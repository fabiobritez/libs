# `uart`: transporte UART sobre una tty de Linux

Transporte UART para Linux 4.1, sobre cualquier tty con `termios`. Un handle
es un nodo (`/dev/ttyAL0`, por ejemplo). Es un flujo de bytes: la librería no
arma tramas ni conoce protocolos. Pone el puerto en modo crudo 8N1, sin
control de flujo, a la velocidad que se le pide, y después lee y escribe
bytes.

El primer uso previsto es una UART de la FPGA (el IP de UART de Altera)
manejada por el driver `altera_uart` del kernel, que la expone como
`/dev/ttyALn`. Qué hay del otro lado de la línea y a qué velocidad habla es
cosa de la aplicación; la librería no depende de nada propio de ese driver.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias: ninguna (`DEPENDS` vacío). Linkear con `-lpthread`.
- Pruebas de PC en `test/test_uart.c`, sobre un par de pseudoterminales del
  kernel (ver «Pruebas de PC»).

## API

```c
#include "uart.h"

const char *uart_version(void);                     /* "0.1.0+<commit>" */

int uart_open(const char *path, unsigned baud, struct uart **out);
int uart_close(struct uart *dev);

int uart_lock(struct uart *dev);
int uart_unlock(struct uart *dev);

int uart_write(struct uart *dev, const uint8_t *buf, size_t len);
int uart_drain(struct uart *dev);
int uart_read(struct uart *dev, uint8_t *buf, size_t len,
              unsigned timeout_ms, size_t *got);
int uart_flush(struct uart *dev);

int uart_set_tap(struct uart *dev,
                 void (*fn)(void *ctx, const uint8_t *tx, size_t tx_len,
                            const uint8_t *rx, size_t rx_len, int result),
                 void *ctx);
```

Ejemplo: una pregunta y su respuesta, sin que otro hilo se meta en el medio.
El nodo y la velocidad los pone la aplicación; lo que se manda es inventado.

```c
static const uint8_t ask[] = { 0x02, 0x10, 0x03 };
struct uart *dev = NULL;
uint8_t answer[8];
size_t got = 0;
int r;

r = uart_open(node, 115200, &dev);  /* node: "/dev/ttyAL0", por ejemplo */
if (r)
	return r;                    /* -ENOENT, -ENOTTY, -EBUSY, -EOPNOTSUPP, ... */
r = uart_lock(dev);
if (!r) {
	uart_flush(dev);             /* lo viejo no es la respuesta */
	r = uart_write(dev, ask, sizeof(ask));
	if (!r)
		r = uart_read(dev, answer, sizeof(answer), 100, &got);
	uart_unlock(dev);
}
/* r == 0 y got < 8: no llegó todo en 100 ms. Eso no es un error. */

uart_close(dev);
```

### Reglas comunes

- Toda función devuelve `0` o `-errno`. **En error no escribe ninguna
  salida** (`*out`, `buf` de lectura, `*got`).
- El orden de los parámetros es: handle, qué, salidas.
- Argumentos inválidos dan `-EINVAL` y **no llegan al kernel** (ni al tap):
  handle, buffer o salida `NULL`, largo `0`, una velocidad sin constante
  `Bnnn`.

### Apertura y cierre

- `uart_open(path, baud, &dev)` abre con
  `O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC`. `O_NOCTTY`: el puerto nunca
  pasa a ser la terminal de control del proceso. `O_NONBLOCK`: la apertura
  no espera portadora, y las esperas de lectura y escritura se hacen con
  `poll()`, donde el tiempo se puede acotar.
- **La ruta tiene que ser una tty.** La comprobación es `tcgetattr` (una
  lectura). Errores: el `errno` de `open` (`-ENOENT`, `-EACCES`, `-EISDIR`);
  `-ENOTTY` si no es una tty (un archivo común, `/dev/null`).
- **Velocidad.** Una de las velocidades estándar de Linux: 50, 75, 110, 134,
  150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400, 57600,
  115200, 230400, 460800, 500000, 576000, 921600, 1000000, 1152000, 1500000,
  2000000, 2500000, 3000000, 3500000 y 4000000. Otra da `-EINVAL` antes de
  abrir el nodo. Velocidades arbitrarias (`BOTHER`, `termios2`) no están.
- **Configuración.** Modo crudo: sin eco, sin modo línea, sin señales, sin
  traducción de CR/LF a la entrada ni a la salida, sin `XON/XOFF`, sin
  chequeo de paridad en la entrada. 8 bits, sin paridad, 1 bit de parada,
  sin `CRTSCTS`, receptor encendido (`CREAD`), líneas de módem ignoradas
  (`CLOCAL`). `VMIN = 1`, `VTIME = 0`. `HUPCL` queda como estaba.
- **Releer.** `tcsetattr` da `0` si el driver tomó *alguna* parte del
  pedido, así que la única forma de saber qué quedó es leerlo de vuelta.
  `uart_open` relee con `tcgetattr` y, si la velocidad, 8N1, el control de
  flujo, `CREAD`, `CLOCAL` o el modo crudo no quedaron como se pidieron, **pone
  de vuelta la configuración anterior, cierra y da `-EOPNOTSUPP`**.
  - Por qué `-EOPNOTSUPP`: el pedido es válido (no es `-EINVAL`, que queda
    para un argumento mal formado y se da sin tocar el nodo) pero este
    dispositivo no lo hace. Es el mismo sentido que tiene en `i2c_open`
    («el adaptador no hace transferencias I2C comunes»), y así la aplicación
    distingue «pedí mal» de «este puerto no puede».
  - **Lo que esto no detecta**: un driver que guarda la velocidad pedida sin
    poder producirla. Es el caso de `altera_uart` con un IP de velocidad fija
    (ver «El driver `altera_uart`»). Para eso está la medición de
    `uart_check -t`.
- **La configuración es estado del nodo en el kernel**: queda después de
  `uart_close` y la hereda el próximo que abra el nodo. `uart_close` no la
  restaura (`uart_check` sí restaura `termios`, con un descriptor propio).
- **Abrir y cerrar mueven el hardware**, aunque no se escriba nada. Según el
  fuente de 4.1 (`serial_core.c`, `tty_port.c`, `altera_uart.c`):
  - la **primera** apertura de un puerto que nadie tenía abierto arranca el
    puerto: `altera_uart_startup` escribe el registro de control (con RTS
    apagado) y el núcleo serie aplica `termios` con `old = NULL`, o sea que
    **reescribe el divisor** con la velocidad guardada en `termios`, que en
    un puerto nunca abierto es la inicial (9600);
  - después, como `CBAUD` no es 0, la apertura **activa RTS y DTR**
    (`tty_port_block_til_ready`, también con `O_NONBLOCK`). En `altera_uart`
    solo RTS tiene efecto;
  - el **último** cierre apaga el puerto: baja RTS y DTR si `HUPCL` está
    puesto, y `altera_uart_shutdown` deja el registro de control en 0 (RTS
    apagado) de todos modos.

  Si el IP tiene el pin RTS conectado (sin verificar), cada apertura y
  cierre es un flanco en esa línea. Con `uart_open` sobre un nodo que otro
  ya tiene abierto, nada de esto pasa: solo se aplica la configuración
  nueva.
- **Doble apertura: `-EBUSY`.** `uart_open` toma `flock(LOCK_EX | LOCK_NB)`
  sobre el nodo, igual que `spi` e `i2c`: una segunda apertura con esta
  librería da `-EBUSY`, en el mismo proceso o desde otro. Es *advisory*: no
  frena a un `getty`, a `cat`, a `stty` ni al firmware si no usa la
  librería. Un `getty` en el mismo puerto se lleva bytes que la aplicación
  espera: eso lo controla quien arma el sistema.
- **Un handle no se usa en el hijo después de `fork`.**
- `uart_close` tiene el contrato de `close(2)` y `free`, igual que `spi`:
  el que llama garantiza que ningún otro hilo usa el handle, ni durante ni
  después; con el handle tomado da `-EBUSY` sin cerrar (ayuda de depuración,
  no protección).
- **Cuánto puede tardar `uart_close`.** Si es el último descriptor del
  puerto, el kernel espera hasta `closing_wait` a que se vacíe el buffer de
  salida *de software*: 30 s por defecto (`tty_port_init`). No espera al
  hardware (ver «Fin de transmisión»).
  Para no depender de eso, `uart_drain` antes de cerrar.

### Hilos y `uart_lock`

- Cada handle tiene un mutex recursivo, y todo su estado (descriptor, tap)
  está bajo ese mutex.
- `uart_lock`/`uart_unlock` toman el handle para una secuencia, típicamente
  escribir una pregunta y leer la respuesta sin que otro hilo escriba o lea
  en el medio. Toda función lo toma aunque el que llama ya lo tenga.
- `uart_unlock` da `-EPERM` si el hilo que llama no tiene el handle.
- **`uart_read` tiene el handle tomado mientras espera.** Un hilo que lee con
  `timeout_ms = 1000` bloquea durante ese segundo a otro que quiera escribir.
  Para leer y escribir a la vez desde dos hilos (full duplex), el lector usa
  tiempos cortos (`uart_check -l` lo hace con 20 ms). Se eligió así porque
  dos lectores simultáneos se repartirían el flujo de bytes, y porque es lo
  que hace atómica una pregunta-respuesta.
- Con Go (cgo): **nunca dejar el handle tomado entre dos llamadas cgo**. La
  secuencia entera va en una sola función C.

### Escritura: `uart_write` y `uart_drain`

- `uart_write(dev, buf, len)` entrega los `len` bytes al kernel, esperando
  (en `poll`, sin límite de tiempo) mientras su buffer de salida esté lleno.
  O entrega todo y da `0`, o da error.
- **`uart_write` no espera a que los bytes salgan.** Esperar es
  `uart_drain` (`tcdrain`). Razones para separarlas: en un flujo de bytes,
  esperar en cada escritura frena al que escribe sin ganar nada; en una
  pregunta-respuesta tampoco hace falta, porque la respuesta no puede llegar
  antes de que la pregunta salga. Hace falta esperar antes de cerrar, antes
  de cambiar la velocidad o para medir tiempos.
- **Qué garantiza `uart_drain`**: que el kernel le entregó al driver todo lo
  escrito. Que el último byte también haya salido del cable depende del
  driver. **En `altera_uart` no**: vuelve cuando el último byte pasó al
  registro de transmisión del IP, con uno o dos bytes todavía saliendo (ver
  «Fin de transmisión»). Quien vaya a cambiar la velocidad o a cerrar justo
  después espera además el tiempo de dos bytes (`20 / baud` segundos), como
  hace `uart_check`.
- En error puede que el kernel ya haya tomado parte de los bytes, y esos
  salen. La función no devuelve cuántos (la firma es «todo o error»); el tap
  sí lo ve (`tx_len`).
- `EINTR` (una señal durante la espera) se devuelve, no se reintenta: el que
  llama puede querer cortar.
- Sin `OPOST`, `\n` sale como `0x0A` y nada más.
- **Si la línea no avanza**, `uart_write` (una vez lleno el buffer del
  kernel) y `uart_drain` esperan para siempre, con el handle tomado; solo una
  señal los corta. Sin `CRTSCTS` el kernel no frena la salida; si el IP se
  sintetizó con CTS y la frena por hardware (sin verificar), un CTS inactivo
  la frenaría.

### Lectura: `uart_read`

`uart_read(dev, buf, len, timeout_ms, &got)` lee hasta `len` bytes, o hasta
que pase `timeout_ms` en total, lo que ocurra primero.

- **Vencer el tiempo no es error**: da `0` y `*got < len`, que puede ser 0.
  Se eligió así, y no `-ETIMEDOUT`, porque con `-ETIMEDOUT` hay dos caminos y
  los dos son malos: o se rompe la regla de «en error no se escriben salidas»
  (devolviendo `got` con el error), o se pierden en silencio los bytes que sí
  llegaron. Un `got` corto es el dato: la aplicación decide si eso es un
  timeout de su protocolo.
- `timeout_ms = 0`: lo que ya está en el kernel, sin esperar.
- El tiempo se mide con `CLOCK_MONOTONIC` (el reloj de la placa arranca en
  1970 y puede saltar). Es tiempo total, no entre bytes.
- **Si un error llega después de haber leído bytes, devuelve `0` con esos
  bytes.** Un error que dura (la tty se colgó) vuelve a aparecer en la
  llamada siguiente; uno pasajero (`EINTR`, una señal) se pierde: el que
  llama ve un `got` corto, como si hubiera vencido el tiempo, y mira su
  propia marca de señal. Solo cuando no leyó nada da `-errno`, y entonces
  `buf` y `*got` no cambian. Los bytes ya leídos nunca se tiran para
  informar un error.
- `-EIO` si la tty se colgó (`read` devuelve fin de archivo: con `VMIN = 1`
  eso solo pasa en un *hangup*). `-EINTR` si una señal cortó la espera sin
  que llegara nada.
- Lee directo en `buf`. El `read(2)` de la disciplina de línea de una tty
  (`n_tty`) devuelve los bytes que copió o falla sin haber copiado ninguno,
  así que un error no deja `buf` a medio escribir; y apenas hay un byte en
  `buf`, el resultado es `0`.
- Si otro proceso lee el mismo nodo (sin la librería, que tiene el `flock`)
  puede llevarse los bytes que `poll` anunció: `read` da `EAGAIN` otra vez y
  el bucle sigue intentando, sin dormir, hasta que llegue algo o se acabe el
  tiempo. El tiempo total se respeta igual, pero gasta CPU: no compartir el
  nodo.
- **No hay aviso de bytes perdidos ni dañados.** Un desborde del receptor
  (*overrun*), un error de trama o de paridad no llegan por `uart_read`: en
  `altera_uart` solo suben los contadores del puerto (`TIOCGICOUNT`,
  `/proc/tty/driver/...`). En un desborde el byte falta; uno con error de
  trama o paridad llega como un byte común. `uart_check` muestra esos
  contadores.

### `uart_flush`

Descarta lo recibido que todavía no se leyó (`tcflush(TCIFLUSH)`). No toca
la salida. Lo que esté en ese momento dentro del hardware (el registro de
recepción) puede llegar después del flush.

### Tap

`uart_set_tap(dev, fn, ctx)` instala un callback para el log de la
herramienta de bring-up. Mismas reglas que el de `i2c` y `spi`:

- se llama después de cada `uart_write` y `uart_read` que pasó la
  validación de argumentos, con el handle tomado y con el valor que devuelve
  la función;
- la firma es la de `i2c` sin la dirección: los dos sentidos con su largo.
  Después de una escritura, `tx` es el buffer de quien llama y `tx_len` los
  bytes que tomó el kernel (en error, quizás menos que los pedidos, incluso
  0), y `rx` es `NULL` con `rx_len = 0`. Después de una lectura, `tx` es
  `NULL` con `tx_len = 0` y `rx`/`rx_len` son los bytes devueltos (`NULL` y
  `0` si no llegó nada). **`tx != NULL` quiere decir escritura**: por eso una
  escritura fallida sin bytes tomados igual lleva `tx`, y así el log sabe de
  qué lado fue el error;
- no se llama en `uart_drain`, `uart_flush` ni `uart_open`: no mueven bytes
  de la aplicación;
- tiene que ser corto y **no puede llamar al handle**. Los punteros valen
  solo durante la llamada. Uno por handle; `NULL` lo saca;
- es una función C con parámetros simples. Con cgo se escribe en C; C nunca
  llama a Go.

No hay corte como en `i2c`: no hay timeouts de un chip que contar.

### El driver `altera_uart` en Linux 4.1

Lo que sigue sale de leer el fuente de 4.1 (`drivers/tty/serial/altera_uart.c`,
`serial_core.c`, `drivers/tty/tty_port.c` y `tty_ioctl.c`; consultado, no
copiado). **Nada de esto se midió.** Lo del IP de Altera está marcado
aparte, porque la documentación del IP no se pudo consultar.

| Tema | Qué hace el driver |
|---|---|
| Nodo | `ttyAL<n>`, mayor 204, menor desde 213. La cantidad de puertos la fija `CONFIG_SERIAL_ALTERA_UART_MAXPORTS` |
| Device tree | `compatible = "altr,uart-1.0"`; `clock-frequency` es el reloj del IP (sin él, el probe falla con `-ENODEV`) |
| Velocidad | En cada `tcsetattr`, y al arrancar el puerto en la primera apertura, escribe el registro divisor con `reloj / baud` (división entera, truncada). Acepta de 0 a 4000000. **No tiene ninguna propiedad de velocidad fija**: escribe el divisor siempre, y le devuelve a `termios` la velocidad pedida, no la obtenida |
| Formato | No tiene registro de formato. Además, en cada `tcsetattr` aplica `tty_termios_copy_hw`: de lo pedido conserva solo `HUPCL`, `CREAD` y `CLOCAL`; **todos los demás bits de `c_cflag` (`CSIZE`, `PARENB`, `CSTOPB`, `CRTSCTS`, `CMSPAR`, ...) vuelven a los de la configuración anterior**. Un cambio de formato pedido por `termios` no queda; lo que se lee es lo que había desde que se registró el puerto (`CS8`, sin paridad, 1 bit de parada en el núcleo serie) |
| Control de flujo | No implementa `CRTSCTS`. `TIOCMSET` maneja el bit RTS del registro de control. `TIOCMGET` informa CTS leyendo el registro de estado, y RTS desde una copia de software (no del hardware). No hay DCD, DSR ni RI |
| FIFO | El driver no usa ninguna: nunca asigna `fifosize`, que queda en 0. Que el IP tenga un solo registro de recepción de un byte es dato del IP, sin verificar |
| Recepción | Por interrupción (RRDY) si el device tree da una IRQ; si no, sondea con un temporizador |
| Errores de recepción | Cuenta break, paridad, desborde y trama en los contadores del puerto (`TIOCGICOUNT`), en cadena: un byte con varios errores suma uno solo, en el primero de ese orden. Después enmascara el estado con `read_status_mask`, que el driver nunca asigna (vale 0; es lo que dice el `FIXME`): **ningún error llega a la tty**. No se inserta `TTY_OVERRUN` ni se marca el byte, y no queda nada en `dmesg`. Solo los contadores |
| Fin de transmisión | `tcdrain` (el `ioctl` `TCSBRK`, que llama a `tty_wait_until_sent`; esa parte de `tty_io.c` no la releí) espera a que el buffer de software del núcleo serie quede vacío y después llama a `uart_wait_until_sent`, que **vuelve enseguida porque `fifosize` es 0**. `tx_empty` (bit TMT) existe pero nadie lo llama. `tcdrain` vuelve con el último byte ya en el registro de transmisión: quedan uno o dos bytes saliendo (cuántos depende del IP, sin verificar) |
| Apertura y cierre | Ver «Apertura y cierre»: la primera apertura reescribe el divisor y activa RTS; el último cierre lo apaga |
| Break | Lo hace (bit TRBK); la librería no lo usa |

Consecuencias para esta librería:

- **8N1 en `termios` no garantiza 8N1 en el cable.** El formato lo fija el
  IP al sintetizarlo, y el driver no lo cambia ni lo informa. Que `uart_open`
  dé `0` dice que `termios` quedó en 8N1; que el IP también lo sea es un dato
  del diseño de la FPGA (sin verificar).
- **Velocidad fija en el IP**: si el IP se sintetizó sin divisor
  programable, escribir el divisor no tendría efecto (sin verificar: no se
  pudo leer la documentación del IP) y `termios` igual diría la velocidad
  pedida. `uart_open` no lo puede detectar. **`uart_check -t` lo mide**: el
  tiempo de mandar N bytes da la velocidad real.
- **Divisor truncado**: con un reloj de 50 MHz y 115200, `50000000 / 115200
  = 434,03`, se escribe 434 y sale 115207 (0,006 % de error). A velocidades
  altas el error crece: a 4000000 el divisor es 12 y sale 4166667 (4 %).
  Esto supone que el IP divide por el valor escrito; si divide por el valor
  más uno, como recuerdo de la documentación del IP, el error es otro (sin
  verificar). Lo mide `-t`.
- **Desbordes**: sin FIFO, la interrupción de recepción tiene que atenderse
  antes de que llegue el byte siguiente: 87 µs a 115200, 10 µs a 1000000. Si
  no, se pierde un byte y solo sube el contador `overrun`. Es lo primero a
  medir (`uart_check -l`). En modo sondeo (sin IRQ), el período del
  temporizador sale de `uart_poll_timeout` del núcleo serie, que no releí;
  que a velocidades altas se pierdan bytes es una deducción, no una
  medición.

Del IP «UART core» de Altera/Intel, de memoria y **sin verificar** contra su
documentación (la página no se pudo descargar): la velocidad puede ser fija
o programable por un registro divisor (opción de generación); bits de datos
(7, 8 o 9), paridad y bits de parada se fijan al generar; RTS/CTS es
opcional; no tiene FIFO.

### Qué quedó afuera

Se agrega cuando una aplicación lo pida; un transporte solo crece:

- paridad, bits de datos o de parada configurables: en `altera_uart` no
  tendrían efecto (ver arriba); en otra UART, se agregan si un uso lo pide;
- control de flujo (RTS/CTS, XON/XOFF), señales de módem, RS-485, break;
- velocidades fuera de la tabla (`BOTHER`);
- tiempo entre bytes (`VTIME`) o lectura hasta un delimitador: se arma
  encima con `uart_read`;
- contadores de errores (`TIOCGICOUNT`) desde la librería: `uart_check` los
  lee con su propio descriptor. Si `board_debug` los quiere, se agrega una
  función;
- restaurar la configuración al cerrar.

### Restricciones del header

- Compila solo con `-std=gnu90 -pedantic -Werror`, y como C++
  (`extern "C"`). `build.sh` lo comprueba en cada build.
- Sin `enum`, sin macros con argumentos, sin campos de bits, sin structs
  públicos, sin `typedef` de structs. Guard `DRIVERS_UART_H`. Versión en
  `UART_VERSION_MAJOR`, `_MINOR`, `_PATCH`.
- Compatible con cgo: tipos simples, handle opaco que reserva la librería
  (`uart_open`), no Go. La velocidad es un número (`115200`), no una
  constante `Bnnn`.

## Pruebas de PC

`test/test_uart.c` corre en `build.sh`: en x86_64 con ASan y UBSan y
linkeada contra el `.a`, y en armv7 bajo `qemu-arm`.

- Sin tty: errores de argumentos, de apertura (`-ENOENT`, `-ENOTTY` en
  `/dev/null` y en un archivo común, `-EISDIR`), velocidades sin constante
  (`-EINVAL` antes de abrir), salidas sin cambio.
- Sobre un par de **pseudoterminales del kernel** (`posix_openpt`):
  - las 30 velocidades con su constante `Bnnn` y el modo crudo, leídos desde
    otro descriptor. **El formato no se prueba**: el pty fuerza por su cuenta
    `CS8` y `CREAD` y borra `PARENB`, así que leer 8N1 ahí no dice nada de la
    librería;
  - segunda apertura `-EBUSY`;
  - escritura y lectura en los dos sentidos con bytes de control (`\n`,
    `\r`, `0x00`, `0xFF`, XON, XOFF);
  - 100 KiB escritos de una vez mientras otro hilo vacía el otro extremo:
    más de lo que entra en el kernel, así que la escritura tiene que pasar
    por la espera en `poll(POLLOUT)` (la prueba no cuenta cuántas veces);
  - una lectura de 1000 bytes en una llamada;
  - lectura corta que vence el tiempo; `timeout_ms = 0`; `uart_flush`; el
    tap y su remoción; el lock;
  - 3 bytes y después el otro extremo se cierra en medio de una lectura:
    `0` con los 3 bytes, y la llamada siguiente da `-EIO` sin tocar las
    salidas.

Un pty **es una tty real del kernel, no un modelo de una UART**: no tiene
velocidad (acepta cualquiera y transfiere al instante), no tiene desbordes,
ni errores de trama, ni un driver que se quede con parte de la
configuración. Prueba lo que hace la librería con una tty y nada más. Si no
se puede crear un pty o abrir su esclavo, esa parte imprime `... skipped` y
no es falla.

## Prueba en la placa: `uart_check`

**Todos los pasos de esta guía son «con acuerdo»**, también el que no lleva
opciones: abrir el nodo ya cambia su configuración (el programa la
restaura), mueve RTS y, si nadie lo tenía abierto, reescribe el divisor
(ver «Apertura y cierre»). El paso sin opciones es el más leve: **no
transmite ningún byte**.

Lo que hace sin opciones:

1. Sin hardware: los mismos errores de argumentos y de apertura que la
   prueba de PC.
2. Si el nodo (`-d`, por defecto `/dev/ttyAL0`, valor de referencia) es una
   consola, **no lo toca**: lo informa y termina con
   `RESULT: FAIL (nothing tested)`. Consola es: lo que liste
   `/proc/consoles`, comparado por la ruta real (un enlace simbólico no lo
   esconde), y siempre `/dev/console`, `/dev/tty` y `/dev/tty0`. Poner en
   modo crudo una consola la rompe.
3. Si otro proceso tiene el nodo abierto (lo busca en `/proc/*/fd`), tampoco
   lo toca. Un proceso cuyos descriptores no se pueden leer se informa como
   `cannot read its descriptors`: de ese no se sabe. Un proceso que abra el
   nodo después de esta búsqueda no se ve.
4. Abre el nodo con un descriptor propio, sin la librería. **Apenas lo abre**
   toma los contadores del puerto y apaga `ECHO`, `ECHONL` e `IXOFF`, que
   pondrían bytes en la línea (un eco de lo que llegue, un XOFF). Queda una
   ventana de microsegundos entre el `open` y ese cambio en la que un byte
   que llegue podría tener eco; los contadores la cubren.
5. Muestra el driver (`/sys/class/tty/<nodo>/device/driver`), `TIOCGSERIAL`,
   la línea del puerto en `/proc/tty/driver/<driver>`, la configuración que
   encontró y cuántos bytes había esperando.
6. Abre el nodo con `uart_open` a la velocidad de `-b` o, si no se da, a la
   que ya tenía en `termios` (así `termios` no cambia de velocidad; el
   divisor de un puerto que nadie había abierto igual se reescribe al abrir,
   en el punto 4). Muestra la configuración que quedó, leída desde afuera, y
   comprueba que sea cruda 8N1 a esa velocidad.
7. Lee lo que hubiera esperando (`timeout_ms = 0`) y lo muestra en hexa sin
   juzgarlo: **esos bytes se consumen**. Después `uart_flush`, una lectura
   de 200 ms que tiene que volver después de 200 ms, `uart_drain` sin nada
   escrito, argumentos inválidos con salidas que no cambian, el tap (ninguna
   llamada rechazada le llega; una por lectura, con los bytes leídos;
   `NULL` lo saca), segunda apertura `-EBUSY`, lock recursivo, `-EPERM`,
   cierre con el handle tomado, y 4 hilos × 1000 secciones bajo el lock.
8. Comprueba con `TIOCGICOUNT` que el driver **no transmitió nada** desde el
   `open` del punto 4 hasta el final de los pasos que no transmiten
   (incluido `-r`). Si el driver no tiene ese `ioctl`, lo informa sin
   juzgar.
9. Al final, si una señal cortó `-t` o `-l`, descarta lo que quedó en la
   cola de salida (`TCOFLUSH`). Pone `termios` exactamente como lo encontró
   (eco incluido), cierra enseguida y comprueba que quedó igual. **Lo que se
   restaura es `termios`, no todo el hardware**: al restaurar, el driver
   vuelve a escribir el divisor con la velocidad original (el puerto sigue
   abierto por el descriptor propio); pero el último cierre deja RTS
   apagado, y en un puerto que nadie había abierto el divisor queda escrito
   con la velocidad de `termios` en vez del valor que tenía el IP.

Las señales (`Ctrl-C`, `SIGTERM`, `SIGHUP`, `SIGQUIT`) cortan la espera en
curso; el programa restaura `termios` y termina con
`RESULT: FAIL (interrupted)`. `SIGPIPE` se ignora. Con `kill -9` no hay
restauración: el nodo queda crudo y a la última velocidad pedida.

### Opciones

| Opción | Efecto | Transmite |
|---|---|---|
| `-d nodo` | El nodo a probar. Por defecto `/dev/ttyAL0` | — |
| `-b baud` | Velocidad. Se puede repetir (hasta 8): la primera es la de la prueba sin opciones y la de `-r`; `-t` y `-l` corren en cada una. Por defecto, la que tenía el nodo | No |
| `-r seg` | Escucha `seg` segundos (1 a 3600) y vuelca lo recibido en hexa y ASCII (los primeros 4096 bytes; cuenta todos), con los contadores de errores. RTS queda activo mientras escucha, y los bytes que lleguen se consumen | No |
| `-t` | Manda `-n` bytes `00 01 02 ... FF 00 ...`, espera que el driver los tome (`uart_drain`), mide el tiempo, y espera además el tiempo de dos bytes antes de seguir | **Sí** |
| `-l` | Lazo TX→RX: ráfagas de 1, 16, 64, 256, 1024, 4096 y 16384 bytes (hasta `-n`) comparadas byte por byte; 20 idas y vueltas de un byte bajo el lock (latencia); un hilo lector y uno escritor a la vez. **Necesita un puente TX–RX** | **Sí** |
| `-n bytes` | Bytes de `-t` y ráfaga más grande de `-l` (1 a 65536; por defecto 4096) | — |

Orden dentro de una corrida: la prueba sin opciones, `-r`, la comprobación
de «nada transmitido», `-t` en cada velocidad, `-l` en cada velocidad, y la
restauración.

### Compilar

```bash
docker/run.sh ./build.sh armv7 bus/uart
```

Deja en `out/armv7/bin/` `uart_check` (dinámico), `uart_check_static` y sus
sumas MD5 y SHA-256.

### Correr

Hace falta root (o permiso sobre el nodo). El nodo lo dice el firmware o el
responsable de la placa; no se supone. `NODO` abajo es ese valor.

**Antes** (no abren el nodo):

- `ls -l /dev/ttyAL*` y `cat /proc/consoles`. Si `NODO` aparece en
  `/proc/consoles`, no seguir con ese nodo: anotarlo.
- Copiar `uart_check` y `uart_check_static` a `/tmp` de la placa (nunca a
  la SD) y comprobar `md5sum` contra `out/armv7/bin/uart_check.MD5SUMS`.
  Usar el dinámico si `toolchain_check` dinámico pasó; si no, el estático.
- Saber, por el responsable de la placa, qué hay conectado a ese puerto y
  si RTS va a algún lado: todos los pasos mueven RTS.

Cada paso, con el acuerdo del responsable para ese comando.

1. **Con acuerdo; no transmite ningún byte.** Sin opciones. Efectos: cambia
   `termios` del nodo y lo restaura al final; RTS se activa mientras corre y
   queda apagado al terminar; si nadie tenía el nodo abierto, reescribe el
   divisor con la velocidad que tenía `termios`; consume los bytes que
   hubiera esperando.

   ```sh
   cd /tmp
   NODO=/dev/ttyAL0     # el que corresponda
   ./uart_check -d $NODO > uart_0.txt 2>&1; echo "exit=$?" >> uart_0.txt
   ```

   Se espera `driver: altera_uart`, `RESULT: PASS (0 failed)` y estas dos
   líneas terminadas en `ok` (así salen, con el relleno):

   ```
     nothing transmitted (TIOCGICOUNT tx)                         ok
     settings put back as found                                   ok
   ```

   Para buscarlas: `grep -E '^  (nothing transmitted|settings put back as found) ' uart_0.txt`.
2. **Con acuerdo; no transmite.** Otras velocidades: el driver reescribe el
   divisor con cada una; al final se restaura `termios`, y con eso el
   divisor vuelve a la velocidad original. Si el programa muere con
   `kill -9`, el nodo queda crudo y a esa velocidad.

   ```sh
   ./uart_check -d $NODO -b 9600 > uart_b9600.txt 2>&1; echo "exit=$?" >> uart_b9600.txt
   ./uart_check -d $NODO -b 921600 > uart_b921600.txt 2>&1; echo "exit=$?" >> uart_b921600.txt
   ```

   Con `altera_uart` se espera que acepte las dos (el driver devuelve la
   pedida aunque el IP sea de velocidad fija). `state=refused` quiere decir
   que el driver no se quedó con esa velocidad.
3. **Con acuerdo; no transmite.** Escuchar 10 segundos, para saber si del
   otro lado hay algo que habla solo. RTS queda activo mientras escucha y los
   bytes que lleguen se consumen (no los recibe nadie más). Con `kill -9`
   el nodo queda crudo.

   ```sh
   ./uart_check -d $NODO -r 10 > uart_r.txt 2>&1; echo "exit=$?" >> uart_r.txt
   ```

   Con `-b` se escucha a otra velocidad. Bytes basura con el contador
   `frame` alto sugieren velocidad o formato distintos de los del otro
   extremo.
4. **Con acuerdo; transmite.** Velocidad real. **Pone bytes en la línea**:
   lo que haya del otro lado los recibe. Solo si el responsable sabe qué hay
   conectado y acepta que reciba `00 01 02 ...`, o si la línea está al aire.

   ```sh
   ./uart_check -d $NODO -b 9600 -b 115200 -t -n 2048 > uart_t.txt 2>&1; echo "exit=$?" >> uart_t.txt
   ```

   Mirar las líneas `SUMMARY tx`: si `measured_baud` sigue a `baud` (cerca
   de 9600 y de 115200), el divisor se programa; **si da lo mismo en las
   dos, la velocidad está fija en el IP**, y ese valor es la velocidad real.
   Dos efectos se compensan en parte: el tiempo medido no incluye los últimos
   uno o dos bytes (`uart_drain` vuelve antes de que salgan), lo que sube el
   valor, y la latencia de las llamadas lo baja. Con 2048 bytes los dos
   pesan menos de 0,1 %.
5. **Con acuerdo; transmite.** Lazo. **Necesita un puente físico entre TX y
   RX del puerto** (y nada más conectado), puesto por el responsable de la
   placa. El driver no ofrece un modo de lazo interno.

   ```sh
   ./uart_check -d $NODO -b 9600 -b 115200 -b 921600 -l -n 16384 > uart_l.txt 2>&1; echo "exit=$?" >> uart_l.txt
   ```

   Si la velocidad es fija (paso 4), alcanza con una sola `-b`. Si sin
   puente no vuelve nada, el programa lo dice en la primera ráfaga y saltea
   el resto de `-l`. Los bytes perdidos o dañados no dejan nada en `dmesg`:
   se ven en `bad` y en los contadores `overrun`, `frame` y `buf_overrun` de
   cada `SUMMARY loop`.

**Después:** traer todos los `.txt`.

### Cómo leer el resultado

Las líneas de comprobación salen con el texto relleno hasta la columna 63 y
después `ok` o `FAIL`: buscarlas por el comienzo, no por la línea entera.

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS` y `exit=0` | Se abrió el nodo y la librería se comportó como dice este documento en todo lo que se pudo probar. No dice nada de lo que haya del otro lado |
| `RESULT: FAIL (nothing tested)` | No se abrió el nodo: ver `state=` en el `SUMMARY` |
| `state=console` | El nodo es una consola: no se tocó |
| `state=in-use` y `held by pid ...` | Otro proceso tiene el nodo abierto (¿un `getty`, el firmware?): no se tocó |
| `pid N: cannot read its descriptors` | De ese proceso no se sabe si tiene el nodo: anotarlo |
| `state=absent` | No existe el nodo |
| `state=refused` | `uart_open` dio `-EOPNOTSUPP`: el driver no se quedó con esa velocidad o con 8N1. La línea `... and the settings are back as before` tiene que terminar en `ok` |
| `state=error` con `-EACCES` | Falta permiso: correrlo como root |
| `driver: ...` | `altera_uart` es lo esperado en un `ttyAL`. Otro nombre: anotarlo |
| `TIOCGSERIAL: ... baud_base N` | En el núcleo serie de 4.1, `baud_base` es el reloj del puerto dividido 16: el reloj del IP es `16 × N` |
| `/proc/tty/driver/...: N: uart:... tx:.. rx:.. oe:..` | Contadores del puerto desde el arranque; `oe` son desbordes. Las líneas de módem de ese renglón no dicen si el IP las tiene: RTS es una copia de software, y qué informa CTS sin el pin conectado está sin verificar |
| `settings found: ...` | Lo que tenía el nodo antes. `canonical (line mode)` es lo normal en un puerto que nadie configuró |
| `echo off: ...` | No se pudo apagar el eco al abrir: un byte que llegara podía tener eco. Lo dice el contador |
| `bytes waiting before ...` | Bytes que llegaron antes de la prueba y nadie leyó: del otro lado algo habló |
| `uart_read, timeout 0: ... bytes that were waiting` y el volcado | Esos bytes, sin juzgar |
| `the line is not quiet` | Llegaron bytes durante la lectura de 200 ms: el otro extremo habla solo |
| la línea `nothing transmitted (TIOCGICOUNT tx)` termina en `FAIL` | **Se transmitieron bytes sin que nadie escribiera**: traer la salida completa y la línea `counters before -t and -l` |
| la línea `settings put back as found` termina en `FAIL` | **El nodo quedó con otro `termios`**: anotar la línea `settings put back` y avisar |
| `SUMMARY tx ... measured_baud=M` | La velocidad real, aproximada. Ver el paso 4 |
| una línea `burst of N: every byte back, in order` que termina en `FAIL` | En el lazo se perdieron, cambiaron o sobraron bytes. Mirar `overrun`, `frame` y `buf_overrun` de esa línea `SUMMARY loop` |
| `round trip of one byte: ... min/max/mean` | Latencia de pregunta-respuesta de un byte; la línea dice cuánto tarda un byte en el cable a esa velocidad |
| `two threads: ...` | Lector y escritor a la vez sobre el mismo handle |
| `RESULT: FAIL (interrupted)` | Se cortó con una señal; `termios` se restauró igual (ver la línea `settings put back`) |
| `RESULT: FAIL (bad options)` | Opciones mal escritas, o una `-b` que no es una velocidad de la tabla |

Las líneas `SUMMARY` tienen formato fijo (`grep '^SUMMARY'`):

```
SUMMARY node=/dev/ttyAL0 state=present driver=altera_uart speed_found=115200 baud_asked=115200 baud_read=115200 cflag=8N1 pending_before=0 pending_after=0 tx_during_test=0 failed=0
SUMMARY listen baud=115200 secs=10 bytes=0 overrun=0 frame=0 parity=0 buf_overrun=0
SUMMARY tx baud=9600 bytes=2048 us=2134000 measured_baud=9597 result=0 icount_tx=2048
SUMMARY loop baud=115200 size=4096 got=4096 bad=0 extra=0 overrun=0 frame=0 buf_overrun=0 result=0
SUMMARY latency baud=115200 rounds=20 ok=20 min_us=180 max_us=400 mean_us=220
SUMMARY threads baud=115200 bytes=4096 got=4096 bad=0 overrun=0
```

(Los valores del ejemplo son ilustrativos, no medidos.)

| Campo | Valor |
|---|---|
| `state` | `present`, `absent`, `console`, `in-use`, `refused` o `error` |
| `speed_found`, `baud_asked`, `baud_read` | Velocidad que tenía el nodo, la pedida a `uart_open` y la que quedó en `termios`; `0` si no es estándar o no se leyó |
| `cflag` | Formato que quedó en `termios` (`8N1`); `none` si no se leyó |
| `pending_before`, `pending_after` | Bytes esperando antes y después de `uart_open`; `-1` si no se pudo leer |
| `tx_during_test` | Bytes que el driver transmitió desde el `open` propio hasta antes de `-t` y `-l`: tiene que ser 0; `-1` si no hay `TIOCGICOUNT` |
| `measured_baud` | `bytes × 10 / segundos` de escribir y esperar a `uart_drain`: supone 10 bits por byte (8N1) |
| `bad`, `extra` | Bytes que no volvieron o volvieron distintos; bytes de más |
| `overrun`, `frame`, `parity`, `buf_overrun` | Lo que subieron los contadores del puerto en ese paso; `-1` si no hay `TIOCGICOUNT` |

## Riesgos y qué medir en la placa

Todo lo anterior sale de leer el fuente de 4.1, no de medir. Lo que conviene
medir la primera vez:

- **Si la velocidad se puede cambiar** o está fija en el IP (paso 4).
- **Desbordes**: a qué velocidad y en qué ráfaga empiezan a perderse bytes
  (paso 5, `overrun` y `bad`), y si el puerto tiene IRQ o va por sondeo.
- **Latencia** de una pregunta-respuesta de un byte (paso 5).
- **Formato real del IP** (bits de datos, paridad, parada): ni la librería
  ni el lazo lo ven, porque el lazo usa el mismo IP de los dos lados. Lo
  dice el diseño de la FPGA, o un osciloscopio.
- **RTS y CTS**: si el IP los tiene conectados, y si CTS inactivo frena la
  transmisión. Si la frena, `uart_write` puede quedar esperando para
  siempre.
- **Cuántos bytes quedan saliendo** cuando vuelve `uart_drain` (uno o dos,
  según el IP).

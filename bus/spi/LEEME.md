# `spi`: transporte SPI sobre `spidev`

Transporte SPI para Linux 4.1 con `spidev`. Un handle es un nodo
(`/dev/spidevB.C`), o sea un chip select. Todo lo que llega al bus pasa por
una de dos funciones, `spi_xfer` (palabras de 8 bits) o `spi_xfer16`
(palabras de 16), y cada llamada es un único `ioctl(SPI_IOC_MESSAGE(1))`.
Es la base de los drivers de chips SPI; el primero va a ser el ADS7953.

- Versión: `0.3.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias: ninguna (`DEPENDS` vacío). Linkear con `-lpthread`.
- No hay pruebas de PC (`test/`): la librería no tiene funciones puras. Los
  caminos de error que no necesitan el bus los prueba `spi_check`.

## API

```c
#include "spi.h"

const char *spi_version(void);                      /* "0.3.0+<commit>" */

int spi_open(const char *path, struct spi **out);   /* "/dev/spidev2.0" */
int spi_close(struct spi *dev);

int spi_lock(struct spi *dev);
int spi_unlock(struct spi *dev);

int spi_set_mode(struct spi *dev, unsigned mode);   /* 0 a 3 */

int spi_xfer(struct spi *dev, const uint8_t *tx, uint8_t *rx, size_t len);
int spi_xfer16(struct spi *dev, const uint16_t *tx, uint16_t *rx,
               size_t words);

int spi_set_tap(struct spi *dev,
                void (*fn)(void *ctx, unsigned bits, const void *tx,
                           const void *rx, size_t words, int result),
                void *ctx);
```

Ejemplo: un ADS7953 en el bloque SPI de la FPGA (palabra de 16 bits), una
palabra por llamada y la secuencia bajo `spi_lock`. El nodo lo pasa la
aplicación: lo fija el device tree de cada placa.

```c
/* Modo manual, DI11 = 0: pide el canal 4, después el 2, y sigue. */
static const uint16_t frames[4] = { 0x1200, 0x1100, 0x0000, 0x0000 };
struct spi *dev = NULL;
uint16_t rx[4];
size_t i;
int r;

r = spi_open(node, &dev);           /* node: "/dev/spidev2.0" hoy */
if (r)
	return r;                    /* -ENOENT, -EACCES, -ENOTTY, -EBUSY, ... */
r = spi_set_mode(dev, 0);           /* lo que pide el chip */
if (!r)
	r = spi_lock(dev);          /* las cuatro tramas, sin nadie en el medio */
for (i = 0; !r && i < 4; i++)
	r = spi_xfer16(dev, &frames[i], &rx[i], 1);  /* CS baja, 16 SCLK, CS sube */
spi_unlock(dev);
/* rx[2] >> 12 == 4 y rx[3] >> 12 == 2: el canal pedido sale dos tramas después */

spi_close(dev);
```

La API es mínima a propósito: el ADS7953, el primer chip, habla con tramas
de 16 SCLK, una por cada flanco de bajada de CS, y eso es exactamente un
`spi_xfer16` de una palabra. Lo que podría hacer falta más adelante está en «Qué
quedó afuera».

### Reglas comunes

- Toda función devuelve `0` o `-errno`. **En error no escribe ninguna salida**
  (`*out`, `rx`).
- El orden de los parámetros es: handle, qué, salidas.
- Argumentos inválidos dan `-EINVAL` y **no llegan al kernel** (ni al tap): handle o
  salida `NULL`, `len` o `words` en cero, `tx` y `rx` en `NULL` a la vez,
  modo mayor que 3.
- Más de 4096 bytes (`spi_xfer`) o 2048 palabras (`spi_xfer16`) da
  `-EMSGSIZE`, también sin llegar al kernel ni al tap (ver «Largo máximo»).

### Apertura y cierre

- **La ruta tiene que ser un nodo `spidev`.** `spi_open` abre con
  `O_RDWR | O_CLOEXEC` y comprueba con `SPI_IOC_RD_MODE` (una lectura).
  No hace un `stat` antes: abrir otro dispositivo de caracteres y mandarle
  ese `ioctl` puede tener efectos en ese dispositivo. Errores: el `errno` de
  `open` (`-ENOENT`, `-EACCES`, `-EISDIR` en un directorio); `-ENOTTY` si
  no responde el `ioctl` (un archivo común, `/dev/null`). **No cambia nada
  del nodo**: ni modo, ni velocidad, ni bits por palabra.
- **Doble apertura: `-EBUSY`.** `spi_open` toma `flock(LOCK_EX | LOCK_NB)`
  sobre el nodo: abrir dos veces el mismo nodo con esta librería da
  `-EBUSY`, en el mismo proceso o desde otro. Dos handles serían dos mutex
  para un solo chip select. Es un lock *advisory*: no frena a un programa que
  no lo toma (un `spidev_test`, o las lecturas de configuración de
  `spi_check`, que usan un descriptor propio sin `flock`). **No es el
  mecanismo de exclusión entre hilos**: para eso está el mutex.
- **Un handle no se usa en el hijo después de `fork`**: el descriptor (y su
  `flock`) se heredan, pero el mutex no tiene sentido en otro proceso.
- `spi_close` tiene el contrato de `close(2)` y `free`: **el que llama
  garantiza que ningún otro hilo usa el handle, ni durante ni después**. Como
  ayuda de depuración, si el mutex está tomado (`pthread_mutex_destroy` da
  `EBUSY`) devuelve `-EBUSY` sin cerrar nada. Eso detecta algunos errores de
  uso; no es una protección. Si no, libera el handle siempre; un error de
  `close(2)` se informa, pero Linux libera el descriptor y el `flock` igual.

### Hilos y `spi_lock`

- Cada handle tiene un mutex recursivo, y todo su estado (descriptor,
  buffer de recepción, tap) está bajo ese mutex. El tamaño de palabra no es
  estado: va en cada transferencia.
- **El lock es por chip select, no por bus.** Dos nodos del mismo
  controlador (`spidev0.0` y un futuro `spidev0.1`) tienen handles y mutex
  distintos. El kernel serializa los mensajes de un controlador, así que dos
  tramas nunca se mezclan, pero entre dos `spi_xfer` de una secuencia bajo
  `spi_lock` puede pasar una trama a otro chip select del mismo bus. Para SPI
  eso no importa (cada chip mira solo su CS), salvo que la secuencia
  dependa de algo compartido, como un pin de la FPGA: eso lo coordina la
  aplicación. En la placa hay un solo chip select por controlador.
- `spi_lock`/`spi_unlock` toman el handle para una secuencia. Toda función
  lo toma aunque el que llama ya lo tenga, así que se pueden anidar.
- `spi_unlock` da `-EPERM` si el hilo que llama no tiene el handle (es el
  error de glibc para un mutex recursivo ajeno o libre).
- El kernel ya hace atómica cada transferencia. `spi_lock` sirve para
  secuencias: en el ADS7953, el dato del canal pedido en la trama N sale en
  la N + 2; o una trama que necesita antes un pin de la FPGA.
- Con Go (cgo): **nunca dejar el handle tomado entre dos llamadas cgo**. La
  secuencia entera va en una sola función C. Una goroutine puede cambiar de
  hilo entre llamadas, y entonces `spi_unlock` daría `-EPERM`.

### Modo: `spi_set_mode`

Hace falta. El modo lo pide el chip (el ADS7953 es modo 0: lee SDI en el
flanco de subida y cambia SDO en el de bajada, con SCLK en reposo bajo), y
el device tree deja `spidev0.0` y `spidev1.0` en modo 1. `spidev` no permite
pasar el modo por transferencia: es estado del nodo.

- `mode` es 0 a 3 (bit 0 CPHA, bit 1 CPOL). Lee el modo con
  `SPI_IOC_RD_MODE32`, cambia solo esos dos bits y escribe con
  `SPI_IOC_WR_MODE32`. **Los demás flags (`CS_HIGH`, `LSB_FIRST`, `3WIRE`,
  `LOOP`) quedan como estaban**: son de la placa, los pone el device tree.
  Se usa la forma de 32 bits porque la de 8 borra los flags de los bits 8 a
  11. Los headers del toolchain (Linux 3.1) no traen `MODE32`; la librería
  define el número, que existe desde Linux 3.15.
- Si el modo ya es el pedido no escribe nada (no llama a `spi_setup()`).
- **Cambia estado del nodo en el kernel: vale para todos los que lo abran,
  persiste después de `spi_close` y lo hereda el próximo que abra el nodo**,
  hasta que alguien lo vuelva a escribir o se reinicie. En 4.1,
  `SPI_IOC_WR_MODE` modifica `spi->mode` del `spi_device`. Por eso el driver
  de un chip fija el modo antes de hablar y no supone el que encontró.
- Si el controlador no soporta el modo, el kernel da `-EINVAL` y deja el modo
  anterior (`spi_setup()` falla y `spidev` restaura `spi->mode`).
- Un cambio que el kernel acepta corre `spi_setup()`, que deja el chip
  select en su nivel inactivo; con `cs-gpios` en el device tree eso mueve el
  GPIO (al nivel inactivo, donde ya debería estar).

### Velocidad: la del nodo

No hay función de velocidad: cada transferencia va con `speed_hz = 0`, o sea
la velocidad por defecto del nodo (`SPI_IOC_RD_MAX_SPEED_HZ`), que el device
tree fija por chip select (`spi-max-frequency`). Razones:

- el controlador Altera ignora la velocidad: la SCLK es la del IP;
- en el DesignWare lo pedido no es lo obtenido (divisor par, truncado a 16
  bits, puede salir más rápido que lo pedido: ver «Los dos controladores»);
- agregarla después no rompe nada; sacarla, sí.

En 4.1 otro programa puede cambiar la velocidad por defecto con
`SPI_IOC_WR_MAX_SPEED_HZ`, y el cambio dura hasta que se cierra el último
descriptor del nodo. La librería nunca la escribe.

### Tamaño de palabra: `spi_xfer` y `spi_xfer16`

El tamaño de palabra va en cada transferencia (`bits_per_word` = 8 o 16), así
que el que haya dejado otro usuario en el nodo no aplica, y el handle no
guarda nada. Cuál usar lo decide el hardware:

- **En el bloque SPI de la FPGA el ancho de palabra lo fija el bloque** (dato
  informado: en el nodo del ADS7953 son 16 bits de datos) y cada palabra es
  una trama del hardware. El driver `spi_altera` de 4.1 no compara el
  `bits_per_word` pedido con ese ancho: solo decide si toma 1 o 2 bytes del
  buffer por palabra. **En un bloque de 16 bits no se usa `spi_xfer`**: cada
  byte saldría como una trama de 16 bits propia (el byte en los 8 bits
  bajos y ceros arriba).
- En el DesignWare el ancho lo elige la transferencia (8 o 16).

#### Orden de bytes

`spi_xfer16` recibe y devuelve palabras, no bytes. **El valor es la palabra
tal como sale al cable, con el bit más significativo primero**: `0x1200`
manda `0001 0010 0000 0000`. El que llama no piensa en el orden de bytes,
porque en 4.1 `spidev` y los dos drivers leen la palabra del buffer como un
`uint16_t` nativo de la CPU:

- `spi_altera`: `tx[2k] | tx[2k+1] << 8` al registro de datos, y lo recibido
  al revés; o sea, little endian, que es el orden del ARM;
- `spi-dw`: `*(u16 *)tx` y `*(u16 *)rx`, el orden de la CPU;
- `spidev` copia el buffer tal cual, y el largo en bytes es `2 × words` (el
  núcleo exige que sea múltiplo de 2 con palabras de 9 a 16 bits).

En este ARM la palabra `0x1200` queda en memoria como `00 12`.

Con `spi_xfer` (8 bits) el orden en memoria es el orden en el cable (MSB
primero de `tx[0]`).

#### Chip select entre las palabras de una misma llamada

Según el fuente de 4.1:

| Controlador | Entre palabras de una llamada |
|---|---|
| `spi_altera` (FPGA) | **CS queda bajo durante toda la llamada**: el driver fuerza SS_n con el bit `SSO` al empezar el mensaje y lo suelta al final. Cada palabra es una trama del bloque, pero sin subir CS |
| `spi-dw` (HPS), CS nativo | Lo maneja el hardware: queda bajo mientras la FIFO tiene datos. Si la FIFO se vacía en el medio (la interrupción llegó tarde), sube. Con CPHA = 0 algunos SSI de Synopsys lo suben entre palabras (sin medir, ver «Riesgos») |
| `spi-dw` con `cs-gpios` | El núcleo SPI baja el GPIO al empezar el mensaje y lo sube al final: toda la llamada |

Por eso **un chip que necesita CS por trama, como el ADS7953, se maneja con
una palabra por llamada** (`spi_xfer16(dev, &w, &r, 1)`), y la secuencia de
tramas se arma con `spi_lock`/`spi_unlock`. Varias palabras en una llamada
sirven para un chip que acepta varias palabras con un solo CS.

### `spi_xfer` y `spi_xfer16`

Las mismas reglas para las dos; `spi_xfer16` cuenta palabras en vez de
bytes.

- Un solo `ioctl(SPI_IOC_MESSAGE(1))` con una transferencia de `len` bytes
  (o `words` palabras), full duplex, a la velocidad del nodo: sale `tx` y
  entra lo que llega en `rx`, en el mismo orden.
- CS se baja al empezar y se sube al terminar. **Salvedad del DesignWare**:
  con el CS nativo, el hardware lo mantiene bajo solo mientras la FIFO tiene
  datos (ver «Los dos controladores»).
- `tx` en `NULL`: se mandan ceros (lo dice `spidev.h`, y los dos drivers lo
  hacen así). Es "solo leer", pero MOSI igual se mueve.
- `rx` en `NULL`: lo que llega se descarta. Es "solo escribir".
- Los dos en `NULL` dan `-EINVAL`. `len` o `words` en cero da `-EINVAL`.
- `tx` y `rx` pueden ser el mismo buffer: el kernel copia `tx` antes de
  transmitir, y `rx` se escribe al final.
- `tx` nunca se modifica.

### Largo máximo

`spidev` tiene un buffer de rebote de `bufsiz` bytes para `tx` y otro para
`rx`. `bufsiz` es un parámetro del módulo (4096 por defecto, se ve en
`/sys/module/spidev/parameters/bufsiz`) y pasarlo da `-EMSGSIZE`.

La librería fija su propio máximo en **4096 bytes** (2048 palabras de 16
bits) y da `-EMSGSIZE` arriba de eso
sin llegar al kernel: es el mismo código que daría el kernel con el valor
por defecto, así que "demasiado largo" es un solo error venga de donde
venga. Si en la placa `bufsiz` fuera menor, el error de 4.1 llega igual
(`-EMSGSIZE`). Si fuera mayor, la librería no lo aprovecha. El máximo es
fijo para no depender de un archivo de `sysfs` en cada apertura; el handle
tiene un buffer de 4096 bytes (ver «Salidas sin cambio»).

### Errores

**El `errno` del kernel llega sin cambios.** Según el fuente de Linux 4.1:

| Código | De dónde sale |
|---|---|
| `-EINVAL` | `spi_setup()` rechaza un modo; el núcleo SPI rechaza la transferencia (`__spi_validate`) |
| `-EMSGSIZE` | `len` mayor que `bufsiz` de `spidev` |
| `-EFAULT` | un buffer del que llama que el kernel no puede leer (`tx`) |
| `-ETIMEDOUT` | DesignWare: la transferencia no terminó en `2 × (len × 8 / velocidad) + 100 ms` |
| `-EIO` | DesignWare: desborde de FIFO. También lo da la librería si el kernel informa menos bytes que `len` (en 4.1 no pasa: `spidev` devuelve siempre el total) |
| `-ESHUTDOWN` | el `spi_device` se quitó con el nodo abierto |
| `-ENOMEM` | el kernel no pudo reservar memoria para el mensaje |

El driver de Altera puede dar `-EREMOTEIO` si transfiere menos palabras que
las pedidas, pero con palabras de 8 bits su cuenta es siempre `len`: no
ocurre con esta librería.

**`EINTR`**: se devuelve `-EINTR` y no se reintenta: repetir una trama puede
repetir una escritura que ya llegó al chip. En 4.1 no debería ocurrir:
`spidev` toma su lock con `mutex_lock` y espera con `wait_for_completion`,
y ninguno de los dos se interrumpe con una señal. Una señal que llega en
medio de una transferencia se atiende cuando la transferencia termina.

### Salidas sin cambio

En `drivers/spi/spidev.c` de 4.1 (`spidev_message`), el kernel copia `rx` al
espacio de usuario solo si la transferencia terminó bien, pero lo copia de a
una transferencia y corta en la primera falla: un `-EFAULT` a mitad de la
copia deja parte de `rx` escrito. Para no depender de eso, `spi_xfer` y
`spi_xfer16` reciben en un buffer propio del handle (4096 bytes, alineado
para palabras de 16 bits) y copian a `rx` solo si el
`ioctl` salió bien y con el largo completo.

### Tap

`spi_set_tap(dev, fn, ctx)` instala un callback para el log de la
herramienta de bring-up, o para que un programa de prueba vea toda trama
que sale por un nodo:

- se llama después de cada `spi_xfer` y `spi_xfer16` que pasó la validación
  de argumentos, con el mismo valor que devuelve la función: después de
  cada **intento** de transferencia. Si el kernel falla antes de mandar
  (por ejemplo `-EFAULT`), no salió ninguna trama y el tap se llama igual,
  con ese resultado. Cuando la trama sale, el tap la ve **después**: no
  puede frenarla ni cambiar el resultado;
- `bits` dice qué apuntan `tx` y `rx`: `8`, `uint8_t` (`spi_xfer`); `16`,
  `uint16_t` (`spi_xfer16`). `words` es la cantidad pedida, en palabras de
  ese ancho (en `spi_xfer`, bytes);
- `tx` es el del que llama: `NULL` si pasó `NULL`, y entonces salieron
  ceros. En un `-EFAULT`, `tx` puede no ser legible: el tap que lo copia
  tiene que mirar `result` antes;
- `rx` es `NULL` salvo que `result` sea `0` y el que llama haya pedido `rx`.
  Es el buffer propio del handle, y el tap se llama antes de copiarlo al del
  que llama: si `rx` y `tx` son el mismo buffer, el tap ve igual lo que se
  mandó;
- se llama con el handle tomado: tiene que ser corto y **no puede llamar al
  handle**. Los punteros valen solo durante la llamada: el que quiera
  guardarlos, los copia;
- hay uno solo por handle. Pasar `NULL` lo saca;
- es una función C con parámetros simples. Con cgo se escribe en C (en el
  preámbulo); C nunca llama a Go.

No hay corte como en `i2c`: en SPI no hay ACK ni timeouts del chip que
contar.

### Los dos controladores en Linux 4.1

| | DesignWare (`spi-dw`, `spidev0.0`, `spidev1.0`) | Altera (`spi-altera`, `spidev2.0`) |
|---|---|---|
| Modos | 0 a 3 (`mode_bits` = CPOL, CPHA, LOOP). `CS_HIGH`, `LSB_FIRST` y `3WIRE` no | **Solo el que tiene el IP**: el driver solo declara `CS_HIGH`, así que `spi_set_mode` con CPOL o CPHA da `-EINVAL`. CPOL y CPHA se fijan al sintetizar el IP en la FPGA |
| Velocidad | Divisor par del reloj del controlador (`spi_m_clk`): `div = (reloj / hz + 1) & ~1`, `SCLK = reloj / div`. El divisor mínimo es 2: la SCLK máxima real es `reloj / 2` | **Se ignora**: el driver no tiene `setup_transfer`. SCLK la fija el bloque y depende de la placa (dato informado). `RD_MAX_SPEED_HZ` muestra el device tree, no el reloj real |
| Bits por palabra | 8 o 16 | 1 a 16 en el driver, pero el ancho real lo fija el bloque (16 en el nodo del ADS7953, dato informado) |
| Chip select | Lo maneja el hardware mientras la FIFO tiene datos (o un GPIO durante todo el mensaje, si el device tree tiene `cs-gpios`) | El driver fuerza SS_n (bit `SSO`) durante todo el mensaje, también entre palabras |
| Timeout | Sí: `-ETIMEDOUT` | **No**: con interrupción espera para siempre; sin interrupción, sondea para siempre |

Consecuencias para el que usa la librería y para el device tree:

- **DesignWare, la velocidad puede salir más alta que la pedida.** Con el
  divisor redondeado a par, si `reloj / hz` es par y no exacto, el divisor
  queda abajo. Ejemplo con un reloj de 200 MHz: un `spi-max-frequency` de
  19 MHz da `div = 10` y sale 20 MHz. Para no pasar el máximo de un chip, el
  device tree tiene que pedir exactamente `reloj / (2k)`. `spi_check`
  muestra el reloj si `debugfs` está montado.
- **DesignWare, velocidades muy bajas salen mal**: el divisor es de 16 bits y
  en 4.1 se trunca sin aviso. No bajar de `reloj / 65534` (unos 3 kHz con
  200 MHz).
- **DesignWare, CS en transferencias largas**: el CS nativo baja mientras hay
  datos en la FIFO. La FIFO del Cyclone V es de 256 palabras según el
  manual; una transferencia más larga depende de que la interrupción
  rellene a tiempo, y si no llega, CS puede subir en el medio. Hasta
  medirlo, tramas de hasta 256 bytes.
- **Altera, el modo no se puede cambiar desde Linux.** El driver de un chip
  en el bloque de la FPGA igual llama a `spi_set_mode` con el modo que necesita: si
  coincide con lo que informa el nodo (0), da `0` sin escribir; si no,
  `-EINVAL`, que es la respuesta correcta.
- **Altera, el ancho de palabra lo fija el bloque.** En un bloque de 16 bits
  se usa `spi_xfer16`; con `spi_xfer` cada byte saldría como una trama de 16
  bits propia.
- **Altera, una transferencia puede colgarse sin vuelta atrás** si el IP no
  responde (FPGA sin configurar, bridge apagado): el proceso queda en estado
  `D`, no se puede matar, y un acceso a la FPGA sin componente puede colgar el
  bus del SoC. Antes de transferir en un nodo de la FPGA, la FPGA tiene que estar
  cargada.
- Los dos mandan ceros con `tx` en `NULL`.

### Qué quedó afuera

Se agrega cuando un chip o una herramienta lo pida; un transporte solo crece,
así que agregar no rompe a nadie:

- **Velocidad por handle** (`spi_set_speed`): ver «Velocidad». Si un chip
  necesita ir más lento que lo que fija el device tree para su chip select,
  se agrega.
- **Leer la configuración** (`spi_get_mode` o similar): ningún driver de chip
  la necesita, porque fija el modo que pide. `spi_check` la lee con sus
  propios `ioctl` (`SPI_IOC_RD_*`) sobre un descriptor aparte, y así comprueba
  desde afuera lo que hizo la librería. Si `board_debug` la quiere mostrar,
  se agrega.
- **Varias tramas en un `ioctl`** (`SPI_IOC_MESSAGE(n)` con `cs_change`): el
  ADS7953 en modo auto lee 16 canales con 16 `spi_xfer16`. Si el costo de un
  `ioctl` por trama resultara importante, se agrega una función para N
  tramas.
- **Corte**: `i2c` lo tiene para no esperar timeouts en un bus trabado. En
  SPI no hay ACK ni timeouts del chip que contar, así que no se agrega. El
  tap sí está (ver «Tap»).

### Restricciones del header

- Compila solo con `-std=gnu90 -pedantic -Werror`, y como C++ (`extern "C"`).
  `build.sh` lo comprueba en cada build.
- Sin `enum`, sin macros con argumentos, sin campos de bits, sin structs
  públicos que declare el que llama, sin `typedef` de structs. No define
  `SPI_MODE_0` y compañía: chocarían con `linux/spi/spidev.h`. Los modos son
  los números 0 a 3.
- Guard `DRIVERS_SPI_H`. Versión en `SPI_VERSION_MAJOR`, `_MINOR`, `_PATCH`.
- Compatible con cgo: tipos simples (`unsigned`, `size_t`, `uint8_t`),
  handle opaco como puntero, sin macros que haya que llamar. El handle lo
  reserva la librería (`spi_open`), no Go.

## Prueba en la placa: `spi_check`

**Sin opciones no emite ninguna trama y no escribe ningún modo.** No sabemos
qué chip hay en cada nodo, y una trama SPI siempre escribe algo en MOSI.
Qué hace sin opciones:

1. Informa `bufsiz` de `spidev` y, si `debugfs` está montado, el reloj de los
   DesignWare (`spi_m_clk`).
2. Sin hardware: errores de `spi_open` (ruta que no existe, `/dev/null`, un
   directorio, un archivo común en `/tmp`) y `-EINVAL` con handle `NULL`
   (también `spi_set_tap`).
3. Por cada nodo (`/dev/spidev0.0`, `1.0`, `2.0`): lo abre (ausente se
   informa y no es falla), muestra el driver del controlador y la
   configuración que tiene el kernel: modo con sus flags, orden de bits,
   bits por palabra y velocidad máxima. La compara con la sección 1 de
   `ideas.md` (solo informa).
4. Prueba lo que no emite tramas:
   - argumentos inválidos de `spi_xfer`, `spi_xfer16` y `spi_set_mode`, con
     salidas centinela que no cambian, con el tap puesto (ver abajo);
   - un error del kernel sin trama: `spi_xfer` y `spi_xfer16` con un `tx` que
     el kernel no puede leer (una página sin permisos). En 4.1, `spidev` copia `tx` antes
     de empezar la transferencia, así que da `-EFAULT` sin tocar el bus. Se
     comprueba que el código llega sin cambios y que `rx` no cambia, que el
     tap ve las dos llamadas (ancho, palabras, el mismo `tx`, `rx` en
     `NULL`, `-EFAULT`) y que, después de pasar `NULL`, una tercera llamada
     igual da `-EFAULT` y ya no le llega. Solo si esto corrió (y
     `spi_set_tap` dio 0) cuenta el check de que ninguna llamada rechazada
     llegó al tap; si no, sale como `skipped`;
   - `spi_set_mode` con el modo que ya tiene el nodo (la librería no escribe
     nada) y el nodo queda igual, leído desde afuera. Si no se pudo leer el
     modo, esta prueba se saltea: nunca se usa un modo por defecto;
   - la segunda apertura del mismo nodo da `-EBUSY` (`flock`);
   - `lock`/`unlock` recursivo, `unlock` sin lock y desde otro hilo
     (`-EPERM`), `close` con el handle tomado (`-EBUSY`, sin cerrar);
   - 4 hilos haciendo 1000 secciones bajo `spi_lock`: nunca dos adentro a
     la vez.
5. Al final, una línea `SUMMARY` por nodo (ver abajo). Si no se pudo abrir
   ningún nodo, el resultado es `RESULT: FAIL (nothing tested)`: un `PASS`
   nunca quiere decir "no probé nada".

Con `-m` (sin tramas): en cada nodo cambia CPHA, lo lee de vuelta, cierra,
mira si el cambio persiste, y restaura el modo original. En los DesignWare
mide que el modo es estado del nodo y que los demás flags quedan; en el
Altera tiene que dar `-EINVAL` y dejar el modo igual. Mientras el modo está
cambiado quedan bloqueadas las señales de terminal y `SIGPIPE`, para que un
Ctrl-C o un `| tee` que se corta no dejen el nodo en otro modo.
`spi_setup()` en 4.1 no escribe registros del DesignWare (el modo se aplica
recién en la próxima transferencia; con `cs-gpios` lleva el GPIO a
inactivo) y en el Altera falla antes de tocar nada.

### Transferencias con `-x`: escriben en el chip

**`-x` emite tramas.** Lo que se manda por MOSI lo interpreta el chip que esté
en ese chip select: hay que saber qué hay conectado y qué hace cada byte.
En un chip desconocido, una trama puede escribir un registro, una EEPROM o
una salida. Pedir permiso antes, igual que con cualquier escritura.

Ejemplo para el ADS7953. El nodo se pasa por opción: hoy es `spidev2.0`,
pero lo fija el device tree y puede cambiar.

```sh
NODO=/dev/spidev2.0
./spi_check -n $NODO -x $NODO -M 0 -b 16 -w 1200 -w 1100 -w 0000 -w 0000
```

- `-x nodo`: el nodo al que van las tramas. Se prueba además como los demás.
- `-M modo`: **obligatorio**. Modo para las tramas, con `spi_set_mode`; se
  restaura al terminar. Sin un modo explícito la trama saldría con el que
  tenga el nodo, y el chip leería cualquier cosa. Si el kernel lo rechaza,
  no se manda ninguna trama.
- `-b 16`: palabras de 16 bits. Cada `-w` toma palabras de 4 dígitos
  hexadecimales (`-w 1200`, o varias: `-w 1200:1100`) y **cada palabra sale
  sola, con su propio `spi_xfer16`** (CS sube entre palabras). Con `-b 16`
  no hay `-W` ni `-r`. Sin `-b`, las tramas son de 8 bits.
- `-w hex`: una trama full duplex. Dígitos de a pares; se ignoran espacios,
  `:`, `,`, `.` y `-` (`-w 1200`, `-w 12:00`).
- `-W hex`: una trama solo de escritura (`rx` en `NULL`). Solo 8 bits.
- `-r n`: una trama solo de lectura de `n` bytes (`tx` en `NULL`: manda
  ceros). Solo 8 bits.
- Con 8 bits, cada `-w`, `-W` o `-r` es un `spi_xfer`, con su propio CS, en
  el orden dado, a la velocidad del nodo. Hasta 32 opciones de hasta 4096
  bytes.
- Los números (`-M`, `-b`, `-r`) son decimales sin signo ni espacios.

**En el nodo del ADS7953 (bloque de 16 bits) no se usa `-x` sin `-b 16`**:
cada byte saldría como una trama de 16 bits, que el chip toma como comando.

Por cada trama muestra lo que salió, lo que llegó (`rx (not checked)`), el
resultado y el tiempo; con `-b 16`, como palabras (`tx 0x1200 rx 0x....`).
Con el tap puesto durante las tramas, comprueba que se llamó una vez por
transferencia, con el ancho, la cantidad de palabras, lo que salió, lo que
llegó (o `NULL` con `-W` o si hubo error) y el resultado.
**El programa no valida la respuesta**: con MISO al aire también da `0`. Lo
que llegó lo interpreta la persona, con el datasheet del chip.

En el ejemplo, cada trama `0x1000 | canal << 7` es "modo manual, siguiente
canal, sin tocar rango ni GPIO": DI15-12 = `0001`, DI11 = 0, DI10-7 =
canal. `0x1200` pide el canal 4 y `0x1100` el canal 2; `0x0000` es
"seguir en el modo actual", que no cambia nada. Escribe el registro de
control de modo del ADC, nada más; salvo que un programa anterior haya
cortado una secuencia de programación del chip a la mitad: en ese caso estas
tramas se toman como datos de esa secuencia, y hay que apagar y prender el
chip antes de probar. El dato del canal pedido en una trama
sale dos tramas después, así que en la **tercera respuesta** los 4 bits altos
tienen que valer `4` (`0x4...`) y en la **cuarta**, `2` (`0x2...`), salvo que
alguien haya programado antes DI04 = 1 (entonces salen los GPIO). Dos
canales distintos en el orden esperado confirman el modo, el CS por trama y
el ancho de palabra; con MISO flotando o pegado a un nivel no salen así.

### Opciones

| Opción | Efecto |
|---|---|
| `-n nodo` | Solo ese nodo. Se puede repetir. Por defecto los tres |
| `-m` | Cambia CPHA de cada nodo y lo restaura. Ninguna trama |
| `-x nodo` | Manda a ese nodo las tramas de `-w`, `-W` y `-r`. **Escribe en el chip** |
| `-M modo` | Modo 0 a 3 para esas tramas; obligatorio con `-x`; se restaura |
| `-b 16` | Palabras de 16 bits: cada palabra de `-w` es un `spi_xfer16` propio. Sin `-W` ni `-r` |
| `-w hex`, `-W hex`, `-r n` | Una trama full duplex, solo escritura o solo lectura |

### Compilar

```bash
docker/run.sh ./build.sh armv7 bus/spi
```

Deja en `out/armv7/bin/` `spi_check` (dinámico), `spi_check_static` y sus
sumas MD5 y SHA-256.

### Correr

Con el firmware detenido, y solo con permiso. Hace falta root (o permiso
sobre `/dev/spidev*`). Para ver el reloj de los DesignWare, `debugfs` montado
(`mount -t debugfs none /sys/kernel/debug`; si no está, solo falta ese dato).

1. Antes de empezar, que no haya procesos colgados en el kernel:

   ```sh
   grep -l 'State:.*(disk sleep)' /proc/[0-9]*/status
   ```

   Tiene que no mostrar nada. Cada línea es un proceso en estado `D`; para
   ver cuál es, `cat` de esa ruta con `status` cambiado por `cmdline`. Se lee
   `/proc` directamente porque el `ps` de BusyBox muestra la columna `STAT`
   o no según cómo se compiló (con `CONFIG_DESKTOP` el formato por defecto es
   `PID USER TIME COMMAND`, sin estado). Si el `ps` de la placa la muestra
   (`PID USER VSZ STAT COMMAND`), sirve también
   `ps | grep ' D ' | grep -v grep`.

   Un proceso en estado `D` que usó un `spidev` tiene tomado el lock del
   nodo en el kernel. Ese lock no se interrumpe: hasta el `ioctl` de lectura
   de modo de `spi_open` quedaría esperando para siempre. Si hay uno, o si
   `spi_check` se cuelga al abrir un nodo, hay que reiniciar la placa.
2. Copiar `spi_check` y `spi_check_static` a `/tmp` de la placa. No a la SD.
3. En la placa:

   ```sh
   cd /tmp
   chmod +x spi_check spi_check_static
   md5sum spi_check spi_check_static
   ```

   La salida tiene que coincidir con las sumas de `out/armv7/bin/`. Usar el
   dinámico si `toolchain_check` dinámico pasó; si no, `spi_check_static`.
4. Sin opciones: no emite tramas ni escribe ningún modo.

   ```sh
   ./spi_check > spi_0.txt 2>&1; echo "exit=$?" >> spi_0.txt
   ```

5. Traer de vuelta `spi_0.txt`.

#### Solo con acuerdo: `-m` y `-x`

Estas dos corridas cambian estado del kernel o escriben en un chip. No son
parte de la prueba normal: se hacen solo si quien es responsable de la placa
lo acordó, un nodo por vez, y cada una a su propio archivo.

- **`-m`** cambia el modo (CPHA) de cada nodo y lo restaura. No emite
  tramas, pero mientras dura el nodo queda en otro modo, y si el programa
  muere en el medio (por ejemplo con `kill -9`) queda así.

  ```sh
  ./spi_check -m > spi_m.txt 2>&1; echo "exit=$?" >> spi_m.txt
  ```

- **`-x`** emite tramas: escribe en el chip que haya en ese chip select.
  Solo si se sabe qué chip hay. **En un nodo de la FPGA, la FPGA tiene que
  estar cargada antes de cualquier `-x`.** En el nodo del ADS7953, siempre
  con `-b 16`.

  ```sh
  NODO=/dev/spidev2.0   # el del ADS7953 según el device tree
  ./spi_check -n $NODO -x $NODO -M 0 -b 16 -w 1200 -w 1100 -w 0000 -w 0000 > spi_x.txt 2>&1; echo "exit=$?" >> spi_x.txt
  ```

  Si se cuelga, no va a responder a Ctrl-C (ver «Altera» arriba): anotarlo
  y reiniciar la placa.

Traer de vuelta también esos archivos.

### Cómo leer el resultado

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS` y `exit=0` | Se abrió al menos un nodo y la librería se comportó como dice este documento en todo lo que se pudo probar. Con `-x`, **no** dice nada de lo que respondió el chip |
| `RESULT: FAIL (nothing tested)` | No se pudo abrir ningún nodo (todos ausentes o con error): no se probó nada contra el hardware |
| `Node ... absent (-ENOENT (2))` | No existe ese nodo. No es falla por sí solo, pero si faltan todos el resultado es `nothing tested` |
| `open ... FAIL` con `-EACCES` | Falta permiso: correrlo como root |
| `open ... FAIL` con `-ENOTTY` | El nodo existe pero no es `spidev` |
| `open ... FAIL` con `-EBUSY` | Otro programa con esta librería tiene el nodo abierto (¿el firmware?) |
| `spidev bufsiz` | Si no es 4096, anotarlo: cambia el largo máximo real |
| `spi_m_clk ...` | Reloj de los DesignWare, para calcular qué velocidades salen (la máxima es la mitad). `unknown`: `debugfs` sin montar |
| `controller driver` | `dw_spi_mmio` (DesignWare) o `spi_altera`. Otro nombre: anotarlo |
| `mode 0x.. ... SPI mode N, flags: ...` | El modo del nodo y sus flags. `CS_HIGH` u otro flag cambia cómo se usa el chip select |
| `max speed` | La velocidad a la que salen todas las tramas de la librería |
| `compared with ideas.md ... DIFFERENT` | El nodo no tiene el modo o la velocidad que dice la sección 1. No es falla, pero hay que actualizar uno de los dos |
| `bits per word: 0` | Normal: el kernel usa 8. Otro valor no afecta a la librería, que fija el ancho en cada transferencia (8 o 16) |
| `spi_xfer with an unreadable tx: -EFAULT (14)` (y `spi_xfer16`) | El error del kernel llega sin cambios y sin trama. Otro código es el dato a mirar |
| `spi_set_mode to the current mode: ... skipped` | No se pudo leer el modo: la prueba no escribió nada. Anotar el código |
| `threads: ... in N ms` | Tiempo del lock con 4 hilos; solo informa |
| `-m`: `spi_set_mode(N): 0` y `persists` | DesignWare: el modo es estado del nodo y queda al cerrar, como dice este documento |
| `-m`: `spi_set_mode(N): -EINVAL (22)` | Esperado en el Altera: el IP tiene el modo fijo |
| `mode restored ... FAIL` (con `-m` o con `-x`) | **El nodo quedó en otro modo.** Anotar el `mode now` de la salida y avisar antes de usar ese nodo |
| `-x`: `frame N ...: 0 in T us`, `tx ...`, `rx (not checked) ...` | Lo que se mandó, lo que llegó y cuánto tardó el `ioctl`. El `0` solo dice que el kernel hizo la transferencia; si `rx` es correcto lo decide la persona |
| `-x -b 16`: `frame N (one 16-bit word): tx 0x1200 rx 0x.... (not checked)` | Una palabra por llamada. En el ejemplo del ADS7953: la tercera respuesta empieza con `4` (`0x4...`) y la cuarta con `2` (`0x2...`). Otra cosa: MISO al aire, modo o ancho de palabra mal, o DI04 = 1 |
| `-x`: un `frame` con error | El código del kernel, sin cambios; las demás tramas no se mandan |
| `tap: ...`, `NULL removes the tap ...` o `no rejected call reached the tap` con `FAIL` | El tap no vio lo que hizo la librería: traer la salida completa |
| Algún `FAIL` en las pruebas | La librería no cumple lo que promete: traer la salida completa |
| `RESULT: FAIL (bad options)` | Opciones mal escritas (también `-x` sin `-M`); la salida muestra el uso |

Las líneas `SUMMARY` tienen un formato fijo, para buscarlas con `grep
'^SUMMARY'`:

```
SUMMARY node=/dev/spidev0.0 state=present mode=1 flags=0x0 bits=8 lsb_first=0 max_hz=1000000 failed=0
SUMMARY node=/dev/spidev2.0 state=absent mode=none bits=none lsb_first=none max_hz=none failed=0
```

| Campo | Valor |
|---|---|
| `node` | Ruta del nodo |
| `state` | `present` (se abrió), `absent` (no existe) o `error` (existe pero `spi_open` falló: ver la línea `open:` del nodo) |
| `mode`, `flags` | Modo SPI (0 a 3) y los demás bits de modo en hexadecimal (`0x4` es `CS_HIGH`), leídos del kernel al abrir, antes de cualquier prueba. `none` si no se abrió; `error(...)` si no se pudo leer |
| `bits`, `lsb_first`, `max_hz` | Bits por palabra (0 quiere decir 8), orden de bits y velocidad del nodo, también leídos al abrir |
| `failed` | Comprobaciones que fallaron en ese nodo |

## Riesgos y qué medir en la placa

Todo esto sale de leer el fuente de 4.1, no de medir. Lo que conviene medir
con un analizador lógico la primera vez que se use un chip:

- **CS entre bytes en el DesignWare con modo 0.** Algunos SSI de Synopsys
  suben `ss_n` entre palabras cuando CPHA es 0. Si pasa, una trama de 16 bits
  hecha con dos palabras de 8 se rompe en dos. Ya no afecta al ADS7953, que
  no está en ese controlador, pero sí a un chip futuro en modo 0 sobre
  `spidev0.0` o `spidev1.0`.
- **Ancho de palabra y modo reales del bloque de la FPGA** (16 bits y modo
  0, dato informado, no medido): el ejemplo del ADS7953 con `-b 16` lo
  confirma (`4` y `2` en el nibble alto).
- **Velocidad real del DesignWare** contra `spi-max-frequency` (regla del
  divisor par).
- **CS en transferencias de más de 256 bytes** en el DesignWare.
- **Tiempo de un `spi_xfer16` de una palabra** en cada controlador (`-x` lo
  muestra): define si hace falta una función para varias tramas.

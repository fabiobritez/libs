# `i2c`: transporte I2C sobre `i2c-dev`

Transporte I2C para Linux 4.1 con `i2c-dev`. Todo pasa por una sola función,
`i2c_xfer`, que hace un único `ioctl(I2C_RDWR)`; las transacciones SMBus se
arman encima. Es la base de `pmbus` y de los drivers de chips I2C.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias: ninguna (`DEPENDS` vacío). Linkear con `-lpthread`.
- No hay pruebas de PC (`test/`): la librería no tiene funciones puras. Los
  caminos de error que no necesitan hardware los prueba `i2c_check`.

## API

```c
#include "i2c.h"

const char *i2c_version(void);                      /* "0.1.0+<commit>" */

int i2c_open(const char *path, struct i2c **out);   /* "/dev/i2c-0" */
int i2c_close(struct i2c *bus);

int i2c_lock(struct i2c *bus);
int i2c_unlock(struct i2c *bus);

int i2c_xfer(struct i2c *bus, unsigned addr,
             const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len);

int i2c_read_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t *val);
int i2c_write_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t val);
int i2c_read_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t *val);
int i2c_write_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t val);
int i2c_send_byte(struct i2c *bus, unsigned addr, uint8_t val);
int i2c_recv_byte(struct i2c *bus, unsigned addr, uint8_t *val);
int i2c_read_block(struct i2c *bus, unsigned addr, uint8_t cmd,
                   uint8_t *buf, size_t max, size_t *len);

int i2c_set_tap(struct i2c *bus,
                void (*fn)(void *ctx, unsigned addr,
                           const uint8_t *tx, size_t tx_len,
                           const uint8_t *rx, size_t rx_len, int result),
                void *ctx);
int i2c_set_cutoff(struct i2c *bus, unsigned n);
```

Ejemplo: leer un registro de 16 bits y armar una secuencia con el bus tomado.

```c
struct i2c *bus = NULL;
uint16_t id;
int r;

r = i2c_open("/dev/i2c-0", &bus);
if (r)
	return r;                    /* -ENOENT, -EACCES, -EBUSY, ... */
r = i2c_read_word(bus, 0x5c, 0xe7, &id);

i2c_lock(bus);                      /* nadie más usa el bus hasta unlock */
/* seleccionar el chip (pin de la FPGA), hablar con él, deseleccionarlo */
i2c_unlock(bus);

i2c_close(bus);
```

### Reglas comunes

- Toda función devuelve `0` o `-errno`. **En error no escribe ninguna salida**
  (`*out`, `*val`, `rx`, `buf`, `*len`).
- El orden de los parámetros es: bus, dirección, qué, salidas.
- `addr` es una dirección de 7 bits (`0x00` a `0x7F`). La librería no filtra
  las reservadas: la llamada general (`0x00`) es un uso legítimo, y decidir
  qué se escanea es de la herramienta.
- Argumentos inválidos dan `-EINVAL` y **no llegan al bus** (ni al tap):
  bus o salida `NULL`, dirección mayor que `0x7F`, `tx_len` o `rx_len`
  mayores que 8192 (el límite de `i2c-dev` en 4.1; `i2c_msg.len` es de 16
  bits), un puntero `NULL` con largo distinto de cero, y `tx_len` y `rx_len`
  en cero a la vez (no hay quick command).

### Apertura y cierre

- `i2c_open` abre con `O_RDWR | O_CLOEXEC`, comprueba que responda
  `I2C_FUNCS` y exige `I2C_FUNC_I2C` (todo pasa por `I2C_RDWR`). Errores: el
  `errno` de `open`; `-ENOTTY` si no es un nodo de `i2c-dev` (un archivo
  común, `/dev/null`); `-EOPNOTSUPP` si el adaptador solo hace SMBus.
- **Abrir dos veces el mismo adaptador da `-EBUSY`.** `i2c_open` toma un
  `flock(LOCK_EX | LOCK_NB)` sobre el descriptor. Dos `open` del mismo
  proceso entran en conflicto (el lock es de cada descripción de archivo
  abierta), así que tampoco se puede abrir dos veces desde otro proceso que
  use esta librería. Dos handles serían dos mutex para un solo bus, y una
  secuencia bajo `i2c_lock` dejaría de excluir.
  - Es *advisory*: no frena a `i2cdetect` ni a nada que no use `flock`.
  - No es la exclusión entre hilos: esa es el mutex del handle.
  - Un handle no se usa en el hijo después de `fork()`: comparte el
    descriptor (y el lock) con el padre, y el mutex se copia en el estado
    que tenía.
- `i2c_close` es como `close(2)` y `free()`: **el que llama garantiza que
  ningún otro hilo usa el handle**, ni durante la llamada ni después. Como
  ayuda de depuración, si el mutex está tomado (`pthread_mutex_destroy` da
  `EBUSY`) devuelve `-EBUSY` sin cerrar nada. Eso detecta algunos errores de
  uso; **no es una protección**. Si no, libera el handle siempre; un error de
  `close(2)` se informa, pero Linux libera el descriptor (y el lock) igual.

### Hilos y `i2c_lock`

- Cada handle tiene un mutex recursivo. Serializa las transferencias y
  protege el tap, el corte, la cuenta de timeouts y el buffer interno.
- `i2c_lock`/`i2c_unlock` toman el bus para una secuencia. Toda función
  toma el bus aunque el que llama ya lo tenga, así que se pueden anidar.
- `i2c_unlock` devuelve el resultado de `pthread_mutex_unlock`: `-EPERM` si
  el hilo que llama no tiene el bus (glibc lo comprueba en un mutex
  recursivo).
- Con Go (cgo): **nunca dejar el bus tomado entre dos llamadas cgo**. La
  secuencia entera va en una sola función C. Una goroutine puede cambiar de
  hilo entre llamadas, y entonces `i2c_unlock` daría `-EPERM`.

### `i2c_xfer` y los errores

- Un solo `ioctl(I2C_RDWR)` con uno o dos mensajes: escritura de `tx`,
  START repetido, lectura de `rx`. Un STOP al final.
- **El `errno` del kernel llega sin cambios.** Un NACK da un código que
  depende del adaptador; no se normaliza. Según el fuente de Linux 4.1:
  - DesignWare (`i2c-designware-core.c`): NACK `-EREMOTEIO`; timeout
    `-ETIMEDOUT` (1 s, o unos 20 ms si el controlador queda ocupado);
    arbitraje perdido `-EAGAIN`; lectura de la llamada general
    (`ABRT_GCALL_READ`) `-EINVAL`; otros abortos `-EIO`.
  - OpenCores (`i2c-ocores.c`): NACK y cualquier otro error `-EIO`, timeout
    `-ETIMEDOUT` (1 s).

  `i2c_check` mide el código real de cada bus. Ojo: el `-EINVAL` de
  DesignWare viene del bus, no de la validación de argumentos.
- Si el kernel devuelve menos mensajes que los pedidos (ninguno de los dos
  drivers lo hace, pero `i2c_transfer` lo permite), da `-EIO`: no es un
  `errno` del kernel sino la única forma de no dar por buena una
  transferencia incompleta.
- **`EINTR`**: se devuelve `-EINTR` y no se reintenta. Repetir una
  transferencia interrumpida puede repetir una escritura que ya llegó al
  chip. En 4.1 no debería ocurrir: los dos drivers esperan con
  `wait_for_completion_timeout`/`wait_event_timeout`, que no se interrumpen
  con señales, y el lock del adaptador tampoco.
- **Salidas sin cambio en error.** En `drivers/i2c/i2c-dev.c` de Linux 4.1
  (`i2cdev_ioctl_rdrw`) el kernel copia los datos leídos al espacio de
  usuario solo si `i2c_transfer()` devolvió `>= 0`, pero en ese caso copia
  todos los mensajes de lectura, aunque la cuenta sea corta. Para no
  depender de eso, `i2c_xfer` lee en un buffer propio del handle y copia a
  `rx` solo si la transferencia salió completa.

### Funciones SMBus

Cada una es un solo `i2c_xfer`:

| Función | Bytes en el bus |
|---|---|
| `i2c_read_byte` | escribe `cmd`, lee 1 |
| `i2c_write_byte` | escribe `cmd val` |
| `i2c_read_word` | escribe `cmd`, lee 2; el primero es el LSB |
| `i2c_write_word` | escribe `cmd lsb msb` |
| `i2c_send_byte` | escribe `val` |
| `i2c_recv_byte` | lee 1 (lo que usa un escaneo) |
| `i2c_read_block` | escribe `cmd`, lee `1 + max` |

`i2c_read_block`: ningún adaptador de la placa hace SMBus block read, así que
se leen la cuenta y `max` bytes en una sola transferencia (`1 <= max <=
255`). Si la cuenta es mayor que `max` da `-EMSGSIZE`, sin tocar `buf` ni
`*len`. Si no, copia `cuenta` bytes y deja `*len = cuenta`. Los bytes que
sobran se leen del bus y se descartan. El PEC no lo verifica: es de `pmbus`,
que arma su propia transferencia con `i2c_xfer`.

### Tap

`i2c_set_tap(bus, fn, ctx)` instala un callback para el log de
`board_debug`:

- se llama después de cada `i2c_xfer` que pasó la validación de argumentos,
  incluidas las que dan `-ESHUTDOWN` por el corte (el log muestra que hubo un
  intento), con el mismo valor que devuelve `i2c_xfer`;
- se llama con el bus tomado: tiene que ser corto y **no puede llamar al
  bus**;
- `rx` es `NULL` salvo que `result` sea `0`; `tx_len` y `rx_len` son los
  pedidos. Los punteros valen solo durante la llamada: el que quiera
  guardarlos, los copia;
- en `i2c_read_block`, el tap ve la transferencia cruda; un `-EMSGSIZE` es
  posterior y el tap ve `result = 0`;
- hay uno solo por bus. Pasar `NULL` lo saca;
- es una función C con parámetros simples. Con cgo se escribe en C (en el
  preámbulo); C nunca llama a Go.

### Corte

`i2c_set_cutoff(bus, n)`: después de `n` resultados `-ETIMEDOUT` seguidos,
`i2c_xfer` devuelve `-ESHUTDOWN` sin tocar el bus. Cualquier otro resultado
(éxito, NACK, `-EIO`) reinicia la cuenta. Sirve para que un bus trabado no
tarde minutos (sección 5 de `ideas.md`: unos 112 s para escanear uno).

- `n = 0` lo desactiva. Es el valor al abrir.
- **Se rearma llamando otra vez a `i2c_set_cutoff`** (con el mismo `n` o con
  otro): pone la cuenta en cero. No hay rearme automático: después de
  destrabar el bus, la aplicación decide cuándo volver a intentar.

### Restricciones del header

- Compila solo con `-std=gnu90 -pedantic -Werror`, y como C++ (`extern "C"`).
  `build.sh` lo comprueba en cada build.
- Sin `enum`, sin macros con argumentos, sin campos de bits, sin structs
  públicos que declare el que llama, sin `typedef` de structs.
- Guard `DRIVERS_I2C_H`. Versión en `I2C_VERSION_MAJOR`, `_MINOR`, `_PATCH`.
- Compatible con cgo: tipos simples (`unsigned`, `size_t`, `uint8_t`,
  `uint16_t`), handle opaco como puntero, sin macros que haya que llamar.

## Prueba en la placa: `i2c_check`

### Qué manda al bus

`i2c_check` **nunca llama a una función de escritura** (`i2c_write_byte`,
`i2c_write_word`, `i2c_send_byte`, ni `i2c_xfer` solo con `tx`) y no cambia
ningún registro. Lo único que manda después de una dirección es el número
de registro de una lectura (escritura del registro, START repetido,
lectura). Todo lo que lee:

| Dirección | Chip (tabla de la sección 6) | Qué lee |
|---|---|---|
| `0x1C` | MAX31730 | `0x50` (ID de fabricante), `0x51` (revisión), un receive byte, 16 bits en `0x50` |
| `0x5C`, `0x5E`, `0x5F`, `0x62` | LTC2975 | `0xEF` `MFR_COMMON`; si no está ocupado, `0xE7` `MFR_SPECIAL_ID`, `0x98` `PMBUS_REVISION`, `0x7E` `STATUS_CML`; en el primer LTC2975 identificado, además, `0xC0` `MFR_EIN` (block read de 12 bytes, exacto) |
| `0x3E`, `0x3F` | SX1509B | `0x00` `RegInputDisableB` |
| `0x44`, `0x46`, `0x47` | TPS6287 | `0x00` `VSET` |
| `0x4D` | EMC2305 | `0xFD` (ID de producto), `0xFE` (fabricante), `0xFF` (revisión) |
| `0x60` | Si5351 | `0x00` (estado del dispositivo) |
| `0x50` | EEPROM | una lectura suelta: lee en la dirección actual y avanza el contador interno; no cambia datos |
| cualquier otra | desconocido | una lectura suelta de un byte, como `i2cdetect -r` |

Los registros de la tabla son de solo lectura y no se borran al leerlos,
según el datasheet de cada chip. En las direcciones de la tabla no se hace
una lectura suelta porque no es segura: el LTC2975 la marca como falla de
comunicación (`STATUS_CML`), y en los otros lee el registro que haya quedado
apuntado, que puede borrarse al leerlo (`STATUS` del TPS6287, `RegData` del
SX1509B, estado térmico del MAX31730, estado de ventiladores del EMC2305).
Los chips se buscan **solo por dirección**, no por bus: si los adaptadores
están numerados de otra forma, igual reciben la lectura segura.

**Direcciones que no se tocan** (aparecen como `SK` y `skipped (...)`):

| Dirección | Por qué |
|---|---|
| `0x03` a `0x07`, `0x78` a `0x7F` | Reservadas: el escaneo va de `0x08` a `0x77`, y `-r` no acepta nada fuera de ese rango |
| `0x0C` | Dirección de respuesta de alerta de SMBus: leerla borra las alertas pendientes (el LTC2975, el MAX31730 y el EMC2305 responden ahí) |
| `0x5B` | Dirección global del LTC2975: una lectura ahí no está definida en el datasheet, y el byte de comando les llega a los tres chips |
| `0x5D`, `0x61`, `0x63`, `0x64` | Rango de direcciones del LTC2975 (`0x5C` a `0x64`) que no está en la tabla. Una lectura suelta le enciende `STATUS_CML` y baja `ALERTB` si hay un LTC2975. Con `-l` se sondean con `MFR_COMMON`, **lo que manda un byte de comando `0xEF`** a lo que haya en esa dirección |

`0x60` está en ese rango, pero en la tabla figura como Si5351 y se lee su
registro `0x00`. Si hubiera un LTC2975 ahí, eso es una lectura de `PAGE`,
que no tiene efectos.

**Efectos que sí puede tener**, todos de lectura:

- en una EEPROM, la lectura suelta mueve el contador interno de dirección;
- en un chip desconocido, la lectura suelta lee el registro que haya quedado
  apuntado, igual que `i2cdetect -r`;
- solo con `-o` o `-B`: en el LTC2975, leer `MFR_EIN` de más o de menos
  puede encender un bit de `STATUS_CML` (y bajar `ALERTB`). Eso es lo que se
  quiere medir, pero el bit queda hasta un `CLEAR_FAULTS`, que este programa
  no manda. **Sin esas opciones, la corrida no deja ninguna marca en un
  chip**: el único block read es el de cuenta exacta.

### Qué prueba

1. Sin hardware: errores de `i2c_open` (ruta que no existe, `/dev/null`, un
   directorio, un archivo común en `/tmp`), salida sin cambio, y `-EINVAL`
   con bus `NULL`. Sin `-q`, también las funciones de transferencia con bus
   `NULL` (rechazadas antes de tocar nada).
2. Por cada bus: lee `I2C_FUNCS` con un `open` y un `ioctl` propios (sin
   pasar por la librería) y lo compara con lo medido antes. Un bus ausente
   se informa; es falla solo si se lo pidió con `-b`.
3. Con el handle, sin transferencias: segunda apertura (`-EBUSY` por el
   `flock`), `lock`/`unlock` recursivo, `unlock` sin tener el bus y desde
   otro hilo (`-EPERM`).
4. Llamadas rechazadas, todas de lectura: dirección `0x80` (solo con
   `i2c_xfer` de lectura), `rx` `NULL`, `rx_len` 8193, salidas `NULL` y `max`
   fuera de rango. El tap comprueba que ninguna llegó al bus.
5. Escaneo de `0x08` a `0x77` con el corte activado (3 timeouts seguidos).
6. Histograma de los `errno` del escaneo, con nombre y número. **Es el dato
   más importante de esta prueba**: el `errno` de NACK de cada adaptador.
7. Lo encontrado contra la tabla esperada (solo informa).
8. Identidad de los chips conocidos (se omite con `-i`).
9. En una dirección ausente y desconocida: cada función de lectura devuelve
   el `errno` de NACK sin cambio y no toca sus salidas (buffers centinela);
   el tap ve cada llamada con dirección, bytes, largos y resultado; un corte
   de 1 no salta con NACK; `NULL` saca el tap.
10. Con un chip de referencia (el primer LTC2975 o MAX31730 identificado; se
    omite con `-i`): `i2c_xfer` contra `i2c_read_word`, `rx` en el tap,
    lecturas repetidas, lectura con el bus ya tomado.
11. Block read de `MFR_EIN` (12 bytes) en el **primer LTC2975 identificado
    del bus**, sea o no el chip de referencia (en el bus 0 el de referencia
    es el MAX31730). Antes se vuelve a leer `MFR_COMMON`: si está ocupado, se
    saltea. `STATUS_CML` se lee antes y después de **cada** lectura:
    - por defecto, solo con `max` igual a la cuenta;
    - con `-o`, además: `max` 32 (lee de más), una lectura cruda de 33 bytes
      con `i2c_xfer` (muestra qué manda el chip después del último dato) y
      `max` 4 (`-EMSGSIZE`, salidas sin cambio);
    - con `-B`, además `max` 255, con su tiempo (también lee de más).

    Si `STATUS_CML` no vale 0 antes de una lectura, el resultado de esa
    lectura es `INCONCLUSIVE`. Se omite con `-i`.
12. 4 hilos haciendo 100 secuencias de dos lecturas bajo `i2c_lock`: ningún
    error, ningún valor distinto, y en el log del tap las dos lecturas de
    cada secuencia aparecen juntas. Antes se vuelve a leer `MFR_COMMON`: si
    el LTC2975 está ocupado, la prueba se saltea y se informa.
13. Tiempos: 100 lecturas a un chip conocido (nunca a una dirección
    desconocida ni salteada) y 100 NACK (mínimo, promedio y máximo en µs).
14. Si un bus se cortó durante el escaneo: comprueba que da `-ESHUTDOWN` sin
    tocar el bus y que `i2c_set_cutoff` lo rearma (un intento más, que puede
    tardar 1 s). El resto de las pruebas de ese bus se omiten.
15. Al final, una línea `SUMMARY` por bus.

### Opciones

| Opción | Efecto |
|---|---|
| `-b N` | Solo el bus `N`. Se puede repetir (`-b 0 -b 2`). Por defecto 0 a 3. Un bus pedido así que no está es falla |
| `-r A-B` | Rango del escaneo, en hexadecimal, dentro de `08-77` (el valor por defecto) |
| `-c N` | Timeouts seguidos antes de cortar un bus. Por defecto 3; `0` lo desactiva |
| `-n N` | Vueltas de cada medición de tiempo. Por defecto 100 |
| `-q` | Abre cada bus, lee `I2C_FUNCS`, prueba la segunda apertura y `lock`/`unlock`, y cierra. **No llama a ninguna función de transferencia**, ni siquiera a las que deberían rechazarse: no hay ningún byte en el bus |
| `-i` | Sin identidad ni pruebas con un chip (referencia, block read, hilos; anula `-o` y `-B`). El escaneo sigue usando las lecturas seguras de la tabla |
| `-l` | Sondea el rango del LTC2975 que no está en la tabla con `MFR_COMMON` (manda `0xEF`) |
| `-o` | Block reads de `MFR_EIN` de más (`max` 32 y 33 bytes crudos) y de menos (`max` 4). **Puede dejar un bit en `STATUS_CML` y `ALERTB` bajo** en el LTC2975 |
| `-B` | Block read de `MFR_EIN` con `max` 255, con su tiempo. Lee de más: **puede dejar la misma marca** |

### Compilar

```bash
docker/run.sh ./build.sh armv7 bus/i2c
```

Deja en `out/armv7/bin/` `i2c_check` (dinámico), `i2c_check_static` y las
sumas `i2c_check.MD5SUMS` e `i2c_check.SHA256SUMS`. La primera línea de la
salida dice la versión con el commit; si termina en `-dirty`, el binario se
compiló con cambios sin commitear.

### Correr

Con el firmware detenido, y solo con permiso. Hace falta root (o permiso
sobre `/dev/i2c-*`).

1. Copiar `i2c_check` e `i2c_check_static` a `/tmp` de la placa. No a la SD.
2. En la placa:

   ```sh
   cd /tmp
   chmod +x i2c_check i2c_check_static
   md5sum i2c_check i2c_check_static
   ```

   La salida tiene que coincidir con `out/armv7/bin/i2c_check.MD5SUMS`. Usar
   el dinámico si `toolchain_check` dinámico pasó; si no, `i2c_check_static`.
3. Primero sin ninguna transacción, después un bus por vez, empezando por
   los DesignWare:

   ```sh
   ./i2c_check -q   > i2c_q.txt 2>&1; echo "exit=$?" >> i2c_q.txt
   ./i2c_check -b 0 > i2c_0.txt 2>&1; echo "exit=$?" >> i2c_0.txt
   ./i2c_check -b 1 > i2c_1.txt 2>&1; echo "exit=$?" >> i2c_1.txt
   ./i2c_check -b 2 > i2c_2.txt 2>&1; echo "exit=$?" >> i2c_2.txt
   ./i2c_check -b 3 > i2c_3.txt 2>&1; echo "exit=$?" >> i2c_3.txt
   ```

   Si un bus se comporta raro (tarda, se cuelga), cortar con Ctrl-C, anotar
   cuál fue y seguir con el siguiente usando `-i` o un rango chico
   (`-r 50-5f`). La salida se escribe línea por línea, así que el archivo
   queda con lo que alcanzó a hacer.
4. Traer de vuelta los `i2c_*.txt`.

### Cómo leer el resultado

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS` y `exit=0` | La librería se comportó como dice este documento en todo lo que se pudo probar |
| `RESULT: FAIL (nothing tested)` | No se pudo abrir ningún adaptador (con o sin `-q`): no se probó nada |
| `Bus N ... absent (-ENOENT (2))` | No existe `/dev/i2c-N`. Es falla solo si se lo pidió con `-b` |
| `open ... FAIL` con `-EACCES` | Falta permiso: correrlo como root |
| `open ... FAIL` con `-EBUSY` | Otro programa que usa esta librería tiene el bus abierto |
| `I2C_FUNCS ... DIFFERENT` | El adaptador cambió respecto de lo medido (sección 1 de `ideas.md`) |
| Grilla del escaneo | Como `i2cdetect`: dirección en hex = responde; `--` = NACK; `TO` = timeout; `SH` = cortado; `SK` = no se leyó; `EE` = otro error |
| `0xNN skipped (...)` | Dirección que no se toca, con la razón |
| `NACK errno histogram` | El código de cada error y en cuántas direcciones. Lo esperado: `-EREMOTEIO (121)` en los buses 0 y 1, `-EIO (5)` en el 2 y el 3. Cualquier otro código, o dos códigos distintos en un mismo bus, es el dato a mirar |
| `expected, absent` | Un chip de la tabla no respondió: sin alimentación, enable del traductor de nivel bajo o dirección distinta. No es falla |
| `alternative, absent` en `0x5E` | Normal si el LTC2975 C está en `0x62` |
| `present, expected on bus N` | Un chip de la tabla apareció en otro bus: los adaptadores están numerados distinto |
| `present, unknown` | Responde algo que no está en la tabla. Anotarlo |
| `... MISMATCH` | En esa dirección hay otra cosa, o la identidad no es la del datasheet |
| `MFR_COMMON ... BUSY` | El LTC2975 está ocupado (¿el firmware sigue corriendo?) |
| `receive byte ... DIFFERS` | El MAX31730 no se comporta como dice su datasheet con receive byte |
| `reads past or short of the count: not done (-o)` | Corrida por defecto: solo el block read exacto |
| `block read: no LTC2975 identified` | No hay LTC2975 identificado en ese bus: el block read no se probó |
| `STATUS_CML ... CHANGED` | Esa lectura de bloque le encendió un bit de falla al LTC2975: importa para `pmbus` |
| `STATUS_CML ... INCONCLUSIVE` | `STATUS_CML` ya no valía 0 antes de esa lectura: no se puede saber si la lectura lo cambió |
| `after the data: ...` | Lo que manda el LTC2975 después del último dato del bloque (¿PEC y después `0xFF`?) |
| `threads: skipped, LTC2975 ... busy` | El chip estaba ocupado: la prueba de hilos no se hizo. No es falla |
| `bus cut after 3 timeouts` | El bus está trabado (SDA en 0). Con el corte, el escaneo terminó en segundos en vez de minutos |
| `time of a 1-byte read` / `time of a NACK` | Duración de una transacción y de un NACK en ese adaptador |
| Algún `FAIL` en las pruebas | La librería no cumple lo que promete: traer la salida completa |
| `RESULT: FAIL (bad options)` | Opciones mal escritas; la salida muestra el uso |

Las líneas `SUMMARY` tienen un formato fijo, para buscarlas con `grep
'^SUMMARY'`:

```
SUMMARY bus=0 state=ok funcs=0x0C7E0003 nack_errno=-EREMOTEIO(121) timeouts=0 cut=0 present=5 expected_missing=0 unknown=1 block_overread=NOT_MEASURED failed=0
```

- `state`: `ok`, `quiet` (con `-q`), `absent` o `error` (no se pudo abrir).
- `nack_errno`: los códigos de error del escaneo, sin `ETIMEDOUT` ni
  `ESHUTDOWN`, del más frecuente al menos; varios separados por coma. Si no
  se escaneó o no hubo errores, `NOT_MEASURED`.
- `present`, `expected_missing`, `unknown`: direcciones que respondieron,
  chips de la tabla para ese bus que no respondieron (sin contar `0x5E`), y
  presentes que no están en la tabla. `NOT_MEASURED` si no hubo escaneo.
- `block_overread`: lo que pasó con `STATUS_CML` en las lecturas de bloque de
  más (`max` 32 y la cruda de 33 bytes con `-o`, `max` 255 con `-B`), en el
  primer LTC2975 del bus. `CHANGED` si alguna encendió un bit, si no `ERROR`
  si no se pudo leer `STATUS_CML`, si no `INCONCLUSIVE` si no valía 0 antes, y
  si no `UNCHANGED`. `NOT_MEASURED` si no se pidió `-o` ni `-B`, o no hubo un
  LTC2975 listo.
- `failed`: checks fallidos en ese bus.

# `pmbus`: transporte PMBus sobre `i2c`

Transacciones PMBus (SMBus con `PAGE` y PEC) armadas sobre `i2c_xfer`, más las
funciones puras de PEC y de los formatos LINEAR11 y ULINEAR16. Es la base de
los drivers de chips PMBus (`device/ltc297x`).

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias: `bus/i2c` (`DEPENDS`). Orden de link: dispositivo,
  `libpmbus.a`, `libi2c.a`, `-lpthread`. Sin `libm`.
- **Sin estado**: no hay variables globales, no reserva memoria y no guarda
  nada por dispositivo (ni caché de `PAGE`). Toda la información viaja en
  cada llamada.

## API

```c
#include "i2c.h"
#include "pmbus.h"

#define PMBUS_PEC      0x1   /* flags */
#define PMBUS_NO_PAGE  (-1)  /* page: no escribir PAGE */

const char *pmbus_version(void);                    /* "0.1.0+<commit>" */

int pmbus_read_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
                    uint8_t cmd, uint8_t *val);
int pmbus_write_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
                     uint8_t cmd, uint8_t val);
int pmbus_read_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
                    uint8_t cmd, uint16_t *val);
int pmbus_write_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
                     uint8_t cmd, uint16_t val);
int pmbus_send_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
                    uint8_t cmd);
int pmbus_read_block(struct i2c *bus, unsigned addr, unsigned flags, int page,
                     uint8_t cmd, uint8_t *buf, size_t max, size_t *len);
int pmbus_poll_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
                    uint8_t cmd, uint8_t mask, uint8_t value,
                    unsigned timeout_ms);

uint8_t pmbus_crc8(uint8_t crc, const uint8_t *buf, size_t len);
int pmbus_l11_decode(uint16_t raw, float *val);
int pmbus_l11_encode(float val, uint16_t *raw);
int pmbus_l16_decode(uint16_t raw, int exponent, float *val);
int pmbus_l16_encode(float val, int exponent, uint16_t *raw);
```

Ejemplo: tensión de salida del canal 2 de un LTC2975, con PEC.

```c
uint16_t raw;
float v;
int r;

r = pmbus_read_word(bus, 0x5c, PMBUS_PEC, 2, 0x8b, &raw);   /* READ_VOUT */
if (!r)
	r = pmbus_l16_decode(raw, -13, &v);                   /* VOUT_MODE fijo */
```

### Reglas comunes

- Toda función devuelve `0` o `-errno`. **En error no escribe ninguna
  salida** (`*val`, `buf`, `*len`, `*raw`).
- **El `errno` de `i2c` llega sin cambios**: un NACK da el código del
  adaptador (`-EREMOTEIO` en DesignWare, `-EIO` probablemente en OpenCores),
  un timeout `-ETIMEDOUT`, el corte `-ESHUTDOWN`. `pmbus` solo agrega
  `-EINVAL` (argumentos), `-EBADMSG` (PEC), `-EMSGSIZE` (bloque) y `-EBUSY`
  (`poll_byte`).
- Orden de los parámetros: bus, dirección, flags, página, comando, datos.
- **Argumentos inválidos dan `-EINVAL` y no llegan al bus** (ni al tap):
  - bus o salida `NULL`;
  - dirección fuera de `0x08`–`0x77`. A diferencia de `i2c`, que acepta
    `0x00`–`0x7F`, `pmbus` rechaza las direcciones reservadas de I2C: ningún
    dispositivo PMBus vive ahí, y una escritura a `0x00` (llamada general)
    les llegaría a todos los chips del bus. Las direcciones globales de un
    chip (`0x5B` en el LTC2975) son válidas: decidir si se usan es de la
    aplicación;
  - flags con algún bit distinto de `PMBUS_PEC`;
  - página fuera de rango (ver abajo);
  - en `read_block`, `max` fuera de `1`–`255`; en `poll_byte`, `value` con
    bits fuera de `mask` (la condición nunca se cumpliría).
- Las palabras van LSB primero.
- `struct i2c` es el handle de `i2c`: `pmbus.h` solo lo declara, no incluye
  `i2c.h`.

### Página

- `page = PMBUS_NO_PAGE` (`-1`): no se escribe `PAGE`. Es lo que se usa con
  los comandos que no son paginados (en el LTC2975: `READ_VIN`, `READ_IIN`,
  `READ_PIN`, `READ_TEMPERATURE_2`, `MFR_COMMON`, `MFR_SPECIAL_ID`,
  `STATUS_CML`, `MFR_EIN`, ...: la columna `PAGED` de la tabla de comandos).
- `page = 0` a `0xFE`: cada llamada **toma el bus con `i2c_lock`, escribe
  `PAGE` (con PEC si el flag lo pide), hace la operación y suelta el bus**.
  Así ningún otro hilo puede meter una transacción entre `PAGE` y la
  operación. No hay caché: cada llamada paginada son dos transacciones.
- **Si la escritura de `PAGE` falla, la operación no se hace** y se devuelve
  el error de `PAGE`, sin cambio. Nunca se devuelve el dato de la página que
  había quedado.
- `page = 0xFF` (todas las páginas) solo en las funciones de escritura
  (`write_byte`, `write_word`, `send_byte`). En lectura da `-EINVAL`: PMBus no
  define qué página se lee, y el LTC2975 devuelve datos impredecibles y marca
  una falla CML. En el LTC2975 solo `CLEAR_FAULTS`, `OPERATION` y
  `ON_OFF_CONFIG` aceptan `0xFF` (los afectados los define `MFR_PAGE_FF_MASK`).
- El rango concreto de cada chip (0 a 3 en el LTC2975) lo valida la librería
  del dispositivo: `pmbus` no conoce chips.
- **Cuidado con `PAGE` sin PEC.** Un chip que exige PEC (el LTC2975 con
  `pec_en` en 1) ignora sin error una escritura sin PEC: `PAGE` queda como
  estaba, la escritura "anduvo" y la operación siguiente devuelve el dato de
  **otra página**. `pmbus` no lo puede detectar. Es una razón más para que los
  drivers usen `PMBUS_PEC` siempre.
- Si al final de una operación paginada falla el `i2c_unlock` (solo pasa por
  mal uso: el que llama soltó el bus de más dentro de la secuencia), se
  devuelve ese error aunque la operación, quizás una escritura que ya llegó al
  chip, haya salido bien.

### PEC

- CRC-8, polinomio `0x07`, valor inicial 0, sin reflexión ni XOR final, sobre
  **todos los bytes de la transacción**, incluidos los de dirección con su bit
  R/W. Por software: el PEC del kernel no funciona con `I2C_RDWR`.
- Escritura: se agrega al final. `write_byte` con PEC manda
  `cmd val PEC`, donde `PEC = crc8(addr<<1, cmd, val)`.
- Lectura: se lee un byte más y se compara con
  `crc8(addr<<1, cmd, addr<<1|1, datos...)`. Si no coincide, **`-EBADMSG`** y
  las salidas no cambian.
- `pmbus_crc8(crc, buf, len)` es incremental: se empieza con `0` y se
  encadena el resultado. `buf` puede ser `NULL` solo si `len` es 0 (no hay
  forma de informar otro error: devuelve `crc` sin cambio).
- El LTC2975 siempre verifica el PEC si se lo mandan, y lo acepta aunque
  `pec_en` (bit 2 de `MFR_CONFIG_ALL`) esté en 0 («PEC is accepted but not
  required»). Con `pec_en` en 1 ignora las escrituras sin PEC. Por eso el
  driver usa PEC siempre.

### Block read

Ningún adaptador de la placa hace SMBus block read (`I2C_M_RECV_LEN`), así que
se lee **`1 + max` bytes en una sola transferencia**, más uno con PEC
(decisión de la sección 3 de `ideas.md`):

- el primer byte es la cuenta que manda el chip. Si es mayor que `max`,
  **`-EMSGSIZE`** (sin verificar el PEC, que quedó fuera de lo leído);
- si no, el PEC es **el byte que sigue al último dato según esa cuenta**, no
  el último leído: `rx[1 + cuenta]`;
- se copian `cuenta` bytes a `buf` y `*len = cuenta`. Una cuenta de 0 es
  válida.

**Riesgo.** PMBus parte II considera una falla de comunicación leer más bytes
de los que el dispositivo tiene: el chip manda `0xFF` y puede marcar
`STATUS_CML` (y bajar `ALERTB`). Leer de menos (cortar antes de la cuenta)
también es una transacción mal formada. **El que llama tiene que pasar el
`max` exacto del comando cuando lo conoce** (12 en `MFR_EIN`, 255 en
`MFR_FAULT_LOG` del LTC2975). `i2c_check` mide si el LTC2975 marca algo al
leer de más; `pmbus_check -m` también.

Leer `MFR_FAULT_LOG` (255 bytes) a 100 kHz tarda unos 23 ms, cerca del timeout
corto de SMBus del LTC2975 (25 ms típico, 35 ms máximo). El datasheet
recomienda el timeout largo (`Mfr_config_all_longer_pmbus_timeout`, 200 a
280 ms), que es el valor de fábrica: cuál tiene cada chip depende de su
EEPROM, y es configuración del chip, de la librería del dispositivo.

### `pmbus_poll_byte`

Lee `cmd` hasta que `(byte & mask) == value`:

- `0` en cuanto se cumple. **`-EBUSY`** si no se cumplió en `timeout_ms`.
  Nunca `-ETIMEDOUT`, que quiere decir bus trabado (y que llega sin cambio si
  lo da una lectura).
- La primera lectura es inmediata. Siempre se hace al menos una: con
  `timeout_ms = 0`, una sola lectura.
- **Una lectura que falla termina la espera** con su error, sin cambio (un
  NACK, `-EBADMSG`, ...). Así `-EBUSY` quiere decir siempre "todas las
  lecturas anduvieron y el bit no llegó". (Un adaptador que devolviera
  `-EBUSY` en una lectura se confundiría con eso; ninguno de los dos de la
  placa lo hace según el fuente de Linux 4.1.)
- El tiempo se mide con `CLOCK_MONOTONIC`: el reloj de pared de la placa
  arranca en 1970 y salta cuando se pone en hora.
- Entre lecturas duerme con `nanosleep`: 50 µs, después el doble cada vez,
  hasta 1 ms (50, 100, 200, 400, 800, 1000, 1000, ...), sin pasarse del
  plazo. Un comando de RAM del LTC2975 (menos de 0,5 ms) se ve en 2 o 3
  lecturas; uno de EEPROM (`STORE_USER_ALL`, hasta 4,1 s) hace una lectura por
  milisegundo, más el tiempo de la lectura, y deja el bus libre entre medio.
- Con `page`, cada lectura escribe `PAGE` antes, como cualquier lectura
  paginada. Un LTC2975 ocupado da NACK a esa escritura, así que un poll
  paginado falla al instante con el `errno` de NACK: para esperar el bit de
  `MFR_COMMON` se usa siempre `PMBUS_NO_PAGE`.
- **No toma el bus entre lecturas por su cuenta.** El mutex de `i2c` es
  recursivo, así que el que llama elige:

```c
/* Comando de RAM (típico: menos de 500 µs; el datasheet no da máximo): nadie
 * se mete entre la escritura y la espera. */
i2c_lock(bus);
r = pmbus_write_word(bus, a, PMBUS_PEC, ch, 0x38, gain);   /* IOUT_CAL_GAIN */
if (!r)
	r = pmbus_poll_byte(bus, a, PMBUS_PEC, PMBUS_NO_PAGE,
	                    0xef, 0x40, 0x40, 10);         /* MFR_COMMON */
i2c_unlock(bus);

/* EEPROM (hasta 4,1 s): el bus queda libre para los otros chips. */
r = pmbus_send_byte(bus, a, PMBUS_PEC, PMBUS_NO_PAGE, 0x15); /* STORE_USER_ALL */
if (!r)
	r = pmbus_poll_byte(bus, a, PMBUS_PEC, PMBUS_NO_PAGE,
	                    0xef, 0x40, 0x40, 5000);
```

  Con el bus tomado, los otros hilos esperan durante todo el `poll_byte`.
  `pmbus_check` lo prueba: un hilo toma el bus y espera; la lectura de otro
  hilo aparece en el tap recién después de la última lectura del primero.
- La librería del dispositivo no duerme: cuando hay que esperar al chip, usa
  esta función.

### Formatos

Todo en `float`, sin `libm`. El `nm -u` real de `libpmbus.a` en armv7 es
`__aeabi_ldivmod __errno_location clock_gettime i2c_lock i2c_unlock i2c_xfer
nanosleep`: nada de `ldexpf`, `floorf` ni otra función de `libm`. (`build.sh`
no lo puede garantizar por sí solo: su lista blanca es todo `libc.so.6`, que
también exporta esas funciones; hay que mirar la línea `nm -u` del build.) Las
potencias de dos se arman multiplicando por 2 o por 0,5, que es exacto.

- **Decodificar es exacto**: todo valor LINEAR11 (mantisa de 11 bits) y
  ULINEAR16 (16 bits) entra en los 24 bits de un `float`.
- **Codificar redondea al más cercano; en el empate, al par** (el redondeo
  por defecto de IEEE 754).
- **LINEAR11** (`Y · 2^N`, `N` de 5 bits y `Y` de 11 bits, con signo):
  - se elige **el exponente más chico (de −16 a 15) cuya mantisa redondeada
    entra en −1024 a 1023**. Es la mejor resolución posible, y coincide con
    todos los valores por defecto del datasheet del LTC2975 (10,0 →
    `0xD280`, 1,0 → `0xBA00`, −5,0 → `0xCD80`, 200 → `0xF320`, ...);
  - el 0 (y el −0) da `0x8000`, como en el datasheet;
  - un valor que redondea a 0 da `0x8000`, no un error: |v| ≤ 2^−17;
  - rango: de −1024·2^15 a 1023·2^15. Fuera, **`-ERANGE`**. El borde es el
    del redondeo: 1023,5·2^15 redondea a 1024 y da `-ERANGE`;
    −1024,5·2^15 redondea a −1024 (par) y se acepta.
- **ULINEAR16** (`Y · 2^exponente`, `Y` de 0 a 65535): el exponente es el de
  `VOUT_MODE` (−13 en el LTC2975) y va de −16 a 15; fuera de eso,
  **`-EINVAL`**, también al decodificar.
  - Negativos: se redondea igual y, si el resultado queda por debajo de 0,
    **`-ERANGE`**. Con −13, −0,5/8192 redondea a 0 y se acepta; cualquier
    cosa más negativa da `-ERANGE`.
  - Arriba: 65535,5·2^e redondea a 65536 y da `-ERANGE`.
- **NaN da `-EINVAL`** (no es un valor); **±infinito da `-ERANGE`**.
- **Un límite codificado se puede mover hasta medio LSB**, y a veces hacia el
  lado menos conservador: `VIN_ON` = 3,1 V queda en `0xC31A` = 3,1015625 V
  (exponente −8, LSB de 3,9 mV); un `VIN_OFF` de 2,9 V queda en 2,8984375 V.
  El que escribe un límite tiene que saberlo, y si importa, corregir el valor
  antes de codificarlo o leer de vuelta lo que quedó.
- `DIRECT` no está: ningún chip de la lista lo usa.

### Restricciones del header

- Compila solo con `-std=gnu90 -pedantic -Werror` y como C++ (`extern "C"`).
  `build.sh` lo comprueba.
- Sin `enum`, sin macros con argumentos, sin campos de bits, sin structs
  públicos, sin `typedef`. Guard `DRIVERS_PMBUS_H`. Versión en
  `PMBUS_VERSION_MAJOR`, `_MINOR`, `_PATCH`.
- Compatible con cgo: `PMBUS_PEC` y `PMBUS_NO_PAGE` son macros sin
  argumentos con un valor constante (cgo las ve como `C.PMBUS_PEC`), los
  tipos son simples y el handle es un puntero opaco.

## Pruebas de PC

`test/test_pmbus.c`, sin framework. `build.sh` la corre en x86_64 con ASan y
UBSan y contra el `.a`, y en armv7 compilada con el GCC 4.8.3 bajo
`qemu-arm`. Las referencias son independientes de `src/`: CRC bit a bit y
formatos calculados en `double`.

- CRC-8 de `"123456789"` = `0xF4`, PEC de `B8 00 01` = `0xBC`; los 65536
  pares (crc, byte) y largos de 0 a 300 contra la referencia, también en dos
  partes.
- LINEAR11: `0xD280` = 10,0, `0xBA00` = 1,0, `0x8000` = 0 y 15 valores del
  datasheet en los dos sentidos; los 65536 códigos (decodificar exacto,
  ida y vuelta al mismo valor, exponente mínimo); 400 000 valores al azar
  contra la referencia; empates, vecinos, límites, infinitos, NaN.
- ULINEAR16: `0x2000` = 1,0 y 12 valores del datasheet (incluidos los que no
  son exactos, como 1,05 V → `0x219A`); los 65536 códigos con −13, ida y
  vuelta exacta; todos los exponentes; 400 000 valores al azar; empates,
  límites, negativos, exponente fuera de rango.
- Salidas sin cambio en cada error, y las funciones de bus con bus `NULL`.

Las funciones de bus no se prueban en el PC: no hay emulador.

## Prueba en la placa: `pmbus_check`

Corre contra los LTC2975 de `/dev/i2c-0` (`0x5C`, `0x5F`, `0x62`, y `0x5E`
como alternativa de la tercera). Incluye `test/test_pmbus.c` y corre **las
mismas pruebas de PC primero**: es el único lugar donde se ejecuta el código
del GCC 4.8.3 en el Cortex-A9.

### Qué emite cada modo

**Siempre, sin tocar el bus:**

- vectores y barridos de las pruebas de PC;
- **todas las pruebas de argumentos inválidos** (direcciones reservadas,
  flags desconocidos, páginas fuera de rango, `0xFF` en lectura, punteros
  `NULL`, `max` 0 y 256, `value` fuera de `mask`), con **un handle que no es
  un bus abierto**: un buffer estático propio, en cero, alineado y más grande
  que cualquier handle. Con la validación sana nunca se usa. Si a la
  validación le faltara un chequeo, `i2c` tomaría su mutex en cero y haría un
  `ioctl` sobre el descriptor 0, que el programa apunta a `/dev/null` antes de
  empezar: da `-ENOTTY` (un FAIL), o el programa se cuelga y un `alarm()` de
  20 s lo termina con `RESULT: FAIL (timeout in the argument checks ...)`, o
  se cae. **Nunca una transferencia a un chip.** Con el bus real solo se
  llama con argumentos válidos. Esto corre también sin adaptador.

**Por defecto (sin opciones), en el bus:**

1. En la dirección de NACK (`-n`, por defecto `0x30`):
   - un receive byte (como `i2cdetect -r`) para confirmar que no responde.
     Solo cuenta como NACK `-EREMOTEIO`, `-EIO` o `-ENXIO`; cualquier otro
     código se informa como inesperado. Si responde o da otro código, todo
     lo que sigue en esa dirección se saltea;
   - lecturas de cada función, sin y con PEC (comando, START repetido,
     dirección de lectura: NACK en la primera dirección);
   - **tramas de escritura**: `pmbus_write_byte`, `pmbus_write_word` y
     `pmbus_send_byte` con argumentos válidos, sin y con PEC, sin página y
     con las páginas 0, 2 y `0xFF`, y lecturas paginadas. **Se emite una
     condición de START y una dirección de escritura a una dirección que no
     respondió; ningún chip la reconoce**, así que el adaptador corta ahí y
     no sale ningún byte de datos. El tap de `i2c` recibe igual los bytes que
     se iban a mandar, y el programa los compara con vectores escritos a mano
     (para `0x30`; con otra `-n`, calculados con un CRC bit a bit propio, no
     con `pmbus_crc8`). Con página, la escritura de `PAGE` da NACK y se
     comprueba que la operación no se manda.
2. En cada LTC2975, **solo lecturas de comandos no paginados** con
   `PMBUS_NO_PAGE`: `MFR_COMMON`, `MFR_SPECIAL_ID`, `PMBUS_REVISION`,
   `MFR_CONFIG_ALL`, `STATUS_CML`, `READ_VIN`, `READ_IIN`, `READ_PIN`,
   `READ_TEMPERATURE_2`, `MFR_VIN_PEAK`, `MFR_VIN_MIN`, `MFR_IIN_PEAK`,
   `VIN_ON`, `VIN_OFF` y el bloque `MFR_EIN` con `max` 12 (el exacto). Ninguna
   escritura de registro, ni siquiera `PAGE`.

**Con `-p`, además**, en cada LTC2975: escrituras del registro `PAGE` (0 a 3)
y lecturas paginadas de `VOUT_MODE`, `READ_VOUT`, `READ_IOUT`,
`READ_TEMPERATURE_1`, `READ_POUT`, `VOUT_COMMAND`, `VOUT_OV_FAULT_LIMIT` y
`STATUS_WORD`. `PAGE` solo elige a qué canal se dirigen los comandos
paginados siguientes; no cambia ninguna tensión ni ningún estado, y no se
guarda en EEPROM. Con el firmware detenido nadie más depende de su valor. El
programa lo lee al empezar y lo restaura (con PEC, y lo lee de vuelta) al
terminar, también si una prueba falla o llega `SIGINT`, `SIGTERM`, `SIGHUP`
o `SIGQUIT` (Ctrl-C). Solo un `SIGKILL` o un corte de luz lo dejarían
cambiado; el programa avisa con `WARNING: PAGE ... NOT restored` si no pudo
restaurarlo.

**Con `-m`, además**, una sola medición por chip: un block read de `MFR_EIN`
con PEC y `max` 32, mayor que la cuenta (12). Es lo que hay que medir para
decidir la estrategia de block read: si el chip marca `STATUS_CML` cuando se
lee de más. No escribe, pero puede encender un bit de `STATUS_CML` (y bajar
`ALERTB`) hasta el próximo `CLEAR_FAULTS`, que el programa no manda.

**Nunca**: `CLEAR_FAULTS`, `OPERATION` ni ninguna otra escritura a un chip
que responda; la dirección global `0x5B` y la de alerta `0x0C` (las rechaza
como opción).

### Qué prueba en cada LTC2975

Antes de cada grupo mira `MFR_COMMON`; si el chip está ocupado, saltea el
grupo y lo informa. Si una prueba falla con un error de bus, relee
`MFR_COMMON`: si el chip está ocupado, la línea termina en `BUSY` y no cuenta
como falla de la librería.

- **Identidad**: `MFR_SPECIAL_ID` sin y con PEC (iguales, `& 0xFFF0` =
  `0x0220`), `MFR_COMMON` con PEC, `PMBUS_REVISION`. Si algo no coincide,
  imprime los bytes crudos del tap: un defecto de PEC o de orden de bytes se
  ve ahí y no pasa por "otro chip".
- **`pec_en`**: lee `MFR_CONFIG_ALL` (bit 2) y lo informa. Si vale 1, el chip
  ignora las escrituras sin PEC, así que con `-p` todo lo que escribiría
  `PAGE` sin PEC (la escritura de `PAGE` y las lecturas paginadas sin PEC) se
  saltea con un aviso, y los hilos usan siempre PEC.
- **Telemetría no paginada** en L11, sin y con PEC, con su valor (`VIN_ON` y
  `VIN_OFF`, configuración, tienen que coincidir).
- **Block read** de `MFR_EIN` con `max` exacto, sin y con PEC. `STATUS_CML` se
  lee antes y después de **cada** lectura de bloque: si antes no vale 0 el
  resultado es `INCONCLUSIVE` (los bits son pegajosos; un escaneo anterior,
  por ejemplo de `i2c_check`, pudo dejarlos en 1); si vale 0, una línea
  ok/FAIL, y si apareció un bit, cuál (`cmd`, `data`, `pec`, `memory`,
  `other_comm`). Queda en `SUMMARY` como `cml_exact=`.
- **`poll_byte`** sobre el bit 6 de `MFR_COMMON`: listo (0), con PEC, con el
  bus tomado; esperando "ocupado", que no llega: `-EBUSY` con timeout 0 (una
  lectura) y con 20 ms (entre 20 y 500 ms); y el mutex recursivo: un hilo
  toma el bus y espera, y la lectura de otro hilo aparece en el tap recién
  después de la última lectura del primero.
- **Tramas de lectura** con el tap: cada función, sin y con PEC, emite
  exactamente `cmd`, lee los bytes justos, el PEC del chip coincide con el
  calculado aparte, y el valor devuelto es el del bus.
- Con `-m`: la lectura de bloque de más (`cml_overread=` en `SUMMARY`; es una
  medición, no un FAIL de la librería).
- Con `-p`, por cada página 0 a 3: `write_byte` de `PAGE` (trama exacta y
  lectura de vuelta); deja `PAGE` en otra página y lee `VOUT_MODE` paginado
  (`0x13`), con el tap viendo la escritura de `PAGE` y después la lectura;
  las lecturas paginadas de la lista. Y 4 hilos, uno por página, leyendo
  `VOUT_COMMAND`: ningún error, cada hilo recibe el valor de su página, y en
  el tap cada lectura va justo después de la escritura de `PAGE` correcta del
  mismo hilo.

### Opciones

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 0 |
| `-a A` | Dirección de un LTC2975, en hex. Se repite (`-a 5c -a 5e`). Reemplaza la lista por defecto |
| `-n A` | Dirección ausente para las pruebas de NACK y de tramas de escritura, en hex. Por defecto `30` |
| `-t N` | Lecturas por hilo en la prueba de hilos. Por defecto 100 |
| `-p` | Lecturas paginadas: **escribe `PAGE`** y lo restaura |
| `-m` | Un block read con `max` mayor que la cuenta: puede marcar `STATUS_CML` |

### Compilar

```bash
docker/run.sh ./build.sh armv7 bus/pmbus
```

Deja en `out/armv7/bin/` `pmbus_check`, `pmbus_check_static` y las sumas
`pmbus_check.MD5SUMS` y `pmbus_check.SHA256SUMS`.

### Correr

Con el firmware detenido, y solo con permiso. Hace falta root. Conviene haber
corrido antes `toolchain_check` e `i2c_check -b 0` (para saber qué
direcciones están libres: `0x30` tiene que estar vacía, si no, usar `-n`).

1. Copiar `pmbus_check` y `pmbus_check_static` a `/tmp` de la placa. No a la
   SD.
2. En la placa:

   ```sh
   cd /tmp
   chmod +x pmbus_check pmbus_check_static
   md5sum pmbus_check pmbus_check_static
   ```

   Tiene que coincidir con `out/armv7/bin/pmbus_check.MD5SUMS`. Usar el
   dinámico si `toolchain_check` dinámico pasó; si no, el estático.
3. Primero sin opciones; después, si eso pasó, con `PAGE`:

   ```sh
   ./pmbus_check    > pmbus_def.txt 2>&1; echo "exit=$?" >> pmbus_def.txt
   ./pmbus_check -p > pmbus_p.txt   2>&1; echo "exit=$?" >> pmbus_p.txt
   ```

   La salida se escribe línea por línea: si hay que cortar con Ctrl-C, el
   archivo queda con lo que alcanzó a hacer (y `PAGE` se restaura).
4. Traer los `pmbus_*.txt`.

### Solo con acuerdo: `-m`

`-m` no es parte de la secuencia normal. Hace un block read de `MFR_EIN` con
`max` mayor que la cuenta, que PMBus considera una falla de comunicación. Lo
que puede dejar marcado en ese chip:

- un bit **pegajoso** de `STATUS_CML` (el programa dice cuál: `cml_overread=`
  en `SUMMARY`), con el resumen correspondiente en `STATUS_BYTE` y
  `STATUS_WORD`;
- `ALERTB` en bajo, que ve cualquier host o supervisor que mire esa línea.

No se borra solo. Según el datasheet, se borra con `CLEAR_FAULTS` (comando
`0x03`), que **es una escritura** y además borra los `MFR_*_PEAK` y
`MFR_*_MIN` del chip, o con un ciclo de alimentación del chip. El programa no
hace ninguna de las dos cosas. Correrlo solo con acuerdo del responsable de la
placa, sobre un chip (`-a`), sabiendo quién y cómo va a borrar la marca:

```sh
./pmbus_check -m -a 5c > pmbus_m.txt 2>&1; echo "exit=$?" >> pmbus_m.txt
```

### Cómo leer el resultado

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS (... N LTC2975 tested ...)` y `exit=0` | La librería se comportó como dice este documento en todo lo que se pudo probar |
| `..., write frames NOT tested)` al final de `RESULT` | La dirección de NACK respondió o dio un código raro: las tramas de escritura no se verificaron. Repetir con `-n` |
| `SUMMARY vectors_and_arguments failed=0` | Vectores, barridos y chequeos de argumentos pasaron con el GCC 4.8.3 en el procesador real |
| `SUMMARY vectors_and_arguments failed=N` con N > 0 | El código generado por el GCC 4.8.3 no da lo mismo que en el PC, o falta un chequeo de argumentos: traer la salida completa |
| `RESULT: FAIL (timeout in the argument checks ...)` | Una llamada con argumentos inválidos llegó al handle falso: falta un chequeo en la librería. No tocó ningún chip |
| `RESULT: FAIL (vectors and argument checks passed; bus NOT TESTED ...)` | No se pudo abrir el adaptador (`-ENOENT`: no existe; `-EACCES`: correr como root; `-EBUSY`: otro programa lo tiene abierto con estas librerías) |
| `RESULT: FAIL (no LTC2975 tested ...)` | Ningún chip respondió o todos estaban ocupados: ver los `SUMMARY` |
| `SUMMARY addr=... state=absent errno=...` | No respondió en esa dirección. Normal en `0x5E` si el C está en `0x62`, o en `0x62` si está en `0x5E` |
| `state=busy`, `busy_skips` o `busy_checks` > 0, líneas que terminan en `BUSY` | `MFR_COMMON` dijo ocupado: ¿el firmware sigue corriendo? No cuenta como falla de la librería |
| `state=not_ltc2975` | `MFR_SPECIAL_ID` no es el del LTC2975. Mirar los bytes crudos que se imprimen: si el bus trae `26 02` (LSB primero) la librería está mal; si trae otra cosa, hay otro chip en esa dirección |
| `0x30 answers` | Hay algo en la dirección de NACK: repetir con `-n` y otra dirección ausente |
| `i2c_recv_byte gives ...: UNEXPECTED` | La dirección ausente dio un código que no es de NACK (`-ETIMEDOUT`: bus trabado): es el dato a mirar |
| `SUMMARY bus=0 nack_errno=...` | El `errno` de un NACK en ese adaptador (lo esperado en DesignWare: `-EREMOTEIO(121)`). En las líneas `SUMMARY` los códigos van sin espacio, como en `i2c_check`: cada campo es `clave=valor` |
| `write_byte ... exact bytes` FAIL | La trama de escritura no es la esperada: se imprimen los bytes del tap. Grave |
| `pec_en=1` | El chip exige PEC: con `-p`, las escrituras de `PAGE` sin PEC se saltean (`every PAGE write without PEC is SKIPPED`) |
| `... with PEC` FAIL con `-EBADMSG` | El PEC que manda el chip no coincide con el calculado: ruido en el bus o un error de la librería; traer la salida |
| `cml_exact=ok` | Leer bloques con el `max` exacto no marca nada en `STATUS_CML` |
| `cml_exact=SET`, `STATUS_CML stays 0 ...` FAIL | El block read con `max` exacto marca una falla CML: la línea dice qué bit. Grave para la estrategia de block read |
| `cml_exact=INCONCLUSIVE` | `STATUS_CML` ya no valía 0 antes (bits pegajosos de antes): no se puede concluir. Repetir después de un `CLEAR_FAULTS` hecho por el responsable de la placa |
| `cml_overread=ok` / `SET(0x..)` (con `-m`) | El dato a decidir: si leer de más marca `STATUS_CML` y qué bits |
| `poll for busy, 20 ms: ... ms, N reads` | Cuánto tardó y cuántas lecturas hizo la espera |
| `another thread's read waits until the holder unlocks` FAIL | El bus tomado no excluye a otro hilo durante `poll_byte`: grave |
| `page N: ...` (con `-p`) | Valores de cada canal. `VOUT_COMMAND` debería ser el nominal de cada canal (0,55, 0,75, 1,2 y 1,8 V con los valores de referencia) |
| `VOUT_COMMAND is not different on every page` | Dos canales tienen el mismo nominal: la prueba de hilos no puede ver un dato de la página equivocada por el valor; el control del tap sigue valiendo |
| `threads: every value ...` o `... right after its own PAGE write` FAIL | Con `pec_en=0`: algún hilo recibió el dato de otra página, o una lectura no fue precedida por su `PAGE`. Grave |
| `PAGE restored` y `page_restored=yes` | `PAGE` quedó como estaba |
| `WARNING: PAGE of 0x.. NOT restored` | Restaurarlo a mano con el valor del aviso, por ejemplo `i2cset -y 0 0x5c 0x00 0x00` si el BusyBox trae `i2cset`, y **verificarlo** con `i2cget -y 0 0x5c 0x00`: `i2cset` va sin PEC y, con `pec_en=1`, el chip lo ignora sin aviso. Si no queda, reiniciar el chip |
| `RESULT: FAIL (interrupted ...)` | Se cortó con una señal; `PAGE` se restauró igual (ver la línea `PAGE restored`) |
| `RESULT: FAIL (bad options)` | Opciones mal escritas; la salida muestra el uso |

### Qué hay que medir en la placa

- Que los vectores y los chequeos de argumentos pasen con el binario del
  GCC 4.8.3.
- Que las tramas de escritura salgan exactas (contra la dirección ausente).
- Que el LTC2975 responda con PEC correcto en lectura, el valor de `pec_en`,
  y (con `-p`) que acepte las escrituras de `PAGE` con PEC.
- `cml_exact` (tiene que ser `ok`) y, con `-m`, `cml_overread`: lo que decide
  la estrategia de block read.
- Cuánto tarda la espera de `poll_byte` y que el bus tomado excluya.
- Que ningún hilo lea la página equivocada.
- La dirección real del LTC2975 C (`0x62` o `0x5E`).

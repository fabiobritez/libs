# `sx1509b`: expansor de E/S SX1509B

Driver del SX1509B: 16 líneas de E/S digital por I2C, en dos bancos de 8
(banco A = `IO0`–`IO7`, banco B = `IO8`–`IO15`), con driver de LED, motor de
teclado, antirrebote, interrupciones y traductor de nivel. Entra en el
contrato común de dispositivos (`device/ltc297x/LEEME.md`, sección 1) **sin
cambiarlo**, con los niveles `registers` y sin `values`.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libsx1509b.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada dirección, efecto y valor de reset:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Nada de esta versión corrió todavía contra el chip.

**Una advertencia antes que nada.** Cada línea del chip puede estar
manejando cualquier cosa en una placa: un enable de alimentación, un reset,
un LED, una entrada de estado. Una escritura equivocada de `RegDir`,
`RegData`, los pulls, la polaridad o el drenador abierto **mueve una señal
real**. La librería no sabe qué hay en cada línea, y no lo vigila: eso es
de la aplicación.

## 1. Cómo entra en el contrato

`CONTRACT` dice `bus i2c` y `registers`. `test/contract.c` lo comprueba en
cada build de x86_64. Este chip no tiene valores físicos: no implementa
`decode`, `encode`, `read_value` ni `write_value`.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`, `addr`. Nada más |
| `page` | Siempre 0; otro valor da `-EINVAL`. `pages` vale 0 en todos los descriptores |
| Descriptor | **Una entrada por registro de 8 bits**: 110 entradas, `size` 1, `code` = la dirección, `unit` vacío, formato `FMT_RAW` en todas. Nombres como identificadores (`REG_DATA_B`, tabla de la sección 2) |
| Transacciones | **Solo de un byte de dato**: una lectura es el byte de registro y un byte leído (`i2c_read_byte`); una escritura, el byte de registro y un byte (`i2c_write_byte`). Nunca lecturas ni escrituras de varios bytes, nunca `i2c_read_word`/`i2c_write_word` ni lecturas sueltas. Así nada depende del bit de autoincremento de `RegMisc` y ninguna transferencia arrastra al registro siguiente (por ejemplo, 2 bytes desde `RegDirA` leerían también `RegDataB`) |
| PEC | Nunca: el chip no tiene, y el byte de más iría al registro siguiente |
| Flags comunes | `R`, `W`, `FMT_RAW`, `LIVE`, `EFFECT`, `DANGER`, `READ_EFFECT`, `CLEARS`, con los valores comunes. `FMT_SCALED`, `SIGNED`, `NVM`, `NVM_WRITE`, `SLOW` y `CONTEXT` están definidos (el contrato los pide) y ningún registro los lleva. Sin flags propios del chip |
| `init` | Solo lee: un read byte de `RegReset` (`0x7D`), que siempre lee 0 (sección 4) |

Qué lleva cada flag:

| Flag | Registros |
|---|---|
| `R` | Los 110 |
| `W` | Todos menos `RegKeyData1` y `RegKeyData2` (solo informan) |
| `EFFECT` | Los que pueden mover un pin al escribirse (una línea de E/S, `NINT` u OSCIO): slew, drive, pulls, drenador abierto, polaridad, dirección, datos, máscara y sensibilidad de interrupción, `RegInterruptSource`, `RegEventStatus`, traductor de nivel, `RegClock`, `RegMisc`, habilitación del LED, `RegKeyConfig1` (con el teclado barriendo, cambia cuánto se maneja cada fila) y `RegKeyConfig2`, los 64 del driver de LED, `RegHighInput` (por precaución: cambia lo que tolera una entrada) y `RegReset`. **No** los que solo cambian cómo se lee una entrada: `RegInputDisable`, `RegDebounceConfig`, `RegDebounceEnable` |
| `LIVE` | `RegDataB/A`, `RegInterruptSourceB/A`, `RegEventStatusB/A`, `RegKeyData1/2` |
| `READ_EFFECT` | `RegDataB/A` (borran las interrupciones pendientes con `RegMisc` b0 = 0, el valor de reset; el flag va siempre) y `RegKeyData2` (borra el dato de teclado y reanuda el barrido) |
| `CLEARS` | `RegInterruptSourceB/A` y `RegEventStatusB/A` (escribir 1 borra), `RegSenseHigh/LowB/A` (cambiar la sensibilidad borra eventos) y `RegReset` |
| `DANGER` | `RegReset`, `RegTest1`, `RegTest2` («not to be written») |

`DANGER` va solo en el reset y en los registros de prueba; los que mueven un
pin llevan `EFFECT` (`REGISTROS.md`, sección 8, proponía un `DANGER` más
amplio, y `RegKeyConfig1` sin `EFFECT`: lo alinea el orquestador).

Lo que el contrato no puede expresar, y por eso va en el header y acá:

- **`RegData` es asimétrico**: `write_reg` escribe el latch de salida y
  `read_reg` lee los pines. Lo leído no es lo escrito. El chip no tiene
  ningún registro que devuelva el latch.
- **`update_reg` de `RegData`** lee los pines y escribe el latch de todo el
  banco: en cada línea que no está al nivel de su latch (una entrada, una
  salida de drenador abierto que otro tira a 0, una línea con LED) copia al
  latch el nivel del pin (`REGISTROS.md` 6.2). Además la lectura borra las
  interrupciones.
- **`update_reg` de `RegInterruptSource` o `RegEventStatus`** reescribe cada
  1 leído y **borra todo lo pendiente**, no solo lo de la máscara.
- **`RegKeyData2`** borra también `RegKeyData1`: leer `RegKeyData1` primero.
- **El reset** son dos `write_reg` de `RegReset` (`0x12` y después `0x34`),
  con el bus tomado y nada en medio. La librería no tiene función para eso.

## 2. API

`include/sx1509b.h` tiene los comentarios de cada función. Resumen:

```c
#define SX1509B_LINES 16

struct sx1509b {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
};

/* capa funcional: bit n = línea IOn (banco B en los bits 15-8) */
int sx1509b_read_lines(struct sx1509b *dev, unsigned *levels);
int sx1509b_set_lines(struct sx1509b *dev, unsigned levels);
int sx1509b_get_direction(struct sx1509b *dev, unsigned *outputs);
int sx1509b_set_direction(struct sx1509b *dev, unsigned outputs);
```

Ejemplo: qué líneas son salidas y qué nivel tiene cada una.

```c
struct sx1509b dev;
unsigned outputs, levels;
int r;

r = sx1509b_init(&dev, bus, 0x3e);                 /* solo lee 0x7D */
if (!r)
	r = sx1509b_get_direction(&dev, &outputs); /* bit en 1: salida */
if (!r)
	r = sx1509b_read_lines(&dev, &levels);     /* borra interrupciones */
```

Cambiar una sola salida: la aplicación lleva el valor de las 16 líneas y lo
escribe entero.

```c
static unsigned lines = 0xffff;       /* lo que la aplicación quiere en cada línea */

lines &= ~(1u << 5);                   /* IO5 a 0 */
r = sx1509b_set_lines(&dev, lines);    /* escribe las 16, sin leer antes */
```

Por la capa de registros, lo que no tiene función propia:

```c
const struct sx1509b_reg *reg = sx1509b_reg_find(&dev, "REG_PULL_UP_A");

r = sx1509b_update_reg(&dev, reg, 0, 1u << 3, 1u << 3);   /* pull-up en IO3 */
```

Los nombres son identificadores: el nombre del datasheet partido en
palabras (`RegLEDDriverEnableB` → `Reg LED Driver Enable B`, `RegTOn0` →
`Reg T On 0`), en mayúsculas, unidas con `_`.

| Identificador | Dirección | Nombre en el datasheet |
|---|---|---|
| `REG_INPUT_DISABLE_B` | `0x00` | RegInputDisableB |
| `REG_INPUT_DISABLE_A` | `0x01` | RegInputDisableA |
| `REG_LONG_SLEW_B` | `0x02` | RegLongSlewB |
| `REG_LONG_SLEW_A` | `0x03` | RegLongSlewA |
| `REG_LOW_DRIVE_B` | `0x04` | RegLowDriveB |
| `REG_LOW_DRIVE_A` | `0x05` | RegLowDriveA |
| `REG_PULL_UP_B` | `0x06` | RegPullUpB |
| `REG_PULL_UP_A` | `0x07` | RegPullUpA |
| `REG_PULL_DOWN_B` | `0x08` | RegPullDownB |
| `REG_PULL_DOWN_A` | `0x09` | RegPullDownA |
| `REG_OPEN_DRAIN_B` | `0x0A` | RegOpenDrainB |
| `REG_OPEN_DRAIN_A` | `0x0B` | RegOpenDrainA |
| `REG_POLARITY_B` | `0x0C` | RegPolarityB |
| `REG_POLARITY_A` | `0x0D` | RegPolarityA |
| `REG_DIR_B` | `0x0E` | RegDirB |
| `REG_DIR_A` | `0x0F` | RegDirA |
| `REG_DATA_B` | `0x10` | RegDataB |
| `REG_DATA_A` | `0x11` | RegDataA |
| `REG_INTERRUPT_MASK_B` | `0x12` | RegInterruptMaskB |
| `REG_INTERRUPT_MASK_A` | `0x13` | RegInterruptMaskA |
| `REG_SENSE_HIGH_B` | `0x14` | RegSenseHighB |
| `REG_SENSE_LOW_B` | `0x15` | RegSenseLowB |
| `REG_SENSE_HIGH_A` | `0x16` | RegSenseHighA |
| `REG_SENSE_LOW_A` | `0x17` | RegSenseLowA |
| `REG_INTERRUPT_SOURCE_B` | `0x18` | RegInterruptSourceB |
| `REG_INTERRUPT_SOURCE_A` | `0x19` | RegInterruptSourceA |
| `REG_EVENT_STATUS_B` | `0x1A` | RegEventStatusB |
| `REG_EVENT_STATUS_A` | `0x1B` | RegEventStatusA |
| `REG_LEVEL_SHIFTER_1` | `0x1C` | RegLevelShifter1 |
| `REG_LEVEL_SHIFTER_2` | `0x1D` | RegLevelShifter2 |
| `REG_CLOCK` | `0x1E` | RegClock |
| `REG_MISC` | `0x1F` | RegMisc |
| `REG_LED_DRIVER_ENABLE_B` | `0x20` | RegLEDDriverEnableB |
| `REG_LED_DRIVER_ENABLE_A` | `0x21` | RegLEDDriverEnableA |
| `REG_DEBOUNCE_CONFIG` | `0x22` | RegDebounceConfig |
| `REG_DEBOUNCE_ENABLE_B` | `0x23` | RegDebounceEnableB |
| `REG_DEBOUNCE_ENABLE_A` | `0x24` | RegDebounceEnableA |
| `REG_KEY_CONFIG_1` | `0x25` | RegKeyConfig1 |
| `REG_KEY_CONFIG_2` | `0x26` | RegKeyConfig2 |
| `REG_KEY_DATA_1` | `0x27` | RegKeyData1 |
| `REG_KEY_DATA_2` | `0x28` | RegKeyData2 |
| `REG_T_ON_0` | `0x29` | RegTOn0 |
| `REG_I_ON_0` | `0x2A` | RegIOn0 |
| `REG_OFF_0` | `0x2B` | RegOff0 |
| `REG_T_ON_1` | `0x2C` | RegTOn1 |
| `REG_I_ON_1` | `0x2D` | RegIOn1 |
| `REG_OFF_1` | `0x2E` | RegOff1 |
| `REG_T_ON_2` | `0x2F` | RegTOn2 |
| `REG_I_ON_2` | `0x30` | RegIOn2 |
| `REG_OFF_2` | `0x31` | RegOff2 |
| `REG_T_ON_3` | `0x32` | RegTOn3 |
| `REG_I_ON_3` | `0x33` | RegIOn3 |
| `REG_OFF_3` | `0x34` | RegOff3 |
| `REG_T_ON_4` | `0x35` | RegTOn4 |
| `REG_I_ON_4` | `0x36` | RegIOn4 |
| `REG_OFF_4` | `0x37` | RegOff4 |
| `REG_T_RISE_4` | `0x38` | RegTRise4 |
| `REG_T_FALL_4` | `0x39` | RegTFall4 |
| `REG_T_ON_5` | `0x3A` | RegTOn5 |
| `REG_I_ON_5` | `0x3B` | RegIOn5 |
| `REG_OFF_5` | `0x3C` | RegOff5 |
| `REG_T_RISE_5` | `0x3D` | RegTRise5 |
| `REG_T_FALL_5` | `0x3E` | RegTFall5 |
| `REG_T_ON_6` | `0x3F` | RegTOn6 |
| `REG_I_ON_6` | `0x40` | RegIOn6 |
| `REG_OFF_6` | `0x41` | RegOff6 |
| `REG_T_RISE_6` | `0x42` | RegTRise6 |
| `REG_T_FALL_6` | `0x43` | RegTFall6 |
| `REG_T_ON_7` | `0x44` | RegTOn7 |
| `REG_I_ON_7` | `0x45` | RegIOn7 |
| `REG_OFF_7` | `0x46` | RegOff7 |
| `REG_T_RISE_7` | `0x47` | RegTRise7 |
| `REG_T_FALL_7` | `0x48` | RegTFall7 |
| `REG_T_ON_8` | `0x49` | RegTOn8 |
| `REG_I_ON_8` | `0x4A` | RegIOn8 |
| `REG_OFF_8` | `0x4B` | RegOff8 |
| `REG_T_ON_9` | `0x4C` | RegTOn9 |
| `REG_I_ON_9` | `0x4D` | RegIOn9 |
| `REG_OFF_9` | `0x4E` | RegOff9 |
| `REG_T_ON_10` | `0x4F` | RegTOn10 |
| `REG_I_ON_10` | `0x50` | RegIOn10 |
| `REG_OFF_10` | `0x51` | RegOff10 |
| `REG_T_ON_11` | `0x52` | RegTOn11 |
| `REG_I_ON_11` | `0x53` | RegIOn11 |
| `REG_OFF_11` | `0x54` | RegOff11 |
| `REG_T_ON_12` | `0x55` | RegTOn12 |
| `REG_I_ON_12` | `0x56` | RegIOn12 |
| `REG_OFF_12` | `0x57` | RegOff12 |
| `REG_T_RISE_12` | `0x58` | RegTRise12 |
| `REG_T_FALL_12` | `0x59` | RegTFall12 |
| `REG_T_ON_13` | `0x5A` | RegTOn13 |
| `REG_I_ON_13` | `0x5B` | RegIOn13 |
| `REG_OFF_13` | `0x5C` | RegOff13 |
| `REG_T_RISE_13` | `0x5D` | RegTRise13 |
| `REG_T_FALL_13` | `0x5E` | RegTFall13 |
| `REG_T_ON_14` | `0x5F` | RegTOn14 |
| `REG_I_ON_14` | `0x60` | RegIOn14 |
| `REG_OFF_14` | `0x61` | RegOff14 |
| `REG_T_RISE_14` | `0x62` | RegTRise14 |
| `REG_T_FALL_14` | `0x63` | RegTFall14 |
| `REG_T_ON_15` | `0x64` | RegTOn15 |
| `REG_I_ON_15` | `0x65` | RegIOn15 |
| `REG_OFF_15` | `0x66` | RegOff15 |
| `REG_T_RISE_15` | `0x67` | RegTRise15 |
| `REG_T_FALL_15` | `0x68` | RegTFall15 |
| `REG_HIGH_INPUT_B` | `0x69` | RegHighInputB |
| `REG_HIGH_INPUT_A` | `0x6A` | RegHighInputA |
| `REG_RESET` | `0x7D` | RegReset |
| `REG_TEST_1` | `0x7E` | RegTest1 |
| `REG_TEST_2` | `0x7F` | RegTest2 |

## 3. Capa de registros de este chip

- La tabla está en `src/sx1509b.c`, con los 110 registros del mapa del
  SX1509B (tabla 10 del datasheet). Las direcciones fuera del mapa
  (`0x6B`–`0x7C`, `0x80`–`0xFF`) no son descriptores: no hay forma de leerlas
  por la capa de registros.
- `write_reg` escribe un byte; `update_reg` lee y escribe ese byte con el bus
  tomado, y escribe siempre (también con `mask` 0).
- **Un registro `READ_EFFECT` se lee si se pide**: la capa de registros no lo
  protege; la herramienta decide por el flag. Vale para todos los que leen
  el chip: leer `RegData` le borra las interrupciones a quien las espere.
- Los bits sin uso no están en el descriptor: `update_reg` usa la máscara del
  que llama. `REGISTROS.md` recomienda escribirlos en 0.
- Sin espera ni estado "ocupado": el chip no tiene.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic` o sin bus, puntero `NULL`, descriptor que no es de esta librería, `page` distinto de 0, `update_reg` con `val` fuera de `mask` |
| `-EACCES` | Escribir `RegKeyData1` o `RegKeyData2` |
| `-ERANGE` | `raw` o `mask` mayores que `0xFF`; `set_lines` o `set_direction` con un valor mayor que `0xFFFF` |

En el bus, el error de `i2c` sin cambios: un NACK es `-EREMOTEIO` en los
adaptadores DesignWare y `-EIO` en los OpenCores.

## 4. `init`

Solo lee, y nada más:

1. La dirección tiene que ser `0x3E`, `0x3F`, `0x70` o `0x71` (las únicas del
   chip, tabla 6); si no, `-ENODEV` **sin tocar el bus**. Una dirección de más
   de 7 bits da `-EINVAL`.
2. Un read byte de `RegReset` (`0x7D`): tiene que leer `0x00` («Always reads
   0», p31); si no, `-ENODEV`.

Un error de bus llega sin cambios (un NACK si no hay nada). No escribe ningún
registro y **no lee ningún registro de datos** (`RegDataB/A` borran interrupciones) ni
`RegKeyData2`. La instancia cambia solo si todo salió bien. Toda lectura
manda antes el byte de registro (`0x7D`): en `0x70` y `0x71`, donde suele
haber multiplexores I2C, un multiplexor lo tomaría como dato.

**La identificación es débil**: el chip no tiene ningún registro de
identidad, y cualquier cosa que conteste `0x00` en `0x7D` en una de esas
cuatro direcciones pasa por un SX1509B. **Un `init` exitoso no prueba que el
chip sea un SX1509B.** `REGISTROS.md` (sección 1, P10) propone exigir además
los bits sin uso de `RegClock`, `RegDebounceConfig`, `RegKeyConfig1` y
`RegKeyConfig2` en 0, pero el datasheet no dice qué se lee en ellos: `init`
no los exige hasta medirlos en hardware (M3). El programa de placa los lee e
informa (`unused_bits_zero=`).

## 5. Capa funcional

Mínima, la de la sección 7 de `REGISTROS.md`: leer las 16 líneas, escribir
las 16 salidas, leer y escribir la dirección de las 16. Un valor de 16 bits
tiene la línea `IOn` en el bit n: el banco A en los bits 7–0, el B en los
15–8. Cada función hace dos transacciones de un byte, **primero el banco B y
después el A**, con el bus tomado.

| Función | Registros | Efecto en el chip |
|---|---|---|
| `read_lines(dev, &levels)` | Lee `RegDataB` (`0x10`) y `RegDataA` (`0x11`) | **Borra las interrupciones pendientes** (con `RegMisc` b0 = 0, el valor de reset), para todos los que leen el chip. Da el nivel de los pines después de la polaridad, también en las salidas; **no** lo último que se escribió. Los dos bancos se leen uno después del otro, no en el mismo instante |
| `set_lines(dev, levels)` | Escribe `RegDataB` y `RegDataA` | Escribe el latch de las 16 líneas **sin leer antes**: cada línea toma su bit, así que la aplicación arma el valor entero. Las salidas cambian; el banco B cambia antes que el A (no es simultáneo). Si falla la segunda escritura, el banco B ya quedó escrito |
| `get_direction(dev, &outputs)` | Lee `RegDirB` (`0x0E`) y `RegDirA` (`0x0F`) | Ninguno. **Bit en 1 = salida** (el chip tiene un 0 para una salida: la función invierte) |
| `set_direction(dev, outputs)` | Escribe `RegDirB` y `RegDirA` | Sin leer antes. Una línea que pasa a salida maneja en el acto el nivel que tenga su latch (si el chip guarda lo escrito con `set_lines` mientras la línea era entrada no está especificado, D9). Banco B antes que el A |

Por qué así:

- **Las que escriben no leen antes** (`docs/DESIGN.md`): leer `RegData` da
  los pines y no el latch, y borra interrupciones; un leer-modificar-escribir
  ahí puede cambiar otra salida (sección 1). La aplicación es la que sabe qué
  quiere en cada línea.
- **Bit en 1 = salida** en la dirección: coincide con el nombre del
  parámetro, y un valor en cero (lo olvidado, lo que da `calloc`) deja todas
  las líneas como entradas, que es el estado de reset del chip.
- Cambiar un solo bit de un registro de configuración (un pull, la
  polaridad) es `update_reg`, que es explícitamente un
  leer-modificar-escribir.
- Lo demás (LED, teclado, interrupciones, antirrebote, reloj, traductor de
  nivel, reset) queda en la capa de registros, hasta que un uso real pida una
  función.

**`set_lines` no se probó en hardware.** Su camino de bus es el mismo par de
escrituras de un byte que usa `set_direction`, que sí se ejercita en la
placa (paso 3, reescribiendo el mismo valor). Una prueba que escriba las
salidas se agrega cuando se conozca qué maneja cada línea de una placa.

Si la aplicación usa `NINT`, conviene que ponga `RegMisc` b0 = 1 al
configurar el chip: así `read_lines` y una herramienta no le roban
interrupciones. Es una escritura de la aplicación, no de la librería.

## 6. Pruebas de PC

`test/test_sx1509b.c`, sin framework y sin bus. `build.sh` la corre en x86_64
con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. Una instancia
"inicializada" sin chip se arma con el `magic` privado (`src/private.h`); su
bus es un buffer en cero que no es un adaptador. Un `alarm()` de 60 s corta
la prueba si una llamada se cuelga en ese bus falso.

- La tabla: **las 110 filas** comparadas campo por campo (código, nombre,
  unidad, tamaño, páginas, flags) con una tabla esperada generada desde la
  sección 3 de `REGISTROS.md` por `test/rows_from_registros.sh`, con reglas
  propias que están en su cabecera (el build no lo corre; la salida está
  pegada en la prueba). Además: nombres y códigos únicos, cada dirección del
  mapa en exactamente un descriptor, tres registros `READ_EFFECT`, y que
  `EFFECT`, `DANGER` y `CLEARS` vayan solo en registros escribibles.
- El mapeo entre línea, bit y banco (`src/private.h`): la línea n es el bit
  n, los 65536 valores se parten en B y A y se vuelven a armar, la inversión
  de la dirección, y que en los 15 pares de registros de un bit por línea el
  banco A esté en la dirección del B + 1.
- Todas las funciones con una instancia en cero, con otro `magic` y `NULL`:
  `-EINVAL`. Todos los errores de argumentos de la sección 3, con las
  salidas sin cambio; `init` con direcciones inválidas no toca el bus ni la
  instancia.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 7.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `sx1509b_check OPC` | **Solo lee**, y no lee ningún registro que se borre al leerse (ni los de datos ni el de teclado) ni los de prueba | **Solo lectura** |
| 2 | `sx1509b_check -l OPC` | Además **lee el nivel de las 16 líneas** (`RegDataB/A`), lo que **borra las interrupciones pendientes** | **Con acuerdo** |
| 3 | `sx1509b_check -s -a XX` | Además escribe `RegDirB/A` y `RegPullUpB/A` de un chip, **cada uno con el valor que ya tiene**. Es la primera vez que el código que escribe corre sobre el chip: **si la librería tuviera un defecto, la escritura llega antes de que el control la detecte** (puede pasar entradas a salida o sacar pulls). Solo si el paso 1 dio `PASS` en la misma tanda | **Con acuerdo**, con advertencia (7.6) |

Ningún paso escribe las salidas (`RegData`): escribirlas en un chip cuyas
líneas no se conocen puede mover un enable o un reset, y esa prueba se
agrega cuando se sepa qué maneja cada línea. Tampoco toca el reset, el reloj, el oscilador, `RegMisc`, el driver de
LED, el teclado, el traductor de nivel ni los registros de prueba. El paso 3
**no reescribe los registros de datos**: lo que se lee ahí es el nivel de los
pines, no el latch, y reescribirlo podría cambiar una salida. Los pasos 2 y 3
hacen primero todo lo del paso 1, y **solo siguen si eso no tuvo ningún
`FAIL`**; si no, lo dicen (`the read-only part failed: ... NOT run`, y
`lines=not_run` o `same=not_run`) y no tocan nada más.
"Con acuerdo" quiere decir el sí de la persona responsable de la placa, para
ese comando y esa vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba. Deja pasar solo: lecturas de un byte con byte de
registro, en las direcciones de la corrida, de los registros `0x00`–`0x0F`,
`0x12`–`0x27`, `0x29`–`0x6A` y `0x7D`; `RegDataB/A` (`0x10`, `0x11`) solo en
el paso 2, en el chip que se prueba y con un número fijo de lecturas.
Nunca `RegKeyData2` (`0x28`) ni `RegTest1/2` (`0x7E`, `0x7F`). Escrituras:
ninguna en los pasos 1 y 2; en el 3, solo `RegPullUpB/A` y `RegDirB/A` con
exactamente el valor que se leyó. Una transacción fuera de eso, de
varios bytes, o a otra dirección, **corta todo**: el programa no llama más a
la librería (en el paso 3 hace solo cuatro lecturas propias para mostrar cómo
quedaron `RegPullUp` y `RegDir`) y termina con `ABORTED: ...`,
`state=aborted` y `RESULT: FAIL (aborted: unexpected transaction; ...)`. La
transacción que lo dispara ya llegó al chip: el control la detecta, no la
puede impedir, y la llamada de la librería en curso termina (en el paso 3,
eso puede ser la escritura del otro banco). Y si fallan las pruebas sin
bus (tabla, mapeo, argumentos), el programa **no abre el bus**.

### 7.2 Antes de empezar: qué averiguar en el firmware

Este chip maneja líneas de la placa, y **la librería no sabe qué maneja cada
una**. Antes de correr nada, buscar en el código del firmware de la placa (y
en sus headers de hardware), como pide `docs/LAB.md`:

1. **Qué placas** de las disponibles en el laboratorio tienen SX1509B.
2. Para cada una, **en qué bus y en qué direcciones** están. El chip solo
   puede estar en `0x3E`, `0x3F`, `0x70` o `0x71`. Si hay que habilitar algo
   antes (un traductor de nivel, un enable), anotarlo: el programa no lo hace
   y un chip detrás de un enable bajo no responde.
3. Para **cada línea de cada chip**: si el firmware la configura como
   **entrada o salida**, **qué maneja o qué lee** (nombre de la señal), y si
   le pone pull-up, pull-down, drenador abierto o polaridad
   invertida.
4. Si el firmware usa el driver de LED, el teclado, las interrupciones
   (`NINT`), el antirrebote o el traductor de nivel, y si cambia `RegMisc`.

Con eso se decide:

- La placa y las opciones (`-b`, `-a`). Los valores por defecto del programa
  son el bus 1 y las direcciones `0x3E` y `0x3F`, y se cambian con esas
  opciones según la placa. En los
  comandos de abajo, `OPC` son esas opciones: vacío con los valores por
  defecto, o por ejemplo `-b 2 -a 70`. No inventar direcciones
  (`docs/LAB.md`, regla 5).
- **Qué pasos corresponden.** El paso 1 se corre siempre. El 2, si el
  firmware lee las líneas (y con `NINT`, sabiendo que borra lo pendiente). El
  3, si el firmware configura la dirección o los pull-ups (casi siempre).
  **Si la configuración de un chip no se puede determinar, no se corre en él
  el paso 3**: se corren 1 y 2 y se informa qué faltó saber.

Además:

5. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` del bus de
   los SX1509B: ver
   [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md), pasos 1 y 3. Si
   no pasaron, no seguir.
6. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4). Esta prueba usa el bus como el
   firmware, y el firmware podría estar escribiendo estos chips.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `sx1509b_check` (dinámico) y
`sx1509b_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el
commit del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el
commit en su primera línea (`sx1509b_check 0.1.0+<commit> ...`), y tiene que
ser el mismo. Si los binarios no están, o el commit no coincide, parar y
avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x sx1509b_check sx1509b_check_static
md5sum sx1509b_check sx1509b_check_static > sx_md5.txt 2>&1
cat sx_md5.txt
grep sx1509b_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla de
registros, mapeo de líneas, chequeos de argumentos contra una instancia cuyo
bus no es un adaptador real). Después, en cada dirección, **solo lecturas de
un byte**:

- `sx1509b_init`, con el tap mirando: un read byte de `0x7D`, nada más;
- una lectura de cada registro del mapa **salvo** `0x10`, `0x11`, `0x28`,
  `0x7E` y `0x7F` (105 registros), cada una en una sola transacción; los que
  no cambian solos, dos veces;
- `get_direction`: `0x0E` y después `0x0F`;
- una prueba de hilos: tres hilos sobre la misma instancia, cada uno 100
  veces `get_direction` y una lectura de `RegPullUpB`.

**Ninguna escritura y ninguna lectura que borre**: el programa lo comprueba
con su control y lo dice en `read_only_writes=0`.

```sh
./sx1509b_check$S OPC > sx_1.txt 2>&1; echo "exit=$?" >> sx_1.txt
tail -n 12 sx_1.txt
```

**Si está bien.** La primera línea es
`sx1509b_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes, no read that clears)`. Después
`SUMMARY vectors_and_arguments failed=0`, y por cada chip (los valores son
los del chip):

```
Chip at 0x3E
  sx1509b_init, with the tap
    0x3E read 7D -> 00, 0
    init gives 0
  init: no write on the bus                                      ok
  init: one read of RegReset (0x7D), one byte, nothing else      ok
  init: RegReset read 0x00                                       ok
  init fills the instance (address, bus)                         ok
  every register but RegDataB/A, RegKeyData2, RegTest1/2 (register layer)
    registers as read (hex):
          00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F
    0x00: 00 00 00 00 00 00 0C 81 00 00 00 00 02 00 F0 0F
    0x10: -- -- EF FE 00 00 00 00 10 01 00 00 00 00 00 00
    ...
    105 registers read; RegDataB, RegDataA, RegKeyData2, RegTest1, RegTest2 NOT read
  every descriptor is in the program's map                       ok
  register layer: the 105 registers without a read effect, no error ok
  ... each one transfer: its register byte, then one byte        ok
  ... what does not change by itself reads the same twice        ok
  per line (...)
    line  bank bit  direction pull_up pull_down open_drain polarity led_driver input_off high_input
    IO0   A    0    input     yes     no        no         normal   off        no        no
    ...
  chip settings
    RegClock 0x00: oscillator off, OSCIO input (b[3:0] 0)
    RegMisc 0x00: ClkX 0, NRESET as POR, auto-increment on, reading RegData CLEARS the pending interrupts
    keypad: off (RegKeyConfig2 0x00); level shifter 0x00 0x00; debounce 0x00
    interrupts: mask 0xEFFE, source 0x1001, events 0x0000; RegKeyData1 0xFF
    unused bits (...): all 0
  direction (functional layer)
    ...
  get_direction: reads RegDirB, then RegDirA, nothing else       ok
  ... outputs are the lines with a 0 in RegDir, bit n = IOn      ok
  ...
  threads: each RegDirA read right after its own RegDirB read    ok
    0 writes in the read-only part
  read-only part: no write, no read that clears (guard)          ok
```

(`--` en `0x10`, `0x11`, `0x28`, `0x7E`, `0x7F` y en el hueco `0x6B`–`0x7C`:
no se leyeron, a propósito.) Y al final, tres líneas `SUMMARY` por chip y
una del bus:

```
SUMMARY addr=0x3E state=ok init_reads=1 init_writes=0 reg_reset=0x00 read_only_writes=0 level=read_only lines=skipped same=skipped failed=0
SUMMARY config addr=0x3E outputs=0x0FF0 dir=0xF00F pull_up=0x0C81 pull_down=0x0000 open_drain=0x0000 polarity=0x0200 led_driver=0x0000 input_disable=0x0000 high_input=0x0000 long_slew=0x0000 low_drive=0x0000 debounce=0x0000 interrupt_mask=0xEFFE sense_b=0x0000 sense_a=0x0000 level_shifter_1=0x00 level_shifter_2=0x00 clock=0x00 misc=0x00 debounce_config=0x00 key_config_1=0x00 key_config_2=0x00 unused_bits_zero=yes
SUMMARY pending addr=0x3E interrupt_source=0x1001 event_status=0x0000 key_data_1=0xFF
...
SUMMARY bus=1 open=ok chips_tested=2

RESULT: PASS (0 failed, 2 chips tested, level read_only)
exit=0
```

Cómo leer `SUMMARY config`: todos los valores de 16 bits tienen la línea
`IOn` en el bit n (`0x0001` es `IO0`, `0x0100` es `IO8`). `outputs` son las
salidas (bit en 1 = salida); `dir` es `RegDir` tal cual (bit en 1 =
**entrada**: es el complemento de `outputs`). Los demás, tal como los tiene
el chip: bit en 1 = pull-up, pull-down, drenador abierto, polaridad
invertida, driver de LED, buffer de entrada apagado, entrada de 5 V, etc.
`sense_b`/`sense_a` son los dos registros de sensibilidad de cada banco
(`RegSenseHigh` en el byte alto). La configuración, los pendientes y
`unused_bits_zero` son **datos del chip, no fallas**. Con un solo chip en la
placa, el otro sale `state=absent` (no es una falla del programa:
`chips_tested` dice cuántos se probaron).

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `sx_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `sx_1.txt` |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Si es una lectura de `10`, `11` o `28`, se borró un estado del chip; si es una escritura, se escribió un registro. Parar, no correr ningún otro paso, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` mayor que 0, o `read_only_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no SX1509B found ...)` con `state=absent` en todos | No contestó nada en esas direcciones (`errno=` dice el código del NACK). ¿Bus o direcciones equivocados, o un enable bajo? Parar y preguntar; no probar otras direcciones por cuenta propia |
| `state=not_sx1509b` | Contestó algo cuyo `0x7D` no lee `0x00` (`reg_reset=` dice qué leyó). Parar e informar |
| `... what does not change by itself reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `unused_bits_zero=no` | No es falla: anotarlo (responde la medición M3 de `REGISTROS.md`) |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** las líneas `SUMMARY config` y `SUMMARY pending` de
cada chip, la tabla por línea y el volcado de registros. Comparar `outputs`,
`pull_up`, `pull_down`, `open_drain` y `polarity` con lo que el firmware dice
que configura (7.2, punto 3), y anotar cada diferencia.

### 7.5 Paso 2: el nivel de las líneas (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el firmware detenido y con
el sí de la persona responsable.

**Qué hace, además del paso 1** (solo si la parte del paso 1 no tuvo ningún
`FAIL`), en cada chip: `read_lines` (lee `RegDataB` y después `RegDataA`),
después `read_reg` de `RegDataB` y de `RegDataA`, y después relee
`RegInterruptSourceB/A`. **No escribe nada.** Leer
`RegData` **borra las interrupciones pendientes** del chip (con `RegMisc` b0
= 0; la línea `RegMisc` del paso 1 dice `reading RegData CLEARS the pending
interrupts` o `does not clear`) y puede soltar `NINT`. Si el firmware usa
`NINT`, preguntar a la persona responsable antes de correrlo. La relectura
dice qué quedó pendiente después de leer **los dos** registros de datos, no
qué borró cada uno: no responde si leer `RegDataA` borra también lo del banco
B (D8).

```sh
./sx1509b_check$S -l OPC > sx_l.txt 2>&1; echo "exit=$?" >> sx_l.txt
tail -n 14 sx_l.txt
```

**Si está bien.** La segunda línea termina en
`level read_lines (no writes, READS the levels: clears interrupts)`.
Después de lo del paso 1, en cada chip:

```
  levels of the 16 lines (-l): read_lines, then read_reg of RegDataB and RegDataA
    0x3E read 10 -> 57, 0
    0x3E read 11 -> 3A, 0
    read_lines: 0, 0x573A
  read_lines: reads RegDataB, then RegDataA, nothing else        ok
  ... the value is RegDataB << 8 | RegDataA (bit n = IOn)        ok
  read_reg of RegDataB and RegDataA: no error                    ok
    line  direction level
    IO0   input     0
    ...
  RegInterruptSourceB/A read after it                            ok
    RegInterruptSource 0x1001 before, 0x0000 after reading the levels
```

y una línea más de `SUMMARY` por chip:

```
SUMMARY lines addr=0x3E levels=0x573A data_b=0x57 data_a=0x3A interrupt_source_before=0x1001 interrupt_source_after=0x0000
```

con `level=read_lines lines=tested ... failed=0` en la línea `SUMMARY addr=`,
`RESULT: PASS (0 failed, 2 chips tested, level read_lines)` y `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, `lines=aborted` | **Grave**: parar, avisar a la persona responsable y traer la salida |
| `the read-only part failed: read_lines NOT run`, `lines=not_run` | No se leyó ningún registro de datos. Parar e informar, como un `FAIL` del paso 1 |
| `note: lines 0x.... changed between read_lines and read_reg` | No es falla: una entrada cambió entre las dos lecturas. Anotar |
| Una salida (`OUTPUT`) con un nivel inesperado | No es falla del programa: anotar la línea y el nivel. Puede ser una salida de drenador abierto que otro tira a 0, o la polaridad |
| Cualquier `FAIL` | Parar e informar |

### 7.6 Paso 3: la primera escritura (con acuerdo, con advertencia)

**Advertencia.** Es la primera vez que el código de la librería que escribe
corre sobre el chip. Escribe cada registro con el valor que ya tiene, pero si
la librería tuviera un defecto (por ejemplo, la dirección sin invertir), la
escritura llega al chip **antes** de que el control del programa la detecte:
en ese ejemplo, todas las líneas cambian de dirección antes del aborto.

Correrlo solo si el paso 1 dio `RESULT: PASS` **en la misma tanda**, con el
firmware detenido, con el sí de la persona responsable, **un chip por vez**
(`-a` obligatorio) y solo en un chip cuya configuración se conoce (7.2).

**Qué escribe** (solo si la parte del paso 1 no tuvo ningún `FAIL`): lee
`RegPullUpB`, `RegPullUpA`, `RegDirB` y `RegDirA`, y escribe cada uno **con el
valor que leyó**: primero con `write_reg` y después con `update_reg` de
máscara 0 (que lo lee otra vez y lo escribe igual); después `get_direction`,
`set_direction` con lo que dio, y `get_direction` otra vez. Al final relee
los cuatro y los compara con los de antes. Esos registros se leen tal como se
escribieron, así que reescribirlos con su valor no cambia nada. **No toca los
registros de datos.** El control del programa corta todo si sale otra
escritura u otro valor.

```sh
./sx1509b_check$S -s -a 3e OPC > sx_s_3e.txt 2>&1; echo "exit=$?" >> sx_s_3e.txt
tail -n 14 sx_s_3e.txt
```

(`3e` es la dirección del chip; `OPC` acá es solo `-b N` si hace falta.
Para el otro chip, lo mismo con `-a 3f` y `sx_s_3f.txt`, otro acuerdo.)

**Si está bien.** La segunda línea termina en
`level write_same (WRITES RegDir and RegPullUp with their own value)`.
Después de lo del paso 1:

```
  RegPullUpB/A and RegDirB/A (-s): written with the value they hold
    RegPullUp 0x0C81, RegDir 0xF00F (outputs 0x0FF0)
    write_reg REG_PULL_UP_B 0x0C
      0x3E WRITE 06 0C, 0
  write_reg: one write, the value read, nothing else             ok
    update_reg REG_PULL_UP_B, mask 0x00
      0x3E read 06 -> 0C, 0
      0x3E WRITE 06 0C, 0
  update_reg: reads it, writes the same value, nothing else      ok
  ... (lo mismo para REG_PULL_UP_A, REG_DIR_B, REG_DIR_A)
  get_direction before set_direction                             ok
      0x3E WRITE 0E F0, 0
      0x3E WRITE 0F 0F, 0
    set_direction 0x0FF0: 0
  set_direction: writes RegDirB, then RegDirA, the values read   ok
  ... get_direction gives the same outputs                       ok
  RegPullUp and RegDir read back unchanged                       ok
```

y una línea más,

```
SUMMARY write addr=0x3E pull_up_before=0x0C81 dir_before=0xF00F pull_up_after=0x0C81 dir_after=0xF00F
```

con `before` igual a `after`, `level=write_same ... same=tested failed=0` en
la línea `SUMMARY addr=`, `RESULT: PASS (0 failed, 1 chips tested, level
write_same)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: write not allowed in this step ...`, `same=aborted` | **Grave**: salió una escritura con otro valor o a otro registro (la línea dice cuál), y puede haber cambiado una línea de entrada a salida o un pull. La línea `after the abort` y `SUMMARY write` dicen cómo quedaron (`before` y `after`). Parar, avisar a la persona responsable de inmediato con esos valores y no arrancar el firmware hasta que decida |
| `RegPullUp and RegDir read back unchanged` FAIL, o `before` distinto de `after` | Igual que el anterior: avisar con la salida |
| `the read-only part failed: write_same NOT run`, `same=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `RESULT: FAIL (bad options)` | Falta `-a` o hay más de uno: este paso va a un solo chip |
| Cualquier otro `FAIL` | Parar e informar |

### 7.7 Qué traer

| Archivo | Paso |
|---|---|
| `sx_md5.txt` | Verificación |
| `sx_1.txt` | 1 |
| `sx_l.txt` | 2, si se corrió |
| `sx_s_3e.txt`, `sx_s_3f.txt` | 3, si se corrió (uno por chip) |

```sh
cd /tmp
dmesg > sx_dmesg.txt 2>&1
tar -cf sx_resultados.tar sx_md5.txt sx_1.txt sx_l.txt sx_s_3e.txt sx_dmesg.txt
```

(sacar de la lista los que no se generaron, y agregar los del otro chip). Y
el informe con el formato de `docs/LAB.md`: comando exacto, línea `RESULT`,
`exit=` y todas las líneas `SUMMARY` de cada paso; las líneas `FAIL`
completas; qué pasos no se corrieron y por qué.

En `CHIP EN ESTA PLACA` del informe, además del bus y las direcciones, **la
configuración de cada línea tal como la deja el firmware**, sin copiar
código: por chip, una línea por cada `IOn` con entrada o salida, qué señal
maneja o lee, y pulls, drenador abierto o
polaridad si los pone. Y lo que no se pudo determinar. Es lo que hace falta
para agregar una prueba que escriba las salidas (sección 5).

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 9.4): la
configuración que tiene el chip (`SUMMARY config` y el volcado: M1,
`misc=`: M2), los bits sin uso (`unused_bits_zero`: M3), lo pendiente
(`SUMMARY pending`: M4) y, con el paso 2, los niveles y lo que quedó
pendiente después de leerlos (`SUMMARY lines`: M5 en parte, M6).

### 7.8 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Firmware | Placa, bus, direcciones y configuración de cada línea (7.2) | — | Anotados |
| ☐ | Copia | `md5sum sx1509b_check sx1509b_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./sx1509b_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./sx1509b_check$S -l OPC` | Con acuerdo | `lines=tested`, `RESULT: PASS (... level read_lines)` |
| ☐ | 3 | `./sx1509b_check$S -s -a XX` | Con acuerdo, con advertencia | `same=tested`, `before` = `after`, `RESULT: PASS (... level write_same)` |

### 7.9 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 1 |
| `-a XX` | Dirección de un chip, en hex: `3e`, `3f`, `70` o `71`; se repite para varios. Por defecto `3e` y `3f` |
| `-l` | Lee además el nivel de las 16 líneas (borra las interrupciones) |
| `-s` | Reescribe `RegDir` y `RegPullUp` con su propio valor; necesita un solo `-a` |

`-l` y `-s` no se combinan: un nivel por corrida. Opciones mal escritas
dan `RESULT: FAIL (bad options)` y el uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/sx1509b    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/sx1509b     # .a y programa de placa
```

El uso en una aplicación está en `examples/reference/gpio.c`: identifica los
dos chips y muestra la dirección y el nivel de cada línea, sin escribir nada.

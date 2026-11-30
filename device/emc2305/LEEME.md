# `emc2305`: controlador de ventiladores EMC2305

Driver del EMC2305: cinco ventiladores con PWM y tacómetro, por SMBus. Entra
en el contrato común de dispositivos (`device/ltc297x/LEEME.md`, sección 1)
**sin cambiarlo**.

- Versión: `0.1.1` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libemc2305.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada dirección, tamaño, formato y efecto:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Solo el EMC2305: `init` rechaza el EMC2301, el EMC2302 y el EMC2303
  (`REGISTROS.md`, sección 1).
- La `0.1.1` no corrió todavía contra el chip. De la `0.1.0` corrió el
  paso de solo lectura en un EMC2305 real (2026-11-30); de ahí sale la
  corrección de la `0.1.1` (`CHANGELOG.md`).

## 1. Cómo entra en el contrato

`CONTRACT` dice `bus i2c`, `registers` y `values`. `test/contract.c` lo
comprueba en cada build de x86_64.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`, `addr`; nada más |
| `page` | Siempre 0; otro valor da `-EINVAL`. `pages` vale 0 en todos los descriptores |
| Descriptor | Nombres como identificadores (`FAN_1_SETTING`, tabla de la sección 2). **Una entrada por valor, no por byte**: 75 entradas (60 de 1 byte y 15 de 2). Un valor de 13 bits es un registro de `size` 2 cuyo `code` es la dirección par del par; `raw` es `alto << 8 \| bajo`, y la cuenta, `raw >> 3` |
| Valores de 13 bits | Una sola `i2c_xfer` para leer (2 bytes) y una para escribir (3 bytes). **El orden en el bus cambia entre pares**: `TACH n Reading` tiene el byte alto en la dirección par y se lee alto primero, como pide el interlock del chip; `TACH n Target` y `Fan n Drive Fail Band` tienen el bajo en la par, y la escritura deja el alto, que aplica el objetivo, para el final. El orden no aparece en la API |
| PEC | **Nunca**: el datasheet no lo menciona, y un byte de más sería el registro siguiente |
| Flags comunes | `R`, `W`, `FMT_RAW`, `FMT_SCALED`, `LIVE`, `EFFECT`, `DANGER`, `READ_EFFECT`, `CONTEXT`, con los valores comunes. `SIGNED`, `NVM`, `NVM_WRITE`, `SLOW` y `CLEARS` están definidos (el contrato los pide) y ningún registro los lleva |
| Formato propio | `EMC2305_REG_FMT_TACH` (`0x40`): cuenta de tacómetro ↔ RPM |
| `CONTEXT` | `TACH n Reading` y `TACH n Target`: su conversión depende del rango (`RNG`) de `Fan n Configuration 1` |
| `READ_EFFECT` | Los cuatro registros de estado, `0x24`–`0x27`, que se borran al leer |
| `init` | Solo lee (`0xFE` y `0xFD`), rechaza `0x0C` |

**Drive.** `Fan n Setting` y `Fan n Minimum Drive` van en `FMT_SCALED`, en
% (ecuación 4-1: código × 100 / 255). La capa funcional usa el mismo
registro y la misma unidad, %, de 0 a 100.

**Tacómetro.** La conversión es la ecuación 4-2 del datasheet:
`RPM = (n − 1) × m × 32768 × 60 / (polos × cuenta)`, con `n` las aristas
(`EDG`), `m` el multiplicador del rango (`RNG`) y los polos del
ventilador, **que el chip no sabe**. Por eso:

- `decode` y `encode` dan `-EOPNOTSUPP` (no tocan el bus).
- `read_value` y `write_value` leen `Fan n Configuration 1` en la misma
  toma del bus y **suponen que `EDG` está puesto para el ventilador** (la
  tabla 4-7 ata aristas y polos: 3/1, 5/2, 7/3, 9/4). Con eso
  `(n − 1) / polos` es 2 y queda la ecuación 4-3,
  `RPM = 3932160 × m / cuenta`. Es la configuración que recomienda el
  datasheet.
- Con un ventilador para el que `EDG` no está puesto así, la velocidad real
  sale de la capa funcional, que recibe los polos (como `vref` en
  `ad5593r`).
- **Todo valor con el byte alto en `0xFF`** (cuentas 8160 a 8191) es
  **0 RPM**, en la lectura y en el objetivo. Es un criterio de la librería,
  no un dato del datasheet, apoyado en una medición sobre un chip: en un
  EMC2305 real, un canal sin ventilador conectado leyó `0xFFF0` (cuenta
  8190), no el `0xFFF8` del reset. Esas cuentas valen entre 480 y 482 RPM
  × `m`, por debajo del mínimo de cada rango ("500 / 1000 / 2000 / 4000 RPM
  minimum", p38), así que no se pierde ninguna velocidad especificada. En
  el objetivo es además la lectura de la librería de "set the TACH Target
  Register to FFh" (p14, p45), que no dice qué byte (`REGISTROS.md` D9).
  0 RPM se escribe como `0xFFF8`, y una velocidad que caería en 8160–8190
  da `-ERANGE`. La cuenta 0 da `-ERANGE`.
- El reloj se toma como 32,768 kHz también con el oscilador interno (el
  datasheet no da otro valor nominal, `REGISTROS.md` D10).

Nada se guarda en la instancia.

## 2. API

`include/emc2305.h` tiene los comentarios de cada función. Resumen:

```c
struct emc2305 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
};

struct emc2305_status {
	unsigned watchdog;     /* 1: venció el watchdog */
	unsigned stall;        /* bit n - 1: ventilador n */
	unsigned spin_up;
	unsigned drive_fail;
};

/* capa funcional: fan de 1 a 5, poles de 1 a 4 */
int emc2305_read_rpm(struct emc2305 *dev, unsigned fan, unsigned poles, float *rpm);
int emc2305_get_drive(struct emc2305 *dev, unsigned fan, float *percent);
int emc2305_set_drive(struct emc2305 *dev, unsigned fan, float percent);
int emc2305_get_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles, float *rpm);
int emc2305_set_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles, float rpm);
int emc2305_read_status(struct emc2305 *dev, struct emc2305_status *status);
```

Ejemplo: un ventilador de 2 polos en el canal 3, en modo directo.

```c
struct emc2305 dev;
float rpm;
int r;

r = emc2305_init(&dev, bus, 0x4d);                  /* solo lee */
if (!r)
	r = emc2305_set_drive(&dev, 3, 60.0f);      /* 60 %: cambia la velocidad */
if (!r)
	r = emc2305_read_rpm(&dev, 3, 2, &rpm);
```

Por la capa de registros, lo que no tiene función propia:

```c
const struct emc2305_reg *reg = emc2305_reg_find(&dev, "FAN_3_MINIMUM_DRIVE");
float v;

r = emc2305_read_value(&dev, reg, 0, &v);    /* en % */
```

Los nombres son identificadores: el nombre del datasheet sin
`Low Byte`/`High Byte`, en mayúsculas, con cada tramo de otros caracteres
cambiado por un `_`. Por ventilador (`n` de 1 a 5, bloque en
`0x20 + 0x10·n`):

| Identificador | Dirección | Nombre en el datasheet |
|---|---|---|
| `CONFIGURATION` | `0x20` | Configuration |
| `FAN_STATUS` | `0x24` | Fan Status |
| `FAN_STALL_STATUS` | `0x25` | Fan Stall Status |
| `FAN_SPIN_STATUS` | `0x26` | Fan Spin Status |
| `DRIVE_FAIL_STATUS` | `0x27` | Drive Fail Status |
| `FAN_INTERRUPT_ENABLE` | `0x29` | Fan Interrupt Enable Register |
| `PWM_POLARITY_CONFIG` | `0x2A` | PWM Polarity Config |
| `PWM_OUTPUT_CONFIG` | `0x2B` | PWM Output Config |
| `PWM_BASEF45` | `0x2C` | PWM BaseF45 |
| `PWM_BASEF123` | `0x2D` | PWM BaseF123 |
| `FAN_n_SETTING` | `0x?0` | Fan n Setting |
| `PWM_n_DIVIDE` | `0x?1` | PWM n Divide |
| `FAN_n_CONFIGURATION_1` | `0x?2` | Fan n Configuration 1 |
| `FAN_n_CONFIGURATION_2` | `0x?3` | Fan n Configuration 2 |
| `GAIN_n` | `0x?5` | Gain n |
| `FAN_n_SPIN_UP_CONFIGURATION` | `0x?6` | Fan n Spin Up Configuration |
| `FAN_n_MAX_STEP` | `0x?7` | Fan n Max Step |
| `FAN_n_MINIMUM_DRIVE` | `0x?8` | Fan n Minimum Drive |
| `FAN_n_VALID_TACH_COUNT` | `0x?9` | Fan n Valid TACH Count |
| `FAN_n_DRIVE_FAIL_BAND` | `0x?A` (2 bytes) | Fan n Drive Fail Band Low/High Byte |
| `TACH_n_TARGET` | `0x?C` (2 bytes) | TACH n Target Low/High Byte |
| `TACH_n_READING` | `0x?E` (2 bytes) | TACH n Reading High/Low Byte |
| `SOFTWARE_LOCK` | `0xEF` | Software Lock |
| `PRODUCT_FEATURES` | `0xFC` | Product Features |
| `PRODUCT_ID` | `0xFD` | Product ID |
| `MANUFACTURER_ID` | `0xFE` | Manufacturer ID |
| `REVISION` | `0xFF` | Revision |

## 3. Capa de registros de este chip

- La tabla está en `src/emc2305.c`, con los 90 registros del mapa
  agrupados en 75 valores. Las direcciones fuera del mapa no son
  descriptores.
- `write_reg` toma el tamaño del descriptor: una escritura más larga pisaría
  el registro siguiente.
- `update_reg` lee y escribe el valor entero con el bus tomado, y escribe
  siempre.
- **Un registro `READ_EFFECT` se lee si se pide**: leer `0x24`–`0x27` borra
  los bits de estado para todos los que leen el chip.
- Con `LOCK` = 1 (`SOFTWARE_LOCK`), los registros marcados `SWL` en
  `REGISTROS.md` quedan de solo lectura hasta un corte de alimentación;
  qué contesta el chip a una escritura ahí no está especificado, y la
  librería no lo mira.
- Sin espera ni estado "ocupado".

| Flag | Registros | Por qué |
|---|---|---|
| `LIVE` | `CONFIGURATION`, `FAN_n_SETTING`, `TACH_n_READING`, `0x24`–`0x27` | Una lectura de la dirección de alerta con `/ALERT` bajo pone `MASK` = 1 (p23); el drive lo cambian el algoritmo, el spin-up, la rampa y el watchdog |
| `EFFECT` | Todos los escribibles | Cambian un drive, una velocidad, un pin o cuándo baja `/ALERT` |
| `DANGER` | `CONFIGURATION`, `PWM_POLARITY_CONFIG`, `PWM_OUTPUT_CONFIG`, `FAN_n_CONFIGURATION_1`, `SOFTWARE_LOCK` | `CLK` como salida, watchdog continuo, polaridad invertida, push-pull, cambio de modo o de rango, bloqueo hasta un corte de alimentación |

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic` o sin bus, puntero `NULL`, descriptor que no es de esta librería, `page` distinto de 0, `update_reg` con `val` fuera de `mask`, NaN, ventilador 0 o mayor que 5, polos 0 o mayores que 4 |
| `-EOPNOTSUPP` | `decode`/`encode` de un registro sin formato físico o con `CONTEXT`; `read_value`/`write_value` de uno sin formato |
| `-EACCES` | Escribir uno de solo lectura |
| `-ERANGE` | `raw` o `mask` que no entran en `size`; un drive fuera de 0 a 100 % (con medio código de margen); una velocidad negativa |

En el bus, el error de `i2c` sin cambios: un NACK es `-EREMOTEIO` o `-EIO`
según el adaptador. Un `write_value` de `TACH_n_TARGET` y un
`set_target_rpm` leen el rango antes de codificar: una velocidad que no
entra en 13 bits con ese rango da `-ERANGE` después de esa lectura, sin
escribir nada.

### Valores

| Formato | Registros | Conversión |
|---|---|---|
| Drive (`FMT_SCALED`, %) | `FAN_n_SETTING`, `FAN_n_MINIMUM_DRIVE` | código × 100 / 255. Codificar redondea al código más cercano (al par en el empate) y acepta medio código fuera de los extremos |
| Tacómetro (`FMT_TACH`, `CONTEXT`, RPM) | `TACH_n_READING`, `TACH_n_TARGET` | Ecuación 4-3 con `m` del chip (sección 1). Todo byte alto `0xFF` (cuentas 8160–8191) se lee 0 RPM, en la lectura y en el objetivo; 0 RPM se escribe 8191 (`0xFFF8`). Codificar redondea a la cuenta más cercana; una cuenta fuera de 1 a 8159 da `-ERANGE` (8160–8190 se leerían 0 RPM, `REGISTROS.md` sección 3 y D9) |
| Crudo (`FMT_RAW`) | Bits, divisor, paso, `Valid TACH Count`, `Drive Fail Band`, identidad | Sin conversión. `Valid TACH Count` es una cuenta × 32 y la banda una diferencia de cuentas: `REGISTROS.md`, sección 3 |

## 4. `init`

Solo lee, dos read byte, y nada más:

1. `0xFE` Manufacturer ID: tiene que ser `0x5D`; si no, `-ENODEV`.
2. `0xFD` Product ID: tiene que ser `0x34` (EMC2305); si no, `-ENODEV`.

Un error de bus llega sin cambios (un NACK si no hay nada). Rechaza con
`-EINVAL` la dirección de alerta `0x0C`: el chip contesta ahí con `/ALERT`
bajo **y se escribe `MASK` = 1**. Una dirección de más de 7 bits la rechaza
`i2c`. No escribe nada. La instancia cambia solo si todo salió bien.

Toda lectura reinicia el watchdog del chip si está en modo continuo
(`WD_EN`); `init` no lo puede evitar ni lo necesita.

## 5. Capa funcional

Ventiladores **1 a 5**, como el datasheet: los nombres de registros
(`FAN_1_SETTING`), los pines (`PWM1`, `TACH1`) y los bits de estado
(`F1STL`) cuentan desde 1, y así no hay que traducir al leer el datasheet o
un esquemático. En las máscaras de `emc2305_status`, el bit `n − 1` es el
ventilador `n`, como en el chip.

| Función | Transacciones (en una toma del bus) | Efecto en el chip |
|---|---|---|
| `read_rpm(dev, fan, poles, &rpm)` | `R(0x?2)`, `R2(0x?E)` | Ninguno |
| `get_drive(dev, fan, &percent)` | `R(0x?0)` | Ninguno |
| `set_drive(dev, fan, percent)` | `W(0x?0, código)` | **Cambia el drive** en modo directo; desarma el watchdog de encendido |
| `get_target_rpm(dev, fan, poles, &rpm)` | `R(0x?2)`, `R2(0x?C)` | Ninguno |
| `set_target_rpm(dev, fan, poles, rpm)` | `R(0x?2)`, `W(0x?C, bajo, alto)` | **Cambia la velocidad** con el algoritmo habilitado |
| `read_status(dev, &status)` | `R4(0x24)` | **Borra** los cuatro registros de estado |

(`R(p)` = registro `p` y un byte; `R2`, `R4` = dos o cuatro bytes; `W` =
escritura de los bytes indicados; `?` = 3 a 7, el ventilador.)

- **`read_rpm`** aplica la ecuación 4-2 con los polos que pasa el que
  llama: 0 con el byte alto en `0xFF`, cuentas 8160 a 8191 (sección 1),
  `-ERANGE` con cuenta 0. Si la lectura es válida, el datasheet no lo marca.
  En un EMC2305 real un canal sin ventilador conectado leyó `0xFFF0`
  (cuenta 8190), que da 0; qué lee un ventilador parado o uno girando no se
  midió todavía (`REGISTROS.md` M9).
- **`get_drive`**, en %, es lo que el chip aplica ahora según el datasheet
  (p37), en cualquier modo: con el algoritmo, el del algoritmo; durante una
  rampa, el paso al que va; después del watchdog, por cómo lo describe
  (p19, p30), 100. Con `PLRITY` = 1 el ciclo del pin es `100 − drive`.
- **`set_drive`** valida y escribe. Con el algoritmo habilitado (`ENAG`) el
  chip la ignora; de 0 a otro valor arranca el spin-up; con `ENRC` = 1 llega
  por rampa. Riesgo: cambia la velocidad del ventilador, o lo para (0).
- **`get_target_rpm` / `set_target_rpm`**: el objetivo del algoritmo, con
  los mismos polos y la misma conversión que `read_rpm`. Un objetivo con
  el byte alto en `0xFF` se lee 0 RPM, apagado (sección 1); 0 RPM se escribe
  `0xFFF8`. Riesgo: con el algoritmo habilitado, cambia
  la velocidad o para el ventilador; un objetivo más lento que `Valid TACH
  Count` el chip lo ignora. **Habilitar o deshabilitar el algoritmo queda en
  la capa de registros** (`ENAG`, bit 7 de `FAN_n_CONFIGURATION_1`).
- **`read_status`** lee los cuatro registros de estado en una lectura de 4
  bytes. **Leerlos los borra para todos los que leen el chip**; una falla
  que sigue queda marcada.

**Una función hace lo que dice su nombre y nada más.** Ninguna `set_`
consulta antes el modo, la polaridad ni nada del chip: `set_target_rpm` lee
`FAN_n_CONFIGURATION_1` solo porque sin el rango y las aristas no puede
convertir.

### Lo que queda en la capa de registros

| Qué | Registro, bits |
|---|---|
| Habilitar el algoritmo de velocidad | `FAN_n_CONFIGURATION_1` b7 `ENAG` |
| Rango y aristas | `FAN_n_CONFIGURATION_1` b6–b5 `RNG`, b4–b3 `EDG` |
| Período de actualización (PID y rampa) | `FAN_n_CONFIGURATION_1` b2–b0 `UDT` |
| Rampa en modo directo, filtro de glitches, derivativo, ventana de error | `FAN_n_CONFIGURATION_2` |
| Ganancias del PID | `GAIN_n` |
| Spin-up (nivel, tiempo, sin "kick") y cuenta de falla de drive | `FAN_n_SPIN_UP_CONFIGURATION` |
| Paso máximo de la rampa | `FAN_n_MAX_STEP` |
| Drive mínimo del algoritmo | `FAN_n_MINIMUM_DRIVE` (en %, `read_value`/`write_value`) |
| Cuenta máxima válida (stall) | `FAN_n_VALID_TACH_COUNT` |
| Banda de falla de drive | `FAN_n_DRIVE_FAIL_BAND` |
| Frecuencia de PWM | `PWM_BASEF123`, `PWM_BASEF45`, `PWM_n_DIVIDE` |
| Polaridad | `PWM_POLARITY_CONFIG` |
| Push-pull o drenador abierto | `PWM_OUTPUT_CONFIG` |
| Máscaras de `/ALERT` | `CONFIGURATION` b7 `MASK`, `FAN_INTERRUPT_ENABLE` |
| Watchdog continuo | `CONFIGURATION` b5 `WD_EN` |
| Timeout de SMBus | `CONFIGURATION` b6 `DIS_TO` |
| Reloj (externo, salida en `CLK`) | `CONFIGURATION` b0 `USECK`, b1 `DRECK` |
| Bloqueo | `SOFTWARE_LOCK` |
| Dirección y drive de arranque decodificados | `PRODUCT_FEATURES` |

## 6. Pruebas de PC

`test/test_emc2305.c`, sin framework y sin bus. `build.sh` la corre en
x86_64 con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. Una
instancia "inicializada" sin chip se arma con el `magic` privado
(`src/private.h`); su bus es un buffer en cero que no es un adaptador. Un
`alarm()` de 60 s corta la prueba si una llamada se cuelga en ese bus
falso.

- La tabla: **las 75 filas** comparadas campo por campo con una tabla
  esperada que genera `test/gen_rows.py` desde la sección 4 de
  `REGISTROS.md`, con reglas propias (en el script); además nombres y
  códigos únicos, cada uno de los 90 bytes del mapa en exactamente un
  descriptor, los de 2 bytes en dirección par, los que se borran al leer de
  un byte y sin escritura.
- Drive: los 256 códigos ida y vuelta en %, `0x66` = 40 %
  (el reset del drive mínimo), redondeo al par, márgenes, `-ERANGE` y NaN.
- Tacómetro, por `src/format.h` (el mismo código que usan `read_value` y la
  capa funcional): los campos `RNG` y `EDG` (reset `0x2B` = `m` 2, 5
  aristas), la ecuación 4-3 con `m` 1, 2, 4 y 8, la menor velocidad que
  se informa (la cuenta 8159: 481,9 y 963,9 RPM con `m` 1 y 2), la
  equivalencia de la ecuación 4-2 con aristas y polos de la tabla 4-7, los multiplicadores 0,5/1,5/2 cuando no coinciden, el byte
  alto `0xFF` (8160, 8189, 8190 = `0xFFF0`, 8191) → 0 y 0 → 8191,
  las cuentas 1 a 8159 ida y vuelta con cada `m` y 1 a 4 polos, y los
  errores.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Todos los errores de argumentos de la sección 3, con las
  salidas sin cambio; `init` con direcciones inválidas no toca la
  instancia.

El ejemplo de p14, "3000 RPM ... 1296 (51h in the TACH Target Register)",
es un vector: 3000 RPM con `m` = 2 (el rango de fábrica) da 2621,
`0x51E8`, byte alto `0x51`. El decimal 1296 no cierra (`REGISTROS.md` D8).
Además, un objetivo con byte alto `0xFF` se lee apagado.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 7.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `emc2305_check OPC` | **Solo lee**, y no lee ningún registro que se borre al leerse | **Solo lectura** |
| 2 | `emc2305_check -s OPC` | Además lee, **una vez**, los cuatro registros de estado (`0x24`–`0x27`), lo que **los borra** | **Con acuerdo** |
| 3 | `emc2305_check -d N OPC` | Además escribe el drive del ventilador `N` (`FAN_N_SETTING`) tres veces, **cada vez con el valor que ya tiene**. Solo con `ENAG`, `WD_EN` y `ENRC` en 0 y el drive igual al que leyó el barrido | **Con acuerdo** |

Ningún paso cambia la velocidad de un ventilador ni la configuración del
chip, y ninguno toca la dirección de alerta `0x0C`. Los pasos 2 y 3 hacen
primero todo lo del paso 1, y **solo siguen si eso no tuvo ningún `FAIL`**;
si no, lo dicen (`the read-only part failed: ... NOT run`, y
`status=not_run` o `write=not_run`) y no tocan nada más. "Con acuerdo"
quiere decir el sí de la persona responsable de la placa, para ese comando
y esa vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba. Con una lista propia del mapa de registros, deja
pasar solo: lecturas con un byte de registro y exactamente el tamaño de ese
registro (1 byte, o 2 desde la dirección par de un valor de 13 bits), nunca
de `0x24`–`0x27`; en el paso 2, además, una sola lectura de 4 bytes desde
`0x24`; y escrituras solo en el paso 3, a `FAN_N_SETTING` del ventilador
elegido, con exactamente el valor que se leyó. Una transacción a otra
dirección, una lectura sin byte de registro, una que lea de más o
cualquier otra escritura **corta todo**: el programa no hace ninguna
transferencia más (en el paso 3, una sola: relee el drive para mostrar cómo
quedó) y termina con `ABORTED: ...`, `state=aborted` y
`RESULT: FAIL (aborted: unexpected transaction; ...)`. La transacción que lo
dispara ya llegó al chip: el control la detecta, no la puede impedir. Y si
fallan las pruebas sin bus (vectores y argumentos), el programa **no abre el
bus**.

**Lo que queda sin probar en la placa** con esta guía, dicho así: **sin
probar en hardware** `set_target_rpm`, `write_value` de `TACH_n_TARGET`, la
escritura de 3 bytes de cualquier valor de 13 bits (el orden bajo-alto en el
bus), `update_reg`, y toda escritura que no sea `FAN_N_SETTING` con su
mismo valor. La exactitud de las RPM tampoco se prueba: el programa
compara la librería con su propia cuenta, no con la velocidad real del
ventilador (eso es `REGISTROS.md`, M5).

### 7.2 Antes de empezar: qué averiguar en el firmware

Quien corre esta prueba tiene el código del firmware; esta guía no. Lo que
sigue **no se sabe** para ninguna placa y hay que buscarlo en el firmware (y
en sus headers de hardware), como pide `docs/LAB.md`:

1. **Qué placas** de las disponibles en el laboratorio tienen EMC2305.
2. Para cada una, **en qué bus y en qué dirección** está. El EMC2305 solo
   puede estar en `0x2C`, `0x2D`, `0x2E`, `0x2F`, `0x4C` o `0x4D`. El
   programa usa por defecto el bus 1 y `0x4D`; según la placa se cambian
   con `-b` y `-a`. Si hay que habilitar algo antes (un traductor de nivel, un
   enable), anotarlo: el programa no lo hace.
3. **Cuántos ventiladores hay conectados y en qué canales** (1 a 5). No se
   sabe: buscar en el firmware.
4. **De cuántos polos** es cada ventilador (o cuántos pulsos de tacómetro
   da por vuelta). No se sabe: buscar en el firmware o en el modelo del
   ventilador.
5. Si el firmware maneja cada ventilador en **modo directo** (escribe el
   drive) o con el **algoritmo de velocidad** (escribe un objetivo en RPM o
   en cuentas, y pone `ENAG`). No se sabe: buscar en el firmware.
6. Qué escribe el firmware en la **polaridad** (`0x2A`), el **tipo de
   salida** del PWM (`0x2B`, push-pull o drenador abierto), la frecuencia
   (`0x2C`, `0x2D`, divisores) y el rango y las aristas
   (`FAN_n_CONFIGURATION_1`). No se sabe: buscar en el firmware.
7. Si el firmware pone **`WD_EN`** (bit 5 de `0x20`, watchdog continuo).
   **Con `WD_EN` = 1, a los 4 segundos de la última transacción con el chip
   todos los ventiladores pasan al 100 %**, y se quedan así hasta que alguien
   los vuelva a programar: eso pasa al detener el firmware, no por esta
   prueba. Avisarle a la persona responsable antes de que lo detenga.
8. Si `/ALERT` está conectado y a qué, y si el firmware lee los registros
   de estado (`0x24`–`0x27`).

Con eso se decide:

- La placa y las opciones (`-b`, `-a`, `-p`). En los comandos de abajo,
  `OPC` son esas opciones: vacío con los valores por defecto, o por ejemplo
  `-b 2 -a 2e -p 2`. No inventar direcciones (`docs/LAB.md`, regla 5).
- `-p N` son los polos de los ventiladores (1 a 4), para `read_rpm`. Sin
  `-p`, el programa usa los polos que corresponden a `EDG` de cada canal
  (tabla 4-7). Si todos los ventiladores de la placa tienen la misma
  cantidad de polos y se sabe, pasarla; si no se sabe, no pasar `-p` y
  anotarlo.
- **Qué pasos corresponden. Solo se prueba lo que esa placa usa.**
  - El paso 1 se corre siempre. Lee los cinco canales aunque no tengan
    ventilador: es solo lectura.
  - El paso 2, si el firmware usa los registros de estado o `/ALERT`, y
    sabiendo que borra lo que tengan.
  - El paso 3, **solo en un canal que tenga ventilador y que el firmware
    maneje en modo directo**, con `-d` ese canal. Si el firmware usa el
    algoritmo en todos, el paso 3 no corresponde (el programa igual no
    escribe con `ENAG` = 1).
  - **Si la configuración del chip en esa placa no se puede determinar
    desde el firmware (puntos 3, 5 y 6), se corre solo el paso 1** y se
    informa qué faltó saber.

Además:

9. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` del bus del
   EMC2305: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   pasos 1 y 3. Si no pasaron, no seguir.
10. El firmware detenido, con permiso de la persona responsable
    (`PRUEBA_EN_PLACA.md`, sección 4), y sabiendo el punto 7.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `emc2305_check` (dinámico) y
`emc2305_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el
commit del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el
commit en su primera línea (`emc2305_check 0.1.1+<commit> ...`), y tiene que
ser el mismo. Si los binarios no están, o el commit no coincide, parar y
avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x emc2305_check emc2305_check_static
md5sum emc2305_check emc2305_check_static > emc_md5.txt 2>&1
cat emc_md5.txt
grep emc2305_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla de
registros, formatos, chequeos de argumentos contra una instancia cuyo bus no
es un adaptador real). Después, en la dirección del chip, **solo lecturas**:

- `emc2305_init`, con el tap mirando: un read byte de `0xFE` y uno de
  `0xFD`, nada más;
- una lectura de cada registro del mapa **salvo** `0x24`–`0x27` (71
  valores), cada una en una sola transacción de su tamaño, con los bytes
  armados por el programa en el orden del bus de cada par; los que no
  cambian solos, dos veces;
- `Product Features` (`0xFC`): la dirección que decodificó el chip tiene que
  ser la de `-a`;
- `read_value` de los 20 registros con formato (drive en %, objetivo y
  lectura en RPM), comparado con una conversión que hace el programa;
- por cada ventilador, `get_drive`, `read_rpm` y `get_target_rpm`;
- una prueba de hilos: cinco hilos sobre la misma instancia, uno por
  ventilador, cada uno con 100 `read_rpm`.

**Ninguna escritura y ninguna lectura que borre**: el programa lo comprueba
con su control y lo dice en `read_only_writes=0`.

```sh
./emc2305_check$S OPC > emc_1.txt 2>&1; echo "exit=$?" >> emc_1.txt
tail -n 14 emc_1.txt
```

**Si está bien.** La primera línea es
`emc2305_check 0.1.1+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes, no read that clears)`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego (los valores son los del chip; acá, los de reset, salvo la lectura
del tacómetro, que es la medida en un canal sin ventilador):

```
Chip at 0x4D
  emc2305_init, with the tap
    read 0xFE, 1 bytes, 0
    read 0xFD, 1 bytes, 0
    init gives 0
  init: no write on the bus                                      ok
  init: reads 0xFE and then 0xFD, one byte each, nothing else    ok
    Manufacturer ID 0x5D, Product ID 0x34
  ...
    TACH_1_READING                 0x3E: 0xFFF0 (count 8190)
  ...
    71 registers read; Fan Status, Fan Stall, Fan Spin and Drive Fail Status NOT read
  every descriptor is in the program's map with its size         ok
  register layer: every register without a read effect, no error ok
  ... each one transfer of its size; bytes in the bus order      ok
  ... what does not change by itself reads the same twice        ok
    Product Features 0x28: ADR 5 (address 0x4D), FSP 0
  Product Features: ADR is the address of the chip               ok
  ...
    fan 1: read_rpm (2 poles) 0, 0.0 RPM (reading 0xFFF0, count 8190, m 2, 5 edges) (high byte 0xFF: no speed)
  ...
  threads: each reading right after its Configuration 1, own fan ok
    0 writes in the read-only part
  read-only part: no write, no read that clears (guard)          ok
  i2c_close                                                      ok
```

Y al final, las líneas `SUMMARY` (con los valores de este chip):

```
SUMMARY addr=0x4D state=ok manufacturer_id=0x5D product_id=0x34 revision=0x80 init_reads=2 init_writes=0 read_only_writes=0 level=read_only status=skipped write=skipped failed=0
SUMMARY config configuration=0x40 mask=0 dis_to=1 wd_en=0 dreck=0 useck=0 interrupt_enable=0x00 polarity=0x00 output=0x00 basef45=0x00 basef123=0x00 software_lock=0x00 product_features=0x28 adr=5 fsp=0
SUMMARY fan1 setting=0x00 drive=0.0000 config1=0x2B mode=direct range_m=2 edges=5 poles=2 poles_from=edges reading=0xFFF0 rpm=0.0 target=0xFFF8 target_rpm=0.0 valid_tach=0xF5 config2=0x28 gain=0x2A spin_up=0x19 max_step=0x10 min_drive=0x66 divide=0x01 drive_fail_band=0x0000
(una línea por ventilador, fan1 a fan5)
SUMMARY bus=1 open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

La configuración, los drives, las RPM y `revision` son datos del chip, no
fallas. En un EMC2305 real, un canal sin ventilador leyó `reading=0xFFF0`;
con la `0.1.1` informa `rpm=0.0` (todo byte alto `0xFF` es 0 RPM). Con
binarios de la `0.1.0` ese mismo canal informaba 480,1 RPM × `m` (480,1
con `m` = 1): no es una falla del chip. Qué lee un ventilador parado no se
midió. **Una RPM que no coincide con la velocidad real del
ventilador no la detecta esta prueba**: anotarla si se conoce la real
(`REGISTROS.md` M5, D6, D7).

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `emc_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `emc_1.txt` |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Si dice `read of a register that clears`, se borró un estado del chip. Parar, no correr ningún otro paso, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` mayor que 0, o `read_only_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no EMC2305 at 0x..)` con `state=absent` | No contestó nada en esa dirección (`errno=` dice el código del NACK). ¿Bus o dirección equivocados? Parar y preguntar; no probar otras direcciones por cuenta propia |
| `RESULT: FAIL (nothing tested: ...)` con `state=not_emc2305` | Contestó un chip con otro `0xFE` u otro `0xFD` (se imprimen los bytes). Si `product_id=0x35`, `0x36` o `0x37`, es un EMC2303, EMC2302 o EMC2301: la librería no los soporta. Parar e informar |
| `Product Features: ADR is the address of the chip` FAIL | El chip decodificó otra dirección que la que contestó. Anotar la línea `Product Features`; parar e informar |
| `... what does not change by itself reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `fan N: read_rpm ...` o `get_target_rpm ...` FAIL con `-ERANGE (34)` | El chip dio una cuenta 0, que no es una velocidad. Anotar la línea; parar e informar |
| `... the frames expected, and the value as converted here` FAIL | La librería convirtió distinto que el programa, o leyó otra cosa: el volcado de tramas dice qué. Parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

Mientras el programa corre, el tráfico al chip reinicia el watchdog: no
vence durante la corrida. Con `WD_EN` = 1 vence al detener el firmware, o
4 s después de que termina cualquier paso, y los ventiladores pasan al
100 % (punto 7 de 7.2). Si se los ve al 100 % sin otra explicación,
anotarlo, avisar y **no correr el paso 3**.

**El dato que importa:** las líneas `SUMMARY` (identidad, configuración,
cada ventilador) y el bloque de registros del chip.

### 7.5 Paso 2: los registros de estado (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, si corresponde (7.2), con el
firmware detenido y con el sí de la persona responsable.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`):
`read_status`, una lectura de 4 bytes desde `0x24`, una vez. **No escribe
nada.** Leer esos registros **borra lo que tenían**: `WATCH` (watchdog
vencido) se pierde, y los bits de stall, spin-up y falla de drive vuelven a
quedar en 1 solo si la condición sigue. Si `/ALERT` estaba bajo por una
falla que ya pasó, probablemente suba.

```sh
./emc2305_check$S -s OPC > emc_s.txt 2>&1; echo "exit=$?" >> emc_s.txt
tail -n 14 emc_s.txt
```

**Si está bien.** La segunda línea termina en
`level status (READS the status registers, once)`. Después de lo del paso 1:

```
  status registers (-s): read_status, once
      0x4D tx 24, rx 4: 00 00 00 00, 0
    read_status: 0, watchdog 0
    stall: none
    spin-up failed: none
    drive fail: none
  read_status: one 4-byte read from 0x24, nothing else          ok
  read_status: the fields are the bits that were read           ok
```

(Los valores pueden ser otros: son lo que el chip tenía.) Y una línea más
de `SUMMARY`:

```
SUMMARY status fan_status=0x00 watchdog=0 stall=0x00 spin_up=0x00 drive_fail=0x00
```

con `level=status status=tested ... failed=0` en la línea `SUMMARY addr=`,
`RESULT: PASS (0 failed, level status)` y `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, `status=aborted` | **Grave**: parar, avisar a la persona responsable y traer la salida |
| `the read-only part failed: -s NOT run`, `status=not_run` | No se leyó ningún registro que borre. Parar e informar, como un `FAIL` del paso 1 |
| `stall` con canales sin ventilador | No es falla: un canal sin ventilador marca stall (`REGISTROS.md`, sección 5). Anotar qué canales |
| `stall`, `spin-up failed` o `drive fail` en un canal con ventilador | No es falla de la prueba: es lo que el chip tenía. Anotar |
| `watchdog 1` | No es falla de la prueba: el watchdog había vencido (ventiladores al 100 %). Anotar |
| Cualquier `FAIL` | Parar e informar |

### 7.6 Paso 3: el drive con su mismo valor (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, en **un canal con ventilador
que el firmware maneje en modo directo** (7.2), con el firmware detenido y
con el sí de la persona responsable. `N` es ese canal, de 1 a 5.

**No correrlo** si los ventiladores quedaron al 100 % sin explicación
(watchdog, 7.4).

**Qué escribe** (solo si la parte del paso 1 no tuvo ningún `FAIL`): lee
`FAN_N_CONFIGURATION_1` y el drive una vez; el valor a escribir sale de los
bytes que se vieron en el bus. **No escribe**, y lo dice, en estos casos:

- el algoritmo de velocidad está habilitado (`ENAG` = 1; el chip ignoraría
  la escritura): `write=skipped_fsc`;
- `WD_EN` = 1 en `CONFIGURATION` (leído en el barrido): un watchdog vencido
  deja los ventiladores al 100 % hasta que se escriba el drive, y
  reescribirlo podría sacarlos de ahí: `write=skipped_watchdog`;
- `ENRC` = 1 en `FAN_N_CONFIGURATION_2` (leído en el barrido): con la rampa
  de modo directo, reescribir un valor intermedio la cortaría ahí:
  `write=skipped_ramp`;
- el drive leído ahora no es el que leyó el barrido: `write=skipped_moving`.

El programa **no puede ver** un spin-up en curso ni una rampa más lenta que
el tiempo entre el barrido y la escritura: por eso pide `ENRC` = 0. Si no
saltó, escribe `FAN_N_SETTING` **con el mismo valor que ya tiene**, tres
veces, cada una con una sola transacción de 2 bytes (registro, valor): con
`write_reg`, con `write_value` y con `set_drive` (los dos en %). Después de
cada una relee el drive y lo compara.

Qué puede pasar en el chip: en modo directo, con el mismo valor y sin rampa
ni spin-up en curso, *se deduce* que el drive no cambia (no hay diferencia
que aplicar, p19, ni paso desde 0, p18); el datasheet no lo dice. Si el
watchdog de encendido todavía estaba armado (desde el encendido nadie
escribió el drive ni habilitó el algoritmo), esta escritura **lo desarma**
(p19). Todo es RAM del chip.

```sh
./emc2305_check$S -d N OPC > emc_d.txt 2>&1; echo "exit=$?" >> emc_d.txt
tail -n 16 emc_d.txt
```

**Si está bien.** La segunda línea termina en
`level drive_same (WRITES one fan's drive with its own value)`. Después de
lo del paso 1 (acá con `-d 1` y drive `0x99`, 60 %):

```
  FAN_1_SETTING (-d 1): written three times with the value it holds
    Configuration 1: 0 0x2B (direct mode)
    drive: 0 0x99 on the bus, 0x99 in the sweep
  Configuration 1 and the drive read before writing it           ok
      0x4D tx 30 99, rx 0:, 0
  write_reg: one write of the register and the code, nothing else ok
  ... reads back the same                                        ok
      0x4D tx 30 99, rx 0:, 0
    write_value 60.0000 %: 0
  write_value: one write, the same code                          ok
  ... reads back the same                                        ok
      0x4D tx 30 99, rx 0:, 0
    set_drive 60.0000 %: 0
  set_drive: one write, the same code                            ok
  ... reads back the same                                        ok
```

Y `level=drive_same ... write=tested failed=0` en la línea `SUMMARY addr=`,
una línea más,

```
SUMMARY write fan=1 register=0x30 before=0x99 after=0x99
```

con `before` igual a `after`, `RESULT: PASS (0 failed, level drive_same)`,
`exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: write not allowed in this step ...`, `write=aborted` | **Grave**: salió una escritura con otro valor o a otro registro (la línea dice cuál). La línea `after the abort` y `SUMMARY write` dicen cómo quedó el drive (`before` y `after`). Parar, avisar a la persona responsable de inmediato con esos dos valores y no arrancar el firmware hasta que decida |
| `... reads back the same` FAIL, o `before` distinto de `after` | Igual que el anterior: el drive quedó distinto. Avisar con la salida |
| `the read-only part failed: -d NOT run`, `write=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `write=skipped_fsc` | No se escribió nada: ese canal está con el algoritmo. No es falla; anotar (y revisar lo que se encontró en el firmware, punto 5 de 7.2) |
| `write=skipped_watchdog` | No se escribió nada: `WD_EN` = 1. No es falla; anotar. No reintentar por cuenta propia |
| `write=skipped_ramp` | No se escribió nada: `ENRC` = 1 en ese canal. No es falla; anotar |
| `write=skipped_moving` | No se escribió nada: el drive cambió entre el barrido y la escritura. No es falla; anotar. No reintentar por cuenta propia |
| Cualquier otro `FAIL` | Parar e informar |

### 7.7 Qué traer

| Archivo | Paso |
|---|---|
| `emc_md5.txt` | Verificación |
| `emc_1.txt` | 1 |
| `emc_s.txt` | 2, si se corrió |
| `emc_d.txt` | 3, si se corrió |

```sh
cd /tmp
dmesg > emc_dmesg.txt 2>&1
tar -cf emc_resultados.tar emc_md5.txt emc_1.txt emc_s.txt emc_d.txt emc_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: lo encontrado en el firmware (placa, bus, dirección, canales
con ventilador, polos, modo, polaridad, tipo de salida, `WD_EN`, sin copiar
código), comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué; qué funciones quedan sin probar porque la placa no las
usa.

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 10.4):
la identidad (M1), `Product Features` (M2), la configuración que encontró
(`SUMMARY config` y las cinco `SUMMARY fanN`: M3), la lectura de cada
canal, con ventilador y sin él, y si el ventilador giraba (M4 ya se midió
una vez; M9, M10), con `-s` el estado (M6), y, si se conoce la velocidad
real de algún ventilador, compararla con `rpm=` (M5).

### 7.8 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Firmware | Lo de 7.2 | — | Placa, bus, dirección, canales, polos, modo, polaridad, salida, `WD_EN` |
| ☐ | Copia | `md5sum emc2305_check emc2305_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./emc2305_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./emc2305_check$S -s OPC` | Con acuerdo | `status=tested`, `RESULT: PASS (... level status)` |
| ☐ | 3 | `./emc2305_check$S -d N OPC` | Con acuerdo | `write=tested`, `RESULT: PASS (... level drive_same)` |

### 7.9 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 1 |
| `-a XX` | Dirección del chip, en hex, una sola. Por defecto `4d`. Rechaza `0c` y lo que esté fuera de `08`–`77` |
| `-p N` | Polos de los ventiladores, 1 a 4, para `read_rpm` y `get_target_rpm`. Por defecto, los que corresponden a `EDG` de cada canal |
| `-s` | Lee una vez los registros de estado, que se borran al leerse |
| `-d N` | Reescribe `FAN_N_SETTING` (ventilador `N`, 1 a 5) con su propio valor, solo con `ENAG`, `WD_EN` y `ENRC` en 0 y el drive igual al del barrido |

`-s` y `-d` no se combinan: un nivel por corrida. Opciones mal escritas dan
`RESULT: FAIL (bad options)` y el uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/emc2305    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/emc2305     # .a y programa de placa
```

`test/gen_rows.py` regenera la tabla esperada de las pruebas cuando cambia
la sección 4 de `REGISTROS.md` (el build no lo corre).

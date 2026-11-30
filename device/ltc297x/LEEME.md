# `ltc297x`: LTC2975 y LTC2972

Driver de los supervisores PMBus LTC2975 (4 canales) y LTC2972 (2 canales),
sobre `pmbus` e `i2c`. Es el primer dispositivo del repositorio, así que
también fija el **contrato común de dispositivos** (sección 1), que copian
los demás chips.

- Versión: `0.1.1` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/pmbus`, `bus/i2c`. Orden de link:
  `libltc297x.a libpmbus.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada código, tamaño, formato y efecto:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- **El LTC2972 no se probó nunca en hardware.** Su tabla sale del datasheet
  (sección 11 de `REGISTROS.md`), que se contradice en siete lugares; el
  driver toma las decisiones de esa sección. El LTC2975 todavía tampoco: hasta
  ahora solo corrió `pmbus` contra uno real.

## 1. El contrato común de dispositivos

Es una convención de nombres y firmas, no un tipo compartido ni una librería
base: cada chip tiene sus tipos con su prefijo (`ltc297x_`, `max31730_`), pero
las mismas funciones, los mismos parámetros y los mismos campos. Así una
herramienta trata a todos los chips igual: en Go con una plantilla de binding
por chip; en C con una tabla de punteros armada por macro.

`test/contract.c` lo controla: `build.sh` lo compila una vez por
dispositivo en x86_64, con `-Werror -pedantic-errors`, lo linkea contra la
librería y lo corre. Una firma que se desvió, un campo de otro tipo, un campo
de más en el descriptor, un flag común con otro valor o una función que falta
hacen fallar el build; y al correr, llama a cada función con una instancia en
cero y con `NULL`, y exige `-EINVAL` (o `NULL` en las que devuelven un
puntero) sin tocar ningún bus. Qué implementa cada chip lo dice el archivo
`CONTRACT` de su carpeta:

```
bus pmbus
registers
values
block
```

`bus` es `pmbus`, `i2c`, `spi` o `mmio`; `block` solo vale con `pmbus`.

| Nivel | Funciones | Quién |
|---|---|---|
| siempre | `<p>_version`, `<p>_init` | todos |
| `registers` | `<p>_reg_count`, `_reg_at`, `_reg_find`, `_read_reg`, `_write_reg`, `_update_reg` | todos menos ADS7953 |
| `values` | `<p>_decode`, `_encode`, `_read_value`, `_write_value` | LTC297x, MAX31730, TPS6287, EMC2305 |
| `block` | `<p>_read_block` | solo PMBus |

Firmas (con `ltc297x` como prefijo):

```c
const char *ltc297x_version(void);
int ltc297x_init(struct ltc297x *dev, struct i2c *bus, unsigned addr);

int ltc297x_reg_count(const struct ltc297x *dev);
const struct ltc297x_reg *ltc297x_reg_at(const struct ltc297x *dev, int index);
const struct ltc297x_reg *ltc297x_reg_find(const struct ltc297x *dev, const char *name);
int ltc297x_read_reg(struct ltc297x *dev, const struct ltc297x_reg *reg, int page, uint32_t *raw);
int ltc297x_write_reg(struct ltc297x *dev, const struct ltc297x_reg *reg, int page, uint32_t raw);
int ltc297x_update_reg(struct ltc297x *dev, const struct ltc297x_reg *reg, int page, uint32_t mask, uint32_t val);

int ltc297x_decode(const struct ltc297x *dev, const struct ltc297x_reg *reg, uint32_t raw, float *val);
int ltc297x_encode(const struct ltc297x *dev, const struct ltc297x_reg *reg, float val, uint32_t *raw);
int ltc297x_read_value(struct ltc297x *dev, const struct ltc297x_reg *reg, int page, float *val);
int ltc297x_write_value(struct ltc297x *dev, const struct ltc297x_reg *reg, int page, float val);

int ltc297x_read_block(struct ltc297x *dev, const struct ltc297x_reg *reg, int page,
                       uint8_t *buf, size_t max, size_t *len);
```

Reglas del contrato:

- **La instancia la declara la aplicación** (Go la reserva con `C.calloc`).
  El contrato exige un `unsigned magic`, que pone `init`; con `bus pmbus` o
  `bus i2c`, además `struct i2c *bus` y `unsigned addr`; con `bus spi`,
  `struct spi *bus` (el chip select es el nodo). El resto es de cada
  chip, en cualquier orden (este agrega `model`, `channels` y `special_id`).
  Sin el `magic`, toda función da `-EINVAL`. Los campos son de solo lectura
  para la aplicación.
- **`init` recibe el bus y la dirección del chip en los dos buses**:
  `<p>_init(dev, bus, addr)`, con `struct i2c *bus` o `struct spi *bus`. La
  dirección es un dato fijo de la instancia (en SPI, la de los pines de un
  chip que comparte chip select con otros, como el AD5710R). Un chip SPI que
  no se direcciona la recibe igual, en `0`, como un chip sin páginas recibe
  `page` = 0; otro valor da `-EINVAL` sin tocar el bus.
- **El descriptor tiene exactamente seis campos**: `name`, `unit`, `code`,
  `size`, `pages`, `flags`. Nunca lo arma el que llama: sale de `reg_at` o
  `reg_find` (que muestran solo el modelo detectado), y las funciones
  rechazan un puntero que no sea de la tabla.
- **`page`** es la página para un registro paginado (un bit de `pages`) y `0`
  para uno que no lo es. Un chip sin páginas recibe siempre `0`.
- `0` o `-errno`; en error las salidas no cambian; el error del transporte
  llega sin cambios (salvo lo de ocupado en lecturas, sección 3).
- **La capa de registros no vigila lo que se escribe**: es la salida de
  escape de las herramientas. Los flags le dicen a la herramienta qué es cada
  registro, y la herramienta decide. Sí rechaza lo que no tiene sentido.
- **Conversiones que dependen de otro registro**: `decode` y `encode` no
  tocan el bus y dan `-EOPNOTSUPP`; `read_value` y `write_value` leen ese
  otro registro en la misma toma del bus y convierten. Nada se guarda en la
  instancia. El flag `CONTEXT` lo dice.
- **Flags comunes**: mismo nombre (con el prefijo del chip) y mismo valor en
  todos los chips; `test/contract.c` los comprueba. Los de PMBus se
  comprueban solo con `bus pmbus`.

| Flag | Valor | Significado | Comprobado |
|---|---|---|---|
| `_REG_R` | `0x1` | Se puede leer | todos |
| `_REG_W` | `0x2` | Se puede escribir | todos |
| `_REG_SEND` | `0x4` | Comando sin dato (send byte): `write_reg` con `raw` 0 | PMBus |
| `_REG_BLOCK` | `0x8` | Block read; `size` es su largo exacto | PMBus |
| `_REG_FMT_MASK` | `0xF0` | Campo de formato | todos |
| `_REG_FMT_RAW` | `0x00` | Campo de bits o código crudo: `decode`/`encode` no aplican | todos |
| `_REG_FMT_L11` | `0x10` | LINEAR11 | PMBus |
| `_REG_FMT_L16` | `0x20` | ULINEAR16 | PMBus |
| `_REG_FMT_SCALED` | `0x30` | Entero por una escala propia del chip | todos |
| `_REG_SIGNED` | `0x100` | El entero de `FMT_SCALED` tiene signo | todos |
| `_REG_LIVE` | `0x200` | Cambia solo: medición, estado, servo | todos |
| `_REG_EFFECT` | `0x400` | Escribirlo cambia una salida o una protección | todos |
| `_REG_DANGER` | `0x800` | Una herramienta lo escribe solo con confirmación explícita; también los reservados del fabricante | todos |
| `_REG_NVM` | `0x1000` | Se guarda en la memoria no volátil del chip | todos |
| `_REG_NVM_WRITE` | `0x2000` | Escribirlo escribe la memoria no volátil | todos |
| `_REG_SLOW` | `0x4000` | Deja el chip ocupado: el driver espera | todos |
| `_REG_READ_EFFECT` | `0x8000` | Leerlo cambia el estado del chip | todos |
| `_REG_CLEARS` | `0x10000` | Escribirlo borra historia o estado | todos |
| `_REG_PAGE_ALL` | `0x40000` | Acepta la página "todas" en escritura | PMBus |
| `_REG_CONTEXT` | `0x80000` | Su conversión necesita otro registro: solo `read_value`/`write_value` | todos |

`0x20000` quedó libre (era `RESERVED`, retirado). Dentro de
`_REG_FMT_MASK`, los códigos `0x40` a `0xF0` quedan libres para formatos
propios de cada chip. Un registro con `CONTEXT` lleva el formato con que lo
convierte `read_value` (acá `FMT_SCALED`). El contrato se revisa con cada
chip nuevo; ya entraron chips SPI (`ads7953`, sin niveles, y `ad5710r`), con
`init(dev, bus, addr)`; queda por definir la forma de un chip MMIO.

Lo que la parte que corre de `test/contract.c` prueba de verdad: punteros
nulos. Las funciones que reciben un descriptor lo reciben `NULL`, así que
para ellas no prueba el control de la instancia; `reg_count`, `reg_at`,
`reg_find` e `init`, que no reciben descriptor, sí lo prueban con una
instancia en cero y con `NULL`.

## 2. API

`include/ltc297x.h` tiene los comentarios de cada función. Resumen:

```c
#define LTC297X_MODEL_LTC2975 2975      /* dev.model */
#define LTC297X_MODEL_LTC2972 2972
#define LTC297X_PAGE_ALL 0xff           /* write_reg con LTC297X_REG_PAGE_ALL */

struct ltc297x {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
	unsigned model;        /* LTC297X_MODEL_* */
	unsigned channels;     /* 4 o 2 */
	unsigned special_id;   /* MFR_SPECIAL_ID completo */
};
```

Ejemplo: identificar un chip y leer la telemetría del canal 2.

```c
struct ltc297x dev;
struct ltc297x_telemetry t;
int r;

r = ltc297x_init(&dev, bus, 0x5c);          /* solo lee */
if (!r)
	r = ltc297x_read_telemetry(&dev, 2, &t);  /* una escritura de PAGE */
if (!r)
	printf("%.4f V %.3f A\n", t.vout_v, t.iout_a);
```

Por la capa de registros, lo mismo para un registro sin función propia:

```c
const struct ltc297x_reg *reg = ltc297x_reg_find(&dev, "MFR_VOUT_PEAK");
float v;

r = ltc297x_read_value(&dev, reg, 2, &v);   /* -ENODATA: sin muestras */
```

## 3. Capa de registros de este chip

- **Una sola tabla** (`src/regs.h`) con las entradas de los dos modelos. Se
  compila dos veces, una por modelo, y cada pasada se queda con lo suyo:
  `reg_count`, `reg_at` y `reg_find` muestran **solo el modelo detectado**:
  129 registros en el LTC2975 y 131 en el LTC2972, los de `REGISTROS.md`
  (incluido `PAGE`; los `MFR_STATUS_PLUS0/1` no son comandos y no están;
  `MFR_LTC_RESERVED_1` del LTC2975 tampoco, ver abajo).
- `pages` es `0x0F` en los paginados del LTC2975 y `0x03` en los del
  LTC2972. **Excepción**: `READ_IIN`, `READ_PIN` y `MFR_IIN/PIN_PEAK/MIN` del
  LTC2972 tienen `pages` = `0x01`: se leen escribiendo `PAGE` = 0, que es
  correcto con las dos lecturas del datasheet (`REGISTROS.md` D72-3 y P14).
  En el LTC2975 no son paginados.
- `0xB5` es `MFR_FIRST_FAULT` (solo lectura) en el LTC2972. En el LTC2975 el
  datasheet lo da como `MFR_LTC_RESERVED_1` (reservado, R/W), pero un LTC2975
  real da NACK al leerlo (medido el 2026-11-30): la tabla del LTC2975 no lo
  tiene (`REGISTROS.md` D17). Un descriptor del otro modelo da `-EOPNOTSUPP`.
- Los valores de fábrica en conflicto del LTC2972 (`ON_OFF_CONFIG`,
  `MFR_RETRY_COUNT`) no están en la tabla: la tabla no tiene valores por
  defecto, se leen del chip.
- `MFR_IOUT_SENSE_VOLTAGE` del LTC2972 lleva `CONTEXT`: su escala (0,025 o
  0,75 por 2^−13 V) depende de `imon_sel` (bit 8 de `MFR_CONFIG_LTC2972`)
  del mismo canal; `read_value` lee los dos con una sola escritura de
  `PAGE`. `MFR_DAC` y `MFR_DAC_STARTUP` son crudos (son códigos del DAC).
  `MFR_READ_IOUT` se decodifica en **mA** (la unidad del datasheet).
- Lo que el datasheet marca EEPROM en registros de solo lectura
  (`MFR_SPECIAL_ID`, `MFR_SPECIAL_LOT`, `MFR_FAULT_LOG_STATUS`,
  `MFR_FAULT_LOG`) no lleva `NVM`: `STORE_USER_ALL` no los guarda (D10).

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic` o incoherente, puntero `NULL`, descriptor que no es de esta librería, página que no vale para ese registro o modelo, `update_reg` con `val` fuera de `mask`, `read_block` de algo que no es un bloque, NaN |
| `-EOPNOTSUPP` | El registro es del otro modelo; `decode`/`encode` de un registro sin formato físico o con `CONTEXT`; `read_value`/`write_value` de uno sin formato |
| `-EACCES` | Escribir uno de solo lectura, leer un send byte |
| `-ERANGE` | `raw` o `mask` que no entran en `size`; un valor fuera del rango del formato |
| `-EMSGSIZE` | `read_reg` de un bloque; `read_block` con `max` menor que el bloque |

`write_reg` acepta `LTC297X_PAGE_ALL` (`0xFF`) solo en los registros con
`LTC297X_REG_PAGE_ALL` (`OPERATION`, `ON_OFF_CONFIG`, `CLEAR_FAULTS`).

### Transacciones

- **PEC siempre**, en todas las transacciones (también en `init`).
- **Todo acceso espera primero "no ocupado"** en `MFR_COMMON` (bit 6, con
  `PMBUS_NO_PAGE`), con el bus tomado: lecturas, también las no paginadas,
  escrituras y la escritura de `PAGE`. La única excepción es la lectura de
  `MFR_COMMON` mismo, que un chip ocupado nunca rechaza. Así una lectura de
  otro hilo durante los segundos que dura un comando de EEPROM no recibe
  NACK ni deja una falla BUSY.
- Lo paginado: después de la espera, escribe `PAGE` (con PEC) y hace la
  operación, con el bus tomado. Sin caché de `PAGE`.
- **Después de un comando `SLOW`**: si es de RAM (tabla 2 del datasheet:
  límites de OV/UV fault, `TON_RISE`, `IOUT_CAL_GAIN`, `MFR_DAC`, ...)
  espera de nuevo **con el bus tomado**; si es de EEPROM (tabla 1:
  `STORE_USER_ALL`, `RESTORE_USER_ALL`, `MFR_FAULT_LOG_*`, `MFR_EE_*`)
  suelta el bus y espera **con el bus libre**, para que los otros chips del
  bus sigan andando. Con el bus ya tomado por el que llama, sigue tomado: el
  mutex es recursivo.
- **Plazos**, todos con `pmbus_poll_byte`:
  - 100 ms antes de un acceso y después de un comando de RAM. El datasheet
    solo da típicos (menos de 0,5 ms) y ningún máximo; además el chip se pone
    ocupado solo unos 20 ms cuando guarda un fault log. 100 ms cubre cinco
    veces esos 20 ms y es lo máximo que el bus queda tomado por una espera.
    (El driver de Linux tiene un plazo de 100 ms para esa espera, pero con
    el LTC2975 y el LTC2972 no espera nunca: no se la activa.)
  - 5 s después de un comando de EEPROM: cubre el único máximo del datasheet
    (`STORE_USER_ALL`, 4,1 s) y es más de diez veces cada típico del resto
    (el mayor, `MFR_EE_ERASE`, unos 400 ms).
- **Qué devuelve cuando el chip está ocupado**:

| Código | Qué quiere decir |
|---|---|
| `-EBUSY` | El chip siguió ocupado 100 ms antes del acceso, y **el acceso no se hizo** (nada escrito por esa llamada, o por esa escritura dentro de un `set_`). En una lectura o en `init`, también: la lectura recibió NACK y `MFR_COMMON`, releído enseguida, dice ocupado |
| `-EINPROGRESS` | El comando **se escribió** y el chip seguía ocupado al vencer la espera posterior (100 ms en RAM, 5 s en EEPROM) |

  Una escritura que falla devuelve su error original, sin convertirlo: en los
  adaptadores OpenCores `-EIO` también es un arbitraje perdido, y nunca se
  reintenta una escritura (no se sabe si llegó). Si lo que falla con un error
  del bus es la espera **posterior** a una escritura, el error llega sin
  cambios, y el comando ya se escribió.
- **Una lectura con el chip ocupado** (por ejemplo durante los hasta 5 s que
  siguen a un comando de EEPROM de otro hilo) retiene el bus hasta 100 ms
  esperando y devuelve `-EBUSY`, sin haber mandado la lectura.

### Valores

- `float`, en la unidad del datasheet (V, A, W, °C, ms, mΩ, mA, ppm/°C),
  la de `reg->unit`. L16 con exponente −13 (`VOUT_MODE` es fijo en los dos).
- Decodificar L11 y L16 es exacto. **Codificar redondea al más cercano** (lo
  hace `pmbus`): un límite se puede mover hasta medio LSB, a veces hacia el
  lado menos conservador. `VIN_ON` = 3,1 V queda en 3,1015625 V y
  `VIN_OFF` = 2,9 V en 2,8984375 V (`REGISTROS.md`, sección 8, punto 7).
- Un pico o mínimo sin muestras da **`-ENODATA`**: `0x7C00` en los `*_PEAK`
  L11, `0x7BFF` en los `*_MIN` L11 y `0xFFFF` en `MFR_VOUT_MIN` (los valores
  tras un reinicio, sección 6.3). `MFR_VOUT_PEAK` = `0xF800` se decodifica
  como 7,75 V: el datasheet dice "0.0" y no se sabe qué hace el chip (D9).

## 4. `init`

Solo lee, y nada paginado: no sabe en qué página está el chip y no escribe
`PAGE`, ni `CLEAR_FAULTS`, ni nada. Secuencia, todo con PEC y sin página:

1. `MFR_COMMON`. Un error de bus llega sin cambios (`-EREMOTEIO` o `-EIO`:
   no hay nada; `-EBADMSG`: algo contestó sin un PEC correcto). Si los bits
   5 a 2 no valen `1111`, `-ENODEV`. Si dice ocupado, espera hasta 100 ms
   leyendo solo `MFR_COMMON`; si sigue ocupado, **`-EBUSY`**, sin haber
   mandado ningún otro comando (no deja falla BUSY).
2. `MFR_SPECIAL_ID`: `& 0xFFF0` = `0x0220` es un LTC2975, `0x0310` un
   LTC2972 (la máscara de Linux, P5); otro valor, `-ENODEV`.
3. `CAPABILITY` (`0xB0`) y `PMBUS_REVISION` (`0x11`); si no coinciden,
   `-ENODEV`.

`-ENODEV` quiere decir entonces "contestó, con PEC correcto, otra cosa". Si
una lectura de los pasos 2 y 3 falla con NACK, relee `MFR_COMMON`: si el chip
ahora está ocupado (se puso solo, por ejemplo guardando un fault log),
`-EBUSY` y no el NACK. Rechaza con `-EINVAL` la dirección global `0x5B` (le
llegaría a todos los LTC297x a la vez) y la de alerta `0x0C`. La instancia
cambia solo si todo salió bien.

## 5. Capa funcional

Habla de canales, voltios, milisegundos y grados, nunca de la placa. Cada
función toma el bus durante toda la secuencia, da las mismas garantías que la
capa de registros y escribe `PAGE` una sola vez. `channel` va de 0 a
`dev.channels − 1`. Cada función lee o escribe un grupo de límites del
datasheet, más la telemetría de un canal y la entrada:

| Función | Registros | Qué es |
|---|---|---|
| `get_vout` / `set_vout` | `VOUT_COMMAND`, `VOUT_MAX`, OV/UV fault y warn, margin high/low, `POWER_GOOD_ON/OFF` | Las diez tensiones L16 de un canal |
| `get_ton` / `set_ton` | `TON_RISE`, `TON_MAX_FAULT_LIMIT` | Rampa de encendido y su límite de falla |
| `get_temp_limits` / `set_temp_limits` | `OT_FAULT`, `OT_WARN`, `UT_WARN`, `UT_FAULT` | Los cuatro límites de temperatura del canal |
| `get_vin` / `set_vin` | `VIN_ON`, `VIN_OFF` (del chip, no del canal) | Umbrales de la entrada |
| `read_telemetry` | `READ_VOUT`, `READ_IOUT`, `READ_TEMPERATURE_1`, `READ_POUT` | Telemetría de un canal con una sola escritura de `PAGE` |
| `read_input` | `READ_VIN`, `READ_IIN`, `READ_PIN` | La entrada. En el LTC2972 escribe `PAGE` = 0 una vez |

Sin historia de picos, fault log, margining ni encendido de canales: se suman
cuando un uso real los pida. Todo lo demás se alcanza con `read_value` y
`write_value`. Ninguna de estas funciones usa un comando que el LTC2972 no
tenga; si alguna lo necesitara, daría `-EOPNOTSUPP` en ese modelo.

### Cómo escribe un `set_`

- **Solo valida los argumentos, sin leer el chip**, antes de que salga nada
  al bus: cada valor tiene que codificarse (NaN da `-EINVAL`, fuera de rango
  `-ERANGE`), y además:
  - `set_vout`: `max_v`, los dos OV y `margin_high_v` por encima de
    `command_v`; los dos UV, `margin_low_v` y los dos power good por debajo
    (atrapa campos intercambiados). No compara un lado consigo mismo
    (`ov_warn` contra `ov_fault`, por ejemplo): el que llama sabe qué quiere;
  - `set_ton`: ningún tiempo negativo;
  - `set_temp_limits`: los dos UT por debajo de los dos OT;
  - `set_vin`: `off_v` por debajo de `on_v`.
- Después escribe todos los campos, también los que no cambian, **en un
  orden fijo**: el del struct, salvo `set_vout`, que escribe `VOUT_MAX`
  primero y `VOUT_COMMAND` después (así una tensión nueva por encima del
  `VOUT_MAX` viejo no marca `Status_vout_max_warn` ni traba `ALERTB`), y
  después el resto. Con el bus tomado, `PAGE` una vez. No consulta si el
  canal está encendido ni la tensión actual.
- **Con un canal encendido, cambiarle la tensión o los límites puede
  dispararle la protección de sobre o subtensión y apagarlo, o bajarle el
  power good**: la salida sigue a `VOUT_COMMAND` de a poco y el supervisor
  reacciona enseguida.
- Si una escritura falla, o termina en `-EINPROGRESS`, la secuencia se corta
  ahí: quedan escritos los campos anteriores y ninguno de los siguientes
  (con `-EBUSY`, tampoco ese). `get_` dice cómo quedó.

## 6. Pruebas de PC

`test/test_ltc297x.c`, sin framework y sin bus. `build.sh` la corre en x86_64
con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. Una instancia
"inicializada" sin chip se arma con el `magic` privado (`src/private.h`): no
se expone nada nuevo en el header. Su bus es un buffer en cero que no es un
adaptador: ninguna llamada válida lo toca. Un `alarm()` de 60 s corta la
prueba si una llamada se cuelga en ese bus falso.

- Tabla de cada modelo: **las 260 filas** (129 y 131) comparadas campo por
  campo (código, nombre, tamaño, páginas, formato y flags) con una tabla
  esperada generada desde `REGISTROS.md` por un script con reglas propias
  (están en el comentario del archivo) y pegada en la prueba; además nombres
  y códigos únicos, el conjunto de códigos, la coherencia de tamaño, formato
  y acceso, y las diferencias entre modelos (`0xB5`, que en el LTC2975 no
  tiene ningún descriptor; los cuatro y los cinco comandos propios).
- `reg_find`/`reg_at`, también con índices y nombres que no existen.
- `decode`/`encode` contra los ejemplos y valores de fábrica del datasheet,
  40 códigos de tensión (cuatro tensiones por diez factores, calculados en
  `float`) y 7 de L11 calculados a mano, los 65536 códigos de cada formato
  ida y vuelta, los formatos escalados, `CONTEXT`, `-ENODATA`.
- Todas las funciones con una instancia en cero, con otro `magic`, incoherente
  y `NULL`: `-EINVAL`. Todos los errores de argumentos de la sección 3 y de
  la capa funcional, con las salidas sin cambio.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 7.1 Qué toca cada paso

| Paso | Comando | Qué escribe en un chip | Tipo |
|---|---|---|---|
| 1 | `ltc297x_check` | **Nada**, ni siquiera `PAGE`. Solo lecturas | **Solo lectura** |
| 2 | `ltc297x_check -p` | Solo el registro `PAGE` de cada chip, que restaura al final | **Con acuerdo** (riesgo bajo) |
| 3 | `ltc297x_check -u -a XX` | `USER_DATA_04` de un chip: un patrón y después el valor original | **Con acuerdo** |
| 4 | `ltc297x_check -s -a XX` | Los límites de un chip, cada uno con el valor que ya tiene, y `PAGE` | **Con acuerdo**, con advertencia (7.7) |

Ningún paso escribe un valor distinto del que el chip ya tiene en un registro
con efecto eléctrico, y ninguno toca `OPERATION`, `ON_OFF_CONFIG`,
`STORE_USER_ALL`, `CLEAR_FAULTS`, la EEPROM ni la dirección global `0x5B`.
"Con acuerdo" quiere decir el sí de la persona responsable de la placa, para
ese comando y esa vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba: en cada paso solo deja pasar las escrituras que ese
paso tiene que emitir (ninguna en el paso 1; solo `PAGE` en el 2; solo
`USER_DATA_04` en el 3; en el 4, cada registro con exactamente el valor que
se leyó) y ninguna lectura de los comandos que no se leen nunca
(`MFR_FAULT_LOG`, `MFR_EE_DATA`, `MFR_COMMAND_PLUS`, `MFR_DATA_PLUS0/1`,
`MFR_EE_UNLOCK`, `MFR_EE_ERASE`; lista del programa, sección 6.4 de
`REGISTROS.md`). Ante la primera transacción fuera de eso, **no toca ningún
otro canal, grupo ni chip**, restaura lo que había guardado (`PAGE`,
`USER_DATA_04`) y termina con `ABORTED: ...` y
`RESULT: FAIL (aborted: ...)`. La transacción que lo dispara ya llegó al
chip: el control la detecta, no la puede impedir. Y la llamada de la
librería que estaba en curso **terminó**: si era una función `set_`, pudo
dejar cambiados los registros de ese grupo. Por eso, después de abortar, el
programa relee el grupo y lista cada registro que quedó distinto de lo que
había leído antes (`NOMBRE: 0xVIEJO -> 0xNUEVO`, o `none changed`). Si el
programa abortó por una escritura de `PAGE` antes de haberlo guardado,
también lo dice (`PAGE of 0x.. was never saved: it may differ ...`). Y si fallan
las pruebas sin bus (vectores y argumentos), el programa **no abre el bus**.

### 7.2 Antes de empezar

1. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) y `pmbus_check`: ver
   [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md), pasos 1 y 6.
   Si no pasaron, no seguir.
2. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4). Esta prueba usa el bus I2C como el
   firmware.
3. Preguntar a la persona responsable **en qué bus y en qué direcciones están
   los LTC2975/LTC2972 de esta placa**. Los valores por defecto del programa
   son el bus 0 y las direcciones `0x5C`, `0x5F`, `0x62` y `0x5E`; según la
   placa, se cambian con `-b N` y un `-a XX` por chip (hex, sin `0x`). No inventar direcciones (`docs/LAB.md`, regla 5).
   En los comandos de abajo, `OPC` son esas opciones: vacío con los valores
   por defecto, o por ejemplo `-b 1 -a 5c -a 5d`.

### 7.3 Los binarios

Los de `prebuilt/armv7/`: `ltc297x_check` (dinámico) y
`ltc297x_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. Anotar ese commit: el programa
lo imprime en su primera línea (`ltc297x_check 0.1.1+<commit> ...`), y tiene
que ser el mismo. Si los binarios no están, o el commit no coincide, parar y
avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x ltc297x_check ltc297x_check_static
md5sum ltc297x_check ltc297x_check_static > ltc_md5.txt 2>&1
cat ltc_md5.txt
grep ltc297x_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla de
registros, formatos, chequeos de argumentos contra una instancia cuyo bus no
es un adaptador real). Después, en cada dirección:

- `ltc297x_init`, con el tap mirando: lecturas de `MFR_COMMON`,
  `MFR_SPECIAL_ID`, `CAPABILITY` y `PMBUS_REVISION`, nada más;
- una lectura de cada registro **no paginado** que se puede leer, salvo los
  de la lista del programa que no se leen nunca (7.1); los de configuración
  dos veces. Incluye el bloque `MFR_EIN` con su largo exacto (12), como
  `pmbus_check`;
- `get_vin` y, en un LTC2975, `read_input` (en un LTC2972 no: escribiría
  `PAGE`).

Todo con PEC. **Ninguna escritura**, ni siquiera `PAGE`: el programa lo
comprueba con el tap y lo dice en `read_only_writes=0`.

```sh
./ltc297x_check$S OPC > ltc_1.txt 2>&1; echo "exit=$?" >> ltc_1.txt
tail -n 12 ltc_1.txt
```

**Si está bien.** La primera línea es
`ltc297x_check 0.1.1+<hash> (pmbus 0.1.0+<hash>, i2c 0.1.0+<hash>)` y la
segunda termina en `level read_only (no writes at all, not even PAGE)`.
Después:

```
SUMMARY vectors_and_arguments failed=0
```

En cada chip presente (los valores son los de cada chip):

```
Chip at 0x5C
  ltc297x_init, with the tap
    read 0xEF (byte), 0
    read 0xE7 (word), 0
    read 0x19 (byte), 0
    read 0x98 (byte), 0
    init gives 0
  init: no write on the bus (not even PAGE)                      ok
  ...
    LTC2975, MFR_SPECIAL_ID 0x0226, 4 channels
  ...
  not paged: 50 registers read, no error                         ok
  ... configuration reads the same twice                         ok
  ...
  read-only part: no write on the bus, not even PAGE             ok
  MFR_I2C_BASE_ADDRESS + ASEL pins is this address               ok
```

(50 registros en un LTC2975, 45 en un LTC2972.)

Y al final (una línea `SUMMARY addr=` por dirección; las direcciones donde
no hay chip salen `state=absent`):

```
SUMMARY addr=0x5C state=ok model=LTC2975 special_id=0x0226 init_reads=4 init_writes=0 read_only_writes=0 asel_addr=0x5C pec_en=0 long_timeout=1 wp_pin=0 write_protect=0x00 busy=0 level=read_only paged=skipped page_restored=n/a userdata=skipped set=skipped failed=0
...
SUMMARY bus=0 open=ok chips_tested=3

RESULT: PASS (0 failed, 3 chips tested, level read_only)
exit=0
```

`pec_en`, `long_timeout`, `wp_pin`, `write_protect` y `special_id` pueden
valer otra cosa: son datos del chip, no fallas.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `ltc_1.txt` |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué y a qué chip; si dice `PAGE ... was never saved`, `PAGE` pudo quedar distinto). Parar, no correr ningún otro paso y avisar a la persona responsable con la salida. **El firmware no se arranca hasta que esa persona la vea** |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `ltc_1.txt` |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N ...)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no LTC2975 or LTC2972 found ...)` | Ningún chip respondió como LTC297x. Mirar los `SUMMARY`; parar e informar |
| `state=absent` en todas las direcciones | ¿Bus o direcciones equivocados? Parar y preguntar; no probar otras direcciones por cuenta propia |
| `state=absent` en algunas | El programa prueba todas sus direcciones (por defecto, `0x5C`, `0x5F`, `0x62` y `0x5E`); la que no contesta sale `state=absent`. Anotar. Con `-a` se pasan solo las de la placa |
| `state=busy` o `busy=` mayor que 0 | El chip estaba ocupado: ¿el firmware sigue corriendo? Parar e informar |
| `state=not_ltc297x` | En esa dirección hay otro chip (se imprimen los bytes crudos). Anotar; no es una falla del programa |
| `init: no write on the bus ...` FAIL, `init_writes=` mayor que 0, o `read-only part: no write on the bus ...` FAIL | **Grave**: la librería escribió en el modo de solo lectura. Parar, no correr ningún otro paso, avisar a la persona responsable y traer la salida |
| `MFR_I2C_BASE_ADDRESS + ASEL pins is this address` FAIL | Anotar los valores de `MFR_PADS` y `MFR_I2C_BASE_ADDRESS` de la salida; parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** las líneas `SUMMARY` (sobre todo `special_id`,
`asel_addr`, `pec_en`, `long_timeout`, `write_protect`, `wp_pin`) y el
bloque de registros no paginados de cada chip (`MFR_CONFIG_ALL_*`,
`MFR_PADS`, `MFR_FAULT_LOG_STATUS`, `STATUS_CML`, `STATUS_INPUT`).

### 7.5 Paso 2: `PAGE` (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, y con el sí de la persona
responsable.

**Qué escribe**: en cada chip, el registro `PAGE` (`0x00`), con valores de 0
al número de canales menos uno, muchas veces, y al final el valor que tenía
al empezar (lo lee antes y lo relee después). Nada más. `PAGE` solo elige a
qué canal van los comandos siguientes: no cambia ninguna tensión y no se
guarda en EEPROM. Si una prueba falla o llega Ctrl-C, `SIGTERM`, `SIGHUP` o
`SIGQUIT`, lo restaura igual; solo un `kill -9` o un corte de luz lo
dejarían cambiado, y el programa lo avisa.

**Qué lee, además del paso 1**: cada registro legible de cada página (salvo
los que tienen efecto al leerse), la configuración de cada canal con
`get_vout`, `get_ton` y `get_temp_limits`, la telemetría con
`read_telemetry`, y la entrada con `read_input` en un LTC2972; en un LTC2972,
además, `read_value` de `MFR_IOUT_SENSE_VOLTAGE` de cada canal, comparado
con el código crudo por la escala que corresponde al bit `imon_sel` leído
(`channel N: read_value of the sense voltage uses imon_sel ... ok`). Y una prueba
de hilos: un hilo por canal sobre la misma instancia, cada uno leyendo
`VOUT_COMMAND` de su página.

```sh
./ltc297x_check$S -p OPC > ltc_p.txt 2>&1; echo "exit=$?" >> ltc_p.txt
tail -n 12 ltc_p.txt
```

**Si está bien.** La segunda línea termina en `level page (writes PAGE only)`.
En cada chip, `page 0` a `page 3` (o `page 1` en un LTC2972) con sus
registros, y por canal:

```
    channel 0, functional layer
      get_vout: 0
      command <V>, max <V>, ov fault <V>, ...
  channel 0: get_vout equals read_value                          ok
  ...
  channel 0: read_telemetry: wait, one PAGE write, four reads    ok
```

`command` es la tensión programada del canal. Al final de cada chip:

```
  threads: each read right after its wait and its own PAGE       ok
  PAGE restored to 0x00: write 0, read back 0x00
  PAGE restored                                                  ok
```

y `SUMMARY addr=0x.. state=ok ... level=page paged=tested page_restored=yes ... failed=0`,
`RESULT: PASS (0 failed, 3 chips tested, level page)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `VOUT_COMMAND is not different on every page` | Dos canales con la misma tensión programada. No es falla; anotar |
| `threads: every value is the one of its own page` o `... right after its wait and its own PAGE` FAIL | **Grave**: un hilo leyó otra página. Parar e informar |
| `WARNING: PAGE of 0x.. NOT restored (was 0x..)` o `page_restored=NO` | Avisar a la persona responsable **antes de arrancar el firmware**, con la dirección y el valor del aviso. No restaurarlo a mano |
| `RESULT: FAIL (interrupted, ...)` | Se cortó con una señal: mirar que diga `PAGE restored ... ok` |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** los valores de cada página y de cada canal: son la
configuración que tiene programada cada chip.

**Nota.** Con binarios de la `0.1.0` este paso dio en un LTC2975 cuatro
`FAIL` (`page N: M registers read, no error`, uno por página): el chip
rechaza la lectura de `0xB5`. La `0.1.1` ya no lo lee; falta repetir el paso
para confirmar que no queda otro registro con error.

### 7.6 Paso 3: `USER_DATA_04` (con acuerdo)

La primera escritura de una palabra con la librería. Correrlo solo si el
paso 2 dio `RESULT: PASS`, con el sí de la persona responsable, **sobre un
solo chip** (el programa exige un solo `-a`). Por ejemplo, el de `0x5C`:

**Qué escribe**: `USER_DATA_04` (`0xB4`), un registro de borrador del
usuario sin efecto eléctrico (datasheet p84), no paginado: **no escribe
`PAGE`**. Tres escrituras de palabra: un patrón (el valor original con los
bits `0xA55A` invertidos), el mismo patrón con el byte alto cambiado (con
`update_reg`), y el valor original. Cada escritura va precedida de la
lectura de `MFR_COMMON` que espera "no ocupado". Lo que se escribe queda en
la RAM del chip: la EEPROM no cambia (solo la cambiaría un `STORE_USER_ALL`,
que el programa nunca manda), así que hasta un corte de luz deja el valor
original. Si algo falla o llega una señal, lo restaura igual.

```sh
./ltc297x_check$S -u -a 5c OPC > ltc_u.txt 2>&1; echo "exit=$?" >> ltc_u.txt
tail -n 12 ltc_u.txt
```

(`OPC` acá es solo `-b N` si el bus no es el 0: la dirección ya va en `-a`.)

**Si está bien:**

```
  USER_DATA_04 (-u): writes a pattern, then the original value
    USER_DATA_04 is 0x....; STATUS_CML 0x00
  write_reg: wait (MFR_COMMON), then B4 lo hi PEC, nothing else   ok
  the pattern reads back                                         ok
  update_reg: wait, read, wait, write of the merged word         ok
  update_reg keeps the bits outside the mask                     ok
  USER_DATA_04 restored                                          ok
  STATUS_CML has no new bit after the writes                     ok
```

y `SUMMARY ... level=user_data ... userdata=restored ... failed=0`,
`RESULT: PASS (0 failed, 1 chips tested, level user_data)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `the pattern reads back` FAIL | El chip no tomó la escritura: ¿`write_protect=` distinto de `0x00` o `wp_pin=1` en el paso 1? Parar e informar |
| `WARNING: USER_DATA_04 of 0x.. NOT restored (was 0x....)` o `userdata=NOT_RESTORED` | Avisar a la persona responsable con el valor del aviso. No restaurarlo a mano. Un ciclo de alimentación del chip lo recarga de la EEPROM |
| `STATUS_CML has no new bit ...` FAIL | El chip marcó una falla de comunicación con la escritura: parar e informar (el bit queda hasta un `CLEAR_FAULTS`, que el programa no manda) |
| Cualquier otro `FAIL` | Parar e informar |

### 7.7 Paso 4: funciones `set_` (con acuerdo, con advertencia)

**Advertencia.** Es una escritura a un regulador en funcionamiento. El
programa no cambia ninguna configuración: lee cada límite y escribe **el
mismo código que leyó**, y su control (7.1) aborta si sale otro valor. Por
eso mismo este paso no ejercita ningún cambio: lo único que puede mostrar
es que la función escribe lo que tiene que escribir, en el orden y con las
esperas que corresponden, y que nada cambió; no prueba qué pasa al cambiar
un límite. Pero el datasheet no
dice qué hace el chip cuando se reescribe un registro con su mismo valor; en
particular, reescribir `VOUT_COMMAND` podría arrancar un nuevo ciclo de servo
hacia el mismo objetivo. Correrlo solo con el sí explícito de la persona
responsable, sabiendo esto, después de que los pasos 1 a 3 dieron `PASS`, y
**sobre un solo chip**.

**Qué escribe**, en ese chip, en cada canal: `VOUT_COMMAND`, `VOUT_MAX`,
`VOUT_OV_FAULT_LIMIT`, `VOUT_OV_WARN_LIMIT`, `VOUT_UV_WARN_LIMIT`,
`VOUT_UV_FAULT_LIMIT`, `VOUT_MARGIN_HIGH`, `VOUT_MARGIN_LOW`,
`POWER_GOOD_ON`, `POWER_GOOD_OFF`, `TON_RISE`, `TON_MAX_FAULT_LIMIT`,
`OT_FAULT_LIMIT`, `OT_WARN_LIMIT`, `UT_WARN_LIMIT` y `UT_FAULT_LIMIT`; una
vez por chip, `VIN_ON` y `VIN_OFF`. **Cada uno con el valor que ya tiene.**
Además `PAGE`, restaurado al final. Si el valor de un registro no vuelve al
mismo código al decodificarlo y codificarlo, ese grupo no se escribe (lo
dice `NOT written back`). Todo en RAM: la EEPROM no cambia.

```sh
./ltc297x_check$S -s -a 5c OPC > ltc_s.txt 2>&1; echo "exit=$?" >> ltc_s.txt
tail -n 12 ltc_s.txt
```

**Si está bien**, por cada grupo:

```
    channel 0, set_vout
      VOUT_MAX                     0x.... = ... V
      VOUT_COMMAND                 0x.... = ... V
      ...
  set_vout: same codes written back                              ok
  set_vout: no write frame with another value                    ok
  set_vout: frames: wait + write each, PAGE once, wait after slow ok
  set_vout: every register reads back unchanged                  ok
```

y `SUMMARY ... level=set_same page_restored=yes ... set=tested failed=0`,
`RESULT: PASS (0 failed, 1 chips tested, level set_same)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, o `no write frame with another value` FAIL | **Grave**: salió una escritura con otro valor y el programa abortó. Debajo de `ABORTED` está la lista de los registros del grupo que quedaron distintos (`NOMBRE: 0xVIEJO -> 0xNUEVO`), o `none changed`. Parar y avisar a la persona responsable de inmediato con la salida: **el firmware no se arranca hasta que esa persona vea esa lista** |
| `every register reads back unchanged` FAIL | Igual que el anterior |
| `NOT written back` o `fail the check`, y `set=partial` | Ese grupo no se escribió (no es falla): anotar |
| `WARNING: PAGE ... NOT restored` | Avisar antes de arrancar el firmware |
| Cualquier otro `FAIL` | Parar e informar |

### 7.8 Qué traer

| Archivo | Paso |
|---|---|
| `ltc_md5.txt` | Verificación |
| `ltc_1.txt` | 1 |
| `ltc_p.txt` | 2, si se corrió |
| `ltc_u.txt` | 3, si se corrió |
| `ltc_s.txt` | 4, si se corrió |

```sh
cd /tmp
dmesg > ltc_dmesg.txt 2>&1
tar -cf ltc_resultados.tar ltc_md5.txt ltc_1.txt ltc_p.txt ltc_u.txt ltc_s.txt ltc_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué.

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 10.4):
`MFR_SPECIAL_ID` completo de cada chip (M1), `MFR_CONFIG_ALL` (`pec_en`,
timeout, M3), la dirección según `asel_addr` (M4),
`WRITE_PROTECT` y el pin WP (M5), `MFR_FAULT_LOG_STATUS` (M9), y con `-p`
los límites de cada canal (M12) y los picos y mínimos, `MFR_VOUT_PEAK`
incluido (M2).

### 7.9 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Copia | `md5sum ltc297x_check ltc297x_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./ltc297x_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./ltc297x_check$S -p OPC` | Con acuerdo | `page_restored=yes`, `RESULT: PASS (... level page)` |
| ☐ | 3 | `./ltc297x_check$S -u -a XX` | Con acuerdo | `userdata=restored`, `RESULT: PASS (... level user_data)` |
| ☐ | 4 | `./ltc297x_check$S -s -a XX` | Con acuerdo, advertencia | `set=tested`, `RESULT: PASS (... level set_same)` |

### 7.10 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 0 |
| `-a XX` | Dirección de un chip, en hex; se repite. Reemplaza la lista por defecto (`5c 5f 62`, y `5e` como alternativa). Rechaza `5b` y `0c` |
| `-t N` | Lecturas por hilo en la prueba de hilos (`-p`). Por defecto 100 |
| `-p` | Escribe `PAGE` y lo restaura |
| `-u` | Escribe `USER_DATA_04` y lo restaura; exige un solo `-a` |
| `-s` | Reescribe los límites de las funciones `set_` con su propio valor; exige un solo `-a` |

`-p`, `-u` y `-s` no se combinan: un nivel por corrida. Opciones mal
escritas dan `RESULT: FAIL (bad options)` y el uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/ltc297x    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/ltc297x     # .a y programa de placa
```

El ejemplo, para ver que linkea:
`docker/run.sh examples/reference/build.sh armv7` (después del build de
arriba).

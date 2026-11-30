# `ad5710r`: DAC de ocho canales AD5710R

Driver del AD5710R: ocho canales de 16 bits, cada uno salida de corriente
(IDAC, 0 a 50 mA) o de tensión (VDAC, 0 a `VREF` o 0 a 2 × `VREF`), con
referencia interna de 2,5 V y un multiplexor de monitoreo, por SPI
direccionable. Entra en el contrato común de dispositivos
(`device/ltc297x/LEEME.md`, sección 1) con `bus spi` y `registers`, **sin
cambiarlo**, y agrega una función de `init` con dirección (sección 1).

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/spi`. Orden de link:
  `libad5710r.a libspi.a -lpthread`, los `.a` por ruta.
- Fuente de cada registro, bit, ecuación y trama:
  [`REGISTROS.md`](REGISTROS.md) (datasheet Rev. C). Este documento no la
  repite.
- **Modelo**: solo el AD5710R. El AD5711R (12 bits) tiene los mismos
  registros de identificación según el datasheet, así que `init` no puede
  distinguirlo (REGISTROS.md D3); pasaría `init` igual, y la librería lo
  trataría como de 16 bits.
- Nada de esta versión corrió todavía contra el chip.

## 1. Cómo entra en el contrato

`CONTRACT` dice `bus spi` y `registers`. `test/contract.c` lo comprueba en
cada build de x86_64.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`; además `address` (0 a 3), `grade` y `revision` |
| `init` | `init(dev, bus)`, como pide el contrato para SPI: el chip en la dirección 0. Solo lee |
| `page` | Siempre 0; otro valor da `-EINVAL`. `pages` vale 0 en todos los descriptores |
| Descriptor | Uno por registro documentado: **47**, de 1 o 2 bytes, `unit` vacío |
| Flags comunes | `R`, `W`, `FMT_RAW`, `LIVE`, `EFFECT`, `DANGER`, `CLEARS`. `FMT_SCALED`, `SIGNED`, `NVM`, `NVM_WRITE`, `SLOW`, `READ_EFFECT` y `CONTEXT` están definidos (el contrato los pide) y ningún registro los lleva |

**La dirección del chip.** El AD5710R comparte un chip select con hasta
otros tres: cada trama lleva la dirección de los pines `A1:A0` (0 a 3), y el
chip ignora las de otra dirección (REGISTROS.md, sección 2). El contrato fija
`init(dev, bus)` para SPI, sin dirección. Sin cambiar el contrato, la
librería agrega **`ad5710r_init_address(dev, bus, address)`**; `init(dev,
bus)` es lo mismo con la dirección 0. Una herramienta que solo usa el
contrato llega únicamente al chip 0 de cada nodo. **Propuesta para el
contrato** (para que el dueño decida): que la forma SPI de `init` reciba,
como la de I²C, un `unsigned addr` (0 en los chips que no se direccionan).

**Sin nivel `values`.** Ningún registro tiene por sí solo un valor físico:
un código del DAC es corriente o tensión según el tipo del canal
(`CHN_VMODE_EN`), y en tensión depende además del rango (`OUTPUT_CONTROL_0`)
y de la referencia, que el chip no sabe si es externa. Eso es la capa
funcional, que recibe la referencia como argumento.

## 2. API

`include/ad5710r.h` tiene los comentarios de cada función. Resumen:

```c
struct ad5710r {
	unsigned magic;
	struct spi *bus;
	unsigned address;       /* 0 a 3, pines A1:A0 */
	unsigned grade;         /* CHIP_GRADE[7:4] */
	unsigned revision;      /* CHIP_GRADE[3:0] */
};

struct ad5710r_status {
	unsigned not_ready, clock_count_err, crc_err, partial_access_err;
	unsigned update_err, reset_warning, interface_err;
};

#define AD5710R_CHANNELS 8
#define AD5710R_CODE_MAX 0xffffu
#define AD5710R_ADDRESS_MAX 3u
#define AD5710R_IDAC 0u                 /* tipo de salida */
#define AD5710R_VDAC 1u
#define AD5710R_RANGE_VREF 0u           /* rango VDAC */
#define AD5710R_RANGE_2VREF 1u
#define AD5710R_REF_EXTERNAL 0u         /* referencia */
#define AD5710R_REF_INTERNAL 1u
#define AD5710R_MON_OFF 0u              /* lo que muestra MUX_OUT */
#define AD5710R_MON_VOLTAGE 1u
#define AD5710R_MON_CURRENT 2u
#define AD5710R_MON_PVDD 3u
#define AD5710R_MON_TEMPERATURE 4u
#define AD5710R_MON_AGND 5u
#define AD5710R_MON_OTHER 0xffu

int ad5710r_init(struct ad5710r *dev, struct spi *bus);
int ad5710r_init_address(struct ad5710r *dev, struct spi *bus, unsigned address);

/* capa de registros: la del contrato */
int ad5710r_reg_count(const struct ad5710r *dev);
const struct ad5710r_reg *ad5710r_reg_at(const struct ad5710r *dev, int index);
const struct ad5710r_reg *ad5710r_reg_find(const struct ad5710r *dev, const char *name);
int ad5710r_read_reg(struct ad5710r *dev, const struct ad5710r_reg *reg, int page, uint32_t *raw);
int ad5710r_write_reg(struct ad5710r *dev, const struct ad5710r_reg *reg, int page, uint32_t raw);
int ad5710r_update_reg(struct ad5710r *dev, const struct ad5710r_reg *reg, int page, uint32_t mask, uint32_t val);

/* capa funcional; channel de 0 a 7 */
int ad5710r_read_status(struct ad5710r *dev, struct ad5710r_status *status);
int ad5710r_get_output_type(struct ad5710r *dev, unsigned channel, unsigned *type);
int ad5710r_set_output_type(struct ad5710r *dev, unsigned channel, unsigned type);
int ad5710r_get_output_enable(struct ad5710r *dev, unsigned channel, unsigned *enabled);
int ad5710r_set_output_enable(struct ad5710r *dev, unsigned channel, unsigned enabled);
int ad5710r_get_vdac_range(struct ad5710r *dev, unsigned *range);
int ad5710r_set_vdac_range(struct ad5710r *dev, unsigned range);
int ad5710r_get_reference(struct ad5710r *dev, unsigned *source);
int ad5710r_set_reference(struct ad5710r *dev, unsigned source);
int ad5710r_get_dac_code(struct ad5710r *dev, unsigned channel, unsigned *code);
int ad5710r_set_dac_code(struct ad5710r *dev, unsigned channel, unsigned code);
int ad5710r_get_input_code(struct ad5710r *dev, unsigned channel, unsigned *code);
int ad5710r_set_input_code(struct ad5710r *dev, unsigned channel, unsigned code);
int ad5710r_load_dac(struct ad5710r *dev);
int ad5710r_get_dac_volts(struct ad5710r *dev, unsigned channel, float vref, float *volts);
int ad5710r_set_dac_volts(struct ad5710r *dev, unsigned channel, float vref, float volts);
int ad5710r_get_dac_milliamps(struct ad5710r *dev, unsigned channel, float *milliamps);
int ad5710r_set_dac_milliamps(struct ad5710r *dev, unsigned channel, float milliamps);
int ad5710r_get_monitor(struct ad5710r *dev, unsigned *source, unsigned *channel);
int ad5710r_set_monitor(struct ad5710r *dev, unsigned source, unsigned channel);
int ad5710r_reset(struct ad5710r *dev);

/* conversiones, sin bus */
int ad5710r_code_to_volts(unsigned code, float vref, unsigned range, float *volts);
int ad5710r_volts_to_code(float volts, float vref, unsigned range, unsigned *code);
int ad5710r_code_to_milliamps(unsigned code, float *milliamps);
int ad5710r_milliamps_to_code(float milliamps, unsigned *code);
int ad5710r_monitor_to_celsius(float mux_volts, float *celsius);
int ad5710r_monitor_to_milliamps(float mux_volts, float pvdd_volts, float *milliamps);
```

Ejemplo de lectura, con el chip en la dirección 1 de su nodo:

```c
struct ad5710r dev;
unsigned code;
float ma;
int r;

r = spi_set_mode(bus, 0);                           /* el chip pide modo 0 */
if (!r)
	r = ad5710r_init_address(&dev, bus, 1);     /* solo lee */
if (!r)
	r = ad5710r_get_dac_code(&dev, 3, &code);
if (!r)
	r = ad5710r_code_to_milliamps(code, &ma);
```

Ejemplo: encender el canal 2 como VDAC en 1,5 V con la referencia interna,
en el orden de la figura 56 del datasheet (REGISTROS.md, sección 6). Cada
llamada **cambia el chip**; la librería no impone el orden:

```c
r = ad5710r_set_output_type(&dev, 2, AD5710R_VDAC);        /* apagado: IDAC -> VDAC */
if (!r)
	r = ad5710r_set_reference(&dev, AD5710R_REF_INTERNAL); /* VREF pasa a salida */
if (!r)
	r = ad5710r_set_vdac_range(&dev, AD5710R_RANGE_VREF);  /* los 8 canales */
if (!r)
	r = ad5710r_set_dac_volts(&dev, 2, 2.5f, 1.5f);
if (!r)
	r = ad5710r_set_output_enable(&dev, 2, 1);           /* sale 1,5 V */
```

Por la capa de registros, lo que no tiene función propia:

```c
const struct ad5710r_reg *reg = ad5710r_reg_find(&dev, "SW_LDAC_EN_0");
uint32_t v;

r = ad5710r_read_reg(&dev, reg, 0, &v);
```

Los nombres son los del datasheet, en mayúsculas (`HW_LDAC_En_0` →
`HW_LDAC_EN_0`, `CHn_VMODE_EN` → `CHN_VMODE_EN`). La tabla completa, con
dirección, tamaño, reset y efectos, es la sección 3 de `REGISTROS.md`.

## 3. Capa de registros de este chip

- La tabla está en `src/ad5710r.c`: los 47 registros documentados. Las
  direcciones sin registro no son descriptores. Los de dos bytes (`DAC_CHn`,
  `INPUT_CHn`, `MULTI_DAC_CH`, `MULTI_INPUT_CH`) tienen `code` = la
  dirección baja (`DAC_CH0` = `0xD2`) y `size` = 2; `raw` es el valor de 16
  bits.
- Cada acceso es **una trama** (un `spi_xfer`): instrucción de 16 bits y 1 o
  2 bytes de datos. **Un registro de dos bytes se lee o escribe después de
  leer `INTERFACE_CONFIG_A`**, en la misma toma del handle, para armar la trama
  en el orden de direcciones que tiene el chip (`ADDR_ASCENSION`). Así sigue
  andando si alguien cambió el orden; cuesta una trama más. **Esa lectura se
  valida**: b6 y b[3:1] tienen que leer 0 y `SDO_ENABLE` 1 (tabla 18, p42);
  si no, el acceso da `-EIO` y la trama de dos bytes no sale. Una lectura
  falsa daría el orden equivocado, y una palabra en el orden equivocado
  escribe la mitad en el registro vecino: `INPUT_CH0` terminaría en
  `SW_LDAC_TRIG_B` (un LDAC por software) (REGISTROS.md, sección 2). Es una
  defensa del armado de la trama, no una comprobación de cómo está
  configurado el chip.
- `update_reg` lee y escribe con el handle tomado, y escribe siempre. **En
  `INTERFACE_STATUS_A` y `STATUS_CONTROL_0`** (se borran escribiendo 1)
  reescribe cada bandera que leyó en 1, así que borra también las que están
  fuera de `mask`: para borrar solo algunas, `write_reg` con sus bits. En
  `INTERFACE_CONFIG_A`, si los bits de reset leyeran 1 (REGISTROS.md P5),
  reescribirlos resetearía el chip.
- Leer no tiene efecto en ningún registro (REGISTROS.md, sección 1).
- `SW_LDAC_TRIG_A` y `SW_LDAC_TRIG_B` son de solo escritura: `read_reg` y
  `update_reg` dan `-EACCES`.
- **La librería no habla CRC** ni sabe trabajar con `SDO` deshabilitado:
  escribir `INTERFACE_CONFIG_C` (CRC) o `INTERFACE_CONFIG_A` (`SDO_ENABLE`,
  `ADDR_ASCENSION`, reset) lleva `DANGER`.

| Flag | Registros | Por qué |
|---|---|---|
| `LIVE` | `INTERFACE_STATUS_A`, `STATUS_CONTROL_0`, `STREAM_MODE`, `DAC_CH0`–`7` | Banderas; `LOOP_COUNT` vuelve a 0 al subir `/CS`; el pin `/LDAC` cambia el DAC |
| `EFFECT` | `INTERFACE_CONFIG_A` (reset), `OUTPUT_OPERATING_MODE_0/1`, `OUTPUT_CONTROL_0`, `REFERENCE_CONTROL_0`, `MUX_OUT_GROUP_SELECT` (qué chip maneja `MUX_OUT`, p50; D13), `MUX_OUT_SELECT`, `DAC_CHn`, `MULTI_DAC_CH`, `SW_LDAC_TRIG_A/B`, `MULTI_INPUT_CH`, `INPUT_CHn`, `CHN_VMODE_EN` | Cambian, o pueden cambiar, una salida analógica (`OUTn`, `VREF`, `MUX_OUT`) o resetean el chip. Los de entrada, porque con `/LDAC` bajo son transparentes |
| `DANGER` | Todos los `EFFECT`, y `INTERFACE_CONFIG_B`, `STREAM_MODE`, `TRANSFER_CONFIG`, `INTERFACE_CONFIG_C` | Además de los anteriores, los que cambian cómo hay que armar las tramas (instrucción simple, bucle de streaming, CRC) |
| `CLEARS` | `INTERFACE_STATUS_A`, `STATUS_CONTROL_0`, `INTERFACE_CONFIG_A` | Escribir 1 borra una bandera; el reset por software borra todo |

Después de un reset por software (los dos bits de reset de
`INTERFACE_CONFIG_A` en una escritura) el chip necesita 167 µs antes de la
próxima trama: espera el que llama.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, sin bus o con dirección mayor que 3; puntero `NULL`; descriptor que no es de esta librería; `page` distinto de 0; `update_reg` con `val` fuera de `mask`; canal mayor que 7; tipo, `enabled`, rango o referencia distintos de 0 y 1; `vref` que no está en (0, 5,5] V; valor NaN; monitor fuera de la tabla 10 |
| `-EACCES` | `read_reg` o `update_reg` de un registro de solo escritura |
| `-ERANGE` | `raw` o `mask` mayores que `0xFF` (1 byte) o `0xFFFF` (2 bytes); código mayor que `0xFFFF`; corriente fuera de 0 a 50 mA (sin incluir 50); tensión fuera del rango (después de leer el rango, sin escribir) |

En el bus, el error de `spi` sin cambios, y `-EIO` (sin mandar nada más) si
la lectura de `INTERFACE_CONFIG_A` antes de un registro de dos bytes, o la de
`reset`, no parece válida (sección 3). **SPI no tiene ACK**: una
escritura a un chip que no está, o que la ignora (otra dirección, CRC
prendido), da 0.

## 4. `init`

`init_address(dev, bus, address)` lee seis registros, cada uno en una trama
de un byte, con el handle tomado: `CHIP_TYPE`, `PRODUCT_ID_L`,
`PRODUCT_ID_H`, `CHIP_GRADE`, `VENDOR_L`, `VENDOR_H`. Exige lo que da el
datasheet: vendor `0x0456`, `CHIP_TYPE[3:0]` = 8, producto `0x0008`; si no,
`-ENODEV`. Guarda `GRADE` y `DEVICE_REVISION`. No escribe nada y no
resetea. `init(dev, bus)` es lo mismo con la dirección 0.

- **No hace falta ninguna escritura para leer**: `SDO` está habilitado desde
  el reset (p42).
- `-ENODEV` quiere decir que lo leído no es la identidad del datasheet: no
  hay chip en esa dirección, pero también puede haberlo y no contestar bien
  (`SDO` deshabilitado, CRC prendido, menos de 167 µs después de un reset,
  `/CS` que sube entre bytes, un nodo con palabras que no son de 8 bits). Qué
  se lee en cada caso no está descrito (REGISTROS.md P2, P10).
- No fija el modo SPI ni la velocidad: los pone la aplicación
  (`spi_set_mode(bus, 0)`) y el device tree. Las lecturas piden `SCLK` de
  25 MHz como máximo (p8).
- `PRODUCT_ID` = `0x0008` es lo que dice el datasheet, igual a `CHIP_TYPE`
  (REGISTROS.md D3). Si el chip real lee otro valor, `init` da `-ENODEV` y la
  prueba en placa lo muestra (M1).

## 5. Capa funcional

Canales **0 a 7** (`OUT0`–`OUT7`).

| Función | Tramas | Efecto en el chip |
|---|---|---|
| `read_status(dev, &st)` | `R(0x11)`, `R(0xC2)` | Ninguno (no borra) |
| `get_output_type(dev, ch, &t)` | `R(0xFF)` | Ninguno |
| `set_output_type(dev, ch, t)` | `R(0xFF)`, `W(0xFF)` | **Cambia** el canal entre IDAC y VDAC |
| `get_output_enable(dev, ch, &en)` | `R(0x20/0x21)` | Ninguno |
| `set_output_enable(dev, ch, en)` | `R`, `W` del mismo | **Enciende** (`00`) o apaga (`01`) la salida |
| `get_vdac_range(dev, &rg)` / `set_vdac_range(dev, rg)` | `R(0x2A)` / `W(0x2A)` | `set_`: **cambia el rango** de los 8 VDAC |
| `get_reference(dev, &src)` / `set_reference(dev, src)` | `R(0x3C)` / `W(0x3C)` | `set_`: **cambia la referencia**; interna saca 2,5 V por `VREF` |
| `get_dac_code(dev, ch, &c)` / `set_dac_code(dev, ch, c)` | `R(0x00)`, `R2`/`W2(0xD2+2ch)` | `set_`: **cambia la salida** en el momento |
| `get_input_code(dev, ch, &c)` / `set_input_code(dev, ch, c)` | `R(0x00)`, `R2`/`W2(0xEA+2ch)` | `set_`: deja el código en espera; con `/LDAC` bajo, **cambia la salida** |
| `load_dac(dev)` | `W(0xE5)` = `0x80` | **Copia** entrada → DAC en los canales de `SW_LDAC_EN_0` |
| `get_dac_volts` / `set_dac_volts(dev, ch, vref, v)` | `R(0x2A)` y lo de `get_`/`set_dac_code` | Como `set_dac_code` |
| `get_dac_milliamps` / `set_dac_milliamps(dev, ch, mA)` | Lo de `get_`/`set_dac_code` | Como `set_dac_code` |
| `get_monitor(dev, &src, &ch)` | `R(0x93)` | Ninguno |
| `set_monitor(dev, src, ch)` | `W(0x92)` = dirección del chip, `W(0x93)` | **Cambia** lo que sale por `MUX_OUT` |
| `reset(dev)` | `R(0x00)`, `W(0x00)` | **Resetea** el chip: todo apagado |

(`R(n)`/`W(n)` = trama de un byte; `R2`/`W2` = de dos bytes, precedida por
`R(0x00)` para saber el orden.) Cada secuencia, con el handle tomado.

- **Unidades**: tensión en V, corriente en mA, `float`. `vref` es la tensión
  en el pin `VREF`: 2,5 con la referencia interna, la de la placa con una
  externa; la recibe la función porque el chip no la sabe.
  - VDAC: `V = vref × código / 65536 × G`, `G` = 1 o 2 según el rango, que
    `get_`/`set_dac_volts` leen en la misma toma del handle (ecuación 3).
  - IDAC: `I = código / 65536 × 50 mA` (ecuación 2; REGISTROS.md D4).
  - `set_` da el código más cercano; el más alto es 65535/65536 del fondo
    de escala, así que pedir exactamente 2,5 V con `vref` 2,5 y rango
    `VREF`, o 50 mA, da `-ERANGE`.
  - **El tipo del canal no se lee**: `set_dac_volts` en un canal IDAC
    escribe un código que es una corriente. La aplicación sabe qué es cada
    canal.
- **Conversiones sin bus**: `code_to_volts`, `volts_to_code`,
  `code_to_milliamps`, `milliamps_to_code`, y las del monitor,
  `monitor_to_celsius` (ecuación 7) y `monitor_to_milliamps` (ecuación 6, con
  `RSENSE` nominal 1,84 Ω ± 10 %). La tensión de `MUX_OUT` la mide la
  aplicación con su propio ADC.
- **`set_monitor`** escribe antes `MUX_OUT_GROUP_SELECT` con la dirección del
  chip: el chip ignora `MUX_OUT_SELECT` si ese grupo no es su dirección
  (p26), y el valor de reset es 0. Riesgo: `MUX_OUT` maneja lo que tenga
  conectado, y monitorear un canal pone un glitch de hasta 1,3 mV en las
  salidas VDAC (p7).
- **`set_output_type`**: el datasheet pide `DAC_CHn` = 0 antes de cambiar el
  tipo de un canal encendido (p24, figura 56). La función no lo comprueba.
- **`set_output_enable`**: escribe `00` para encender y `01` para apagar,
  como la figura 56; `get_` da apagado para `01`, `10` y `11`. Riesgo:
  encender saca el código del DAC sobre la carga, hasta 50 mA.
- **`set_vdac_range`** y **`set_reference`** escriben el registro sin leerlo
  (sus otros bits son de solo lectura). Riesgo: todas las salidas VDAC
  cambian; la referencia interna pelea con una externa conectada a `VREF`.
- **`reset`** conserva `ADDR_ASCENSION` y `SDO_ENABLE` como los lee. El chip
  necesita 167 µs antes de la próxima trama: espera el que llama.
- **Disipación**: un IDAC disipa `(PVDD − V_OUT) × I`; con `PVDD` = 5 V y la
  carga en corto, 250 mW por canal (REGISTROS.md, sección 6). La librería no
  lo vigila.

**Una función hace lo que dice su nombre y nada más.** Ningún `set_` consulta
el estado del chip para decidir si conviene: `set_output_type` y
`set_output_enable` leen el registro que comparten con otros canales para no
tocarlos; `set_dac_volts` lee el rango porque sin él no puede hacer la
cuenta; los de dos bytes leen el orden de direcciones porque sin él no
pueden armar la trama.

### Criterios de la librería (para que el dueño los confirme)

El datasheet no los define:

1. Solo AD5710R; el AD5711R no se distingue y no se rechaza (sección 4).
2. `init_address` fuera del contrato, por la dirección del chip (sección 1).
3. Antes de cada acceso de dos bytes se lee `INTERFACE_CONFIG_A`, en vez de
   guardar el orden en la instancia o de exigir el orden por defecto; una
   lectura que no parece válida da `-EIO` sin mandar la palabra (sección 3).
4. Sin CRC (REGISTROS.md, sección 2).
5. Fondo de escala del IDAC: 50 mA de la ecuación 2, no los 52 mA de la
   tabla 2 (D4). Temperatura: la ecuación 7, no el 0,61 V a 125 °C de la
   tabla 11 (D6).
6. `vref` aceptada de más de 0 hasta 5,5 V (el máximo de `AVDD`; el
   datasheet no da un mínimo para la referencia externa).
7. Verbos fuera de `read_`/`get_`/`set_`: `load_dac` (el LDAC por software)
   y `reset`, como `reset_pll` en `si5351`.
8. `load_dac` usa `SW_LDAC_TRIG_A`; `SW_LDAC_TRIG_B` es una copia (p56).

### Sin función propia (capa de registros)

| Qué | Registro |
|---|---|
| Canales que actualiza el pin `/LDAC` | `HW_LDAC_EN_0` |
| Canales que actualiza `load_dac` | `SW_LDAC_EN_0` |
| Un mismo código a varios DAC o entradas | `MULTI_DAC_SEL_0` + `MULTI_DAC_CH`, `MULTI_INPUT_SEL_0` + `MULTI_INPUT_CH` |
| Borrar banderas | `INTERFACE_STATUS_A`, `STATUS_CONTROL_0` (escribir 1) |
| Orden de direcciones, streaming, bucle | `INTERFACE_CONFIG_A/B`, `STREAM_MODE`, `TRANSFER_CONFIG` |
| CRC | `INTERFACE_CONFIG_C` (la librería no lo habla) |
| Scratchpad | `SCRATCH_PAD` |
| Identificación | `CHIP_TYPE`, `PRODUCT_ID_L/H`, `CHIP_GRADE`, `SPI_REVISION`, `VENDOR_L/H` |

## 6. Pruebas de PC

`test/test_ad5710r.c`, sin framework y sin bus, sin emuladores ni modelos del
chip. `build.sh` la corre en x86_64 con ASan y UBSan y contra el `.a`, y en
armv7 bajo `qemu-arm`. Una instancia "inicializada" sin chip se arma con el
`magic` privado (`src/private.h`); su bus es un buffer en cero que no es un
nodo. Un `alarm()` de 60 s corta la prueba si una llamada se cuelga en ese bus
falso.

- La tabla: **las 47 filas** comparadas campo por campo con una tabla
  esperada que genera `test/gen_rows.py` desde la sección 3 de
  `REGISTROS.md`, con reglas propias (en el script); además nombres y
  direcciones únicos, cada dirección documentada en exactamente un
  descriptor, y flags coherentes (todo `EFFECT` es `DANGER` y escribible).
- Las tramas, byte por byte, contra tramas escritas a mano desde la
  sección 2 de `REGISTROS.md`: 1 y 2 bytes, lectura y escritura, orden
  ascendente y descendente, las cuatro direcciones (incluido el ejemplo
  `10 D3 80 00`), la instrucción para los 256 registros, y cómo se toma la
  respuesta.
- Los valores que se escriben: qué lecturas de `INTERFACE_CONFIG_A` se
  aceptan (6 válidas, 10 no), el byte de `reset` (`0x10` → `0x91`, `0x30` →
  `0xB1`), los de `set_output_enable` y `set_output_type` con los otros
  canales intactos.
- La tabla 10 del multiplexor, fila por fila, en los dos sentidos.
- Conversiones: `0x8000` = 1,25 V y 2,5 V, `0xFFFF` = 2,499962 V y
  4,999924 V con `vref` 2,5; `0x8000` = 25 mA; los 65 536 códigos ida y
  vuelta con tres referencias, dos rangos e IDAC; el redondeo en medio
  código; fondo de escala, negativos e infinito `-ERANGE`; NaN, `vref` fuera
  de rango, rango 2 y `NULL` `-EINVAL`. Temperatura 0,434 V = 25 °C y 0,61 V
  = 124,21 °C (D6); corriente 92 mV de caída = 50 mA; una entrada del monitor
  fuera de ±100 V, `-ERANGE`.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus,
  con dirección 4 y `NULL`: `-EINVAL`. Todos los errores de la sección 3,
  con las salidas sin cambio; `init` con `NULL` o dirección 4 no toca la
  instancia.

El datasheet no trae ejemplos numéricos: los vectores son sus ecuaciones
calculadas a mano.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

**Cada salida del AD5710R puede estar manejando una carga real**, hasta
50 mA. Por eso **ningún paso cambia una salida analógica, enciende o apaga un
canal, cambia el rango, la referencia o el multiplexor, ni resetea el chip.**

### 7.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `ad5710r_check$S -n NODO OPC` | **Solo lee**: identificación, los 45 registros legibles dos veces, las funciones `get_` y `read_status` | **Solo lectura** |
| 2 | `ad5710r_check$S -n NODO -s OPC` | Además escribe `SCRATCH_PAD` (`0x0A`) con dos valores de prueba y **vuelve a dejarle el que tenía** | **Con acuerdo** |

El paso 2 hace primero todo lo del paso 1 y **solo escribe si eso no tuvo
ningún `FAIL`**; si no, lo dice (`the read-only part failed: -s NOT run`,
`write=not_run`). "Con acuerdo" quiere decir el sí de la persona responsable
de la placa, para ese comando y esa vez (`docs/LAB.md`, regla 2).

**Las lecturas no cambian nada.** Ningún registro del chip tiene efecto al
leerse (REGISTROS.md, sección 1), y leer no necesita ninguna escritura
previa. Cada lectura es una trama de 3 o 4 bytes con `R/W` = 1; *se deduce*
que aunque el controlador subiera `/CS` entre bytes, ningún pedazo de una
trama de la librería, de lectura o de escritura, escribiría otro registro
(REGISTROS.md, sección 2). Lo que sí puede pasar con una trama mal formada es
que el chip marque una bandera de error de interfaz: el programa lee las
banderas justo después de `init` y al final, y compara (M3). Las seis tramas
de `init` quedan antes de esa primera lectura: lo que hubieran marcado se ve
como bandera ya puesta al empezar, y se informa.

**Con el CRC prendido el paso 1 sí cambia el chip**: cada trama sin CRC deja
`CRC_ERR` en 1, y esa bandera solo se borra con una escritura con CRC válido
(p36–p37). Por eso, si el firmware prende el CRC o deshabilita `SDO`, no se
corre ningún paso (7.2).

**Por qué `SCRATCH_PAD`.** El datasheet lo describe como un registro que se
puede escribir y leer "without any device side effects" (p45). Es el único
así: todo otro registro escribible cambia una salida, cómo se arman las
tramas, una bandera, qué chip maneja `MUX_OUT` o a qué canales se aplica
otra escritura. Es RAM: un reset lo vuelve a `0x00`. Si el firmware lo usa
para algo, el paso 2 no corresponde (7.2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transferencia pasa por un control propio del programa (una función `ioctl`
propia), que no depende de la librería que se prueba, y que la frena
**antes** de que salga. Con una lista propia de los registros, deja pasar
solo: tramas de lectura (3 o 4 bytes, primer byte `80 | dirección << 4`,
datos en `00`) de un registro legible documentado — las de 4 bytes, solo
inmediatamente después de una lectura de `INTERFACE_CONFIG_A` del mismo hilo
que el programa considera válida, y solo a la dirección que pide el orden
que esa lectura dice (byte alto en descendente, bajo en ascendente) —, y en
el paso 2 tramas de
escritura de 3 bytes a `SCRATCH_PAD` con exactamente los valores anunciados
(los dos de prueba y el original). Cualquier otra cosa **corta todo**: no
sale y no sale nada más. Termina con `ABORTED: ...` y
`RESULT: FAIL (aborted: refused before it reached the node; ...)`. Además, el
tap de `spi` ve las mismas tramas desde adentro de `spi` (lo que salió, el
resultado y lo que volvió), y el programa comprueba que las dos vistas
coinciden. Al final cuenta las tramas que salieron contra las que el paso
tiene que mandar (`frames_expected=`). Si fallan las pruebas sin bus
(vectores y argumentos), **no abre el nodo**.

**Lo que queda sin probar en hardware** aunque se corra toda la guía:

- todos los `set_`, `load_dac`, `reset`, y `write_reg`/`update_reg` fuera de
  `SCRATCH_PAD`; en particular, las tramas de escritura de dos bytes (`W2`).
  Ninguno se puede probar sin cambiar una salida; habría que hacerlo en una
  placa donde las salidas no manejen nada, con un instrumento, y con otra
  guía;
- el orden de direcciones ascendente (el programa no lo cambia: solo prueba
  el que encuentra, normalmente el descendente);
- otras direcciones de chip: solo la de `-a`;
- el CRC (la librería no lo habla);
- la exactitud de las salidas y del monitor (REGISTROS.md, M8).

Y sin probar en ningún lado (ni en el PC ni en la placa): cómo arma cada
`set_` el valor que escribe a partir de lo que lee, salvo los bytes de
`reset`, `set_output_enable` y `set_output_type`, que las pruebas de PC
comparan con valores escritos a mano.

### 7.2 Antes de empezar: qué averiguar en el firmware

Quien corre esta prueba tiene el código del firmware; esta guía no. Lo que
sigue **no se sabe** para ninguna placa y hay que buscarlo en el firmware (y
en sus headers de hardware), como pide `docs/LAB.md`:

1. **Qué placas** tienen AD5710R (o AD5711R: anotarlo; la librería no los
   distingue).
2. **En qué nodo `spidev`** está, y **en qué dirección** (pines `A1:A0`, 0 a
   3). Si hay varios AD5710R en el mismo chip select, la dirección de cada
   uno. El nodo no tiene valor por defecto: `-n` es obligatorio. La dirección
   por defecto es 0 (valor de referencia, no de una placa).
3. **Qué modo SPI** pone el firmware en ese nodo (el chip pide modo 0, MSB
   primero, sin `CS_HIGH`, `3WIRE`, `LOOP` ni `NO_CS`) y a qué velocidad lo
   usa (las lecturas están especificadas hasta 25 MHz). El programa **no
   cambia el modo ni la velocidad** del nodo: si el modo no es el que pide el
   chip, no manda nada; si la velocidad pasa de 25 MHz, lo anota (ver 7.4).
   **Un `-n` equivocado manda las seis tramas de lectura de `init` a otro
   chip**: el nodo tiene que salir del firmware, nunca de una suposición.
4. Si el nodo es un bloque SPI de la FPGA, **de cuántos bits es su palabra**:
   la librería manda palabras de 8 bits; en un bloque de 16 bits cada byte
   saldría como una trama propia y el chip no entendería nada (`init` daría
   `-ENODEV`). En ese caso no correr y avisar.
5. **Cómo usa el firmware cada canal**: IDAC o VDAC, rango, referencia
   interna o externa (y de cuánto), qué carga tiene cada salida, si usa el
   pin `/LDAC` o `load_dac`, si usa el multiplexor y a qué va `MUX_OUT`. Y
   cómo deja la interfaz: **si prende el CRC o deshabilita `SDO`** (si hace
   cualquiera de las dos, **no correr ningún paso** y avisar: con CRC cada
   trama de lectura deja una bandera que solo se borra escribiendo con CRC,
   y sin `SDO` no hay nada que leer), si usa `SCRATCH_PAD` (si lo usa, el
   paso 2 no corresponde) y cómo deja `STREAM_MODE` y `TRANSFER_CONFIG`.
6. A qué van `/RESET` y `/LDAC`, y si algo los maneja mientras el firmware
   está detenido (por ejemplo la FPGA).

Con eso se decide:

- La placa y las opciones (`-n`, `-a`, `-V`). En los comandos de abajo,
  `OPC` son las opciones que no son `-n` ni `-s`: por ejemplo `-a 1 -V 2.5`.
  No inventar nodos ni direcciones (`docs/LAB.md`, regla 5).
- **Qué pasos corresponden. Solo se prueba lo que esa placa usa.**
  - El paso 1 se corre siempre que se sepan el nodo y la dirección.
  - El paso 2, solo con el sí de la persona responsable.

Además:

7. Tiene que haber pasado antes, en esta placa, `toolchain_check` (dice si se
   usan los binarios dinámicos o los estáticos) y `spi_check` sin opciones en
   ese nodo: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md).
   Si no pasaron, no seguir.
8. El firmware detenido, con permiso de la persona responsable. Averiguar
   también qué hace el firmware con las salidas al detenerse (si las deja
   como están, las apaga o resetea el chip): la prueba no las toca, pero lo
   que se lea va a ser eso.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `ad5710r_check` (dinámico) y
`ad5710r_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el commit
en su primera línea, y tiene que ser el mismo:

```
ad5710r_check 0.1.0+<commit> (spi 0.3.0+<commit>)
```

Si los binarios no están, o el commit no coincide, parar y avisar: no
compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x ad5710r_check ad5710r_check_static
md5sum ad5710r_check ad5710r_check_static > ad_md5.txt 2>&1
cat ad_md5.txt
grep ad5710r_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el nodo, las pruebas de PC (tabla,
tramas, conversiones, chequeos de argumentos contra una instancia cuyo bus no
es un nodo real). Después lee la configuración del nodo en el kernel
(modo y sus flags, orden de bits, velocidad) y, **solo si el nodo está en
modo 0 con MSB primero y sin `CS_HIGH`, `3WIRE`, `LOOP` ni `NO_CS`**, manda
únicamente tramas de lectura, todas a la dirección de `-a`:

- `ad5710r_init_address`, con el control y el tap mirando: seis lecturas de
  un byte (`0x03`–`0x06`, `0x0C`, `0x0D`), nada más;
- `read_status` enseguida: las banderas de referencia para el final;
- `read_reg` de cada uno de los 45 registros legibles, dos veces: una trama
  por registro de un byte; dos (`INTERFACE_CONFIG_A` y el registro) por los de
  dos bytes. El valor de cada lectura se compara con lo que traen sus
  propias tramas, decodificado por el programa;
- las funciones `get_` de los ocho canales (tipo, encendido, código del DAC y
  de entrada, mA; volts con `-V`), el rango, la referencia, el monitor y
  `read_status`, cada una contra un segundo decodificador del programa
  aplicado a sus tramas;
- `get_dac_code` con el control rechazando la segunda trama (no sale), para
  ver que el error de `spi` llega sin cambios;
- una prueba de hilos: tres hilos sobre la misma instancia, cada uno con 20
  `get_dac_code` y 20 `read_status`;
- `read_status` al final, para comparar las banderas con las de después de
  `init`.

**Ninguna escritura**: el programa lo comprueba con su control y lo dice en
`writes=0`.

```sh
./ad5710r_check$S -n NODO OPC > ad_1.txt 2>&1; echo "exit=$?" >> ad_1.txt
tail -n 30 ad_1.txt
```

**Si está bien.** La primera línea es
`ad5710r_check 0.1.0+<commit> (spi 0.3.0+<commit>)` y la segunda termina en
`level read_only (read frames only)`, o en
`level read_only (read frames only), vref 2.5000 V` con `-V 2.5`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego (los valores son los del chip; acá, uno recién encendido en la
dirección 0):

```
Node /dev/spidevB.C
  spi_set_tap                                                    ok
  settings of the node, read from the kernel
    SPI mode 0 (CPOL 0, CPHA 0), mode flags 0x00
    ...
  ad5710r_init_address(0), with the guard and the tap
    tx 80 03 00, rx 00 00 08, 0
    tx 80 04 00, rx 00 00 08, 0
    tx 80 05 00, rx 00 00 00, 0
    tx 80 06 00, rx 00 00 01, 0
    tx 80 0C 00, rx 00 00 56, 0
    tx 80 0D 00, rx 00 00 04, 0
    init gives 0
    identity on the bus: CHIP_TYPE 0x08, PRODUCT_ID 0x0008, CHIP_GRADE 0x01, VENDOR 0x0456
  init: no write on the bus                                      ok
  init: six reads of one byte, 0x03-0x06, 0x0C, 0x0D             ok
  init: the tap saw the same frames                              ok
  init: 0                                                        ok
  ... identity is the datasheet's (vendor 0x0456, type 8, product 8) ok
  ... grade and revision kept as read                            ok
  read_status right after init
    tx 80 11 00, rx 00 00 00, 0
    tx 80 C2 00, rx 00 00 04, 0
  read_status right after init                                   ok
  read_reg of every readable register, two passes
    0x00 INTERFACE_CONFIG_A       0x10
    ...
    0xD2 DAC_CH0                  0x0000
    ...
    45 registers read, twice
  register layer: every readable register, no error              ok
  ...
  no interface flag set by this run (M3)                         ok
  writes only where the level allows them                        ok
  frames sent: exactly what the step emits                       ok
  the tap saw every transfer the guard saw                       ok
  spi_close                                                      ok
```

En cada `rx`, los dos primeros bytes llegan mientras el chip todavía no
maneja `SDO` (alta impedancia durante la instrucción, p33): `00 00`, `FF FF`
u otro valor son igual de normales. El dato es el tercer byte (y el cuarto en
los registros de dos bytes).

Y al final, las líneas `SUMMARY`:

```
SUMMARY identity chip_type=0x08 product_id=0x0008 chip_grade=0x01 grade=0 revision=1 vendor=0x0456 spi_revision=0x84
SUMMARY interface config_a=0x10 order=descending sdo=on config_b=0x00 mode=streaming config_c=0x23 crc=off stream_mode=0x00 transfer_config=0x00 device_config=0x00 scratch_pad=0x00
SUMMARY flags_start status_a=0x00 status_control=0x04 not_ready=0 clock_count=0 crc=0 partial=0 update=0 reset_warning=1 interface=0 already_set=0x00,0x00
SUMMARY flags_end status_a=0x00 status_control=0x04 not_ready=0 clock_count=0 crc=0 partial=0 update=0 reset_warning=1 interface=0 new_interface_flags=0x00
SUMMARY outputs vmode=0x00 mode_0=0xFF mode_1=0xFF range=vref reference=external mux_group=0 monitor=off hw_ldac=0xFF sw_ldac=0xFF multi_dac_sel=0xFF multi_dac=0x0000 multi_input_sel=0xFF multi_input=0x0000
SUMMARY ch0 type=idac output=off mode=11 dac=0x0000 input=0x0000 ma=0.0000
(una línea por canal, ch0 a ch7)
SUMMARY dump registers=45 errors=0 bad_frames=0 bad_values=0 unstable=0 tap=same
SUMMARY functions errors=0 differ=0
SUMMARY spi_error=-EIO(5) codes_unchanged=yes
SUMMARY threads=done errors=0 bad=0 calls=120 switches=...
SUMMARY node=/dev/spidevB.C open=ok mode=0 mode_flags=0x00 lsb_first=0 bits_per_word=8 max_speed_hz=... address=0 init=0 init_frames=6 init_writes=0 level=read_only frames_sent=446 frames_expected=446 frames_refused=0 writes=0 tap_frames=446 failed=0

RESULT: PASS (0 failed, level read_only, 446 frames sent, 0 writes)
exit=0
```

Qué quiere decir cada `SUMMARY`:

| Línea | Campos |
|---|---|
| `vectors_and_arguments` | `failed=`: checks sin bus que fallaron (tiene que ser 0) |
| `identity` | Lo que leyó `init`: `chip_type`, `product_id`, `chip_grade` (con `grade` y `revision`), `vendor`; `spi_revision` del volcado. Es la medición M1 |
| `interface` | Cómo está la interfaz: `config_a` (`order` de direcciones, `sdo`), `config_b` (`mode`: streaming o instrucción simple), `config_c` (`crc`), `stream_mode`, `transfer_config`, `device_config` (P6), `scratch_pad`. Es M2 y M6. **`crc=on` o `sdo=off`: parar** (7.2) |
| `flags_start`, `flags_end` | Las banderas justo después de `init` y al final, decodificadas por el programa. `already_set=` son las que ya estaban en 1 al empezar (las de `INTERFACE_STATUS_A`, y `UPDATE_ERR` e `INTERFACE_ERR`; no `reset_warning`): las pudieron dejar el firmware o las seis tramas de `init`, no es falla, se informa. `new_interface_flags` son las de interfaz que pasaron de 0 a 1 durante la corrida (tiene que ser `0x00`). `reset_warning=1` solo dice que hubo un reset (o un encendido) y nadie borró la bandera: no es falla. Es M3 |
| `outputs` | Registros compartidos: tipos (`vmode`), encendido (`mode_0`, `mode_1`), `range`, `reference`, `mux_group`, `monitor`, máscaras de LDAC y de escritura múltiple |
| `chN` | Cada canal: `type`, `output` (`on` si `mode=00`), `mode` (los dos bits), `dac` y `input` (códigos), y `ma=` (IDAC) o `volts=` (VDAC, solo con `-V`) calculados por el programa. Es M5 |
| (cualquiera) | Un campo `NOT_READ` es un registro que no se pudo leer: eso ya vino con un `FAIL` antes. El programa no inventa valores ni calcula sobre lo no leído |
| `dump` | `registers=45`; `errors`, `bad_frames`, `bad_values`, `unstable` tienen que ser 0; `tap=same` |
| `functions` | `errors` y `differ` tienen que ser 0 |
| `spi_error`, `codes_unchanged` | El error inyectado: `-EIO(5)`; `yes` quiere decir que el código que devolvía la función no cambió (no se refiere a las salidas analógicas, que ningún paso toca) |
| `threads` | `errors` y `bad` en 0; `calls=120` (3 hilos × 40) |
| `node` | El nodo y su configuración (`mode_flags` es el byte de flags de `spidev`), la dirección, cuántas tramas salieron (`frames_sent`) y cuántas tenía que mandar el paso (`frames_expected`: 446 en el paso 1, 470 con `-V`, 8 más en el paso 2), cuántas se rechazaron (0), cuántas escrituras (0 en el paso 1) y cuántas vio el tap (las mismas que salieron) |

La configuración, los códigos, las banderas y la identidad son **datos del
chip, no fallas**: los compara la librería con lo que el programa decodifica,
no con un valor esperado (salvo la identidad, que tiene que ser la del
datasheet para que `init` dé 0).

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: node NOT opened ...)` | Parar. No se tocó el nodo. Traer `ad_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `ad_1.txt` |
| `RESULT: FAIL (bad options ...)` | Faltó `-n` o una opción está mal escrita. Corregir el comando según 7.2 |
| `RESULT: FAIL (nothing tested: cannot open ...)` | El nodo no se abrió: ver `spi_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root; `-ENOTTY`: no es un nodo `spidev`). Parar e informar |
| `note: the chip needs mode 0, MSB first, no CS_HIGH ...` y `node in mode 0, MSB first, before any frame FAIL` | No salió ninguna trama. El nodo no está en modo 0, o tiene otro flag (`other flags:` dice cuál). Anotar `mode=`, `mode_flags=` y `lsb_first=` e informar; **no cambiar el modo a mano** |
| `note: reads are specified up to 25 MHz (p8) ...` | No es falla del programa: la velocidad del nodo pasa la de lectura del chip, y las lecturas pueden salir mal. Anotar `max_speed_hz=` e informar; el programa no cambia la velocidad |
| `RESULT: FAIL (nothing tested: no AD5710R at address N ...)` | `init` dio `-ENODEV`. La línea `identity on the bus` y la `SUMMARY identity` dicen qué se leyó. Causas posibles: nodo o dirección equivocados, `SDO` deshabilitado, CRC prendido, un nodo con palabras que no son de 8 bits, `/CS` que sube entre bytes (M4); el datasheet no dice qué se lee en cada caso. Si lo leído parece una identidad pero distinta de la del datasheet, es un dato importante (D3, M1). Parar e informar; no probar otras direcciones por cuenta propia |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería quiso mandar algo que este paso no permite (la línea `ABORTED` dice qué). No salió. Parar, no correr el paso 2, avisar y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` o `writes=` mayores que 0 | **Grave**, igual que el anterior |
| `... one frame per byte register, config and value per word` FAIL | La librería armó tramas distintas de las del datasheet: las líneas `bad frames:` las muestran. Parar e informar |
| `... what does not change by itself reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `... read_reg gives what the frames carry` o `... every result as the second decoder gives it` FAIL | La librería decodificó distinto que el programa. Parar e informar |
| `no interface flag set by this run (M3)` FAIL | Alguna trama le llegó mal al chip (`new_interface_flags` dice cuál: `0x10` cuenta de flancos, `0x02` registro a medias, `0x08` CRC, `0x80` no listo). Puede ser `/CS` que sube entre bytes (M4) o el CRC prendido. Parar e informar |
| `threads: ...` FAIL | Parar e informar |
| `frames sent: exactly what the step emits` FAIL | Salieron más o menos tramas que las que el paso manda (`frames_sent` contra `frames_expected`). Parar e informar |
| `note: flags already set: ...` | No es falla: banderas que ya estaban en 1 después de `init`. Anotar la línea y `already_set=` e informar |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** las líneas `SUMMARY identity`, `interface`,
`flags_*`, `outputs` y `chN`, y el bloque de registros.

### 7.5 Paso 2: `SCRATCH_PAD` (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el firmware detenido y con
el sí de la persona responsable.

**Qué escribe** (solo si la parte de solo lectura no tuvo ningún `FAIL`):
lee `SCRATCH_PAD` (`antes`), y elige dos valores de prueba: `antes` con los
bits invertidos, y `0xA5` (o `0x3C` si coincide con uno de los otros). Los
anuncia al control, que no deja pasar ningún otro valor. Después:

1. `write_reg` con el primero: una trama de 3 bytes (`dirección << 4`,
   `0A`, valor); lo relee.
2. `update_reg` con el segundo, aunque la primera haya fallado: una
   lectura y una escritura; lo relee.
3. `write_reg` con `antes`, aunque algo de lo anterior haya fallado; lo
   relee y compara.

Qué puede pasar en el chip: según el datasheet, nada ("without any device
side effects", p45). Es RAM: un reset o un corte de alimentación lo vuelve a
`0x00`.

```sh
./ad5710r_check$S -n NODO -s OPC > ad_s.txt 2>&1; echo "exit=$?" >> ad_s.txt
tail -n 30 ad_s.txt
```

**Si está bien.** La segunda línea termina en
`level scratch (WRITES SCRATCH_PAD with two patterns and its own value)`
(con `, vref ... V` al final si se pasó `-V`). Corre todo lo del paso 1, y
entre la prueba de hilos y `read_status at the end` va la parte de
`SCRATCH_PAD` (acá con `SCRATCH_PAD` en `0x00`):

```
  SCRATCH_PAD (-s): two patterns and its own value back
  SCRATCH_PAD read before writing it                             ok
    before: 0x00; patterns 0xFF and 0xA5
    tx 00 0A FF, 0
  write_reg: one frame, the register and the pattern             ok
  ... reads back the pattern                                     ok
    tx 80 0A 00, rx 00 00 FF, 0
    tx 00 0A A5, 0
  update_reg: one read and one write, the second pattern         ok
  ... reads back the pattern                                     ok
    tx 00 0A 00, 0
  write_reg: its own value back                                  ok
    after: 0x00
  ... reads back the value it had                                ok
```

y en las `SUMMARY`:

```
SUMMARY scratch write=tested before=0x00 patterns=0xFF,0xA5 after=0x00
SUMMARY node=... level=scratch ... writes=3 ... failed=0

RESULT: PASS (0 failed, level scratch, ... frames sent, 3 writes)
```

con `before` igual a `after` y `writes=3`.

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -s NOT run`, `write=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `ABORTED: frame not allowed ...`, `write=aborted` | **Grave**: la librería quiso escribir otra cosa; no salió, y después del aborto ya no sale ninguna trama, así que no se pudo devolver ni releer el valor (`after=NOT_READ`). El valor original está en `before=`, y la última escritura que sí salió, en el volcado de tramas de la salida. Parar, avisar a la persona responsable y traer la salida |
| `... reads back the pattern` FAIL | El chip no guardó lo escrito: dato importante sobre la escritura (M7). Ver si `... reads back the value it had` pasó. Parar e informar |
| `... reads back the value it had` FAIL, o `before` distinto de `after` | `SCRATCH_PAD` quedó con otro valor. No tiene efecto en el chip, pero avisar con la salida |
| `no interface flag set by this run (M3)` FAIL | Una escritura le llegó mal al chip. Parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

### 7.6 Qué traer

| Archivo | Paso |
|---|---|
| `ad_md5.txt` | Verificación |
| `ad_1.txt` | 1 |
| `ad_s.txt` | 2, si se corrió |

```sh
cd /tmp
dmesg > ad_dmesg.txt 2>&1
tar -cf ad_resultados.tar ad_md5.txt ad_1.txt ad_s.txt ad_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: lo encontrado en el firmware (placa, nodo, dirección, modo y
velocidad, cómo usa cada canal, referencia, `/LDAC`, `MUX_OUT`; sin copiar
código), comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué.

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 11): la
identidad (M1), la interfaz (M2), las banderas (M3), si las tramas llegan
enteras (M4: `new_interface_flags=0x00` y `bad_frames=0`), la configuración de
cada canal (M5), `device_config` (M6) y, con el paso 2, la escritura (M7).

### 7.7 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Firmware | Lo de 7.2 | — | Placa, nodo, dirección, modo, uso de cada canal |
| ☐ | Copia | `md5sum ad5710r_check ad5710r_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./ad5710r_check$S -n NODO OPC` | Solo lectura | `writes=0`, `RESULT: PASS (... level read_only ...)` |
| ☐ | 2 | `./ad5710r_check$S -n NODO -s OPC` | Con acuerdo | `write=tested`, `before` = `after`, `RESULT: PASS (... level scratch ...)` |

### 7.8 Opciones del programa

| Opción | Efecto |
|---|---|
| `-n NODO` | El nodo `spidev` del chip (`/dev/spidevB.C`). **Obligatoria** |
| `-a N` | Dirección del chip, pines `A1:A0`: `0` a `3`. Por defecto `0` |
| `-V VREF` | La referencia, en V (más de 0 y hasta 5,5), para mostrar `volts=` de los canales VDAC. Sin ella no se muestran |
| `-s` | Paso 2: escribe `SCRATCH_PAD` con dos valores de prueba y le devuelve el suyo |

Opciones mal escritas, o sin `-n`, dan `RESULT: FAIL (bad options)` y el
uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/ad5710r    # pruebas de PC, contrato
docker/run.sh ./build.sh armv7 device/ad5710r     # .a y programa de placa
```

`test/gen_rows.py` regenera la tabla esperada de las pruebas cuando cambia
la sección 3 de `REGISTROS.md` (el build no lo corre).

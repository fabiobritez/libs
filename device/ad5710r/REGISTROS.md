# AD5710R: tabla de registros

Tabla de registros y protocolo del AD5710R, sacados del datasheet, como paso
previo al driver `ad5710r`. No es código: es la referencia contra la que se
escribe y se revisa el driver.

## Fuentes y convenciones

- **Datasheet** AD5711R/AD5710R, Rev. C (3/2026), 60 páginas:
  `ad5711r-ad5710r.pdf` del repositorio de datasheets y su conversión
  `output/ad5711r-ad5710r/ad5711r-ad5710r.llm.md`. Citado **pNN** (página
  del PDF, que coincide con el número impreso al pie: "Rev. C | NN of 60").
  Las tablas 13, 14, 17 y 18 se compararon con el PDF
  (`pdftotext -layout`); coinciden con la conversión.
- **Los datos del chip salen solo del datasheet.** Los drivers de Analog
  Devices se consultaron después, para comparar criterios: sección 12.
- Lo que no está en el datasheet se marca **«no especificado»**. Lo que es
  razonamiento propio va marcado *deducción*, y una decisión de la
  librería, **criterio de la librería** (para que el dueño la confirme).
- Direcciones de registro en hexadecimal (`0xD2`). Nombres de registros y
  campos en inglés, como el datasheet; el identificador de la librería va en
  mayúsculas (`HW_LDAC_En_0` → `HW_LDAC_EN_0`, `CHn_VMODE_EN` →
  `CHN_VMODE_EN`, como la figura 109).
- El datasheet cubre dos modelos: **AD5710R** (16 bits) y AD5711R (12 bits)
  (p1, tabla 1). Esta tabla es la del AD5710R; donde el AD5711R difiere, se
  dice.

---

## 1. Modelo e identificación

| Modelo | Resolución | Diferencia documentada | Ref |
|---|---|---|---|
| AD5710R | 16 bits | — | p1, p4 |
| AD5711R | 12 bits | En los registros de 2 bytes los 4 bits bajos se ignoran y quedan en 0 (tabla 12) | p1, p32, p33 |

Ocho canales `OUT0`–`OUT7`, cada uno IDAC (0 a 50 mA) o VDAC (0 a `VREF` o 0
a 2 × `VREF`), referencia interna de 2,5 V, multiplexor de monitoreo a
`MUX_OUT`, WLCSP de 25 bolillas (p1, p12).

### Registros de identificación

| Registro | Dir. | Valor según el datasheet | Ref |
|---|---|---|---|
| `CHIP_TYPE` | `0x03` | `0x08`: b[3:0] = `0x8`, "Precision DAC"; b[7:4] reservados | p43 |
| `PRODUCT_ID_L` | `0x04` | `0x08` | p44 |
| `PRODUCT_ID_H` | `0x05` | `0x00` | p44 |
| `CHIP_GRADE` | `0x06` | `0x01`: `GRADE` b[7:4] = 0, `DEVICE_REVISION` b[3:0] = 1 | p44 |
| `SPI_REVISION` | `0x0B` | `0x84`: `SPI_TYPE` b[7:6] "Always Reads as 0x2", `VERSION` b[5:0] = 4 | p45 |
| `VENDOR_L` | `0x0C` | `0x56` | p45 |
| `VENDOR_H` | `0x0D` | `0x04`: Vendor ID `0x0456`, "Analog Devices Vendor ID" | p46 |

**El AD5711R y el AD5710R no se distinguen leyendo el chip.** El datasheet
da un solo valor de `PRODUCT_ID` para los dos y lo describe como "Device Chip
Type/Family" (tablas 22 y 23, que se cambiaron en la Rev. B, la que agregó el
AD5711R: p2, y los cambios de las tablas 22 y 23 en p3). Ningún otro registro depende del modelo (D3). *Deducción*:
para distinguirlos habría que escribir un código con los 4 bits bajos en 1 en
un registro de 2 bytes y leerlo (el AD5711R los devolvería en 0), y eso es
una escritura en un registro de entrada o del DAC: no lo hace `init`.

**Criterio de la librería** (`init`): lecturas de un byte de `CHIP_TYPE`,
`PRODUCT_ID_L`, `PRODUCT_ID_H`, `CHIP_GRADE`, `VENDOR_L` y `VENDOR_H`, cada
una en su trama. Exige `VENDOR` = `0x0456`, `CHIP_TYPE[3:0]` = `0x8` y
`PRODUCT_ID` = `0x0008`; si no, `-ENODEV`. Guarda `GRADE` y
`DEVICE_REVISION`. Sin chip, lo que se lee depende de la placa (`MISO`
flotando o con un pull); *se espera* que no coincida con los tres valores.
`-ENODEV` también puede darse con el chip presente y sin contestar bien
(`SDO` deshabilitado, CRC prendido, antes de los 167 µs de un reset, `/CS`
que sube entre bytes): qué se lee en esos casos no está descrito. La librería es para el AD5710R; un AD5711R pasaría
`init` igual.

### Lecturas seguras para un `init` que solo lee

- Ningún registro documenta un efecto al leerse (p40–p59): no hay registros
  que se borren al leer. Los bits de estado se borran **escribiendo** un 1
  (p36, p40).
- La lectura no necesita ninguna escritura previa: `SDO_ENABLE` arranca en 1
  ("SDO pin enabled (default, 4-wire)", p42).
- Después de un reset el chip necesita 167 µs antes de la primera trama
  (`t_SPI_RDY`, p9, p37); antes, la trama "may not succeed" y queda
  `NOT_READY_ERR` en 1 (p37).

---

## 2. Protocolo SPI

### Señales y tiempos (p8–p9, p12, p32)

- Cuatro hilos: `/CS`, `SCLK`, `SDI`, `SDO`. **Modo 0** (CPOL = 0,
  CPHA = 0): el chip muestrea `SDI` en el flanco de subida y cambia `SDO` en
  el de bajada. **MSB primero** en todo (p32).
- `SCLK` hasta 50 MHz en escritura (`t_1` ≥ 20 ns) y **25 MHz en lectura**
  (`t_1` ≥ 40 ns) (p8, p12). Con varios chips en el mismo `SDO`, bajar la
  frecuencia (p36).
- Con `/CS` alto, `SCLK` se ignora y `SDO` está en alta impedancia (p32).
- `/RESET` (activo bajo, por nivel) y `/LDAC` (activo bajo, por flanco de
  bajada) son pines; la librería no los maneja (son de la placa).
- `VIO` = `IOVDD`, 1,08 a 1,98 V (p6).

### La trama (p32–p33, figura 2)

Una trama empieza con la bajada de `/CS`. Tiene una **fase de instrucción**
y una **fase de datos**:

```
 bit 15   14  13  12  11 .......... 0   | datos: 8 o 16 bits (o más en streaming)
 R/W     A14 A13 A12  A11 ......... A0  |
  1 lee   dirección     dirección de      |
  0 escr. del chip      registro          |
```

- `R/W` alto lee, bajo escribe (p32).
- La dirección es de **15 bits** por defecto (`SHORT_INSTRUCTION` = 0,
  p32). El bit que la acorta a 7 bits es de solo lectura (D1): la librería
  usa siempre 15 bits.
- **`A[14:12]` es la dirección del chip** (p35, tabla 13): los pines
  `A1:A0` del chip deciden cuál de cuatro valores atiende. El chip ignora
  las tramas, de lectura o escritura, cuya dirección no coincide con sus
  pines (p35).

| Pines `A1:A0` | Dirección del chip | `A[14:12]` |
|---|---|---|
| `00` | 0 | `000` |
| `01` | 1 | `001` |
| `10` | 2 | `010` |
| `11` | 3 | `011` |

- Los registros están en `0x00`–`0xFF`, así que `A[11:8]` = 0
  (*deducción*: el datasheet no dice qué hace un `A[11:8]` distinto de 0,
  P1). Con eso el primer byte de una trama es `R/W << 7 | dirección << 4` y
  el segundo, la dirección del registro.
- **Varios chips en un mismo `/CS`**: hasta cuatro, cada uno con su
  dirección (p35, figura 73). Para el kernel es un solo nodo `spidev`.

### Registros de dos bytes y orden de direcciones (p32–p34)

Son `DAC_CHn`, `INPUT_CHn`, `MULTI_DAC_CH` y `MULTI_INPUT_CH` (p33), en dos
direcciones seguidas (`DAC_CH0`: `0xD2` el byte bajo, `0xD3` el alto).

- **Se escriben enteros en una sola trama** (`STRICT_REGISTER_ACCESS` = 1,
  de solo lectura, p32, p47). La escritura toma efecto después del flanco 16
  de la fase de datos (p32).
- El orden lo decide `ADDR_ASCENSION` (`INTERFACE_CONFIG_A` b5, p33, p42):
  - **0, descendente (por defecto)**: la instrucción lleva la dirección del
    byte **alto** (`0xD3`) y los datos van **MSB primero** (p32, figura 69);
  - 1, ascendente: la instrucción lleva la del byte **bajo** (`0xD2`) y los
    datos van **LSB primero** (figura 68).
- Escribir o leer un registro de dos bytes de a uno: el registro no cambia y
  queda `REGISTER_PARTIAL_ACCESS_ERR` en 1 (p33, p36).

**Criterio de la librería**: cada acceso a un registro de dos bytes lee
antes `INTERFACE_CONFIG_A` (una trama de un byte), con el handle tomado, y
arma la trama con el orden que encuentra. Así la librería sigue hablando bien
si otro programa (o `write_reg`) cambió el orden; nada se guarda en la
instancia. Costo: una trama más por acceso.

**Esa lectura se valida** (criterio de la librería): según la tabla 18
(p42), b6 y b[3:1] de `INTERFACE_CONFIG_A` son reservados de solo lectura
en 0, y si la lectura trae datos es porque `SDO_ENABLE` (b4) está en 1. Si
`(valor & 0x5E) != 0x10`, el acceso da `-EIO` y la trama de dos bytes no
sale. Es una defensa del armado de la trama, no una comprobación de cómo
está configurado el chip: una lectura falsa (`MISO` fijo, `SDO`
deshabilitado, una trama rota) daría el orden equivocado, y una escritura
de dos bytes en el orden equivocado escribe la mitad en el registro vecino
(*deducción* de p32–p34). Ejemplos, con el chip en descendente y la librería
creyéndolo ascendente: `INPUT_CH0` se mandaría `00 EA LSB MSB`; el chip
escribe `0xEA` a medias (no lo cambia) y sigue con `0xE9` =
`SW_LDAC_TRIG_B` con el MSB: si su b7 es 1, dispara un LDAC por software en
los canales de `SW_LDAC_EN_0` (`0xFF` desde el reset). Igual
`MULTI_INPUT_CH` → `0xE5` (`SW_LDAC_TRIG_A`) y `DAC_CH0` → `0xD1`
(`SW_LDAC_EN_0`). La misma validación usa `reset`, que reescribe b5 y b4
como los lee. Los bits de reset (b7, b0) no se miran (P5).

### Streaming e instrucción simple (p33–p34)

- **Streaming (por defecto, `SINGLE_INST` = 0)**: una instrucción y después
  datos de registros contiguos; la dirección baja (o sube) sola después de
  cada byte. Sin `LOOP_COUNT`, al pasar de `0x00` sigue en `0xFF` (y al
  revés) (p34).
- **Instrucción simple** (`SINGLE_INST` = 1): cada fase de datos lleva un solo
  registro y la sigue otra instrucción, aunque `/CS` siga bajo (p33).
- `STREAM_MODE.LOOP_COUNT` ≠ 0: después de tantos bytes la dirección vuelve a
  la de la instrucción (p34). Vuelve a 0 cuando sube `/CS`, salvo que
  `KEEP_STREAM_LENGTH_VAL` = 1 (p34, p46). Con `LOOP_COUNT` > 0 y escrituras
  a `DAC_CHn`, `MULTI_DAC_CH` (o a las de entrada con `/LDAC` bajo), `SCLK`
  tiene que ser de al menos 12,5 MHz (p34; `t_1` ≤ 80 ns, p8).

**Las tramas de la librería** llevan un solo registro y suben `/CS` al
final: valen igual en streaming y en instrucción simple. `SINGLE_INST`
cambia cómo se arma una trama de varios registros (p33): por eso
`INTERFACE_CONFIG_B` lleva `DANGER`, como los demás registros que cambian
el armado. Con
`LOOP_COUNT` = 1 retenido (`KEEP_STREAM_LENGTH_VAL` = 1), un acceso de dos
bytes volvería a la dirección del primero después del primer byte
(*deducción*): por eso `STREAM_MODE` y `TRANSFER_CONFIG` llevan `DANGER`.

| Trama | Bytes en `SDI` (chip en dirección 0) |
|---|---|
| Leer un byte, registro `rr` | `80 rr 00`; el dato llega en el tercer byte de `SDO` |
| Escribir un byte | `00 rr vv` |
| Leer dos bytes, descendente | `80 (rr+1) 00 00`; llegan MSB y LSB |
| Escribir dos bytes, descendente | `00 (rr+1) MSB LSB` |
| Leer dos bytes, ascendente | `80 rr 00 00`; llegan LSB y MSB |
| Escribir dos bytes, ascendente | `00 rr LSB MSB` |

Con la dirección `d` del chip, el primer byte es `80 | d << 4` o `d << 4`.
Ejemplo: escribir `0x8000` en `DAC_CH0` del chip 1, descendente:
`10 D3 80 00`.

### CRC (p36–p37)

Opcional y **apagado por defecto**. CRC-8, polinomio x⁸ + x² + x + 1
(`0x07`), semilla `0xA5` en la primera (tabla 14). Se prende escribiendo en
una sola trama `CRC_ENABLE` = `01` y `CRC_ENABLEB` = `10`
(`INTERFACE_CONFIG_C`), y se apaga con `00` y `11`. Con CRC prendido una
escritura sin CRC válido no cambia nada y deja `CRC_ERR` en 1 (p36–p37).

**La librería no habla CRC** (criterio de la librería): escribir
`INTERFACE_CONFIG_C` lleva `DANGER`. Qué contesta el chip a una lectura sin
CRC con el CRC prendido no está especificado (P2). La semilla de los CRC
siguientes en streaming es confusa (tabla 14; P9).

### Qué pasa con una trama mal formada

| Caso | Qué hace el chip | Ref |
|---|---|---|
| La fase de datos no completa el byte del registro | No lo cambia; `CLOCK_COUNT_ERR` = 1 | p32, p36 |
| Un registro de dos bytes a medias (`/CS` sube antes, o de a un byte) | No lo cambia; `REGISTER_PARTIAL_ACCESS_ERR` = 1 | p33, p36 |
| `/CS` sube a mitad de una trama de varios registros | Los registros completos se escriben o leen; el que quedó a medias se descarta | p32 |
| Dirección de chip que no es la de sus pines | Ignora la trama (lectura o escritura) | p35 |
| CRC prendido y CRC faltante o malo | No escribe; `CRC_ERR` = 1 | p36–p37 |
| Trama antes de los 167 µs de un reset | "may not succeed"; `NOT_READY_ERR` = 1 | p37 |
| Escritura de bits de solo lectura | Se ignora | p40 |
| `MUX_OUT_SELECT.SEL` fuera de la tabla 10 | Se ignora, `SEL` no cambia | p25, p51 |
| Dos actualizaciones del DAC a menos de 640 ns | La segunda falla; `UPDATE_ERR` = 1 | p28, p52 |
| Lectura de un registro de solo escritura o de una dirección sin registro | **No especificado** (P3). La librería no las lee | — |

*Deducción*: si el controlador subiera `/CS` entre bytes, ninguna trama de
la librería, de lectura o de escritura, escribiría otro registro. Un pedazo
escribe algo solo si tiene al menos 24 flancos con `/CS` bajo y su primer
bit (`R/W`) en 0. Una trama de 3 bytes no se puede partir en un pedazo de 3
bytes que no sea ella misma. Una de 4 bytes (registro de dos bytes) deja dos
pedazos de 3 posibles: los tres primeros, que son la trama con el registro
a medias (no se escribe y queda `REGISTER_PARTIAL_ACCESS_ERR`, p33), o los
tres últimos, que empiezan con la dirección del registro, `0xD2`–`0xF9`,
con b7 en 1: una lectura. Lo que sí puede quedar es una bandera de error de
interfaz.

---

## 3. Tabla completa de registros

**47 registros** (mapa en p40–p41, detalle en p42–p59). Todos volátiles: no
hay memoria no volátil.

Columnas:

- **Identificador**: el nombre del descriptor en la librería.
- **Tam.**: bytes. Los de 2 bytes ocupan `Dir.` y `Dir.` + 1.
- **L/E**: `R` solo lectura, `R/W` lectura y escritura, `W` solo escritura,
  según la columna `Access` de la tabla 17. Un registro `R/W` puede tener
  bits de solo lectura (p40).
- **Reset**: el de la tabla 17.
- **Efectos** (abreviaturas):
  - `SALIDA`: escribirlo cambia, o puede cambiar, una salida analógica: un
    pin `OUTn`, el pin `VREF` o `MUX_OUT`.
  - `RESET`: escribirlo puede resetear el chip (todas las salidas apagadas).
  - `TRAMA`: escribirlo cambia cómo hay que armar las tramas (orden de
    direcciones, `SDO`, CRC, bucle de streaming).
  - `VIVO`: cambia sin que se lo escriba (banderas, el pin `/LDAC`, el fin de
    trama).
  - `BORRA`: escribirlo borra estado (banderas: escribir 1).
  - `ID`: identificación, fijo.
  - `RSV`: tiene bits reservados.
- **Ref**: página del detalle del registro.

| Dir. | Identificador | Tam. | L/E | Reset | Efectos | Ref |
|---|---|---|---|---|---|---|
| `0x00` | `INTERFACE_CONFIG_A` | 1 | R/W | `0x10` | RESET; TRAMA; RSV | 42 |
| `0x01` | `INTERFACE_CONFIG_B` | 1 | R/W | `0x00` | TRAMA; RSV | 42 |
| `0x02` | `DEVICE_CONFIG` | 1 | R | `0x00` | RSV | 43 |
| `0x03` | `CHIP_TYPE` | 1 | R | `0x08` | ID; RSV | 43 |
| `0x04` | `PRODUCT_ID_L` | 1 | R | `0x08` | ID | 44 |
| `0x05` | `PRODUCT_ID_H` | 1 | R | `0x00` | ID | 44 |
| `0x06` | `CHIP_GRADE` | 1 | R | `0x01` | ID | 44 |
| `0x0A` | `SCRATCH_PAD` | 1 | R/W | `0x00` | — | 45 |
| `0x0B` | `SPI_REVISION` | 1 | R | `0x84` | ID | 45 |
| `0x0C` | `VENDOR_L` | 1 | R | `0x56` | ID | 45 |
| `0x0D` | `VENDOR_H` | 1 | R | `0x04` | ID | 46 |
| `0x0E` | `STREAM_MODE` | 1 | R/W | `0x00` | TRAMA; VIVO | 46 |
| `0x0F` | `TRANSFER_CONFIG` | 1 | R/W | `0x00` | TRAMA; RSV | 46 |
| `0x10` | `INTERFACE_CONFIG_C` | 1 | R/W | `0x23` | TRAMA; RSV | 47 |
| `0x11` | `INTERFACE_STATUS_A` | 1 | R/W | `0x00` | VIVO; BORRA; RSV | 47 |
| `0x20` | `OUTPUT_OPERATING_MODE_0` | 1 | R/W | `0xFF` | SALIDA | 48 |
| `0x21` | `OUTPUT_OPERATING_MODE_1` | 1 | R/W | `0xFF` | SALIDA | 49 |
| `0x2A` | `OUTPUT_CONTROL_0` | 1 | R/W | `0x00` | SALIDA; RSV | 49 |
| `0x3C` | `REFERENCE_CONTROL_0` | 1 | R/W | `0x00` | SALIDA; RSV | 50 |
| `0x92` | `MUX_OUT_GROUP_SELECT` | 1 | R/W | `0x00` | SALIDA; RSV | 50 |
| `0x93` | `MUX_OUT_SELECT` | 1 | R/W | `0x00` | SALIDA; RSV | 51 |
| `0xC2` | `STATUS_CONTROL_0` | 1 | R/W | `0x04` | VIVO; BORRA; RSV | 52 |
| `0xD0` | `HW_LDAC_EN_0` | 1 | R/W | `0xFF` | — | 52 |
| `0xD1` | `SW_LDAC_EN_0` | 1 | R/W | `0xFF` | — | 53 |
| `0xD2` | `DAC_CH0` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xD4` | `DAC_CH1` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xD6` | `DAC_CH2` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xD8` | `DAC_CH3` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xDA` | `DAC_CH4` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xDC` | `DAC_CH5` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xDE` | `DAC_CH6` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xE0` | `DAC_CH7` | 2 | R/W | `0x0000` | SALIDA; VIVO | 54 |
| `0xE2` | `MULTI_DAC_CH` | 2 | R/W | `0x0000` | SALIDA | 54 |
| `0xE4` | `MULTI_DAC_SEL_0` | 1 | R/W | `0xFF` | — | 55 |
| `0xE5` | `SW_LDAC_TRIG_A` | 1 | W | `0x00` | SALIDA; RSV | 56 |
| `0xE6` | `MULTI_INPUT_CH` | 2 | R/W | `0x0000` | SALIDA | 56 |
| `0xE8` | `MULTI_INPUT_SEL_0` | 1 | R/W | `0xFF` | — | 57 |
| `0xE9` | `SW_LDAC_TRIG_B` | 1 | W | `0x00` | SALIDA; RSV | 58 |
| `0xEA` | `INPUT_CH0` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xEC` | `INPUT_CH1` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xEE` | `INPUT_CH2` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xF0` | `INPUT_CH3` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xF2` | `INPUT_CH4` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xF4` | `INPUT_CH5` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xF6` | `INPUT_CH6` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xF8` | `INPUT_CH7` | 2 | R/W | `0x0000` | SALIDA | 58 |
| `0xFF` | `CHN_VMODE_EN` | 1 | R/W | `0x00` | SALIDA | 58 |

Las direcciones que no están en la tabla (`0x07`–`0x09`, `0x12`–`0x1F`,
`0x22`–`0x29`, …, `0xFA`–`0xFE`) no tienen registro documentado y no son
descriptores.

Por qué cada efecto, donde no es obvio:

- `INPUT_CHn` y `MULTI_INPUT_CH` son `SALIDA` porque con `/LDAC` bajo los
  registros de entrada son transparentes: escribir uno cambia el DAC en el
  momento (p28). La librería no sabe en qué nivel está el pin.
- `REFERENCE_CONTROL_0` es `SALIDA` porque con `SEL` = 1 el pin `VREF` pasa a
  ser salida (p50), y todas las salidas cambian con la referencia.
- `MUX_OUT_SELECT` es `SALIDA` porque maneja el pin `MUX_OUT` (±9 mA, p6) y
  porque monitorear un canal pone un glitch de hasta 1,3 mV en las salidas
  VDAC (tabla 3, nota 4, p7–p8).
- `DAC_CHn` es `VIVO` porque el pin `/LDAC` lo cambia sin una escritura
  (p28).
- `MUX_OUT_GROUP_SELECT` es `SALIDA` porque la tabla 37 dice que elige qué
  chip manda su salida a `MUX_OUT` (p50; D13).
- `HW_LDAC_EN_0`, `SW_LDAC_EN_0`, `MULTI_DAC_SEL_0` y `MULTI_INPUT_SEL_0` no
  cambian ninguna salida por sí solos: eligen a qué canales se aplica otra
  escritura o el pin `/LDAC`. Que
  habilitar un canal en `HW_LDAC_EN_0` con `/LDAC` ya bajo no lo actualice no
  está escrito (P7).

---

## 4. Detalle de bits

### `0x00` `INTERFACE_CONFIG_A` (p42). R/W, reset `0x10`

| Bits | Campo | Descripción |
|---|---|---|
| 7 | `SW_RESET` | Primero de los dos bits de reset por software. Los dos en 1 en la misma escritura resetean el chip; todos los registros salvo este vuelven a su valor de reset |
| 6 | reservado | R |
| 5 | `ADDR_ASCENSION` | 0: la dirección baja en streaming (por defecto); 1: sube |
| 4 | `SDO_ENABLE` | 0: `SDO` deshabilitado; 1: habilitado (por defecto, 4 hilos) |
| 3:1 | reservado | R |
| 0 | `RESET_SW` | Segundo bit de reset (ver b7) |

Qué hace el chip con `SDO_ENABLE` = 0 (¿3 hilos? ¿`SDI` bidireccional?) no
está descrito (P10). Con `SDO` deshabilitado la librería no puede leer. Si
los bits de reset vuelven solos a 0 no está escrito (P5).

### `0x01` `INTERFACE_CONFIG_B` (p42–p43). R/W, reset `0x00`

| Bits | Campo | Descripción |
|---|---|---|
| 7 | `SINGLE_INST` | 0: streaming (por defecto); 1: instrucción simple |
| 6:4 | reservado | R |
| 3 | `SHORT_INSTRUCTION` | 0: dirección de 15 bits; 1: de 7 bits. **R** (D1) |
| 2:0 | reservado | R |

### `0x02` `DEVICE_CONFIG` (p43). R, reset `0x00`

b[1:0] `OPERATING_MODES`, "Operating Modes. Read only." Sin valores
descritos (P6). b[7:2] reservados.

### `0x03`–`0x06`, `0x0B`–`0x0D`: identificación

Sección 1.

### `0x0A` `SCRATCH_PAD` (p45). R/W, reset `0x00`

b[7:0] `SCRATCH_VALUE`: "Software can write to and read from this location
without any device side effects." **El único registro escribible sin
efecto**: es el que usa el paso con acuerdo de la prueba en placa.

### `0x0E` `STREAM_MODE` (p46). R/W, reset `0x00`

b[7:0] `LOOP_COUNT`: bytes por vuelta en streaming, hasta 255; 0 sin bucle.
Vuelve a 0 al subir `/CS` salvo con `KEEP_STREAM_LENGTH_VAL` = 1 (p34).

### `0x0F` `TRANSFER_CONFIG` (p46). R/W, reset `0x00`

b2 `KEEP_STREAM_LENGTH_VAL`: con 1, `LOOP_COUNT` no vuelve a 0 al subir
`/CS`. b[7:3] y b[1:0] reservados.

### `0x10` `INTERFACE_CONFIG_C` (p47). R/W, reset `0x23`

| Bits | Campo | Descripción |
|---|---|---|
| 7:6 | `CRC_ENABLE` | 0: CRC apagado; 1 (`01`): prendido, solo si `CRC_ENABLEB` lleva el valor invertido en la misma escritura |
| 5 | `STRICT_REGISTER_ACCESS` | 1, R: los registros de 2 bytes se acceden enteros |
| 4 | reservado | R |
| 3:2 | `ACTIVE_INTERFACE_MODE` | R. "0:" sin texto: valores no descritos (P6) |
| 1:0 | `CRC_ENABLEB` | El inverso de `CRC_ENABLE` (`11` en reset) |

### `0x11` `INTERFACE_STATUS_A` (p47–p48). R/W, reset `0x00`

Banderas: en 1 indican la condición; se borran escribiendo 1 (p36, p47).

| Bits | Campo | Acceso | Descripción |
|---|---|---|---|
| 7 | `NOT_READY_ERR` | R/W1C | Trama antes de terminar la inicialización (p37). "not an error": se puede sondear (p36) |
| 6:5 | reservado | R | |
| 4 | `CLOCK_COUNT_ERR` | **R/W** (D2) | Cantidad de flancos que no es múltiplo de 8 |
| 3 | `CRC_ERR` | R/W1C | CRC faltante o malo; para borrarla hace falta un CRC correcto |
| 2 | reservado | R | |
| 1 | `REGISTER_PARTIAL_ACCESS_ERR` | R/W1C | Registro de 2 bytes a medias |
| 0 | reservado | R | |

### `0x20`, `0x21` `OUTPUT_OPERATING_MODE_0/1` (p48–p49). R/W, reset `0xFF`

Dos bits por canal: `MODE_CH_3` b[7:6], `MODE_CH_2` b[5:4], `MODE_CH_1`
b[3:2], `MODE_CH_0` b[1:0] en `0x20`; los canales 7 a 4 igual en `0x21`.

| `MODE_CH_n` | Salida |
|---|---|
| `00` | Canal habilitado (operación normal) |
| `01`, `10`, `11` | Apagado: alta impedancia como IDAC; 15 kΩ a GND como VDAC |

(Tablas 9, 33 y 34, p25, p48–p49.) La figura 56 usa `01` para apagar.

### `0x2A` `OUTPUT_CONTROL_0` (p49–p50). R/W, reset `0x00`

b2 `RANGE`: 0, VDAC de 0 a `VREF`; 1, VDAC de 0 a 2 × `VREF`. En los dos, IDAC
de 0 a 50 mA. **Uno solo para los ocho canales** (p24). b[7:3] y b[1:0]
reservados.

### `0x3C` `REFERENCE_CONTROL_0` (p50). R/W, reset `0x00`

b0 `SEL`: 0, el pin `VREF` es entrada y hace falta una referencia externa
(por defecto); 1, referencia interna de 2,5 V, que además sale por `VREF`.
b[7:1] reservados.

### `0x92` `MUX_OUT_GROUP_SELECT` (p50). R/W, reset `0x00`

b[1:0] `GROUP_SEL`. El registro "Selects which die's multiplexer will be
used" y el campo "controls which device sends output to Mux Out", con
`00`–`11` = el chip de dirección 0–3 (tabla 37, p50). La sección del
multiplexor dice otra cosa: un chip ignora una escritura de `MUX_OUT_SELECT`
si su `GROUP_SEL` no es su propia dirección (p26) (D13). Con el valor de
reset (0), según p26 solo el chip 0 acepta cambiar su multiplexor
(*deducción*). Por qué hace falta si cada trama ya va a un solo chip: no está
explicado (P4).

### `0x93` `MUX_OUT_SELECT` (p51). R/W, reset `0x00`

b[4:0] `SEL`, tabla 10 (p25–p26). b[7:5] reservados. Un valor fuera de la
tabla se ignora.

| `SEL` | `MUX_OUT` |
|---|---|
| 0 | Apagado (por defecto) |
| 1 + 3·n | Tensión del canal n (n = 0 a 7) |
| 2 + 3·n | Corriente del canal n, por `RSENSE` |
| 3 + 3·n | `PVDD0` (canales 0–3) o `PVDD1` (4–7) |
| 25 (`0x19`) | Temperatura del chip |
| 26 (`0x1A`) | `AGND` |

### `0xC2` `STATUS_CONTROL_0` (p51–p52). R/W, reset `0x04`

| Bits | Campo | Descripción |
|---|---|---|
| 7:4 | reservado | R |
| 3 | `UPDATE_ERR` | R/W1C. Una actualización de `DAC_CHn` a menos de 640 ns de la anterior |
| 2 | `RESET_WARNING` | R/W1C. Hubo un reset (1 después del encendido) |
| 1 | `INTERFACE_ERR` | R/W1C. Hay una bandera en 1 en `INTERFACE_STATUS_A` |
| 0 | reservado | R |

### `0xD0` `HW_LDAC_EN_0`, `0xD1` `SW_LDAC_EN_0` (p52–p54). R/W, reset `0xFF`

Un bit por canal (b n = canal n): 1, el canal toma su registro de entrada con
el pin `/LDAC` (`HLD_EN_CH_n`) o con el LDAC por software (`SLD_EN_CH_n`).

### `0xD2`–`0xE1` `DAC_CH0`–`DAC_CH7` (p54). R/W, 2 bytes, reset `0x0000`

`DAC_VAL[15:0]`: el código de la salida. Escribirlo actualiza la salida en el
momento, sin LDAC, y no toca el registro de entrada (p28).

### `0xE2` `MULTI_DAC_CH` (p54–p55). R/W, 2 bytes, reset `0x0000`

Escribirlo escribe el mismo valor en cada `DAC_CHn` elegido en
`MULTI_DAC_SEL_0`. Leído, da el último valor escrito.

### `0xE4` `MULTI_DAC_SEL_0` (p55–p56). R/W, reset `0xFF`

Un bit por canal: qué `DAC_CHn` escribe `MULTI_DAC_CH`.

### `0xE5` `SW_LDAC_TRIG_A`, `0xE9` `SW_LDAC_TRIG_B` (p56, p57–p58). W, reset `0x00`

b7 `SLD_TRIG_A` / `SLD_TRIG_B`: escribir 1 copia `INPUT_CHn` a `DAC_CHn` en
los canales de `SW_LDAC_EN_0`; escribir 0 no hace nada. b[6:0] reservados.
Los dos son iguales ("a copy of", p56, p57); hay dos para que uno quede
pegado a cada bloque de streaming (`0xE5` junto a `MULTI_INPUT_CH`,
figura 65; *deducción*).

### `0xE6` `MULTI_INPUT_CH` (p56). R/W, 2 bytes, reset `0x0000`

Como `MULTI_DAC_CH`, para los `INPUT_CHn` elegidos en `MULTI_INPUT_SEL_0`.

### `0xE8` `MULTI_INPUT_SEL_0` (p56–p57). R/W, reset `0xFF`

Un bit por canal: qué `INPUT_CHn` escribe `MULTI_INPUT_CH` (D9).

### `0xEA`–`0xF9` `INPUT_CH0`–`INPUT_CH7` (p58). R/W, 2 bytes, reset `0x0000`

`INPUT_VAL[15:0]`: el código en espera. No cambia la salida hasta un LDAC
(salvo `/LDAC` bajo, sección 6).

### `0xFF` `CHN_VMODE_EN` (p58–p59). R/W, reset `0x00`

Un bit por canal: 0, IDAC; 1, VDAC.

---

## 5. Salidas, referencia y monitor

### Ecuaciones (p24)

- **IDAC**: `I_OUT = D / 2^N × 50 mA` (ecuación 2), `N` = 16. Código
  `0xFFFF` = 49,9992 mA (*cálculo*). Ver D4 sobre el fondo de escala.
- **VDAC**: `V_OUT = VREF × D / 2^N × G` (ecuación 3), `G` = 1 con
  `RANGE` = 0 y 2 con `RANGE` = 1. Con `VREF` = 2,5 V: código `0x8000` =
  1,25 V (G = 1) o 2,5 V (G = 2); `0xFFFF` = 2,499962 V o 4,999924 V
  (*cálculo*).
- Codificación binaria directa (p24).
- La salida VDAC no pasa de un poco menos que `PVDD` (p24): con `PVDD` debajo
  del rango, el código de fondo de escala no se alcanza.
- VDAC: entrega 50 mA y absorbe 10 mA (p4, p24); cabecera 70 mV (p1, D11).
  IDAC: hasta 50 mA con 250 mV de caída máxima (p5).
- `PVDD0` alimenta `OUT0`–`OUT3`; `PVDD1`, `OUT4`–`OUT7` (p24).

### Referencia (p25, p50)

Por defecto **externa**: el pin `VREF` es entrada y hace falta una
referencia. Con `SEL` = 1, interna de 2,5 V (2,4925 a 2,5075 V, p5), que sale
por `VREF` y entrega hasta 5 mA (p25) o 7 mA (p5) (D8). El datasheet pide
que una referencia externa no supere `AVDD` durante el encendido (p25).

### Multiplexor (p25–p26)

27 entradas (tabla 10), apagado por defecto. Fondo de escala de `MUX_OUT`
(tabla 11): corriente y `PVDD`, `PVDD`; tensión, `VREF` o 2 × `VREF` (D7);
temperatura, 0,61 V a 125 °C.

- Tensión de un canal: `V = MUX_OUT` con `RANGE` = 0, `V = 2 × MUX_OUT` con
  `RANGE` = 1 (ecuaciones 4 y 5).
- Corriente de un canal: `I = (PVDD − MUX_OUT) / RSENSE`, `RSENSE` =
  1,84 Ω ± 10 % (ecuación 6).
- Temperatura: `T = (MUX_OUT − 0,434 V) / 1,774 mV/°C + 25 °C` (ecuación 7).
- `PVDD`: `V = MUX_OUT` (ecuación 8).
- `MUX_OUT` tiene ±9 mA de salida, 0,54 Ω, 50 mV de error y hasta 10 nF de
  carga (p6).

La librería convierte temperatura y corriente (`monitor_to_celsius`,
`monitor_to_milliamps`); la tensión de `MUX_OUT` la mide la aplicación con
su propio ADC.

---

## 6. Secuencias con efecto físico

### Registro de entrada y registro del DAC (p28)

Cada canal tiene un registro de entrada (`INPUT_CHn`) y uno del DAC
(`DAC_CHn`). **La salida sigue a `DAC_CHn`.**

| Escritura | Cuándo cambia la salida | Ref |
|---|---|---|
| `DAC_CHn` | Enseguida: la transición empieza ~1,06 µs (VDAC) o ~2,41 µs (IDAC) después del último flanco de la trama (`t_OUT_SYNC`) | p9, p28 |
| `MULTI_DAC_CH` | Enseguida, en los canales de `MULTI_DAC_SEL_0` | p28, p30, p55 |
| `INPUT_CHn`, `MULTI_INPUT_CH` | Con el próximo LDAC (pin o software) de los canales habilitados. **Con `/LDAC` bajo durante la escritura, enseguida** (transparente) | p28 |
| `SW_LDAC_TRIG_A/B` = `0x80` | Los canales de `SW_LDAC_EN_0` toman su `INPUT_CHn` | p28, p56 |
| Flanco de bajada de `/LDAC` | Los canales de `HW_LDAC_EN_0` toman su `INPUT_CHn` | p28 |

- Escribir `DAC_CHn` no cambia `INPUT_CHn` (p28).
- Entre dos actualizaciones del DAC, al menos 640 ns (`t_L2`, `t_L3`); si no,
  `UPDATE_ERR` (p9, p28, p52).
- Un canal apagado acepta escrituras en sus registros, que no llegan al pin
  hasta encenderlo (p25; con una salvedad confusa, P8).
- Las seis "opciones" de actualización (p29–p31, figuras 58–65) combinan
  esto: inmediata con `DAC_CHn` o `MULTI_DAC_CH`; controlada con
  `INPUT_CHn`/`MULTI_INPUT_CH` y LDAC por pin o por software. Las figuras
  tienen erratas (D10).

### Tipo y encendido de un canal (p24–p25, figura 56)

Estados: VDAC encendido (`VMODE_EN` = 1, `MODE` = `00`), IDAC encendido
(`VMODE_EN` = 0, `MODE` = `00`), VDAC apagado (15 kΩ a GND), IDAC apagado
(alta impedancia). Transiciones de la figura 56:

| De → a | Condición |
|---|---|
| VDAC encendido ↔ IDAC encendido | `DAC_CHn` en 0 antes de cambiar |
| IDAC encendido ↔ IDAC apagado | `DAC_CHn` en 0 antes de cambiar |
| VDAC encendido ↔ VDAC apagado | Cualquier código |
| VDAC apagado ↔ IDAC apagado | Cualquier código |
| Diagonales (VDAC encendido ↔ IDAC apagado, IDAC encendido ↔ VDAC apagado) | No recomendadas |

El texto pide `DAC_CHn` = 0 antes de **toda** transición entre IDAC y VDAC
(p24), y la figura lo pide solo con el canal encendido (D5).

*Deducción*, secuencia para encender un canal como VDAC desde el reset
(apagado, IDAC, código 0): con el canal apagado, `VMODE_EN` = 1 (apagado
IDAC → apagado VDAC, cualquier código); rango y referencia; el código en
`DAC_CHn`; `MODE_CH_n` = `00` (apagado VDAC → encendido VDAC, cualquier
código). Para un IDAC: el código con el canal apagado y después `00`; la
figura pide código 0 en IDAC apagado ↔ encendido, así que el código se
escribiría después de encender (*deducción*). La librería no impone ningún
orden: cada `set_` escribe lo suyo.

### Tiempos de encendido y asentamiento (p5, p6–p7)

Salir de apagado: 4,5 µs (VDAC) y 4 µs (IDAC) típicos. Asentamiento de ¼ a ¾
de escala: 7 µs (VDAC) y 17,5 µs (IDAC).

### Disipación (p38–p39)

La disipación viene sobre todo de los canales IDAC: `(PVDD − V_OUT) × I`
por canal. El ejemplo del datasheet: 50 mA, `PVDD` 1,71 V, 25 Ω, 23 mW. Con
`PVDD` = 5 V y la carga en corto, 250 mW por canal (*cálculo*); `θ_JA` =
51,8 °C/W (p11).

---

## 7. Encendido y reset

| Mecanismo | Qué hace | Ref |
|---|---|---|
| Encendido (POR, `AVDD` cruza ~2,5 V) | Todos los registros a su reset. Salidas apagadas hasta que se cambie su modo | p37 |
| Pin `/RESET` bajo | Estado de POR; mientras está bajo, ignora tramas y `/LDAC`, `SDO` en alta impedancia. Al subir, inicializa y todos los registros a su reset | p37 |
| Reset por software (`SW_RESET` y `RESET_SW` en una escritura) | POR e inicialización; todos los registros a su reset **salvo `INTERFACE_CONFIG_A`** | p37, p42 |

Después de cualquiera, 167 µs antes de la próxima trama (`t_SPI_RDY`).
`/RESET` de al menos 160 ns; la salida empieza a caer 3,6 µs después del
flanco (p9). Sin restricciones de secuencia de alimentación (p38).

**Estado de cada canal después de un reset**: IDAC (`CHN_VMODE_EN` = 0),
apagado en alta impedancia (`MODE_CH_n` = `11`), `DAC_CHn` = `INPUT_CHn` =
0, rango 0 a `VREF`, referencia **externa**, multiplexor apagado, LDAC por pin
y por software habilitados en los ocho canales, `MULTI_*_SEL` en `0xFF`
(tabla 17, p24–p25). `RESET_WARNING` = 1.

---

## 8. Lo que usa la librería

| Función | Tramas |
|---|---|
| `init` | `R(0x03)`, `R(0x04)`, `R(0x05)`, `R(0x06)`, `R(0x0C)`, `R(0x0D)` |
| `read_reg`, `write_reg` de 1 byte | `R(rr)` o `W(rr)` |
| `read_reg`, `write_reg` de 2 bytes | `R(0x00)`, después `R2(rr)` o `W2(rr)` en el orden leído |
| `update_reg` | Igual que `read_reg` y después la escritura, todo con el handle tomado |
| `read_status` | `R(0x11)`, `R(0xC2)` |
| `get_output_type` / `set_output_type` | `R(0xFF)` / `R(0xFF)`, `W(0xFF)` |
| `get_output_enable` / `set_output_enable` | `R(0x20 o 0x21)` / `R`, `W` del mismo |
| `get_vdac_range` / `set_vdac_range` | `R(0x2A)` / `W(0x2A)` |
| `get_reference` / `set_reference` | `R(0x3C)` / `W(0x3C)` |
| `get_dac_code` / `set_dac_code` | `R(0x00)`, `R2(0xD2 + 2n)` / `R(0x00)`, `W2(0xD2 + 2n)` |
| `get_input_code` / `set_input_code` | `R(0x00)`, `R2(0xEA + 2n)` / `R(0x00)`, `W2(0xEA + 2n)` |
| `load_dac` | `W(0xE5)` con `0x80` |
| `get_dac_volts` / `set_dac_volts` | `R(0x2A)` y lo de `get_dac_code` / `set_dac_code` |
| `get_dac_milliamps` / `set_dac_milliamps` | Lo de `get_dac_code` / `set_dac_code` |
| `get_monitor` / `set_monitor` | `R(0x93)` / `W(0x92)` con la dirección del chip, `W(0x93)` |
| `reset` | `R(0x00)`; si la lectura es válida (sección 2), `W(0x00)` con b7 y b0 en 1 y b5, b4 como se leyeron |

(`R(rr)` = trama de lectura de un byte; `R2(rr)` = de dos bytes.) Cada
secuencia, con el handle tomado. Antes de `R2` o `W2`, la lectura de
`INTERFACE_CONFIG_A` se valida (sección 2): si no es válida, `-EIO` y la
trama de dos bytes no sale.

---

## 9. Contradicciones del datasheet

- **D1.** Instrucción de 7 bits: el texto dice que se habilita con
  `SHORT_INSTRUCTION` (p32) y la figura 67 dibuja una lectura con 7 bits de
  dirección; la tabla 19 y la figura 78 dan `SHORT_INSTRUCTION` como **solo
  lectura** (p42–p43). Además, 7 bits no alcanzan para los registros de
  `0x80` en adelante ni para la dirección del chip. La librería usa siempre
  15 bits.
- **D2.** `CLOCK_COUNT_ERR` figura como **R/W** (tabla 32, figura 91,
  p47–p48), y las demás banderas como R/W1C; el texto dice que todas las
  banderas de `INTERFACE_STATUS_A` se borran escribiendo 1 (p36, p40). La
  librería no escribe ese registro por su cuenta; lo marca `CLEARS`.
- **D3.** `PRODUCT_ID` = `0x0008` es igual a `CHIP_TYPE` y se describe como
  "Device Chip Type/Family" (p44), con un solo valor para el AD5710R y el
  AD5711R. Las tablas 22 y 23 se cambiaron en la Rev. B, la que agregó el
  AD5711R (historia de revisiones, p3). El datasheet no da un identificador propio de cada modelo. Medir
  (M1).
- **D4.** Fondo de escala del IDAC: la ecuación 2 da 50 mA × D / 2^N (p24) y
  la tabla 35 "0A to 50mA" (p49–p50); la tabla 2 da el error de ganancia con
  "FSR = 52mA nominal" y el rango de salida "0 to >50 mA" (p5). La misma
  tabla da un error de ganancia típico de 5,5 % del FSR (p5), del orden de
  la diferencia entre 50 y 52 mA (4 %). La librería usa la ecuación 2.
- **D5.** Cambio IDAC ↔ VDAC: el texto pide `DAC_CHn` = 0 antes de toda
  transición (p24); la figura 56 permite cambiar el tipo de un canal apagado
  con cualquier código (p25).
- **D6.** Temperatura: la tabla 11 da 0,61 V a 125 °C (p26); la ecuación 7
  con 0,61 V da 124,2 °C. La librería usa la ecuación 7.
- **D7.** Fondo de escala del monitor de tensión: la tabla 11 da "VREF or
  2 × VREF" (p26), y el texto dice que `VREF` en `MUX_OUT` representa el
  fondo de escala del canal "regardless of the ... range" (p26), que es lo
  que da la ecuación 5 (`V = 2 × MUX_OUT`).
- **D8.** Corriente de la referencia interna: "up to +5mA" (p25) y "+7 mA,
  AVDD ≥ 3V" (tabla 2, p5).
- **D9.** Erratas de nombres y descripciones de registros: `SW_LDAC_TRIG_B`
  "identified by SW_LDAC_EN_0, SW_LDAC_EN_1, SW_LDAC_EN_2, and
  SW_LDAC_EN_3" (p57), y solo existe `SW_LDAC_EN_0`; los bits de
  `MULTI_INPUT_SEL_0` dicen "write operation on MULTI_DAC_CH does not affect
  INPUT_CHn" y el bit 0 nombra `MULTI_INPUT_SEL_CH0` en vez de `INPUT_CH0`
  (p57); la figura 103 dice `MUTLI_DAC_SEL_0` (p55); el texto de p28 nombra
  `MULTI_DAC_INPUT_SEL_0`, que no existe (es `MULTI_DAC_SEL_0`).
- **D10.** Erratas de las figuras de actualización (p29–p31): la opción 3
  pone `SW_LDAC_En_0[HLD_EN_CH_x]` (el campo es `SLD_EN_CH_x`); la opción 4
  dibuja `Multi_Input_Sel_0 [MI_SEL_CH_x]` y el texto usa `MULTI_DAC_SEL_0`;
  la figura 61 rotula `HW_LDAC_En_0` como "(SW_En_Ch7:SW_En_Ch0)"; las
  figuras 64 y 65 dicen "Address Ascending" con los datos en orden
  descendente (`0xE8`, `0xE7`, `0xE6`); la opción 6 se describe como
  "immediate" y es una actualización controlada por LDAC (p31).
- **D11.** Tabla 2 (p5): la cabecera del VDAC aparece con Min 70 y Typ 50
  mV, y el pie con Min 250 y Typ 120 mV: el mínimo mayor que el típico. Las
  características dicen "70mV max headroom" (p1): la columna sería Max.
- **D12.** Conexión a un microprocesador (p38): "a data input signal (MISO),
  a data output signal (MOSI)", al revés de la figura 76 (`MOSI` a `SDI`).
- **D13.** `MUX_OUT_GROUP_SELECT`: la tabla 37 y el encabezado del registro
  dicen que elige qué chip manda su salida a `MUX_OUT` (p50); la sección del
  multiplexor dice que un chip ignora `MUX_OUT_SELECT` si su `GROUP_SEL` no
  es su dirección (p26), sin hablar de qué chip maneja el pin. La librería lo
  trata como `SALIDA` (`EFFECT`, `DANGER`) y en `set_monitor` escribe la
  dirección del propio chip, que es lo que piden las dos lecturas.
- **D14.** La figura 66 (p32) rotula la instrucción `R/W`, `ADDR15` …
  `ADDR0` (17 bits) bajo "INSTRUCTION PHASE: 16 BITS"; el texto (p32) y la
  figura 2 (p9) dan `R/W` y `A14` … `A0`. Sin efecto en la librería: 16 bits
  con la dirección de 15.

---

## 10. Dudas del chip

- **P1.** Qué hace el chip con `A[11:8]` distinto de 0, y con `A14` = 1
  (tabla 13 solo lista `A14` = 0). La librería manda 0 en los dos.
- **P2.** Con el CRC prendido, una lectura también tiene que llevar su byte
  de CRC desde el host ("For register reads, the host must also send the
  correct CRC byte that is checked by the DAC", p36), y si falta queda
  `CRC_ERR` (p36). Lo que queda abierto: si el dato igual sale por `SDO`.
- **P3.** Qué da leer un registro de solo escritura (`SW_LDAC_TRIG_A/B`) o
  una dirección sin registro. La librería no lo hace.
- **P4.** Para qué sirve `MUX_OUT_GROUP_SELECT` si cada trama ya va a un
  solo chip (p26, p35), y qué hace de verdad: p50 dice que elige qué chip
  manda su salida a `MUX_OUT` ("controls which device sends output to Mux
  Out"), p26 que filtra las escrituras de `MUX_OUT_SELECT` (D13). ¿Con los
  `MUX_OUT` de varios chips unidos, decide cuál maneja el pin? ¿Las escrituras llegan a todos los chips del mismo
  `/CS`? La librería escribe `GROUP_SEL` con la dirección del chip antes de
  `MUX_OUT_SELECT`, que es correcto en cualquier caso.
- **P5.** Si `SW_RESET` y `RESET_SW` vuelven solos a 0 después del reset
  (`INTERFACE_CONFIG_A` conserva su valor, p37).
- **P6.** Valores de `DEVICE_CONFIG.OPERATING_MODES` y de
  `INTERFACE_CONFIG_C.ACTIVE_INTERFACE_MODE`: no descritos.
- **P7.** `/LDAC` es "falling edge sensitive" pero con el pin bajo los
  registros de entrada son transparentes (p28): ¿habilitar un canal en
  `HW_LDAC_EN_0` con el pin ya bajo lo actualiza? ¿Y una escritura de
  `MULTI_INPUT_CH`?
- **P8.** "The input or DAC registers can still be updated but do not
  reflect on the DAC output pins, except during switching between DAC output
  modes" (p25): qué pasa al cambiar el tipo de un canal apagado.
- **P9.** Semilla del CRC en las fases de datos siguientes del streaming
  (tabla 14, p37): "the LSB of the register address".
- **P10.** Qué hace el chip con `SDO_ENABLE` = 0.

---

## 11. Qué conviene medir en la placa

Todo con lecturas, salvo donde se dice. Con el firmware detenido.

- **M1.** Los registros de identificación (`0x03`–`0x06`, `0x0B`–`0x0D`):
  ¿`PRODUCT_ID` = `0x0008` (D3)? ¿`CHIP_GRADE` y `SPI_REVISION`? Si hay un
  AD5711R a mano, si su `PRODUCT_ID` es distinto.
- **M2.** El estado de la interfaz como la deja el firmware:
  `INTERFACE_CONFIG_A/B/C`, `STREAM_MODE`, `TRANSFER_CONFIG`. ¿Descendente,
  streaming, sin CRC?
- **M3.** Las banderas (`INTERFACE_STATUS_A`, `STATUS_CONTROL_0`) al empezar
  y al terminar la prueba: si las lecturas de la librería dejan alguna en 1
  (una trama mal formada lo haría).
- **M4.** Que el controlador del nodo sostiene `/CS` bajo durante las 3 o 4
  palabras de 8 bits de una trama, en modo 0 (`bus/spi/LEEME.md`, sección
  «Los dos controladores»). Si no, las lecturas dan basura o `init` da
  `-ENODEV`.
- **M5.** La configuración de cada canal que dejó el firmware: tipo,
  encendido, rango, referencia, códigos de `DAC_CHn` e `INPUT_CHn`, máscaras
  de LDAC, multiplexor.
- **M6.** `DEVICE_CONFIG` (P6): su valor y si cambia.
- **M7.** (Con acuerdo) `SCRATCH_PAD`: escribir, releer y restaurar. Es la
  primera escritura al chip y confirma el armado de una escritura de un byte.
- **M8.** (Fuera de esta guía: cambia salidas) que la salida de un canal
  coincide con las ecuaciones 2 y 3, el fondo de escala del IDAC (D4) y la
  temperatura del monitor (D6), con una carga conocida y un instrumento.
- **M9.** Qué devuelve una lectura de `SW_LDAC_TRIG_A` (P3), con una trama
  armada a mano: la librería no lo lee. Sirve para saber qué hace el
  leer-modificar-escribir de los drivers de Analog Devices (sección 12).
- **M10.** (Con acuerdo: cambia `MUX_OUT`) que la entrada 3 + 3·n del
  multiplexor da `PVDD` (tabla 10), y no una corriente (sección 12).

---

## 12. Comparación con los drivers de Analog Devices

Se consultaron como referencia, sin copiar código, el driver no-OS de Analog
Devices (`analogdevicesinc/no-OS`, `drivers/dac/ad5710r`, licencia
BSD-3-Clause) y el de Linux de ADI (`drivers/iio/dac/ad3530r.c`, que cubre
el AD5710R y el AD5711R). Lo que sigue son afirmaciones sobre ese código, no
sobre el chip.

- **Identidad (D3, M1).** no-OS exige `PRODUCT_ID` = `0x0008` para el
  AD5710R (un commit de noviembre de 2025 lo cambió desde `0x00`). El de
  Linux no lee la identidad: elige AD5710R o AD5711R por el `compatible` del
  device tree. Ninguno distingue los dos modelos leyendo el chip. Si algún
  día esta librería soporta el AD5711R, se elige por parámetro.
- **Fondo de escala del IDAC (D4).** El de Linux usa 50 mA, como esta
  librería.
- **Dirección del chip.** no-OS la recibe al inicializar (`dev_addr`) y la
  pone en cada trama, en los mismos bits que esta librería; de ahí viene que
  `init` reciba la dirección. El de Linux no soporta direcciones distintas
  de 0.
- **Orden de bytes de los registros de 2 bytes.** Coincide. no-OS guarda una
  copia de `ADDR_ASCENSION` en vez de leer `INTERFACE_CONFIG_A`; esta
  librería lo lee y lo valida a propósito, porque un reset por software
  conserva ese registro (sección 7).
- **`MUX_OUT_GROUP_SELECT` (D13, P4).** no-OS no lo define ni lo escribe.
  Esta librería lo escribe con la dirección del chip antes de
  `MUX_OUT_SELECT`, que es correcto con las dos lecturas del datasheet.
- **LDAC por software (P3).** Los dos drivers de ADI hacen
  leer-modificar-escribir sobre `SW_LDAC_TRIG_A/B`, que el datasheet da como
  de solo escritura. Esta librería escribe sin leer (M9).
- **Apagado de un canal.** no-OS escribe `11` y el de Linux `01`; el
  datasheet los da como equivalentes. Esta librería escribe `01`.
- **CRC.** no-OS usa polinomio `0x07` y semilla `0xA5`, y al escribir espera
  que el chip devuelva el CRC del dato escrito; la tabla 14 del datasheet
  dice que ese CRC se calcula con dato `0x00`. Si se agrega CRC, medirlo
  antes.
- **`init`.** Los dos drivers de ADI resetean y configuran el chip al
  inicializar. El `init` de esta librería solo lee, a propósito.
- **Nombres del multiplexor.** El enum de no-OS llama "source/sink mode" a
  las entradas que la tabla 10 del datasheet da como corriente por `RSENSE`
  y `PVDD`. Esta librería sigue la tabla 10 (M10).

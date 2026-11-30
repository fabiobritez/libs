# AD5593R: tabla de registros

Tabla de registros del AD5593R (8 pines configurables como ADC, DAC o GPIO,
con interfaz I2C) sacada del datasheet, como paso previo a la librería
`ad5593r`. No es código: es la referencia contra la que se escribe y se revisa
la librería.

Este chip **no es un mapa de registros simple**: cada transacción empieza con
un byte puntero cuyo nibble alto elige un modo (configurar, escribir un DAC,
leer el ADC, leer un DAC, leer los GPIO, leer un registro). Los registros de
configuración se escriben con un puntero y se leen con **otro**. Leer el ADC
arranca una conversión. La sección 2 explica el protocolo, y la sección 9
discute qué entra en el contrato de dispositivos y qué no.

En la placa de referencia hay tres AD5593R en la misma dirección, separados por
el pin `A0`, que maneja la FPGA (`ideas.md` §5). Configurar mal un pin pone a
manejar una línea que quizás no debería manejarse: la sección 7 junta todo lo
que tiene efecto eléctrico.

## Fuentes y convenciones

- Datasheet de Analog Devices, **Rev. H** (8/2023; historial de revisiones,
  p2), 47 páginas: `ad5593r.pdf` del repositorio de datasheets, y su
  conversión a texto `output/ad5593r/ad5593r.llm.md`. Se leyó la conversión
  entera y se comparó con el PDF (`pdftotext -layout` y las figuras
  renderizadas) en: interfaz serie y figuras de tiempo (p20–p25, figuras 36 a
  42), mapa de registros (p28–p29), sensor de temperatura (p19), función de
  reset (p19, p26) y los histogramas del ADC (p9). En esas páginas la
  conversión coincide con el PDF; las figuras de tiempo son imágenes y se
  leyeron del PDF. Las fórmulas de temperatura de p19 se toman del PDF
  renderizado, que trae los paréntesis (la conversión a texto también los
  conserva; `pdftotext -layout` los pierde). **Cuando no coinciden, vale el
  PDF.**
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie («Rev. H | NN of 47»).
- Lo que no está en el datasheet se marca **«no especificado»**. Se separa lo
  que dice el datasheet (con cita o página) de lo que es *deducción* (una
  cuenta o una inferencia a partir del texto) y de lo que es *recomendación*
  (una propuesta para la librería).
- Una sola referencia externa al datasheet: el driver de Linux
  `drivers/iio/dac/ad5593r.c` (y `ad5592r-base.c`), consultado como ejemplo
  de cómo arma las transacciones un driver existente. Se cita como «Linux»,
  nunca como dato del chip.
- Nombres de registros y bits en inglés, como en el datasheet (tabla 10,
  p28–p29). Direcciones I2C de 7 bits. Punteros en hexadecimal (`0x7B`) o en
  binario como el datasheet (`0b01111011`).
- Canales: el datasheet llama a los pines `I/O0` a `I/O7`. En todo registro de
  bits por pin, **el bit n es el pin `I/On`** (sección 5). «Canal n» en este
  documento = `I/On`.
- Palabras de 16 bits: **siempre MSB primero en el bus** (sección 2). El valor
  `raw` de este documento es el número tal como lo escribe el datasheet,
  `MSB << 8 | LSB`.

---

## 1. Identificación y direcciones

### Dirección

«The AD5593R has a 7-bit slave address; its six MSBs are set to 001000. The
LSB is set by the state of the A0 address pin» (p20). El pin `A0` es «Address
Input. Sets the LSB of the 7-bit slave address» (p8, tabla 7).

| `A0` | Dirección (7 bits) | 8 bits (W / R) |
|---|---|---|
| 0 | **`0x10`** | `0x20` / `0x21` |
| 1 | **`0x11`** | `0x22` / `0x23` |

- No hay otra dirección, ni dirección global: «Support is not provided for
  10-bit addressing and general call addressing» (p20).
- `A0` **no se muestrea al encender**: el datasheet prevé cambiarlo en
  marcha. «The facility to change the logic level of the A0 pin before a read
  or write operation allows the user to incorporate multiple AD5593R devices
  on one bus» (p20). Cuánto tiempo antes del START tiene que estar estable `A0`:
  **no especificado** (la tabla 3 de tiempos, p6, no lo incluye). Qué pasa si
  `A0` cambia en medio de una transacción: no especificado.
- **Placa de referencia** (`ideas.md` §5): tres AD5593R «en `0x10`, separados
  por un pin `A0` que maneja la FPGA». *Deducción*: con un solo bit de
  dirección, en cada momento cada chip está en `0x10` o en `0x11`. Si el chip
  elegido queda en `0x10`, los otros dos quedan **juntos en `0x11`** (o al
  revés). Dos chips en la misma dirección contestan a la vez: una escritura
  llega a los dos y una lectura devuelve el AND cableado de los dos. Ver P1 y
  la sección 7.5: hay una dirección del bus que **no se debe tocar**, y cuál
  es depende de cómo maneje la FPGA los tres `A0`.
- `0x10` y `0x11` no chocan con ningún otro chip de la tabla de `ideas.md` §6.
  En qué bus están los AD5593R: no figura en `ideas.md` (P2).

### Identificador

**El chip no tiene ningún registro de identidad, de fabricante ni de
revisión** (tabla 10, p28–p29). Tampoco tiene un valor fijo en algún registro
legible: todos los registros de configuración son R/W y valen lo que haya
escrito el firmware.

Lo que sí da una identificación razonable, de más fuerte a más débil:

| Lectura | Qué garantiza el datasheet | Fuerza | Página |
|---|---|---|---|
| Lectura de DAC con puntero `0x5n` (n = 0..7) | El dato vuelve con b15 = 1 y b[14:12] = n: «the MSB of the most significant data byte is a 1 to indicate that the result is a DAC register. The next three bits (Bits[14:12]) contain the DAC register address» | **La mejor**: un patrón que cambia con n y que otro chip difícilmente repite en ocho lecturas | p24, p44 (tabla 32) |
| Lectura de registro con puntero `0x7r` | Bits reservados en 0: `NOP` b[15:11], `ADC_SEQ` b[15:10], `GEN_CTRL_REG` b[15:10] y b[3:0], `ADC_CONFIG`…`IO_TS_CONFIG` b[15:8], `LDAC_MODE` b[15:2], `PD_REF_CTRL` b[15:11] y b8 | Indicio: «Reserved», acceso `R`, reset 0. No dice que se lean siempre 0 | p31–p43 |
| Respuesta en `0x10`/`0x11` | Solo que hay algo que da ACK | Nula | — |

**Ninguna de estas lecturas detecta dos AD5593R en la misma dirección**
(*deducción*). En la dirección donde quedan juntos los dos chips no elegidos
(sección 1), los dos contestan la relectura de DAC con la misma marca (b15 = 1,
b[14:12] = n) y solo difieren en los 12 bits de dato; el AND cableado conserva
la marca, y los bits reservados de los registros siguen en 0. `init` aceptaría
esa dirección como un chip válido, y las escrituras siguientes configurarían
dos chips a la vez. Que la dirección tenga un solo chip depende enteramente de
que la aplicación seleccione bien con `A0`.

Restricción de la primera: «Data can be read back from a DAC only when no ADC
conversion sequence is taking place» (p24). Qué devuelve si se lee durante una
secuencia: no especificado. Tampoco dice si la lectura de DAC funciona en un
pin que no está configurado como DAC (*deducción*: los ocho registros de
entrada existen siempre, porque el puntero acepta los ocho canales, tabla 14).
Hay que medirlo (M3).

*Propuesta* para `init` (solo lecturas; cada una es «escribir el puntero» +
«leer 2 bytes», sección 2):

1. La dirección tiene que ser `0x10` o `0x11`; si no, `-ENODEV` sin tocar el
   bus.
2. Leer la lectura de DAC de los canales 0 a 7 (punteros `0x50` a `0x57`) y
   exigir `raw & 0xF000 == 0x8000 | n << 12`.
3. Leer los 13 registros legibles (punteros `0x70`, `0x72`–`0x7D`, sección 4) y
   exigir los bits reservados en 0. Es un indicio; si se exige, puede dar falso
   negativo en una revisión futura del chip (P4).
4. Guardar en la instancia, como dato informativo, lo que no hace falta para
   identificar. Ninguna conversión debe usarlo después (sección 9).

Riesgo de falso positivo: bajo frente a **otro tipo** de chip; **no
detectable** frente a dos AD5593R en la misma dirección (arriba). Riesgo de
falso negativo: un chip con una
secuencia de ADC en curso (paso 2), o con un comportamiento de la lectura de
DAC distinto en pines que no son DAC.

### Lecturas seguras para un `init` que solo lee

| Transacción | ¿Segura? | Por qué |
|---|---|---|
| Puntero `0x70`–`0x7D` (salvo `0x71`, `0x7E`, `0x7F`) + 2 bytes | **Sí** | Lee un registro de configuración (p22, p31 tabla 16). Solo deja el puntero en modo lectura de registro |
| Puntero `0x50`–`0x57` + 2 bytes | Sí, con la condición de p24 | Lee el registro de entrada del DAC; no lo cambia |
| Puntero `0x60` + 2 bytes | Sí | Lee el estado de los pines GPIO de entrada (p26). No cambia nada |
| Puntero `0x40` + 2 bytes | **No** | **Arranca una conversión** y avanza la secuencia (p22 figura 39, p25). Cambia el estado del ADC que el firmware dejó |
| Puntero `0x71`, `0x7E`, `0x7F` | **No** | No están en la tabla 16 (p31): qué hacen, no especificado |
| Puntero de configuración (`0x0X`) o de DAC (`0x1X`) **solo**, sin los dos bytes de dato | **No** | Es el comienzo de una escritura (p20). Qué hace el chip con una escritura cortada después del puntero: no especificado |
| Puntero con nibble alto `0x2`, `0x3`, `0x8`–`0xF` | **No** | No son modos (tabla 8, p28) |
| Lectura suelta (sin escribir el puntero) | **No** | Lee según el último puntero de cualquier programa; si era `0x40` con una secuencia elegida, arranca una conversión (sección 2) |

La palabra «solo lee» del proyecto (`ideas.md` §3) se cumple igual que en un
read byte de SMBus: se manda un byte de selección (el puntero) y después se
lee. Lo que no es seguro es mandar un puntero de modo escritura.

---

## 2. Protocolo

### Generalidades

- I2C, no SMBus: no hay PEC, ni block read con cuenta, ni timeout de bus
  especificado (el datasheet no los menciona). Modos: «standard mode (100 kHz)
  and fast mode (400 kHz)» (p20); `t_1` (ciclo de SCL) ≥ 2,5 µs (p6, tabla 3).
- Clock stretching: no especificado (ni en el texto ni en la tabla 3).
- *Deducción*: como chip I2C puro sin timeout especificado, entra en la
  categoría de `ideas.md` §5: si queda tirando SDA a 0 no hay garantía de que
  suelte el bus solo.
- Niveles: SCL/SDA respecto de `V_LOGIC` (1,8 V a `V_DD`), V_INH ≥ 0,7 ×
  V_LOGIC, V_INL ≤ 0,3 × V_LOGIC (p5).

### El byte puntero

«The pointer byte contains eight bits. Bits[7:4] are mode bits that select the
operation to be executed. The data contained in Bits[3:0] depend on the
operation required» (p22). Tabla 8 y 9 (p28) y detalle p29–p31:

| b[7:4] | Nombre | Modo | b[3:0] | Lo que sigue en el bus | Página |
|---|---|---|---|---|---|
| `0x0` | `CONFIG_MODE_POINTER` | Configuración: escribir un registro de control | Registro (tabla 11): `0x0`, `0x2`–`0xD`, `0xF` | MSB y LSB del dato (escritura de 3 bytes) | p28, p29 |
| `0x1` | `DAC_WR_POINTER` | Escritura de DAC | Canal (b[2:0], tabla 12; b3: no especificado, escribir 0) | MSB y LSB del código | p24, p29–p30 |
| `0x4` | `ADC_RD_POINTER` | Lectura del ADC | Reservado, 0 | Lecturas de 2 bytes; cada una es una conversión | p25, p30 |
| `0x5` | `DAC_RD_POINTER` | Lectura del registro de entrada de un DAC | Canal (tabla 14) | Lectura de 2 bytes | p24, p30 |
| `0x6` | `GPIO_RD_POINTER` | Lectura de los GPIO | Reservado, 0 | Lectura de 2 bytes; el estado está en el LSB | p26, p31 |
| `0x7` | `REG_RD_POINTER` | Lectura de un registro de control | Registro (tabla 16): `0x0`, `0x2`–`0xD` | Lectura de 2 bytes | p22, p31 |

Los nibbles `0x2`, `0x3` y `0x8`–`0xF` no figuran: reservados (no
especificado). Las tablas de p29–p31 dan un «Reset» para cada modo (`0x00`,
`0x10`, `0x40`, `0x50`, `0x60`, `0x70`): es el valor del puntero con los bits
bajos en 0, **no** dice a qué modo queda el puntero al encender. Valor del
puntero al encender o después de un reset: no especificado.

### Transacciones

Escritura (figura 36, p20): «The AD5593R requires three bytes of data. The
first byte is the pointer byte. [...] The pointer byte is followed by the most
significant byte and the least significant byte».

```
S  001000 A0 W  A  puntero  A  MSB (D15..D8)  A  LSB (D7..D0)  A  P
```

Lectura (p21): «The pointer byte is then written to select what is to be read
back. A repeat start or a new I2C transmission can then follow to read two
bytes of data». Dos formas, las dos del datasheet:

| Figura | Forma | Bytes en el bus |
|---|---|---|
| 37 (p21) | Con STOP en el medio | `S dir+W A puntero A P` · `S dir+R A MSB A(m) LSB NA(m) P` |
| 38 (p21) | START repetido («Maintain Control of the Bus») | `S dir+W A puntero A Sr dir+R A MSB A(m) LSB A(m) P` |
| 39 (p22) | START repetido y varias palabras seguidas (I2C block read, solo tiene sentido en el ADC) | `S dir+W A puntero A Sr dir+R A MSB A LSB A MSB A … LSB NA P` |

(`A(m)` = ACK del maestro; `NA` = NACK del maestro.)

- **Orden de bytes: MSB primero** en escrituras y lecturas (figuras 36 a 39).
  Es el **contrario** de `i2c_read_word`/`i2c_write_word`, que mandan el LSB
  primero (`bus/i2c/include/i2c.h`: «Words go LSB first»). Linux usa
  `i2c_smbus_write_word_swapped` y `get_unaligned_be16` por la misma razón.
- Cómo se arma con `bus/i2c` (*recomendación*: `i2c_xfer` directo, para que
  el orden de bytes quede escrito una sola vez):

  | Operación | Con `i2c` |
  |---|---|
  | Escribir (configuración o DAC) | `i2c_xfer(b, a, {ptr, msb, lsb}, 3, NULL, 0)` |
  | Leer con START repetido (figura 38) | `i2c_xfer(b, a, {ptr}, 1, rx, 2)` |
  | Leer con STOP (figura 37) | `i2c_xfer(b, a, {ptr}, 1, NULL, 0)` y después `i2c_xfer(b, a, NULL, 0, rx, 2)`, las dos dentro de un `i2c_lock` |
  | Leer N palabras del ADC (figura 39) | `i2c_xfer(b, a, {0x40}, 1, rx, 2N)` |

- Linux hace siempre la forma de la figura 37: `i2c_smbus_write_byte(ptr)` y
  después `i2c_master_recv(2)`, dos transferencias separadas (con STOP en el
  medio). El datasheet admite las dos (p21). Ver D7 y M2.
- `i2c_xfer` le pone NACK al último byte leído (el adaptador). La figura 38
  dibuja ACK del maestro también en el LSB antes del STOP (D2); en I2C
  estándar el último byte lleva NACK, y así lo dibuja la figura 37.

### El puntero persiste entre transacciones

*Deducción* sobre las figuras 37 y 42: el puntero se escribe en una
transacción terminada en STOP, y la lectura viene en otra («a new I2C
transmission», p21; paso 3 y paso 4 de la figura 42, p25). Por lo tanto el
chip **recuerda el último puntero** de una transacción a otra, y una lectura
sin puntero (dirección con R justo después del START) se interpreta según el
último puntero que escribió **cualquier** programa en **ese** chip.

Lo que no está especificado:

- Qué devuelve una lectura con el puntero en un modo de escritura (`0x0X`
  después de configurar, `0x1X` después de escribir un DAC).
- Qué pasa con una lectura de **un solo byte** (como la de `i2cdetect -r` o la
  lectura suelta de `i2c_check`): si el chip queda a mitad de palabra, y si la
  próxima lectura empieza por el MSB o por el LSB.
- Qué pasa con una escritura de más o de menos de 3 bytes.

### Lectura de un registro de configuración

Puntero `0x70 | r` (r = 0, 2..0xD), y dos bytes: «The contents of the control
registers can be read back using the read sequence shown in Figure 37 or
Figure 38» (p22). Los 16 bits vuelven tal cual (`raw = MSB << 8 | LSB`): el
datasheet no dice que la lectura de registro lleve una marca en los bits
altos, como la del DAC o la del ADC. `SW_RESET` (`0xF`) no está en la tabla 16
(p31): no se lee. Que una lectura de `0x7r` no tenga otro efecto que mover el
puntero es *deducción* (el datasheet no le atribuye ninguno).

Ejemplo (*deducción* con los valores de reset, p28): puntero `0x76` devuelve
`0x00 0xFF` (`PULLDWN_CONFIG` = `0x00FF`) en un chip recién reseteado.

### Lectura del ADC: conversiones y secuencias

Es la parte más particular del chip (p18, p22, p25):

1. Configurar los pines como ADC (`ADC_CONFIG`, puntero `0x04`): «The user
   must write to the ADC pin configuration register [...] before initiating any
   conversions» (p25).
2. Escribir la secuencia (`ADC_SEQ`, puntero `0x02`): un bit por canal, más
   `TEMP` (b8) y `REP` (b9). «When the sequence register has been written to,
   the ADC begins to track the first channel in the sequence» (p25); «Each
   channel can track the input signal for a minimum of 500 ns» (p18).
3. Poner el puntero en `0x40`.
4. Leer palabras de 2 bytes. **La conversión la arranca la lectura**: «The
   conversion is initiated on the rising edge of the clock for the acknowledge
   (ACK) that occurs after the slave address» (p18); «Conversion is started by
   the rising edge of SCL at the acknowledge (ACK) preceding the MSB» (p25). La
   figura 39 marca «START OF ADC CONVERSION» en el ACK de la dirección de
   lectura, con la nota «ONLY APPLICABLE IF AN ADC SEQUENCE HAS BEEN
   SELECTED» (p22).

Reglas de la secuencia (p25):

- «the ADC converts all selected channels sequentially in ascending order».
  En una lectura de varias palabras (figura 39) cada palabra es el canal
  siguiente: «each serial transfer selects the next channel for conversion».
- Con `REP` = 1, al terminar los canales elegidos vuelve a empezar: «The
  conversions are repeated until a stop condition is given by the controller»
  (p25, en el texto que describe la figura 42).
- Con `REP` = 0: «the ADC clocks out the last result on subsequent I2C reads».
  Si repite la última conversión o devuelve el último dato sin convertir: no
  especificado (D4).
- Cambiar la secuencia: «can be changed by writing the new sequence to the ADC
  sequence register when conversions are not taking place. When a new sequence
  is written, any channels remaining to be converted from the earlier sequence
  are ignored and the ADC starts converting the first channel of the new
  sequence».
- Detenerla: «clear the REP, TEMP, and ADC7 to ADC0 bits in the ADC sequence
  register to 0».
- El sensor de temperatura entra en la secuencia con `TEMP` = 1: «The
  temperature result is then added to the ADC sequence» (p19). **En qué lugar
  de la secuencia** (antes del canal 0, después del 7): no especificado (D5).
- Qué pasa en una nueva transacción de lectura con `REP` = 1 después de un
  STOP: si sigue donde quedó o vuelve al primer canal: no especificado.
- Qué devuelve una lectura de `0x40` con `ADC_SEQ` = 0: no especificado.

Ejemplo del datasheet, figura 42 (p25), canales 0 y 7 con repetición:

| Paso | Bytes | Qué hace |
|---|---|---|
| 1 | `S dir+W` `0x04` `0x00` `0x81` `P` | `ADC_CONFIG` = `0x0081`: I/O7 e I/O0 como ADC |
| 2 | `S dir+W` `0x02` `0x02` `0x81` `P` | `ADC_SEQ` = `0x0281`: `REP` = 1, ADC7 y ADC0 |
| 3 | `S dir+W` `0x40` `P` | Puntero en lectura de ADC |
| 4 | `S dir+R` ADC0 (MSB, LSB), ADC7 (MSB, LSB), ADC0, ADC7, …, `NA` `P` | Conversiones alternadas hasta el STOP |

Tiempos: conversión 2 µs máx. (`t_CONV`, p3); seguimiento ≥ 500 ns (`t_TRACK`,
p3); temperatura 5 µs con el buffer del ADC y 20 µs sin él (p19 lo llama
«conversion»; la tabla 2, p5, «Track Time»: D21). Cómo se compatibiliza la
conversión con un MSB que sale apenas después del ACK de la dirección:
**no especificado** (D6, M5).

*Deducción* que acota el riesgo: los primeros cuatro bits que salen son la
marca (b15 y b[14:12]), que el chip conoce sin convertir; el primer bit de dato
(b11) sale en el quinto pulso de SCL después del ACK. A 400 kHz (`t_1` ≥
2,5 µs, p6) son al menos 10 µs, más que los 2 µs de un canal común y que los
5 µs de la temperatura con buffer. El caso dudoso queda acotado a la
temperatura **sin** buffer (20 µs), y solo si esos 20 µs son de conversión y no
de seguimiento previo (D21).

### Lectura de un DAC

Puntero `0x50 | n` y dos bytes (p24, figura 41). El dato es el **registro de
entrada**, no necesariamente lo que hay en la salida (sección 6, LDAC). Formato
en la sección 3. Ejemplo de la figura 41: puntero `0x52` (DAC2), respuesta
`0b1010xxxx xxxxxxxx` (la figura dibuja siete bits en cada byte, D9).

### Lectura de los GPIO

Puntero `0x60` y dos bytes: «The status of any I/O pin set as a
general-purpose input appears in the appropriate bit location in the least
significant data byte» (p26). Qué trae el MSB: no especificado. Qué vale el
bit de un pin que no es entrada: no especificado (Linux devuelve el LSB
entero sin enmascarar).

### Escritura de un DAC

Puntero `0x10 | n` y el código en 12 bits (b[11:0]), con b[15:12] reservados
(p24, tabla 31 p44): `S dir+W A 0x1n A MSB A LSB A P`. Lo que pasa después
depende de `LDAC_MODE` y de `ALL_DAC` (sección 6).

### Reset por software

Puntero `0x0F`, MSB `0x0D`, LSB `0xAC` (p19, p26): `S dir+W A 0x0F A 0x0D A
0xAC NA P`. **El chip no da ACK al último byte**: «The reset function is
triggered on the SCL falling edge of the eighth bit of the least significant
byte [...] and the AD5593R does not generate an ACK signal for this byte of
data» (p26). Después, 250 µs sin actividad en SCL (sección 6).

---

## 3. Formatos

### Palabras de lectura del ADC, del DAC y del sensor

| Formato | b15 | b[14:12] | b[11:0] | Página |
|---|---|---|---|---|
| `ADC_RESULT` (conversión de un canal) | 0 | Canal (`000` = ADC0 … `111` = ADC7) | Código del ADC | p25, p45 (tabla 33) |
| `TMP_SENSE_RESULT` (sensor de temperatura) | b[15:12] = `1000` | (dentro de b[15:12]) | Código del ADC | p19, p45 (tabla 34) |
| `DAC_DATA_RD` (lectura del registro de entrada de un DAC) | 1 | Canal (`000` = DAC0 … `111` = DAC7) | Código del DAC | p24, p44 (tabla 32) |

- «The temperature result has an address of 0b1000 [...] and care must be
  taken that this result is not confused with the readback from DAC0» (p19).
  *Deducción*: `0x8xxx` es a la vez «temperatura» y «DAC0». La palabra sola no
  alcanza para distinguirlos: hay que saber qué puntero se usó (`0x40` o
  `0x50`).
- *Recomendación*: la librería comprueba la marca de cada palabra (b15 y
  b[14:12]) contra lo que pidió, y da un error si no coincide. Es la única
  forma de detectar que la secuencia del ADC no está donde se creía.

### Palabra de escritura del DAC

`DAC_WR` (tabla 31, p44): b[15:12] reservados (`R`, 0), b[11:0] el código.
*Recomendación*: escribir b[15:12] = 0.

### Código del DAC

«The input coding to the DAC is straight binary» (p17):

```
V_OUT = G × V_REF × D / 2^N        (ecuación 3, p17)
```

`G` = 1 (rango 0 a `V_REF`) o 2 (0 a 2 × `V_REF`), `D` = 0..4095, `N` = 12.
`G` es `DAC_RANGE` = `GEN_CTRL_REG` b4, **común a los ocho DAC**: «Because the
range bit is shared by all channels, it is not possible to set different output
ranges on a per channel basis» (p17).

Límites prácticos (p6 nota 4, p17–p18):

- Zona muerta inferior de unos 4,88 mV sin carga; zona muerta superior de
  10 mV «When V_REF = V_DD for gain = 1 or V_REF = 0.5 × V_DD for gain = 2».
  La linealidad está especificada en los códigos 8 a 4085 (p6).
- «When V_REF = V_DD, the 0 V to 2 × V_REF range does not allow the DAC to
  swing the output beyond V_DD» (p17). *Deducción*: con la referencia interna
  (2,5 V) y `G` = 2, el fondo de escala es 5 V, que solo se alcanza con `V_DD`
  ≥ 5 V.
- Carga: hasta 2 nF sin resistencia, 10 nF con 1 kΩ; resistencia mínima 1 kΩ
  (p3); corriente de cortocircuito 25 mA típ. (p4).

Ejemplos (*deducción* con la ecuación 3; el datasheet no da ejemplos
numéricos del DAC):

| `V_REF` | `G` | LSB | `D` = 2048 | `D` = 4095 |
|---|---|---|---|---|
| 2,5 V | 1 | 0,6104 mV | 1,25 V | 2,4994 V |
| 2,5 V | 2 | 1,2207 mV | 2,5 V | 4,9988 V |

Los 4,88 mV de zona muerta son 8 LSB con `V_REF` = 2,5 V y `G` = 1, lo que
cuadra con la linealidad desde el código 8.

### Código del ADC

«The output coding of the ADC is straight binary» (p18). Rango 0 a `V_REF`
(`ADC_RANGE` = 0) o 0 a 2 × `V_REF` (`ADC_RANGE` = 1), `ADC_RANGE` =
`GEN_CTRL_REG` b5, común a todos los canales: «All input channels share the
same range» (p18).

**El datasheet no da la ecuación del ADC.** *Deducción* con las definiciones de
offset y ganancia (la primera transición ideal en «AGND + 1 LSB», la última en
«V_REF − 1 LSB», p14):

```
V ≈ code × G × V_REF / 4096        (LSB = G × V_REF / 4096)
```

La fórmula del sensor de temperatura usa 4095 en vez de 4096 (p19): la
diferencia es de un LSB en el fondo de escala (D10). Con el buffer del ADC hay
una zona muerta de 0 a 5 mV (p6 nota 1).

Ejemplo del datasheet: los histogramas de las figuras 10 y 11 (p9) dicen
«V_IN = 1.5V, GAIN = 1, EXTERNAL REFERENCE = 2.5V» y muestran códigos 2528–2530
y 2520–2526. Con la ecuación de arriba, 1,5 V son 2457,6: **la diferencia es de
unos 70 códigos (≈ 43 mV)**, muy fuera del error de offset (±5 mV) y de
ganancia (0,3 % FSR) de p3. No sirve como vector de prueba (D11).

### Referencia

| Fuente | Cómo | Valor | Página |
|---|---|---|---|
| Interna | `PD_REF_CTRL` b9 (`EN_REF`) = 1. «The reference is powered down by default» | 2,495 / 2,5 / 2,505 V (mín./típ./máx.), 20 ppm/°C | p4, p19, p41 |
| Externa | `EN_REF` = 0 y una tensión en el pin `V_REF`. «Set this bit to 0 if an external reference is used» | 1 V a `V_DD` | p4, p8, p41 |

- Con `EN_REF` = 1 **el chip maneja el pin `V_REF`**: «the reference voltage
  appears on the V_REF pin» (p19). Si hay una referencia externa conectada, las
  dos pelean (*deducción*; sección 7).
- Impedancia de entrada de `V_REF` con referencia externa: 12 kΩ (DAC en `G` =
  2) o 24 kΩ (`G` = 1) (p4).
- **La tensión de una referencia externa no se puede leer por I2C.** Toda
  conversión a voltios necesita `V_REF`, que es un dato de la placa (sección 9,
  P3).

### Sensor de temperatura

Fórmulas (p19), con `code` = b[11:0] de la palabra `TMP_SENSE_RESULT`:

```
ADC gain = 1:  T (°C) = 25 + (code − (0,5 / V_REF) × 4095) / (2,654 × (2,5 / V_REF))
ADC gain = 2:  T (°C) = 25 + (code − (0,5 / (2 × V_REF)) × 4095) / (1,327 × (2,5 / V_REF))
```

- «gain» es `ADC_RANGE` (`G` = 1 o 2). *Deducción* sobre las dos fórmulas: el
  sensor da unos 0,5 V a 25 °C y su código se calcula con el rango del ADC; la
  pendiente es ≈ 1,62 mV/°C en los dos rangos (2,654 × 2,5 / 4095 V).
- Rango de códigos: «approximately 645 to 1035, (for ADC gain = 1)
  corresponding to a temperature between −40°C and +105°C» (p19). Con `G` = 2
  el datasheet no lo da; *deducción*: la mitad, unos 322 a 518.
- Exactitud: ±3 °C típica (p5); «typically 3°C when averaged over five
  samples» (p19). Resolución 12 bits, rango −40 a +105 °C (p5).
- 5 µs con el buffer del ADC (`ADC_BUF_EN` = 1) y 20 µs sin él: «conversion
  takes» según p19, «Track Time» según la tabla 2 (p5). Ver D21.
- El ADC se enciende solo para leer la temperatura: «The ADC powers up if a
  read of the temperature indicator is initiated» (p26).

Ejemplos (*deducción* con las fórmulas, `V_REF` = 2,5 V):

| `G` | Código a 25 °C | Pendiente | Código 645 | Código 1035 |
|---|---|---|---|---|
| 1 | 819 | 2,654 códigos/°C | −40,6 °C | +106,4 °C |
| 2 | 409,5 | 1,327 códigos/°C | ≈ 322 (−40 °C) | ≈ 518 (+105 °C) |

Los extremos con `G` = 1 cuadran con el rango que da el datasheet.

### Corriente de entrada del ADC (p18)

Solo para el diseño de la placa: `f_S × C × V_DIFF` (+1 nA), con 5,8 pF en modo
con buffer y 28,9 pF (5,8 + 23,1) sin buffer; ejemplos 88 nA y 433,5 nA con
0,5 V y 2 V a 10 kHz. El texto rotula las dos fórmulas como «buffered» (D13).

---

## 4. Tabla completa de registros

**Tabla 10 (p28–p29): 15 filas.** Son 14 registros de control (punteros
`0x00`, `0x02`–`0x0D` y `0x0F`; no existen `0x01` ni `0x0E`) y `DAC_WR`
(`0x10`), que en realidad es el modo de escritura de DAC del puntero, uno por
canal. De los 14 de control, **13 se leen** (con `0x70 | r`) y `SW_RESET` solo
se escribe. Además hay tres **formatos de lectura** que no son registros
direccionables (tablas 32–34, p44–p45) y seis **modos de puntero** (tabla 8,
p28), que están en la sección 2.

Todos los registros son de 16 bits (dos bytes, MSB primero), sin páginas, y
volátiles: no hay memoria no volátil (el datasheet no la menciona). Valores de
reset de la tabla 10; los vuelven a poner un encendido, el pin `/RESET` y el
reset por software (p19, p26).

Efectos (al **escribir**), abreviaturas:

- `FUN`: cambia la función de uno o más pines.
- `SAL`: maneja una salida (un pin pasa a manejar la línea, o cambia lo que
  maneja).
- `REF`: cambia una referencia o un rango (la misma salida o el mismo código
  pasan a valer otra tensión).
- `CONV`: elige o arranca conversiones del ADC.
- `PD`: apaga o enciende un bloque.
- `RST`: resetea el chip.
- `LOCK`: bloquea la configuración.
- `—`: sin efecto eléctrico.

| Puntero escr. | Puntero lect. | Nombre | R/W | Bytes | Reset | Efectos | Pág. |
|---|---|---|---|---|---|---|---|
| `0x00` | `0x70` | `NOP` | R/W | 2 | `0x0000` | `—` | p28, p31–p32 |
| `0x02` | `0x72` | `ADC_SEQ` | R/W | 2 | `0x0000` | `CONV` (pone en seguimiento el primer canal; incluye el sensor; `REP`) | p28, p32–p33 |
| `0x03` | `0x73` | `GEN_CTRL_REG` | R/W | 2 | `0x0000` | `REF` (b5 rango del ADC, **b4 rango de los DAC: duplica o divide a la mitad todas las salidas DAC**), `SAL` (b6 `ALL_DAC`), `LOCK` (b7), `PD` (b9:8 buffer del ADC) | p28, p33–p34 |
| `0x04` | `0x74` | `ADC_CONFIG` | R/W | 2 | `0x0000` | `FUN` (pines como entrada de ADC), `PD` (el ADC se enciende al configurar el primer pin ADC y se apaga solo cuando no queda ninguno, p26) | p26, p28, p34–p35 |
| `0x05` | `0x75` | `DAC_CONFIG` | R/W | 2 | `0x0000` | `FUN`, `SAL` (**el pin empieza a manejar la tensión del DAC**) | p28, p35–p36 |
| `0x06` | `0x76` | `PULLDWN_CONFIG` | R/W | 2 | `0x00FF` | `FUN` (85 kΩ a GND) | p28, p36–p37 |
| `0x07` | `0x77` | `LDAC_MODE` | R/W | 2 | `0x0000` | `SAL` (`10` copia los registros de entrada a los DAC: **todas las salidas DAC cambian a la vez**); cambia solo de `10` a `01`. Si pasar de `01` a `00` copia lo pendiente: no especificado, puede mover salidas DAC | p24, p28, p37 |
| `0x08` | `0x78` | `GPIO_CONFIG` | R/W | 2 | `0x0000` | `FUN`, `SAL` (**el pin empieza a manejar el nivel de `GPIO_OUTPUT`**) | p26, p28, p37–p38 |
| `0x09` | `0x79` | `GPIO_OUTPUT` | R/W | 2 | `0x0000` | `SAL` (nivel de las salidas GPIO) | p26, p28, p38–p39 |
| `0x0A` | `0x7A` | `GPIO_INPUT` | R/W | 2 | `0x0000` | `FUN` (pines como entrada digital; **no es el registro de datos**, a pesar del nombre) | p26, p28, p39–p40 |
| `0x0B` | `0x7B` | `PD_REF_CTRL` | R/W | 2 | `0x0000` | `PD` (b7:0 apaga DAC, que quedan en alta impedancia; b10 apaga todo), `SAL` (un DAC que sale del apagado vuelve a manejar su pin, sección 7.1), `REF` (b9: **la referencia interna maneja el pin `V_REF`**) | p26, p28, p40–p41 |
| `0x0C` | `0x7C` | `GPIO_OPENDRAIN_CONFIG` | R/W | 2 | `0x0000` | `SAL` (push-pull ↔ drenador abierto: cambia si el nivel alto se maneja o no) | p26, p28, p41–p42 |
| `0x0D` | `0x7D` | `IO_TS_CONFIG` | R/W | 2 | `0x0000` | `FUN` (pin en tres estados: deja de manejar) | p26, p28, p42–p43 |
| `0x0F` | — | `SW_RESET` | W | 2 | `0x0000` | `RST` con `0x0DAC`: **todos los pines vuelven a pull-down**, se apagan DAC y GPIO de salida | p19, p26, p29, p43–p44 |
| `0x10`–`0x17` | `0x50`–`0x57` (formato `DAC_DATA_RD`) | `DAC_WR` | W (lectura por otro modo) | 2 | `0x0000` | `SAL` (con `LDAC_MODE` = `00`, la salida del DAC cambia ya) | p24, p29, p44 |

Notas:

- La tabla 31 (p44) pone «R/W» en `DAC_WR` b[11:0], pero el registro
  no se lee con el puntero `0x1n`: lo que se lee es el registro de entrada, con
  el modo `0x5n` y otro formato (tabla 32). En la tabla de arriba figura como W
  con su lectura aparte.
- `NOP`: b[10:0] figuran como R/W (tabla 17, p32). Para qué sirve guardar un
  valor en `NOP`, y si se guarda: no especificado.
- `LDAC_MODE` y `SW_RESET` tienen campos «R/W» según sus tablas, pero `SW_RESET`
  no está en la tabla 16 de lectura (p31), y `LDAC_MODE` cambia solo (`10` →
  `01`, p24). Ver D3 y D8.
- Los registros de configuración no tienen bits que se borren al leer: ninguna
  lectura con `0x7r` tiene efecto sobre el estado (*deducción*: el datasheet no
  le atribuye ninguno). La única lectura con efecto es la del ADC (`0x40`).

### Formatos de lectura (no direccionables)

| Puntero | Nombre | Bytes | Contenido | Efecto de leer | Pág. |
|---|---|---|---|---|---|
| `0x40` | `ADC_RESULT` / `TMP_SENSE_RESULT` | 2 por conversión | Sección 3 | **Arranca una conversión y avanza la secuencia** | p22, p25, p45 |
| `0x5n` | `DAC_DATA_RD` | 2 | b15 = 1, b[14:12] = n, código | Ninguno (*deducción*) | p24, p44 |
| `0x60` | (estado de los GPIO) | 2 | LSB: un bit por pin de entrada | Ninguno (*deducción*) | p26, p31 |

---

## 5. Registros de bits, bit por bit

En todos los registros de configuración por pin, **el bit n corresponde al pin
`I/On`** (n = 0..7) y los bits b[15:8] son reservados (`R`, 0). En los pines
de cada encapsulado (tabla 7, p8): TSSOP `I/O0`–`I/O3` = pines 4–7, `I/O4`–
`I/O7` = pines 10–13.

El significado del 0 en `ADC_CONFIG`, `DAC_CONFIG`, `PULLDWN_CONFIG`,
`GPIO_CONFIG`, `GPIO_INPUT` y `IO_TS_CONFIG` es el mismo: «The I/O pin function
is determined by the pin configuration registers» (es decir, por los otros;
tablas 20 a 29, p34–p43). **Qué hace un pin con su bit en 0 en todos los
registros de función** (nadie lo reclama: ni ADC, ni DAC, ni GPIO, ni tres
estados, ni pull-down): **no especificado**.

### `NOP` (`0x00` / lectura `0x70`, p31–p32). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:11 | `RESERVED` | R | 0 | — |
| 10:0 | `NOP` | R/W | 0 | «No operation» |

### `ADC_SEQ` (`0x02` / `0x72`, p32–p33). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:10 | `RESERVED` | R | 0 | — |
| 9 | `REP` | R/W | 0 | 0: sin repetición; 1: la secuencia se repite |
| 8 | `TEMP` | R/W | 0 | 1: incluye el sensor de temperatura en la secuencia |
| 7..0 | `ADC7`..`ADC0` | R/W | 0 | Bit n = 1: incluye el canal n en la secuencia |

Mapeo: b[7:0] ↔ `I/O7`..`I/O0`; b8 ↔ sensor (marca `0x8` en la palabra leída).
Si un canal está en la secuencia pero no en `ADC_CONFIG`: no especificado (p25
pide configurarlo antes). Si el canal es DAC y ADC a la vez, la conversión
mide la salida del DAC (p18).

### `GEN_CTRL_REG` (`0x03` / `0x73`, p33–p34). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:10 | `RESERVED` | R | 0 | — |
| 9 | `ADC_BUF_PRECH` | R/W | 0 | 0: el buffer del ADC no se usa para precargar; «If the ADC buffer is enabled, it is always powered up». 1: el buffer precarga el ADC; «it is powered up while the conversion takes place and then powered down until the next conversion» |
| 8 | `ADC_BUF_EN` | R/W | 0 | 0: buffer del ADC deshabilitado; 1: habilitado |
| 7 | `IO_LOCK` | R/W | 0 | 0: la configuración de los pines se puede cambiar; 1: «The contents of the I/Ox pin configuration register cannot be changed» |
| 6 | `ALL_DAC` | R/W | 0 | 0: cada escritura de DAC va al canal del puntero. 1: «the DAC address bits are ignored, and all channels configured as DACs are updated with the same data» |
| 5 | `ADC_RANGE` | R/W | 0 | 0: 0 a `V_REF`; 1: 0 a 2 × `V_REF` |
| 4 | `DAC_RANGE` | R/W | 0 | 0: 0 a `V_REF`; 1: 0 a 2 × `V_REF` |
| 3:0 | `RESERVED` | R | 0 | — |

Notas: el modo «sin buffer» del ADC mete corriente en el pin (sección 3); con
buffer hay zona muerta de 0 a 5 mV (p6). Qué registros cubre exactamente
`IO_LOCK` y si el propio `GEN_CTRL_REG` sigue escribible con el bloqueo puesto:
ver D1.

### `ADC_CONFIG` (`0x04` / `0x74`, p34–p35). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `ADC7`..`ADC0` | R/W | 0 | 1: «The I/O pin is an ADC input» |

### `DAC_CONFIG` (`0x05` / `0x75`, p35–p36). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `DAC7`..`DAC0` | R/W | 0 | 1: «The I/O pin is a DAC output» |

Ejemplo del datasheet (figura 40, p23): `0x05 0x00 0x82` configura `I/O1` e
`I/O7` como DAC.

### `PULLDWN_CONFIG` (`0x06` / `0x76`, p36–p37). Reset `0x00FF`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `PULL_DWN_7`..`PULL_DWN_0` | R/W | **1** | 1: «The I/O pin is connected to GND via an 85 kΩ pull-down resistor» |

Es la función de arranque de todos los pines: «On power-up, the I/O pins are
configured as 85 kΩ resistors connected to GND» (p22).

### `LDAC_MODE` (`0x07` / `0x77`, p37). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:2 | `RESERVED` | R | 0 | — |
| 1:0 | `LDAC_MODE` | R/W | `00` | `00`: lo escrito en un registro de entrada pasa ya al DAC y la salida cambia. `01`: queda en el registro de entrada; la salida no cambia. `10`: copia todos los registros de entrada a los DAC y las salidas cambian a la vez; «The LDAC mode bits then revert to 01» (p24). `11`: no especificado |

La tabla 23 (p37) describe `00` en términos de las escrituras que vengan
(«Data written to an input register is immediately copied»). **Si pasar de
`01` a `00` copia a los DAC lo que había quedado pendiente en los registros de
entrada: no especificado.** Si lo copia, esa escritura mueve salidas DAC (M11).

### `GPIO_CONFIG` (`0x08` / `0x78`, p37–p38). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `GPIO7`..`GPIO0` | R/W | 0 | 1: «The I/O pin is a general-purpose output pin» |

### `GPIO_OUTPUT` (`0x09` / `0x79`, p38–p39). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `GPIO7`..`GPIO0` | R/W | 0 | 0: salida en 0; 1: salida en 1 (con drenador abierto, 1 = no maneja) |

«A data bit is ignored if it is written to a location that is not configured
as an output» (p26). Si «ignored» quiere decir que el bit no se guarda (y se
lee 0 con `0x79`) o que se guarda sin efecto: no especificado (D14). La
lectura con `0x79` devuelve lo escrito, **no** el nivel del pin: el nivel se
lee con el puntero `0x60` (sección 6).

### `GPIO_INPUT` (`0x0A` / `0x7A`, p39–p40). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `GPIO7`..`GPIO0` | R/W | 0 | 1: «The I/O pin is a general-purpose input pin» |

Es la **configuración** de entradas («GPIO Read Configuration Register»). Los
datos de entrada se leen con el puntero `0x60`.

### `PD_REF_CTRL` (`0x0B` / `0x7B`, p40–p41). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:11 | `RESERVED` | R | 0 | — |
| 10 | `PD_ALL` | R/W | 0 | 0: el estado lo dan `EN_REF` y `PD7`–`PD0`. 1: «The reference, DACs and ADC are powered down». «The PD_ALL bit also overrides the settings of Bits[9:0]» (p26) |
| 9 | `EN_REF` | R/W | 0 | 0: referencia interna y su buffer apagados (hace falta una externa). 1: encendidos; «The reference is available on the VREF pin» |
| 8 | `RESERVED` | R | 0 | — |
| 7..0 | `PD7`..`PD0` | R/W | 0 | 1: «The channel is powered down if it is configured as a DAC». En power-down «the DAC outputs are three-stated»; al volver, «the DAC output returns to its previous value» (p26) |

Mapeo: b[7:0] ↔ DAC7..DAC0 (= `I/O7`..`I/O0`). El ADC no tiene apagado propio:
«the ADC is automatically powered down if none of the I/Ox pins are selected
as ADCs» (p26).

### `GPIO_OPENDRAIN_CONFIG` (`0x0C` / `0x7C`, p41–p42). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `GPIO7`..`GPIO0` | R/W | 0 | 0: salida push-pull; 1: drenador abierto. «The selected I/Ox pin must be set as digital output pin in the GPIO_CONFIG register» (p41) |

### `IO_TS_CONFIG` (`0x0D` / `0x7D`, p42–p43). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:8 | `RESERVED` | R | 0 | — |
| 7..0 | `TS7`..`TS0` | R/W | 0 | 1: «The I/O pin is a three-state output pin» |

### `SW_RESET` (`0x0F`, sin lectura, p43–p44). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:11 | `RESERVED` | R | 0 | — |
| 10:0 | `SW_RESET` | R/W (tabla 30) | 0 | `10110101100` (`0x5AC`): «Reset the AD5593R» |

El valor que hay que escribir es `0x0DAC` (p19, p26), que además del `0x5AC`
de b[10:0] pone en 1 el bit 11, «reservado» según la tabla 30 (D8).
*Recomendación*: escribir exactamente `0x0D 0xAC`, como dice el texto.

### `DAC_WR` (`0x10`–`0x17`, p44). Reset `0x0000`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 15:12 | `RESERVED` | R | 0 | — |
| 11:0 | `DAC_DATA_WR` | R/W | 0 | Código de 12 bits del DAC del puntero (b[2:0] del puntero = canal) |

### Mapeo entre bit y canal, resumen

| Dónde | Canal n está en |
|---|---|
| Registros por pin (`0x04`–`0x06`, `0x08`–`0x0A`, `0x0C`, `0x0D`) | bit n |
| `ADC_SEQ` | bit n; sensor en b8 |
| `PD_REF_CTRL` | bit n (solo pines DAC) |
| Puntero de escritura/lectura de DAC | b[2:0] del puntero (`0x1n`, `0x5n`) |
| Palabra leída del ADC o del DAC | b[14:12]; sensor = b[15:12] `1000` |
| Lectura de GPIO (`0x60`) | bit n del LSB |

---

## 6. Funciones del chip

Todas las escrituras son de 3 bytes (`puntero MSB LSB`) y todas las lecturas,
puntero + 2 bytes (sección 2). «The I/O pins can be reconfigured any time when
the AD5593R is in an idle state, that is, no ADC conversions are taking place
and no registers are being read back. The lock configuration bit must also be
set to 0» (p23).

### Configurar la función de un pin

| Función | Registros | Secuencia |
|---|---|---|
| ADC | `ADC_CONFIG` (`0x04`) bit n = 1 | Escribir `0x04` con el bit (preservando los demás). Para convertir: sección «Leer el ADC» |
| DAC | `DAC_CONFIG` (`0x05`) bit n = 1 | *Recomendación* (no está en el datasheet): fijar antes el rango (`GEN_CTRL_REG` b4) y escribir el código del DAC, y recién después `0x05`. Si el chip acepta y guarda un código escrito a un pin que todavía no es DAC: no especificado (D15) |
| ADC y DAC a la vez | `0x04` y `0x05` con el mismo bit | «an I/Ox pin can be set as both a DAC and ADC [...] the primary function is as a DAC and the ADC can be used to measure the voltage being provided by the DAC» (p23). Si el orden importa: no especificado |
| GPIO de entrada | `GPIO_INPUT` (`0x0A`) bit n = 1 | Leer el estado con el puntero `0x60` |
| GPIO de salida (push-pull) | `GPIO_CONFIG` (`0x08`) bit n = 1; nivel en `GPIO_OUTPUT` (`0x09`) | «the output is driven to V_DD or GND as determined by the data in the GPIO write data register» (p26). Ver abajo el orden |
| GPIO de salida y entrada | `0x08` y `0x0A` con el mismo bit | «the primary function is as an output pin. This configuration allows the status of the output pin to be determined by [...] setting the pointer byte to 0b01100000» (p23, también p19) |
| Drenador abierto | `0x08` bit n = 1 y `GPIO_OPENDRAIN_CONFIG` (`0x0C`) bit n = 1 | «driven to GND when a data bit [...] sets the pin low. When the pin is set high, the output is not driven and must be pulled high by an external resistor» (p26) |
| Tres estados | `IO_TS_CONFIG` (`0x0D`) bit n = 1 | p26, tabla 29 |
| Pull-down de 85 kΩ | `PULLDWN_CONFIG` (`0x06`) bit n = 1 | Es el estado de arranque (p22, p26) |

**Orden de una salida GPIO** (*deducción*): como «A data bit is ignored if it
is written to a location that is not configured as an output» (p26), no se
puede dejar preparado el nivel antes de convertir el pin en salida. El pin
empieza a manejar el nivel que haya en `GPIO_OUTPUT` para ese bit en el momento
en que se escribe `GPIO_CONFIG`: 0 después de un reset, o lo que haya quedado
de un uso anterior si el bit se guarda (D14). Para drenador abierto el datasheet
pide el pin ya configurado como salida (p41): entre la escritura de `0x08` y la
de `0x0C` el pin es push-pull. Con `GPIO_OUTPUT` = 0 en ese bit, los dos
estados manejan el mismo 0; con 1, el pin maneja un 1 activo un instante
(sección 7). Si `0x0C` se puede escribir **antes** de `0x08` y queda guardado:
no especificado.

### Choques entre funciones y prioridad

Regla del datasheet (p22–p23):

1. «In the event that the bit for an I/O channel is set in multiple
   configuration registers, the I/O channel adopts the function dictated by
   the last write operation.»
2. Excepciones: DAC + ADC (gana el DAC; el ADC mide la salida) y GPIO de
   entrada + salida (gana la salida; la entrada lee el pin).

Lo que **no** dice y hace falta saber (D16, M7):

- Si escribir un registro de configuración **borra** el bit del mismo pin en
  los otros registros (y por lo tanto si la relectura de los registros refleja
  la función real). Ejemplo: después de un reset `PULLDWN_CONFIG` vale
  `0x00FF`; si se escribe `ADC_CONFIG` = `0x0001`, ¿`0x76` sigue leyendo
  `0x00FF`?
- Si «la última escritura» se refiere a la escritura del registro aunque el bit
  de ese pin no cambie. Si es así, **reescribir un registro con el mismo valor
  puede cambiar la función de pines que no se tocaron**: por ejemplo, reescribir
  `PULLDWN_CONFIG` = `0x00FF` devolvería a pull-down todos los pines cuyo bit
  quedó en 1, incluidos DAC y salidas GPIO configurados después. Un
  read-modify-write ingenuo de cualquier registro de configuración tiene ese
  riesgo.
- La prioridad entre combinaciones que no son las dos excepciones (DAC + GPIO,
  ADC + pull-down, tres estados + cualquier otra): solo vale la regla 1.
- Qué hace un pin cuando su bit queda en 0 en todos los registros de función:
  no especificado (sección 5).
- *Recomendación* mientras no se mida: al cambiar la función de un pin,
  escribir **primero** el registro de la función nueva (que por la regla 1 ya
  gana) y limpiar **después** el bit de ese pin en los registros de las
  funciones viejas. Al revés, el pin pasaría por el estado «nadie lo reclama»,
  que no está especificado. Y no reescribir registros de configuración sin
  necesidad.

### Leer el ADC

**Un canal** (*recomendación*, igual a lo que hace Linux en
`ad5593r_read_adc`):

1. Escribir `ADC_SEQ` = `1 << n` (`0x02 0x00 (1<<n)`): `REP` = 0, `TEMP` = 0.
2. Escribir el puntero `0x40`.
3. Leer 2 bytes. Comprobar b15 = 0 y b[14:12] = n. Código = b[11:0].

**Una secuencia**: `ADC_SEQ` con varios bits; leer 2 bytes por canal elegido,
en orden ascendente, en una sola lectura de 2 × N bytes (figura 39). Cada
palabra trae su canal.

**Repetición** (`REP` = 1): la secuencia vuelve a empezar después del último
canal mientras siga la lectura (figura 42). *Recomendación*: la librería no
deja `REP` = 1 al terminar, porque cambia lo que devuelve la próxima lectura
de cualquier programa.

**Sensor de temperatura**: `ADC_SEQ` = `0x0100` (`TEMP`), puntero `0x40`, leer
2 bytes, comprobar b[15:12] = `0x8`, convertir con la fórmula de la sección 3
(necesita `ADC_RANGE` y `V_REF`). Conversión de 5 µs o 20 µs según el buffer.

**Detener**: `ADC_SEQ` = 0 (p25).

### Escribir y leer el DAC

- Escribir: `0x1n`, MSB, LSB con el código en b[11:0] (p24).
- Con `LDAC_MODE` = `00` (reset), la salida cambia al terminar la escritura. El
  tiempo de establecimiento (6 µs típ., de ¼ a ¾ de escala) se mide «from the
  rising edge of SDA that generates the stop condition» (p15, p4).
- **`LDAC`** (actualización simultánea, p24): poner `LDAC_MODE` = `01`;
  escribir los registros de entrada de los canales; escribir `LDAC_MODE` = `10`:
  las salidas cambian a la vez y el modo vuelve solo a `01`. Para volver a la
  actualización inmediata hay que escribir `00`; si esa escritura copia lo que
  haya quedado pendiente en los registros de entrada: no especificado (M11).
  **No hay pin `LDAC`**: es solo por software.
- **`ALL_DAC`** (`GEN_CTRL_REG` b6 = 1): toda escritura de DAC va a **todos**
  los pines configurados como DAC, ignorando el canal del puntero (p34).
- Leer: `0x5n` y 2 bytes; comprobar b15 = 1 y b[14:12] = n (p24). Devuelve el
  registro de entrada: con `LDAC_MODE` = `01`, la salida puede tener otro valor.
  «Data can be read back from a DAC only when no ADC conversion sequence is
  taking place» (p24).

### Buffer y precarga del ADC

`ADC_BUF_EN` (b8) y `ADC_BUF_PRECH` (b9) de `GEN_CTRL_REG` (p33). Con buffer,
el pin ve 5,8 pF a cargar por canal; sin buffer, 28,9 pF y más corriente de
entrada (p18). Con buffer hay zona muerta de 0 a 5 mV (p6). Con precarga, el
buffer se enciende solo durante la conversión. Afecta la conversión de
temperatura (5 o 20 µs, p19).

### Bloqueo de configuración

`IO_LOCK` (`GEN_CTRL_REG` b7) = 1: «any writes to the pin configuration
registers are ignored» (p23). El chip **no avisa**: la escritura recibe ACK
(*deducción*: el datasheet dice «ignored», no que dé NACK). Una herramienta
que escribe y relee ve que no cambió. Ver D1.

### Apagado por canal y de la referencia

- `PD_REF_CTRL` b n = 1: el DAC n queda en alta impedancia; al volver, vuelve
  a su valor (p26).
- `EN_REF` = 1: referencia interna encendida y presente en el pin `V_REF`.
- `PD_ALL` = 1: apaga DAC, referencia, buffer y ADC, por encima de b[9:0] (p26,
  p41).
- Tiempo de salida del power-down: 7 µs típ. con `V_DD` = 5 V (p4). Tiempo de
  arranque de la referencia interna: no especificado.

### Reset

- Software: `0x0F 0x0D 0xAC` (sección 2), sin ACK en el último byte.
- Hardware: flanco descendente en `/RESET` (p8, p19, p26). Pulso mínimo 250 ns
  (`t_RESETL_PW`, p6).
- Los dos: «resets all registers to their default values and reconfigures the
  I/Ox pins to their default values (85 kΩ pull-down to GND)» (p26). «Both the
  hardware and the software reset functions take 250 μs maximum and there must
  be no activity on the SCL pin of the AD5593R during this time» (p26); p19
  dice «do not write new data to the AD5593R during this time».
- Después del reset: todos los registros en la tabla de la sección 4: pines en
  pull-down, DAC en código 0 y sin configurar, referencia interna apagada,
  rangos ×1, `LDAC_MODE` = `00`, sin bloqueo.

---

## 7. Registros y operaciones con efecto

### 7.1 Un pin empieza a manejar la línea

| Escritura | Qué maneja el pin |
|---|---|
| `DAC_CONFIG` bit n = 1 | La tensión del DAC n (registro DAC, que vale lo último cargado; 0 después de un reset) |
| `GPIO_CONFIG` bit n = 1 | `V_DD` o GND según `GPIO_OUTPUT` bit n |
| `GPIO_OPENDRAIN_CONFIG` bit n = 0 (con el pin salida) | Pasa de drenador abierto a push-pull: un 1 pasa de «no maneja» a «maneja `V_DD`» |
| `GPIO_OUTPUT` bit n de 1 a 0 (con el pin salida de drenador abierto) | El pin pasa de soltar la línea a manejarla en bajo (sección 6, p26) |
| `PD_REF_CTRL` bit n = 0 (con el pin DAC) | Sale del power-down: la salida vuelve a su valor |
| `PD_REF_CTRL` `PD_ALL` = 0 | Ídem para todos los DAC |
| `PD_REF_CTRL` `EN_REF` = 1 | El chip maneja el pin `V_REF` con 2,5 V. **Si la placa tiene una referencia externa, pelean** (*deducción* sobre p19 y p41: «Set this bit to 0 if an external reference is used») |
| `SW_RESET` | Ningún pin maneja: todos a pull-down (pero eso es *soltar* la línea, ver 7.2) |

### 7.2 Un pin cambia lo que maneja o deja de manejar

| Escritura | Efecto |
|---|---|
| `DAC_WR` (`0x1n`) con `LDAC_MODE` = `00` | La salida del DAC n cambia ya |
| `DAC_WR` con `ALL_DAC` = 1 | **Cambian todos los DAC configurados**, no solo el del puntero |
| `LDAC_MODE` = `10` | Todas las salidas DAC toman a la vez lo que haya en sus registros de entrada (que puede ser viejo) |
| `LDAC_MODE` de `01` a `00` | No especificado si copia lo pendiente: **puede mover salidas DAC** (M11) |
| `ADC_CONFIG` | Enciende el ADC al configurar el primer pin ADC; con todos en 0 el ADC se apaga solo (p26) |
| `GEN_CTRL_REG` `DAC_RANGE` | **Todas las salidas DAC se duplican o se dividen por dos** sin cambiar ningún código (*deducción* sobre la ecuación 3, p17) |
| `GPIO_OUTPUT` | Cambia el nivel de las salidas GPIO |
| `ADC_CONFIG`, `GPIO_INPUT`, `IO_TS_CONFIG`, `PULLDWN_CONFIG` bit n = 1 | El pin, si manejaba algo, **deja de manejar** (regla de la última escritura, p23), salvo la excepción DAC + ADC y salida + entrada |
| `PD_REF_CTRL` bit n = 1 o `PD_ALL` = 1 | DAC en alta impedancia |
| `PD_REF_CTRL` `EN_REF` = 0 sin referencia externa | Los DAC y el ADC quedan sin referencia (*deducción*) |
| `SW_RESET` (o `/RESET`) | **Todo vuelve a pull-down**: se cae toda salida DAC y GPIO del chip |
| Reescribir un registro de configuración con el mismo valor | Puede re-tomar pines configurados después con otra función (D16, sección 6) |

### 7.3 Reset por software: qué deja

Todos los registros a su valor de reset (sección 4), los ocho pines en
pull-down de 85 kΩ, referencia interna apagada, DAC sin configurar. Mientras
dura (hasta 250 µs) **no puede haber actividad en SCL** (p26): eso incluye
transacciones con otros chips del mismo bus. Y el chip no da ACK al último
byte, así que `i2c_xfer` devuelve el `errno` de un NACK aunque el reset haya
funcionado; ese `errno` no distingue «no hay chip» de «el reset se hizo»
(*deducción*; ver P8). Qué pasa con el puntero: no especificado.

### 7.4 Lecturas: cuáles son realmente inocuas

| Lectura | Efecto |
|---|---|
| Puntero `0x7r` + 2 bytes | Ninguno sobre el chip salvo dejar el puntero en `0x7r` (*deducción*). **Inocua** |
| Puntero `0x5n` + 2 bytes | Ídem. Inocua (con la condición de p24) |
| Puntero `0x60` + 2 bytes | Ídem. Inocua |
| Puntero `0x40` + 2 bytes | **Arranca una conversión** (o tantas como palabras se lean), **avanza la secuencia** y deja el puntero en modo ADC. No mueve ningún pin, pero cambia el estado que el firmware dejó |
| Funcional «leer un canal» | **Escribe `ADC_SEQ`**: reemplaza la secuencia del firmware (y su `REP`/`TEMP`) |
| Lectura suelta (sin puntero) | Depende del último puntero de cualquiera: si quedó en `0x40` con secuencia, convierte; si quedó en un modo de escritura, no especificado |
| Lectura de 1 byte (como `i2cdetect -r`) | Además, deja una palabra leída a medias: no especificado (sección 2) |

Toda lectura con puntero **cambia el puntero**. Un programa que dependa de
lecturas sueltas encadenadas (como el paso 4 de la figura 42, repetido en
varias transacciones) se rompe si otro programa lee en el medio. El firmware y
`board_debug` nunca corren a la vez (`ideas.md` §1), pero una herramienta que
lee después del firmware cambia lo que el firmware encuentra al volver.

### 7.5 Lo que una herramienta de depuración no debería hacer sin saberlo

- **Tocar la dirección donde quedan juntos los chips no elegidos** (`0x11` o
  `0x10`, según cómo maneje la FPGA los `A0`, sección 1): una escritura
  configura dos chips a la vez, y una lectura devuelve el AND de dos. Eso
  incluye el escaneo de `i2c_check`, que hoy hace una lectura suelta de 1 byte
  en `0x10` y `0x11` (no están en su tabla, `bus/i2c/LEEME.md`).
- Hablar con un AD5593R sin haber fijado `A0` en la misma toma del bus
  (`i2c_lock`): la transacción puede ir a otro de los tres chips.
- Hacer lecturas sueltas o de 1 byte.
- Leer el ADC (`0x40`) en un volcado general: no es una lectura de registro.
- Mandar un puntero de modo escritura (`0x0X`, `0x1X`) sin los dos bytes de
  dato, o un puntero con nibble alto no listado.
- Usar `i2c_read_word`/`i2c_write_word` sin invertir los bytes.
- Escribir `DAC_CONFIG` o `GPIO_CONFIG` sin saber qué hay conectado al pin.
- Cambiar `DAC_RANGE` (cambia todas las salidas DAC), poner `ALL_DAC` = 1 (la
  próxima escritura de un DAC va a todos), poner `LDAC_MODE` = `10` (aplica
  registros de entrada que pueden ser viejos), pasar `LDAC_MODE` de `01` a
  `00` (si copia lo pendiente no está especificado, D23).
- Poner `EN_REF` = 1 sin saber si la placa tiene referencia externa.
- Mandar `SW_RESET` (se caen todas las salidas del chip) o cualquier tráfico
  en el bus durante los 250 µs siguientes.
- Escribir `IO_LOCK` = 1: las escrituras siguientes a la configuración se
  ignoran sin error.
- Reescribir registros de configuración «con el mismo valor» (D16).
- Escribir bits reservados en 1 o los punteros `0x01`, `0x0E`.

---

## 8. Lo que la librería va a necesitar

Capa funcional mínima, para discutir. Todas con el bus tomado durante toda la
secuencia (`ideas.md` §3). Como en la placa hay tres chips en la misma
dirección, **la toma del bus la abre la aplicación** (`i2c_lock`, fijar `A0`,
llamar a la función, `i2c_unlock`); la librería, con su mutex recursivo, toma
el bus otra vez por dentro y no sabe nada de la selección. «Transacción» = un
`i2c_xfer`. `W(p, v)` = escritura de 3 bytes; `R(p)` = puntero + 2 bytes.

| Función propuesta | Qué hace | Transacciones (bajo un solo `i2c_lock`) |
|---|---|---|
| `ad5593r_read_adc(dev, ch, vref, &volts)` | Convierte un canal y da voltios | `R(0x73)` (`ADC_RANGE`), `W(0x02, 1<<ch)`, `R(0x40)`: 3 (4 si la lectura va con STOP) |
| `ad5593r_read_adc_raw(dev, ch, &code)` | Ídem sin convertir | `W(0x02, 1<<ch)`, `R(0x40)` |
| `ad5593r_read_temperature(dev, vref, &celsius)` | Sensor | `R(0x73)`, `W(0x02, 0x0100)`, `R(0x40)` |
| `ad5593r_set_dac(dev, ch, vref, volts)` | Escribe un DAC | `R(0x73)` (`DAC_RANGE`, que hace falta para convertir), `W(0x1ch, code)`. No comprueba la configuración del pin ni `ALL_DAC`; el header dice en una o dos frases que con `ALL_DAC` = 1 la escritura va a todos los DAC |
| `ad5593r_get_dac(dev, ch, vref, &volts)` | Lee el registro de entrada | `R(0x73)`, `R(0x5ch)` |
| `ad5593r_read_gpio(dev, &bits)` | Nivel de los pines de entrada | `R(0x60)` |
| `ad5593r_set_gpio(dev, ch, level)` | Cambia una salida | `R(0x79)`, `W(0x09, nuevo)`. Read-modify-write: **tiene que ser atómico** |

Notas:

- **Atómico con el bus tomado**: toda la secuencia de cada fila. Y además,
  desde afuera, la selección de `A0` (`ideas.md` §3 y §5). Si `board_debug` es
  Go, la selección y la llamada van en una sola función C.
- Puntero y lectura en la misma toma: si otro hilo escribe otro puntero en el
  medio, la lectura devuelve otra cosa. Con la forma de la figura 37 (STOP en
  el medio) son dos `i2c_xfer`, y el `i2c_lock` es lo único que los une.
- **`V_REF` es un parámetro** (`vref`, en voltios) de toda función que
  convierte a voltios o desde voltios (decisión del proyecto). No se guarda en
  la instancia ni se lee del chip: sirve igual con la referencia interna (2,5 V
  nominal, `EN_REF` = 1) que con una externa, cuyo valor el chip no informa.
  Qué valor pasar es un dato de la placa (P3).
- **Un `set_` valida sus argumentos y escribe; no consulta antes el estado del
  chip** (decisión del proyecto, `docs/DESIGN.md`). La única lectura previa de
  `set_dac` es el rango, que hace falta para convertir; no comprueba que el pin
  sea DAC ni `ALL_DAC`. Los riesgos van comentados junto a la función.
- `read_adc` **escribe** `ADC_SEQ`: es un `read_` (una medición) que necesita
  una selección previa, como `PAGE` en PMBus. Pisa la secuencia que haya dejado
  el firmware. *Recomendación*: que lo diga el header, y que la función no
  restaure la secuencia anterior (restaurarla no devuelve la posición dentro de
  la secuencia).
- `read_adc` sobre un pin que no es ADC (o DAC + ADC): no especificado qué
  devuelve si el pin no está en `ADC_CONFIG`. *Recomendación*: no comprobarlo
  (un `set_`/`read_` no consulta el estado, `docs/DESIGN.md`), y validar la
  marca de canal de la palabra.
- La conversión puede necesitar tiempo antes de leer (D6): la librería no
  duerme (`ideas.md` §3); si hace falta esperar, se mide primero (M5).
- `set_dac` no configura el pin como DAC. La configuración de los pines
  (`set_pin_function` o similar) queda fuera de la capa mínima: es la
  operación más peligrosa del chip y la hace hoy el firmware (P5). Si se
  agrega, se agrega con la secuencia de la sección 6 y los choques de D16
  medidos.
- Reset: fuera de la capa funcional; solo por `write_reg` (y el que lo use
  espera 250 µs sin tráfico, con el bus tomado).
- Lo que el firmware hace hoy con estos chips no está en `ideas.md` (P5):
  según `ideas.md` §9, la capa funcional se arma con lo que pida el ejemplo.

---

## 9. Cómo encaja en el contrato

El contrato (`device/ltc297x/LEEME.md` §1) supone registros con un código que
se leen y se escriben con `read_reg`/`write_reg`, un descriptor de seis campos
(`name`, `unit`, `code`, `size`, `pages`, `flags`) y `page` = 0 en un chip sin
páginas.

### Lo que entra como registro

Los 14 registros de control, uno por descriptor:

| Campo | AD5593R |
|---|---|
| `name` | El del datasheet (`"GEN_CTRL_REG"`) |
| `unit` | `""` |
| `code` | El nibble del registro, `0x0`–`0xF` (el puntero de escritura es `code`, el de lectura `0x70 \| code`) |
| `size` | 2 en todos |
| `pages` | 0 |
| `flags` | Abajo |

`read_reg` = `R(0x70 | code)`; `write_reg` = `W(code, raw)`; `update_reg` =
las dos bajo un `i2c_lock`. `raw` = `MSB << 8 | LSB`; el orden del bus no
aparece en la API.

| Registro | Flags propuestos |
|---|---|
| `NOP` | `R`, `W` |
| `ADC_SEQ` | `R`, `W`, `EFFECT` (cambia lo que convierte la próxima lectura) |
| `GEN_CTRL_REG` | `R`, `W`, `EFFECT`, `DANGER` (rango de DAC, `ALL_DAC`, `IO_LOCK`) |
| `ADC_CONFIG`, `PULLDWN_CONFIG`, `GPIO_INPUT`, `IO_TS_CONFIG` | `R`, `W`, `EFFECT`, `DANGER` (sueltan un pin que manejaba) |
| `DAC_CONFIG`, `GPIO_CONFIG`, `GPIO_OPENDRAIN_CONFIG` | `R`, `W`, `EFFECT`, `DANGER` (un pin empieza a manejar) |
| `GPIO_OUTPUT` | `R`, `W`, `EFFECT` (`DANGER` a decidir: es la salida normal de uso) |
| `LDAC_MODE` | `R`, `W`, `EFFECT`, `LIVE` (vuelve solo de `10` a `01`) |
| `PD_REF_CTRL` | `R`, `W`, `EFFECT`, `DANGER` (`EN_REF` contra una referencia externa, `PD_ALL`) |
| `SW_RESET` | `W`, `EFFECT`, `DANGER`, `CLEARS`; **sin `R`** (no se lee, tabla 16). Escribirlo da el `errno` de un NACK aunque funcione (7.3) |

Ninguno es `NVM`, `SLOW`, `READ_EFFECT` ni `SIGNED`. Todos `FMT_RAW`.

### Lo que no entra: ADC, DAC, temperatura y GPIO por canal (decisión del proyecto)

**ADC, DAC, temperatura y GPIO van solo en la capa funcional.** La capa de
registros tiene los 14 registros de control y nada más. El archivo `CONTRACT`
lleva `bus i2c` y `registers`, **sin `values`**: ningún descriptor tiene
formato físico, así que `decode`, `encode`, `read_value` y `write_value` no
existen para este chip.

Por qué no son registros del contrato:

| Dato | Motivo |
|---|---|
| Registro de entrada del DAC | Se escribe y se lee con dos punteros distintos (`0x1n` y `0x5n`), un canal por registro, y la lectura trae una marca en b[15:12] |
| Conversión del ADC | Leerla arranca una conversión y avanza la secuencia; para un canal dado hay que **escribir** `ADC_SEQ` antes |
| Temperatura | Igual que el ADC, con otra secuencia (`TEMP`) |
| Estado de los GPIO (`0x60`) | Solo lectura, sin código de registro, MSB no especificado |

Se descartaron poner el canal como página (registros virtuales con códigos
`0x40`, `0x50`, `0x60`, con un `read_reg` del ADC que escribe) y una variante
con solo el DAC como registro paginado. Una herramienta que quiera «leer el
DAC 3» usa la capa funcional con código propio por chip (`ideas.md` §3).

### Conversiones que dependen de otro registro (y de algo que no es registro)

| Valor | Depende de | Fuente |
|---|---|---|
| Voltios del DAC | `GEN_CTRL_REG` b4 (`DAC_RANGE`) y `V_REF` | p17, p34 |
| Voltios del ADC | `GEN_CTRL_REG` b5 (`ADC_RANGE`) y `V_REF` | p18, p34 |
| Temperatura | `GEN_CTRL_REG` b5 y `V_REF` | p19 |
| `V_REF` | 2,5 V con la interna (`PD_REF_CTRL` b9 `EN_REF` = 1); con una externa, **una tensión que no se lee** | p19, p41 |

Cómo se resuelve (decisión del proyecto): las conversiones viven solo en la
capa funcional. El rango se lee de `GEN_CTRL_REG` en la misma toma del bus que
la medición o la escritura, cada vez; **`V_REF` es un parámetro de la
función**, que la aplicación pasa como dato de la placa. Nada se guarda en la
instancia y nada se deduce de `EN_REF`.

### Otros puntos que no encajan del todo

| Punto | Comentario |
|---|---|
| Escritura sin ACK (`SW_RESET`) | `write_reg` va a devolver el `errno` de un NACK. O se acepta y se documenta, o `write_reg` de `SW_RESET` traduce ese `errno` a 0 (sin poder distinguirlo de un chip ausente). Además pide 250 µs sin tráfico, y la librería no duerme |
| Lectura y escritura con punteros distintos | Lo resuelve el driver por dentro; el descriptor no lo necesita |
| `IO_LOCK` | Escrituras ignoradas sin error: un `write_reg` «exitoso» que no hizo nada |
| Tres chips en una dirección | No afecta al contrato: cada instancia tiene `addr` = `0x10` (o `0x11`) y la aplicación selecciona. `init` se llama una vez por chip, con su selección |
| `init` | Identificación por el patrón de la lectura de DAC (sección 1). No hay identidad fuerte, y no detecta dos AD5593R en la misma dirección: eso depende de la selección por `A0` de la aplicación |
| Bits de un mismo pin repartidos en ocho registros | La «función de un pin» no está en ningún registro solo; es asunto de la capa funcional |

---

## 10. Dudas y discrepancias

### 10.1 Ambigüedades y contradicciones del datasheet

- **D1. Alcance de `IO_LOCK`**: la tabla 19 dice «the I/Ox pin configuration
  register» (singular, p33); p22 «writes to the configuration registers are
  ignored»; p23 «any writes to the pin configuration registers are ignored».
  No dice cuáles son los «pin configuration registers» (¿incluye
  `GPIO_OUTPUT`? ¿`PD_REF_CTRL`? ¿`GEN_CTRL_REG`?). Si incluyera a
  `GEN_CTRL_REG`, el bloqueo solo se sacaría con un reset. Medir (M8).
- **D2. Figura 38**: dibuja «ACK. BY MASTER» en el LSB antes del STOP (p21). En
  I2C el último byte leído lleva NACK, como en la figura 37. Además p21 dice
  «Both bytes are acknowledged by the master, as shown in Figure 37», y la
  figura 37 muestra NACK en el LSB.
- **D3. `LDAC_MODE` = `11`** no está definido (tabla 23, p37). La vuelta
  automática de `10` a `01` está en el texto (p24) y no en la tabla.
- **D4. Lectura del ADC con `REP` = 0** después de terminar la secuencia: «the
  ADC clocks out the last result on subsequent I2C reads» (p25). No dice si
  vuelve a convertir el último canal o repite el dato viejo, ni qué pasa en
  una nueva transacción después de un STOP.
- **D5. Lugar del sensor en la secuencia**: «added to the ADC sequence» (p19),
  sin decir en qué posición.
- **D6. Tiempo de conversión contra el reloj**: la conversión empieza en el ACK
  de la dirección de lectura y el MSB sale inmediatamente (figura 39); la
  conversión dura hasta 2 µs (20 µs la de temperatura sin buffer). El datasheet
  no dice si el chip estira SCL ni si la palabra que sale es la de esa
  conversión o la anterior. *Deducción* (sección 2): los cuatro bits de marca
  salen antes que el primer bit de dato, al menos 10 µs después del ACK a
  400 kHz, así que el riesgo queda acotado a la temperatura sin buffer (y a
  D21).
- **D7. STOP o START repetido entre puntero y lectura**: el datasheet admite las
  dos (p21, figuras 37 y 38). Linux usa siempre STOP (dos transferencias). No
  hay nada que diga que una sea más segura; medir las dos (M2).
- **D8. Valor del reset por software**: el texto dice `0x0DAC` (p19, p26); la
  tabla 30 define `SW_RESET` = b[10:0] = `10110101100` (`0x5AC`) con b[15:11]
  reservados. `0x0DAC` tiene b11 = 1, un bit reservado. Se toma `0x0DAC`.
- **D9. Figura 41**: dibuja `0b1010XXX` y `0bXXXXXXX` (siete bits por byte,
  p24). Es un error de dibujo: el texto y la tabla 32 dan 16 bits.
- **D10. 4095 contra 4096**: la ecuación del DAC divide por 2^12 = 4096 (p17);
  la fórmula de temperatura multiplica por 4095 (p19). El ADC no tiene ecuación.
- **D11. Histogramas del ADC** (figuras 10 y 11, p9): «V_IN = 1.5V, GAIN = 1,
  EXTERNAL REFERENCE = 2.5V» y códigos 2520–2530, cuando lo ideal es ≈ 2458
  (diferencia de ≈ 43 mV, muy por encima de los errores de p3). Algún dato de la
  leyenda está mal; no usar como vector.
- **D12.** Retirada en la revisión: la fórmula de temperatura con `G` = 2 está
  bien escrita en el PDF (p19, con paréntesis); el error venía de
  `pdftotext -layout`. Se conserva el número para no romper referencias.
- **D13. Corriente de entrada del ADC** (p18): las dos fórmulas dicen «for
  buffered mode», y el «+1 nA» se describe como «leakage current associated
  with unbuffered mode» mientras se suma en la de buffer. Sin impacto en la
  librería.
- **D14. «A data bit is ignored»** en `GPIO_OUTPUT` (p26): no dice si el bit se
  guarda o no. Decide qué nivel toma un pin al convertirse en salida.
- **D15. Escritura de DAC a un pin que no es DAC**: no especificado si el
  registro de entrada la acepta. `ALL_DAC` habla de «all channels configured as
  DACs» (p34), lo que sugiere que el resto no se toca en ese modo.
- **D16. Regla de la última escritura** (p23): no dice si borra los bits de
  los otros registros ni si una reescritura sin cambio cuenta como «última
  escritura» (sección 6).
- **D17. Puntero al encender, lecturas sueltas, lecturas de 1 byte y
  escrituras cortas**: no especificados (sección 2).
- **D18. Referencias cruzadas**: p22 dice «Table 11 shows the control register
  map» (es la tabla 10). La tabla 10 mezcla `DAC_WR` (`0x10`, un modo del
  puntero) con los registros de control. `DAC_CH_SEL_WR` y `DAC_CH_SEL_RD` son
  de 4 bits (b[3:0], tablas 12 y 14) pero solo definen valores de 3 bits; p24
  dice «Bits[2:0] determine which DAC».
- **D19. Lectura de GPIO**: el MSB de la palabra y el valor de los bits de
  pines que no son entrada, no especificados (p26).
- **D20. Lectura de DAC durante una secuencia** prohibida (p24) sin definir
  «sequence taking place» (¿con `REP` = 1 entre transacciones?).
- **D21. 5 y 20 µs del sensor de temperatura**: la tabla 2 (p5) los llama
  «Track Time»; p19 dice «The temperature conversion takes 5 μs with the ADC
  buffer enabled and 20 μs when the buffer is disabled». Importa para saber si
  ese tiempo transcurre antes del ACK de la lectura (seguimiento, después de
  escribir `ADC_SEQ`) o mientras sale la palabra (conversión, D6).
- **D22. Pin sin función**: cada registro de función dice para el 0 «The I/O
  pin function is determined by the pin configuration registers» (tablas 20 a
  29, p34–p43); ninguno define qué hace el pin si su bit está en 0 en todos.
- **D23. `LDAC_MODE` de `01` a `00`**: la tabla 23 (p37) habla de las
  escrituras que vengan; no dice si el cambio copia lo pendiente en los
  registros de entrada (y mueve salidas DAC).
- La conversión a texto coincide con el PDF en las tablas y el texto; las
  figuras de tiempo (36–42) son imágenes y sus descripciones en la conversión
  son correctas salvo detalles (la conversión transcribe bien D2 y D9).

### 10.2 Diferencias con `ideas.md` y la documentación del proyecto

- `ideas.md` §5 dice «tres AD5593R en `0x10`, separados por un pin `A0`». Con un
  solo bit de dirección, los chips no elegidos están en la otra dirección
  (`0x11` si el elegido está en `0x10`), y **están juntos** (sección 1). Eso no
  figura en `ideas.md` y hace que haya una dirección prohibida en ese bus (P1).
- `bus/i2c/LEEME.md` (`i2c_check`): `0x10` y `0x11` no están en la tabla de
  lecturas seguras, así que el escaneo hace ahí una lectura suelta de 1 byte.
  En un AD5593R eso lee según el último puntero (puede arrancar una conversión)
  y deja una palabra a medias; en la dirección de los dos chips no elegidos,
  además, contestan dos a la vez (P6).
- `ideas.md` §3 ubica al AD5593R en el nivel «mapa de registros» y no en
  «valores físicos». Coincide con la decisión del proyecto: `CONTRACT` sin
  `values`, y los voltios solo en la capa funcional, con `V_REF` como parámetro
  (sección 9).
- `ideas.md` §6 no dice en qué bus están los AD5593R.

### 10.3 Preguntas para el dueño del proyecto

- **P1. Selección por `A0`**: ¿qué nivel de `A0` marca al chip elegido? ¿Los
  otros dos quedan en la otra dirección (juntos) o la FPGA los deja en otra
  condición (por ejemplo, sin alimentación o detrás de un switch)? ¿Cuánto
  tarda el cambio de `A0` desde que la aplicación escribe el registro de la
  FPGA?
- **P2. Bus**: ¿en qué adaptador están (`i2c-0` a `i2c-3`)? ¿Comparten bus con
  otros chips (importa para los 250 µs sin SCL del reset)?
- **P3. Referencia**: ¿se usa la interna (`EN_REF` = 1) o hay una externa en el
  pin `V_REF`? Si es externa, ¿de cuánto? ¿Es igual en los tres chips? Es el
  valor que la aplicación pasa como `vref` a la capa funcional (sección 8). Si
  hay externa, `EN_REF` = 1 es peligroso (sección 7).
- **P4. Identificación**: ¿se acepta la del patrón de lectura de DAC (sección
  1)? ¿`init` exige también los bits reservados en 0?
- **P5. Configuración de cada canal en la placa**: para cada uno de los tres
  chips y cada `I/O0`–`I/O7`: función (ADC, DAC, ADC + DAC, entrada, salida
  push-pull o drenador abierto, tres estados, pull-down), qué red tiene
  conectada y qué hay del otro lado. ¿Qué escribe hoy el firmware (y en qué
  orden) y qué lee? ¿Usa `ADC_RANGE`/`DAC_RANGE` en ×2? ¿Usa `LDAC`,
  `ALL_DAC`, `IO_LOCK`, el buffer del ADC, el sensor de temperatura?
- **P6. `i2c_check`**: ¿se agregan `0x10` y `0x11` a la tabla de direcciones
  con lectura segura (por ejemplo `R(0x7B)`, `PD_REF_CTRL`) o a la de
  direcciones que no se tocan?
- **P7. `/RESET`**: ¿está atado a `V_LOGIC` o lo maneja la FPGA? ¿`V_DD` y
  `V_LOGIC` de cuánto son (decide si `G` = 2 con 2,5 V llega a 5 V)?
- **P8. Reset por software en la librería**: ¿entra en la capa de registros
  (con el NACK final como resultado esperado) o se deja afuera?
- **P9.** Resuelta: `set_dac` no comprueba `ALL_DAC` (un `set_` no consulta el
  estado); el riesgo se documenta junto a la función.
- **P10.** Resuelta: ADC, DAC, temperatura y GPIO solo en la capa funcional;
  `CONTRACT` sin `values` (sección 9).
- **P11. Lecturas de ADC del firmware**: ¿el firmware deja una secuencia con
  `REP` = 1 y lee después con lecturas sueltas? Si es así, cualquier lectura
  de otro programa le cambia el puntero.

### 10.4 Qué conviene medir en la placa

Todo con lecturas de registro con puntero (`R(0x7r)`, `R(0x5n)`, `R(0x60)`),
con el firmware detenido, con el bus tomado y `A0` fijado para cada chip, salvo
donde se dice.

- **M1.** Los 13 registros legibles de cada uno de los tres chips, antes y
  después de que corra el firmware: da la configuración real de cada canal, la
  referencia (`EN_REF`) y los rangos. Responde buena parte de P3 y P5.
- **M2.** La misma lectura con START repetido (figura 38) y con STOP en el
  medio (figura 37): ¿dan lo mismo en DesignWare y en OpenCores?
- **M3.** Lectura de DAC de los ocho canales (`0x50`–`0x57`): ¿b15 = 1 y
  b[14:12] = n también en pines que no son DAC (identificación)?
- **M4.** `R(0x60)`: qué trae el MSB y qué valen los bits de pines que no son
  entrada.
- **M5.** Con acuerdo (escribe `ADC_SEQ`, no mueve pines): un canal que ya sea
  ADC, `W(0x02, 1<<n)` y varias `R(0x40)` seguidas; comparar con la tensión
  medida con un multímetro. Ver si la primera lectura después de escribir la
  secuencia es correcta (D6), si el chip estira el reloj (osciloscopio), y qué
  pasa con `REP` = 0 en lecturas siguientes (D4). Repetir con `TEMP` (D5).
- **M6.** Dirección de los chips no elegidos: con cada selección, ¿qué
  direcciones dan ACK? Solo con una lectura con puntero inocuo (`R(0x7B)`),
  nunca una escritura (P1).
- **M7.** Con acuerdo y en un pin sin nada conectado (o que el dueño indique):
  la regla de la última escritura (D16). Escribir `ADC_CONFIG` en un pin con
  pull-down y releer `PULLDWN_CONFIG`; reescribir `PULLDWN_CONFIG` con el mismo
  valor y ver qué función toma el pin. Si se puede, ver también qué hace un pin
  con todos sus bits de función en 0 (D22).
- **M8.** Con acuerdo: `IO_LOCK` = 1, intentar escribir un registro de
  configuración y `GEN_CTRL_REG`, releer (D1), y desbloquear.
- **M9.** Con acuerdo: el `errno` que da el reset por software en cada
  adaptador (7.3), y que el chip responda bien después de 250 µs.
- **M10.** Con acuerdo y escrituras: en un canal DAC conocido, un `set_dac` de
  un paso y su vuelta, midiendo la salida; con `LDAC_MODE` = `01`, ver que la
  salida no cambia hasta `10` y que el modo vuelve a `01`.
- **M11.** Con acuerdo y escrituras, en el mismo canal DAC: con `LDAC_MODE` =
  `01`, escribir un código nuevo y después `LDAC_MODE` = `00` (no `10`): ¿la
  salida toma el código pendiente o se queda hasta la próxima escritura (D23)?

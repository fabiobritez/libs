# MAX31730: tabla de registros

Tabla de registros del MAX31730 sacada del datasheet, como paso previo al
driver `max31730`. No es código: es la referencia contra la que se escribe y
se revisa el driver. Es el primer chip del proyecto que no es PMBus, así que
la sección 8 revisa el contrato de dispositivos contra él.

## Fuentes y convenciones

- Datasheet del MAX31730, **Rev. 2 (4/15)** (historial de revisiones, p48),
  48 páginas: `max31730.pdf` del repositorio de datasheets, y su conversión a
  texto `output/max31730/max31730.llm.md`. Se leyó la conversión entera y se
  compararon con el PDF (`pdftotext -layout`) las tablas dudosas: mapa de
  registros (p22–p24), tablas 1 a 5 (p12–p14), registros `13h`, `36h`, `50h`
  y `51h` (p28, p41, p44), características eléctricas y de I2C (p3–p4) y la
  tabla 17 de direcciones (p46). En esas páginas la conversión coincide con el
  PDF; las contradicciones de la sección 9 son **del datasheet**, no de la
  conversión.
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie. En la tabla de registros, la columna
  `Ref` dice `mapa/detalle`: la página del mapa de registros (p22–p24) y la de
  la descripción del registro ("Register XXh", p24–p44).
- Lo que no está en el datasheet se marca **«no especificado»**. No se
  completó nada con lo que "suelen" hacer los sensores de temperatura de este
  tipo. Lo que es razonamiento propio va marcado *deducción*, y lo que es una
  propuesta, *recomendación*.
- Direcciones de registro en hexadecimal (`0x13` o `13h`, como el
  datasheet). Direcciones de bus siempre en **7 bits** salvo que se diga otra
  cosa: el datasheet usa la forma de 8 bits (sección 1).
- Todos los registros son "SRAM, Volatile" (cada "Register XXh", p24–p44): no
  hay EEPROM ni nada que sobreviva a un corte de alimentación o a un POR.
- Los nombres de registros y bits quedan en inglés, como en el datasheet.
- Canales: el datasheet los llama *Local*, *Remote 1*, *Remote 2* y *Remote 3*.
  En este documento, cuando hace falta un número: canal 0 = local, canales 1 a
  3 = remotos. Es la numeración de los bits de casi todos los registros de bits
  (b0 = local, b1..b3 = remoto 1..3).

---

## 1. Identificación y direcciones

### Dirección

Una sola entrada de selección, `ADD`, **muestreada al encender**: "Sampled at
power-up. One of eight possible addresses can be selected by connecting ADD
to GND, or connecting ADD to a grounded resistor." (p7). Tabla 17 (p46):

| Resistencia de `ADD` a GND | Dirección en la tabla (8 bits, W) | 7 bits |
|---|---|---|
| 15 kΩ a 39 kΩ | `0x9E` | `0x4F` |
| 9,31 kΩ | `0x9C` | `0x4E` |
| 6,81 kΩ | `0x9A` | `0x4D` |
| 4,75 kΩ | `0x98` | `0x4C` |
| 3,01 kΩ | `0x3E` | `0x1F` |
| 1,69 kΩ | `0x3C` | `0x1E` |
| 750 Ω | `0x3A` | `0x1D` |
| 0 (< 250 Ω) | `0x38` | **`0x1C`** |

"Resistor value tolerence must be ±5% of the listed values." (p46).

- **La tabla está en la forma de 8 bits** (dirección desplazada, con R/W = 0).
  El datasheet no lo dice; es *deducción*: los ocho valores son pares, y la
  dirección de alerta también está escrita así ("alert response slave address
  (19h)", p11, que es `0x0C` en 7 bits con R/W = 1). La placa lo confirma: el
  chip responde en `0x1C` = `0x38` / 2, que corresponde a `ADD` a GND.
- **Cuidado al leer la tabla como de 7 bits**: `0x3E` es, en 7 bits, la
  dirección de un SX1509B en `i2c-1` de la placa de referencia (`ideas.md` §6), y `0x4D`
  (7 bits, `ADD` con 6,81 kΩ) es la del EMC2305 en ese mismo bus. No hay
  conflicto en la placa de referencia porque el MAX31730 está en `i2c-0`, pero una tabla de
  direcciones mal convertida pondría al chip en `0x38`–`0x3E`.
- El dibujo de la aplicación típica (p1) muestra `ADD` con una resistencia a
  GND. En la placa de referencia, por la dirección, `ADD` está a GND o con menos de 250 Ω.
- Cambiar `ADD` con el chip encendido no cambia la dirección hasta el próximo
  encendido (*deducción* sobre "Sampled at power-up", p7). Si el bit `POR` de
  `0x13` vuelve a muestrear `ADD`: no especificado.
- **Alert Response Address (ARA)**: `0x0C` (7 bits). El chip responde ahí
  **solo en modo interrupción**: "The device responds to the ARA only when in
  interrupt mode." (p11). El modo de fábrica es comparador (`0x13` b4 = 1,
  p28), así que con la configuración de fábrica no responde en `0x0C`. Ver la
  sección 2 y la sección 6.
- No hay dirección global ni "general call" documentada.

### Variantes

El datasheet cubre un solo modelo en dos encapsulados (p6, p47):

| Parte | Encapsulado | Diferencia |
|---|---|---|
| `MAX31730AUB+`, `MAX31730AUB+T` | µMAX de 10 pines | Un solo `DXN` compartido por los tres canales remotos (p6) |
| `MAX31730ATC+`, `MAX31730ATC+T` | TDFN de 12 pines, 3 mm × 3 mm, con pad expuesto | `DXN1`, `DXN2`, `DXN3` separados (p6) |

`T` = cinta y carrete (p47). El mapa de registros, las direcciones y la
identidad son los mismos para los dos: el datasheet no da ninguna diferencia de
registros entre encapsulados. No hay otras direcciones de fábrica ni otros
modelos en este datasheet.

### Identificador

| Registro | Valor | Fuente |
|---|---|---|
| `0x50` Manufacturer ID | `0x4D` | Mapa (p24); "Factory Default Value: 4Dh" y bits `0100 1101` (p44) |
| `0x51` Revision Code | `0x01` según el mapa y el "Factory Default Value"; **`0x00` según la fila de bits** del mismo registro | p24, p44 (ver D1) |

- **No hay un registro de identificador de dispositivo.** `0x50` es un código
  de fabricante ("Contains the code for the Manufacturer's ID for the device",
  p44) y `0x51` es la revisión del dado ("Read die revision", p24). `0x4D` es
  la "M" en ASCII; que lo compartan otros sensores del mismo fabricante no lo
  dice este datasheet, pero es *deducción* razonable que no identifica al
  modelo: un `init` que solo mira `0x50` acepta cualquier chip de ese
  fabricante que tenga `0x4D` en `0x50`. Ver la pregunta P1.
- El programa de escaneo del proyecto (`bus/i2c/board/i2c_check.c`) ya lo
  identifica así: `0x50` == `0x4D`, e informa `0x51` sin compararlo.

### Lecturas seguras para un `init` que solo lee

Lo que el datasheet permite decir:

1. **Todas las lecturas deben ser read byte (o lecturas de varios bytes) con
   byte de registro.** Nunca un receive byte suelto: lee el registro que haya
   quedado apuntado (p9, p10), que puede ser uno que se borra al leer (`0x32`,
   `0x33`, `0x36`). El puntero inicial al encender: no especificado.
2. **No leer `0x32`, `0x33` ni `0x36`**: se borran al leer, y en modo
   interrupción leer `0x32`/`0x33` además libera el pin `THERM` (p15). Tampoco
   lecturas de varios bytes que los incluyan: por el autoincremento (p9), una
   lectura de 2 bytes desde `0x31` lee también `0x32`, y una desde `0x35` lee
   `0x36`. Ni lecturas con PEC: el byte "de PEC" es el registro siguiente.
3. **No leer `0x0C`** (ARA): en modo interrupción borra la alerta (p11).
4. No leer direcciones que no están en el mapa (`0x08`–`0x0F`, `0x1D`–`0x1F`,
   `0x28`–`0x2F`, `0x37`–`0x3F`, `0x48`–`0x4F`, `0x52`–`0xFF`): qué devuelven
   y si responden con ACK, no especificado.
5. Leer un registro de temperatura tiene un efecto leve: congela el byte bajo
   hasta que se lea o pase el timeout (sección 2, "Coherencia"). No mueve
   nada que importe, pero `init` no lo necesita.

Lista propuesta (*recomendación*), sin efectos según el datasheet:

| Orden | Registro | Transacción | Para qué |
|---|---|---|---|
| 1 | `0x50` Manufacturer ID | read byte | Debe ser `0x4D`; si no, `-ENODEV` |
| 2 | `0x51` Revision Code | read byte | Guardarlo en la instancia; ¿compararlo? (P1, D1) |
| opcional | `0x13` Configuration | read byte | `EXTRANGE` (b1), que hace falta para decodificar toda temperatura (sección 8); `STOP` (b7) |

Alternativa equivalente para 1 y 2: una lectura de 2 bytes desde `0x50` (el
chip avanza el puntero, p9). Es lo que hace `i2c_check` con
`i2c_read_word(0x50)`: si el chip se porta como dice el datasheet, la palabra
LSB primero vale `0x014D` (o `0x004D`, D1).

Efecto inevitable de cualquier lectura con byte de registro: deja el puntero
apuntado a ese registro (sección 2, "Puntero de registro"). Solo importa a
quien use después un receive byte suelto.

*Recomendación*: que `init` rechace la dirección `0x0C` (ARA) con `-EINVAL`
sin tocar el bus, como ya hace `ltc297x_init` (`device/ltc297x/include/ltc297x.h`).

---

## 2. Protocolo

### Transacciones

"The device is SMBus 2.0 compatible and supports four standard SMBus
protocols: write byte, read byte, send byte, and receive byte, as well as
multibyte reads and writes (Figure 1)." (p9). Figura 1 (p10):

| Formato (figura 1) | Tramas | Equivalente en `i2c` |
|---|---|---|
| Write byte | S, dir+W, registro, dato, P | `i2c_write_byte` |
| Multiple write byte | S, dir+W, registro, dato, dato, …, P. "The register address then increments after each byte is written." (p9) | `i2c_xfer` con `tx` = registro + N datos |
| Read byte | S, dir+W, registro, Sr, dir+R, dato, NACK, P | `i2c_read_byte` |
| Multiple read byte | Igual, con N datos; "The register address then increments after each byte is read. Conclude the overall transaction with a NACK and a STOP condition." (p9) | `i2c_xfer` con `rx_len` = N |
| Send byte | S, dir+W, registro, P: "transmit a register address without a transfer of data" (p9) | `i2c_send_byte` |
| Receive byte | S, dir+R, dato, NACK, P: lee "the register that was previously selected"; "After this command completes, the address pointer does not increment." (p9) | `i2c_recv_byte` |

- **Read word y write word del SMBus no se nombran**, pero una lectura de 2
  bytes es exactamente un multiple read byte de N = 2, y una escritura de 2
  bytes un multiple write byte. Según `PENDIENTES.md`, una prueba en otra
  placa (no la de referencia) informó que el chip responde a lecturas de byte
  y de palabra; las salidas de esa prueba no están en el repositorio.
- **No hay block read ni block write** (con byte de cuenta), ni process call.
- **No hay PEC**: el datasheet no lo menciona en ningún lado (no especificado).
  *Deducción* importante: como las escrituras de varios bytes autoincrementan
  el registro (p9), **un byte de PEC agregado a una escritura se escribiría en
  el registro siguiente**. Un write byte a `0x13` con PEC escribiría el PEC
  en `0x14` (Custom Ideality Factor). **Lo mismo en las lecturas**: un read
  byte con PEC lee un byte más, que es el registro siguiente tomado como PEC.
  Un read byte de `0x31` con PEC lee `0x32` y lo borra; uno de `0x35`, `0x36`.
  El driver nunca debe usar PEC con este chip, y la herramienta tampoco.
- Frecuencia de reloj: hasta 400 kHz (`f_CLK`, p3). Mínimo: no especificado.
- El maestro tiene que dar al menos 300 ns de hold en SDA (nota 7, p4).

### Puntero de registro

- Lo fija el byte de registro de un write byte, read byte o send byte (p9,
  p10: "the register commanded by the last read-byte or write-byte
  transmission").
- **Avanza después de cada byte** en una lectura o escritura de varios bytes
  (p9).
- **No avanza** después de un receive byte (p9).
- **Después de un read byte o write byte simple, el puntero queda en ese mismo
  registro.** p9: "The shorter receive-byte protocol allows quicker
  transfers, provided that the correct register was previously selected by a
  read-byte instruction", y la figura 1 (p10): el receive byte lee "THE
  REGISTER COMMANDED BY THE LAST READ-BYTE OR WRITE-BYTE TRANSMISSION".
  `i2c_check` lo confirma en la placa (receive byte después de leer `0x51`,
  M2).
- Dónde queda el puntero después de una lectura o escritura **de varios
  bytes** (en el último registro tocado o en el siguiente): no especificado.
- Qué pasa al autoincrementar sobre un hueco del mapa (`0x07` → `0x08`) o al
  pasar de `0xFF`: no especificado. *Recomendación*: no hacer lecturas de
  varios bytes que crucen un hueco.
- Valor del puntero al encender y después de `POR`: no especificado.
- **Una lectura suelta** (receive byte sin selección previa, como
  `i2cdetect -r`) lee el registro que haya quedado apuntado por la última
  transacción de **cualquier** maestro o programa. Si quedó en `0x32`, `0x33` o
  `0x36`, **borra ese estado**. El datasheet advierte algo parecido para
  sistemas multimaestro: "a second master could overwrite the register byte
  without informing the first master" (p9). El firmware y una herramienta
  sobre el mismo bus son, a estos efectos, dos maestros.

### Orden de bytes

"The MSB is transmitted first." (p12). Cada valor de 16 bits ocupa dos
registros consecutivos: el byte alto (MSB) en la dirección par y el bajo (LSB)
en la siguiente (mapa, p22–p24). Una lectura de 2 bytes desde la dirección par
devuelve primero el MSB.

**Es el orden contrario al de `i2c_read_word`/`i2c_write_word`**, que arman la
palabra con el primer byte como LSB (`bus/i2c/include/i2c.h`: "Words go LSB
first"). Con este chip:

- `i2c_read_word(bus, 0x1C, 0x00, &w)` da `w` = `(LSB << 8) | MSB`: hay que
  invertir los bytes, o usar `i2c_xfer` con `tx` = {registro}, `rx_len` = 2.
- `i2c_write_word(bus, 0x1C, 0x20, v)` manda `0x20, v & 0xFF, v >> 8`: escribe
  el LSB en el registro MSB. Hay que pasar `v` invertido, o usar `i2c_xfer`
  con `tx` = {registro, MSB, LSB}.
- Una lectura o escritura de 2 bytes desde una dirección **impar** mezcla dos
  valores distintos (el LSB de uno y el MSB del siguiente).

### Coherencia de los valores de 16 bits

"When the first byte of a 2-byte temperature value is read, the device
prevents updates of the second byte's contents until the second byte has been
read. If the second byte has not been read within a SMBus timeout period
(nominally 35ms), it is again allowed to update." (p9).

- Una lectura de 2 bytes desde el MSB, en una sola transacción, es coherente.
- Dos read byte separados (MSB y después LSB) también, si el LSB se lee dentro
  del timeout. Leer el LSB primero no está protegido.
- Lo que no dice el datasheet: a qué registros se aplica exactamente ("a 2-byte
  temperature value": seguro las temperaturas `0x00`–`0x07`; si incluye
  `0x10`/`0x11`, no especificado; los umbrales y referencias no cambian solos),
  si "first byte" quiere decir el MSB o cualquiera de los dos, y qué pasa con
  esta ventana cuando el timeout de SMBus está deshabilitado (`0x13` b5 = 1).
- Escrituras: si el chip compara contra un umbral a medio escribir (MSB nuevo y
  LSB viejo) entre los dos bytes de una escritura, no especificado.
  *Recomendación*: escribir los umbrales con una sola escritura de 2 bytes.

### Timeout de bus

| Parámetro | Mín. | Típ. | Máx. | Fuente |
|---|---|---|---|---|
| `t_TIMEOUT` | 25 ms | — | 45 ms | p4 |

- Nota 8 (p4): "Holding the SDA line low for a time greater than t_TIMEOUT
  causes the device to reset SDA to the idle state of the serial-bus
  communication (SDA set high)."
- El texto de p9 dice "nominally 35ms" para la ventana de coherencia; la tabla
  no tiene valor típico (D15).
- **Se puede deshabilitar**: `0x13` b5 `TIMEOUT` = 1 (p28). De fábrica está
  habilitado (b5 = 0). Con el timeout deshabilitado, si el chip queda tirando
  SDA a 0, *deducción*: no se recupera solo, igual que un chip I2C puro
  (`ideas.md` §5).

### Alerta: `THERM`, ARA

- `THERM` es la única salida: drenador abierto, activa en bajo (p7). No hay un
  pin `ALERT` separado: "Can also be used as a SMBus alert output by setting
  the device to interrupt mode" (p7).
- **ARA** (`0x0C`, receive byte): "Upon receiving an interrupt signal, the host
  master can broadcast a receive-byte transmission to the alert response slave
  address (19h). Then, any slave device that generated an interrupt attempts to
  identify itself by putting its own address on the bus." (p11). Si responden
  varios, gana el de dirección más baja; el que pierde "continues to hold the
  THERM pin low until cleared" (p11).
- "Successful completion of the alert response protocol clears the output
  latch. If the condition that caused the alert still exists, the device
  reasserts the interrupt at the end of the next conversion." (p11). Solo en
  modo interrupción (p11).
- El formato exacto del byte que devuelve (la dirección en b[7:1] y qué en b0):
  no especificado en este datasheet.
- Dos sospechas sobre p11 (*deducción*, no confirmadas):
  - "In both cases, the thermal fault is cleared" (lectura del estado o ARA):
    un ARA podría borrar también los bits de `0x32`/`0x33`, no solo el latch
    de `THERM`.
  - "reading the status register associated with the fault": leer `0x32`
    quizás no suelte un `THERM` causado por una falla baja (que está en
    `0x33`), y al revés.
- **Una lectura en `0x0C`** con el chip en modo interrupción y una alerta
  pendiente devuelve su dirección y **suelta `THERM`** (borra el latch). En
  modo comparador (fábrica), no responde. En `i2c-0` de la placa de referencia también
  están los LTC2975, que responden en `0x0C` (`device/ltc297x/REGISTROS.md`,
  sección 1): una lectura ahí puede contestar cualquiera de ellos.

### Durante una conversión

- El chip convierte solo y todo el tiempo (modo continuo) mientras `STOP` = 0
  (p14). El bus sigue atendiendo durante la conversión: el datasheet no
  describe ningún estado "ocupado", ningún NACK por conversión en curso, ni
  ningún bit de "conversión lista". Lo único que protege la lectura es la
  regla de coherencia de arriba.
- Cambios de configuración que afectan la medición (idealidad, beta, filtro,
  offset) se aplican a las conversiones siguientes: "current temperature
  register values do not change until a new conversion has completed" (p17,
  idealidad); "do not change the results currently in the temperature
  registers or temperature conversion in progress" (p19, beta); "filtering
  begins after enabling the filter; the current register contents do not
  change" (p19). Para el offset: no especificado.
- Un cambio de umbral se refleja en los bits de estado en la conversión
  siguiente: "set again after the next conversion unless the fault is
  corrected, either by a change in the measured temperature or by a change in
  the threshold temperature" (p15).
- `STOP` = 1 durante una conversión: "the conversion cycle is finished, then
  the device enters shutdown, and the temperature registers are updated." (p9).
- En standby (`STOP` = 1) los datos se conservan y el bus sigue activo (p9).

### Tiempos

| Parámetro | Condición | Valor | Fuente |
|---|---|---|---|
| Conversión por canal | β compensation deshabilitada | 100 ms máx. | p3 |
| Conversión por canal | β compensation habilitada | 150 ms máx. | p3 |
| Conversión de todos los canales | β compensation deshabilitada | 350 ms máx. | p3 |
| Conversión de todos los canales | β compensation habilitada | no especificado | — |
| Detección de falla de diodo | al principio de cada canal | "approximately 3ms" | p17 |
| Tasa de actualización | — | no es programable; no especificada aparte del tiempo de conversión | — |
| Primera conversión después de encender | — | no especificado | — |
| Tiempo después de `POR` (`0x13` b6) | — | no especificado | — |
| ONE SHOT hasta el resultado | — | no especificado (*deducción*: un ciclo, ≤ 350 ms sin beta) | — |
| Umbral de POR (V_DD subiendo) | — | 2,65 V típ., 2,8 V máx.; histéresis 110 mV típ. | p3 |

- Orden de conversión: remoto 1, remoto 2, remoto 3, local (p8).
- Un canal deshabilitado se saltea (p13); un canal con falla de diodo se
  abandona después de la detección y se pasa al siguiente (p17). El ciclo
  real es más corto que 350 ms si hay canales salteados (*deducción*).
- El máximo por canal (100 ms) y el del ciclo completo (350 ms) son cotas
  independientes: 4 × 100 ms = 400 ms no contradice los 350 ms. Para esperar
  un ciclo completo sin beta compensation vale **350 ms**.
- Hasta la primera conversión, los registros de temperatura valen su POR,
  `0x00` (mapa, p22): se leen como 0 °C. No hay forma documentada de saber si
  ya hubo una conversión.

---

## 3. Formatos

### Temperatura, umbrales y referencias (16 bits)

Tabla 1 (p12): mismo formato para temperatura (`0x00`–`0x07`), temperatura
más alta (`0x10`/`0x11`), umbrales (`0x20`–`0x27`, `0x30`/`0x31`) y
referencias (`0x40`–`0x47`).

| Byte | b7 | b6 | b5 | b4 | b3 | b2 | b1 | b0 |
|---|---|---|---|---|---|---|---|---|
| MSB (D15–D8) | signo | 64 | 32 | 16 | 8 | 4 | 2 | 1 |
| LSB (D7–D0) | 0,5 | 0,25 | 0,125 | 0,0625 | 0 | 0 | 0 | 0 |

- 12 bits útiles (D15–D4), **complemento a dos**, LSB = 0,0625 °C, D3–D0 = 0
  (p12, p24–p25). Resolución ±0,0625 °C (p2).
- **Formato normal** (`EXTRANGE` = 0): `T = (int16_t)raw / 256` °C.
  Representable: −128 a +127,9375 °C. El chip **satura en `0x7FF0`**
  (+127,9375 °C): tabla 2 da `0x7FF0` para +128 y para +150 °C (p12). Qué
  devuelve por debajo de −64 °C: no especificado (es el límite del rango de
  medición).
- **Formato extendido** (`EXTRANGE` = 1): "the measured temperature is the
  value in the temperature register plus 64°C" (p12): `T = (int16_t)raw / 256
  + 64` °C. Máximo +191,9375 °C (p28). El mínimo, −64 °C, no lo da p28: es
  *deducción* (`0x8000` = −128, + 64), y coincide con la fila −64 °C de la
  tabla 2.
- Rango de medición remota: −64 a +150 °C (p1). Rango de operación del chip
  (y por lo tanto de la medición local): −40 a +125 °C (p1). Rango de medición
  local propio: no especificado.
- "when the extended format is selected, all limit and reference temperature
  registers must be written in this format. They are not automatically
  translated by toggling the extended format bit." (p12, repetido en cada
  registro de umbral y referencia). Ver la sección 6.
- Codificar: con `n = round(T × 16)` (normal) o `n = round((T − 64) × 16)`
  (extendido), y `n` dentro de −2048..2047, `raw = (uint16_t)(int16_t)(n * 16)`.
  Así D3–D0 quedan en 0 sin desplazar a la izquierda un entero negativo (que
  en C es comportamiento indefinido). Fuera de rango: el datasheet no dice qué hace el
  chip con un umbral fuera del rango de medición; la librería da `-ERANGE`
  (`ideas.md` §3, como en `pmbus`). *Recomendación*.

Tabla 2 (p12), ejemplos del datasheet (sirven como vectores de prueba):

| Temperatura | Normal | Extendido |
|---|---|---|
| +150 °C | `0x7FF0` (satura) | `0x5600` |
| +128 °C | `0x7FF0` (satura) | `0x4000` |
| +127 °C | `0x7F00` | `0x3F00` |
| +125 °C | `0x7D00` | `0x3D00` |
| +64 °C | `0x4000` | `0x0000` |
| +25 °C | `0x1900` | `0xD900` |
| +0,5 °C | `0x0080` | `0xC080` |
| 0 °C | `0x0000` | `0xC000` |
| −0,5 °C | `0xFF80` | `0xBF80` |
| −25 °C | `0xE700` | `0xA700` |
| −55 °C | `0xC900` | `0x8900` |
| −64 °C | `0xC000` | `0x8000` |
| Diode Fault | `0x0000` | `0x0000` |

Valores de fábrica en este formato (con `EXTRANGE` = 0): umbral alto
`0x7F00` = +127 °C; umbral bajo `0xC900` = −55 °C; referencias `0x0000` = 0 °C
(mapa, p23–p24).

### Códigos especiales: diodo abierto o en corto

- Con falla de diodo (DXP/DXN abiertos, en corto entre sí, a GND o a V_DD),
  "the temperature data for the channel is stored as 0°C (0000h in normal
  format)" (p17), y se pone el bit del canal en `0x36` (p17, p41). Lo mismo con
  beta compensation habilitada y un transistor de β < 0,09: "The diode fault
  bit is set for the corresponding channel and the temperature registers
  updated with 0000h." (p19).
- **El código `0x0000` no se distingue de una medición real**: en formato
  normal es 0 °C; en formato extendido, según la regla de "+64 °C", es
  +64 °C. La tabla 2 pone `0x0000` en las dos columnas (p12) (D27).
- La falla de diodo no baja `THERM` ni deja detectar umbrales del canal (p17).
- El canal local no tiene falla de diodo (`0x36` b0 reservado, "Always 0",
  p41).
- *Deducción*: la única forma de saber si una lectura de `0x0000` es válida es
  leer `0x36`, que **se borra al leer** (sección 6). Y antes de la primera
  conversión las temperaturas también valen `0x0000`.

### Custom Offset (`0x16`, 8 bits)

"-14.875°C + b[7:0]/8 = Temperature Offset" (p21, p29). Sin signo, LSB =
0,125 °C, b7 pesa 16 °C (tabla 14, p21).

| Código | Offset |
|---|---|
| `0x00` | −14,875 °C |
| `0x77` (POR) | 0 °C |
| `0x78` | +0,125 °C |
| `0xFF` | +17,0 °C |

- Rango −14,875 a +17 °C (p21). Codificar: `b = round((offset + 14,875) × 8)`.
- Hay **un solo offset** para todos los canales; `0x17` elige a qué canales
  remotos se aplica (b1..b3; b0 reservado: el canal local no tiene offset,
  p21, p30).
- "The offset value does not affect the value in the highest temperature
  registers." (p21, p30).
- Si el offset se aplica en formato extendido igual: no especificado.

### Custom Ideality Factor (`0x14`, 8 bits)

Registro de 8 bits, D7–D0 todos R/W (p28); los códigos válidos son `0x00` a
`0x3F` y los ≥ `0x40` son "Not Valid" (p18). Código → factor de idealidad n
(tabla 9, p17–p18). **No es lineal exacto**:
hay que usar la tabla. Por defecto n = 1,008 (`0x18`), que es también el valor
fijo cuando el canal no usa el factor propio (p17).

| Cód. | n | Cód. | n | Cód. | n | Cód. | n |
|---|---|---|---|---|---|---|---|
| `0x00` | 0,9844 | `0x10` | 1,0000 | `0x20` | 1,0161 | `0x30` | 1,0328 |
| `0x01` | 0,9853 | `0x11` | 1,0010 | `0x21` | 1,0171 | `0x31` | 1,0338 |
| `0x02` | 0,9863 | `0x12` | 1,0020 | `0x22` | 1,0182 | `0x32` | 1,0349 |
| `0x03` | 0,9873 | `0x13` | 1,0030 | `0x23` | 1,0192 | `0x33` | 1,0360 |
| `0x04` | 0,9882 | `0x14` | 1,0040 | `0x24` | 1,0202 | `0x34` | 1,0370 |
| `0x05` | 0,9892 | `0x15` | 1,0050 | `0x25` | 1,0213 | `0x35` | 1,0381 |
| `0x06` | 0,9902 | `0x16` | 1,0060 | `0x26` | 1,0223 | `0x36` | 1,0392 |
| `0x07` | 0,991 (sic, D12) | `0x17` | 1,0070 | `0x27` | 1,0233 | `0x37` | 1,0402 |
| `0x08` | 0,9921 | `0x18` (POR) | 1,0080 | `0x28` | 1,0244 | `0x38` | 1,0413 |
| `0x09` | 0,9931 | `0x19` | 1,0090 | `0x29` | 1,0254 | `0x39` | 1,0424 |
| `0x0A` | 0,9941 | `0x1A` | 1,0100 | `0x2A` | 1,0265 | `0x3A` | 1,0435 |
| `0x0B` | 0,9950 | `0x1B` | 1,0110 | `0x2B` | 1,0275 | `0x3B` | 1,0445 |
| `0x0C` | 0,9960 | `0x1C` | 1,0120 | `0x2C` | 1,0286 | `0x3C` | 1,0456 |
| `0x0D` | 0,9970 | `0x1D` | 1,0130 | `0x2D` | 1,0296 | `0x3D` | 1,0467 |
| `0x0E` | 0,9980 | `0x1E` | 1,0141 | `0x2E` | 1,0307 | `0x3E` | 1,0478 |
| `0x0F` | 0,9990 | `0x1F` | 1,0151 | `0x2F` | 1,0317 | `0x3F` | 1,0489 |

- "≥ 0x40: Not Valid" (p18). Qué hace el chip si se escribe: no especificado.
- Un solo factor para todos los canales; `0x15` elige qué canales remotos lo
  usan (p18).

### Beta Value (`0x1A`–`0x1C`, 4 bits, solo lectura)

Tabla 12 (p20), b[3:0] → β mínimo; b[7:4] reservados:

| Código | β (mín.) | Código | β (mín.) |
|---|---|---|---|
| `0x0` (POR) | 0,67 | `0x6` | 0,15 |
| `0x1` | 0,50 | `0x7` | 0,13 |
| `0x2` | 0,36 | `0x8` | 0,11 |
| `0x3` | 0,30 | `0x9` | 0,09 |
| `0x4` | 0,25 | `0xF` | "Low B Fault" |
| `0x5` | 0,20 | `0xA`–`0xE` | no especificado |

- Sin unidad (β es una ganancia de corriente). Solo tiene sentido con beta
  compensation habilitada en el canal (p32: "if enabled").
- "Low B Fault" coincide con β < 0,09 → falla de diodo y temperatura `0x0000`
  (p19). Que el código sea `0xF` en ese caso es *deducción* de la tabla.

### Filtro (`0x18`)

No tiene formato numérico: un bit por canal remoto. Habilitado, "average the
previous four conversions to determine the value stored in the temperature
registers" (p19). Ver D16 sobre el modo one-shot.

### Fault queue (`0x13` b[3:2])

`00` = 1 falla, `01` = 2, `10` = 4, `11` = 6 fallas consecutivas antes de
poner el bit de estado y bajar `THERM` (p14, p28). La tabla 5 (p14) lista b3
antes que b2 junto a los códigos `00`..`11`: b3 es el bit alto.

---

## 4. Tabla completa de registros

**46 registros de un byte**, todos los del mapa de registros (p22–p24), una
fila por dirección. Se contaron sobre la conversión y se compararon fila por
fila con el PDF. Forman **14 valores de 16 bits** (28 registros: 4
temperaturas, la temperatura más alta, 4 umbrales altos, 1 umbral bajo y 4
referencias) y **18 registros de 8 bits**. No hay páginas.

Columnas:

- **L/E**: R = solo lectura, R/W = lectura y escritura, según el **mapa**. Si
  la descripción del registro dice otra cosa, va en Efectos y en la sección 9.
- **Tam.**: `1` = registro de 8 bits; `MSB`/`LSB` = mitad de un valor de 16
  bits (leerlo junto con su par, sección 2).
- **Formato**: `T16` = temperatura de la sección 3 (complemento a dos, LSB
  0,0625 °C, normal o extendido según `0x13` b1); `Bits` = campo de bits
  (sección 5); `Ofs` = offset; `Ideal` = código de idealidad; `Beta` = código
  de β; `ID` = constante.
- **POR**: valor de fábrica ("Factory Default Value"), igual al del mapa salvo
  donde se indica.
- **Efectos**, abreviaturas:
  - `RO`: solo lectura.
  - `VIVO`: lo actualiza el chip en cada conversión.
  - `CONG`: leer el MSB congela el LSB hasta que se lea o pase el timeout (p9).
  - `BORRA`: **se borra al leer** (p15).
  - `THERM`: escribirlo (o leerlo, si dice `BORRA`) cambia o puede cambiar el
    pin `THERM`.
  - `MED`: escribirlo cambia la medición (las conversiones siguientes).
  - `CONV`: arranca o detiene conversiones, o cambia qué canales se convierten.
  - `FMT`: cambia cómo se interpretan otros registros.
  - `HIGH`: solo afecta el cálculo de la temperatura más alta (`0x10`/`0x11`).
  - `RSV`: tiene bits reservados.
  - `RESET`: puede volver todos los registros a su POR.

| Dir. | Nombre | L/E | Tam. | Formato | Unidad | POR | Efectos | Ref |
|---|---|---|---|---|---|---|---|---|
| `0x00` | Local Temperature MSB | R | MSB | T16 | °C | `0x00` | RO; VIVO; CONG | 22/24 |
| `0x01` | Local Temperature LSB | R | LSB | T16 | °C | `0x00` | RO; VIVO; b[3:0] = 0 | 22/25 |
| `0x02` | Remote 1 Temperature MSB | R | MSB | T16 | °C | `0x00` | RO; VIVO; CONG; `0x0000` con falla de diodo | 22/25 |
| `0x03` | Remote 1 Temperature LSB | R | LSB | T16 | °C | `0x00` | RO; VIVO | 22/25 |
| `0x04` | Remote 2 Temperature MSB | R | MSB | T16 | °C | `0x00` | RO; VIVO; CONG; `0x0000` con falla de diodo | 22/25 |
| `0x05` | Remote 2 Temperature LSB | R | LSB | T16 | °C | `0x00` | RO; VIVO | 22/26 |
| `0x06` | Remote 3 Temperature MSB | R | MSB | T16 | °C | `0x00` | RO; VIVO; CONG; `0x0000` con falla de diodo | 22/26 |
| `0x07` | Remote 3 Temperature LSB | R | LSB | T16 | °C | `0x00` | RO; VIVO | 22/26 |
| `0x10` | Highest Temperature MSB | R | MSB | T16 | °C | `0x00` | RO; VIVO; máximo de (temperatura − referencia) de los canales elegidos en `0x12`; sin offset (p21). CONG: no especificado | 22/26 |
| `0x11` | Highest Temperature LSB | R | LSB | T16 | °C | `0x00` | RO; VIVO | 22/27 |
| `0x12` | Highest Temperature Enable | R/W | 1 | Bits | — | `0x0F` | HIGH; RSV b[7:4] (tabla 4 dice POR 1 en esos bits, D2) | 22/27 |
| `0x13` | Configuration | R/W | 1 | Bits | — | `0x10` | CONV (`STOP`, `ONE SHOT`); RESET (`POR`); THERM (modo, fault queue); FMT (`EXTRANGE`); timeout de bus | 22/28 |
| `0x14` | Custom Ideality Factor | R/W | 1 | Ideal | — | `0x18` (n = 1,008) | MED (solo canales con `0x15` = 1); ≥ `0x40` no válido | 22/28 |
| `0x15` | Custom Ideality Enable | R/W | 1 | Bits | — | `0x00` | MED; RSV b[7:4], b0 | 22/29 |
| `0x16` | Custom Offset | R/W | 1 | Ofs | °C | `0x77` (0 °C) | MED (solo canales con `0x17` = 1); THERM indirecto (la temperatura corregida se compara con los umbrales, *deducción*) | 22/29 |
| `0x17` | Custom Offset Enable | R/W | 1 | Bits | — | `0x00` | MED; THERM indirecto; RSV b[7:4], b0 | 22/30 |
| `0x18` | Filter Enable | R/W | 1 | Bits | — | `0x00` | MED; RSV b[7:4], b0 | 23/31 |
| `0x19` | Beta Compensation Enable | R/W | 1 | Bits | — | `0x00` | MED; cambia el tiempo de conversión (150 ms) y el C_EXT máximo (200 pF, p2); puede marcar falla de diodo (β < 0,09); RSV b[7:4], b0 | 23/32 |
| `0x1A` | Beta Value Channel 1 | R | 1 | Beta | — | `0x00` | RO; VIVO; RSV b[7:4] | 23/32 |
| `0x1B` | Beta Value Channel 2 | R | 1 | Beta | — | `0x00` | RO; VIVO; RSV b[7:4] | 23/33 |
| `0x1C` | Beta Value Channel 3 | R | 1 | Beta | — | `0x00` | RO; VIVO; RSV b[7:4] | 23/33 |
| `0x20` | Local Thermal High Limit MSB | R/W | MSB | T16 | °C | `0x7F` | THERM | 23/33 |
| `0x21` | Local Thermal High Limit LSB | R/W | LSB | T16 | °C | `0x00` | THERM | 23/34 |
| `0x22` | Remote 1 Thermal High Limit MSB | R/W | MSB | T16 | °C | `0x7F` | THERM | 23/34 |
| `0x23` | Remote 1 Thermal High Limit LSB | R/W | LSB | T16 | °C | `0x00` | THERM | 23/34 |
| `0x24` | Remote 2 Thermal High Limit MSB | R/W | MSB | T16 | °C | `0x7F` | THERM | 23/35 |
| `0x25` | Remote 2 Thermal High Limit LSB | R/W | LSB | T16 | °C | `0x00` | THERM | 23/35 |
| `0x26` | Remote 3 Thermal High Limit MSB | R/W | MSB | T16 | °C | `0x7F` | THERM | 23/35 |
| `0x27` | Remote 3 Thermal High Limit LSB | R/W | LSB | T16 | °C | `0x00` | THERM | 23/36 |
| `0x30` | Thermal Low Limit (All Channels) MSB | R/W | MSB | T16 | °C | `0xC9` | THERM; **compartido por los 4 canales** | 23/36 |
| `0x31` | Thermal Low Limit (All Channels) LSB | R/W | LSB | T16 | °C | `0x00` | THERM; compartido | 23/36 |
| `0x32` | Thermal Status, High Temperature | R | 1 | Bits | — | `0x00` | RO; VIVO; **BORRA**; en modo interrupción leerlo suelta THERM; RSV b[7:4] | 23/37 |
| `0x33` | Thermal Status, Low Temperature | R | 1 | Bits | — | `0x00` | RO; VIVO; **BORRA**; en modo interrupción leerlo suelta THERM; RSV b[7:4] | 23/38 |
| `0x34` | THERM Mask | R/W | 1 | Bits | — | `0x00` | THERM; RSV b[7:4] | 24/39 |
| `0x35` | Temperature Channel Enable | R/W | 1 | Bits | — | `0x0F` | CONV (qué canales se convierten y si se detecta falla de diodo); RSV b[7:4] | 24/40 |
| `0x36` | Diode Fault Status | R (el detalle dice R/W en b[3:1], D4) | 1 | Bits | — | `0x00` | RO; VIVO; **BORRA**; no afecta THERM; RSV b[7:4], b0 ("Always 0") | 24/41 |
| `0x40` | Local Reference Temperature MSB | R/W | MSB | T16 | °C | `0x00` | HIGH | 24/41 |
| `0x41` | Local Reference Temperature LSB | R/W | LSB | T16 | °C | `0x00` | HIGH | 24/42 |
| `0x42` | Remote 1 Reference Temperature MSB | R/W | MSB | T16 | °C | `0x00` | HIGH | 24/42 |
| `0x43` | Remote 1 Reference Temperature LSB | R/W | LSB | T16 | °C | `0x00` | HIGH | 24/42 |
| `0x44` | Remote 2 Reference Temperature MSB | R/W | MSB | T16 | °C | `0x00` | HIGH | 24/43 |
| `0x45` | Remote 2 Reference Temperature LSB | R/W | LSB | T16 | °C | `0x00` | HIGH | 24/43 |
| `0x46` | Remote 3 Reference Temperature MSB | R/W | MSB | T16 | °C | `0x00` | HIGH | 24/43 |
| `0x47` | Remote 3 Reference Temperature LSB | R/W | LSB | T16 | °C | `0x00` | HIGH | 24/44 |
| `0x50` | Manufacturer ID | R (el detalle dice R/W, D5) | 1 | ID | — | `0x4D` | RO | 24/44 |
| `0x51` | Revision Code | R (el detalle dice R/W, D5) | 1 | ID | — | `0x01` (la fila de bits dice `0x00`, D1) | RO | 24/44 |

Notas:

- Lo que el datasheet **no** dice para ningún registro: qué pasa al escribir un
  registro de solo lectura, al escribir un bit reservado, o al leer o escribir
  una dirección fuera del mapa. *Recomendación*: la capa de registros no
  escribe registros R, `update_reg` conserva los bits reservados tal como los
  leyó, y `write_reg` los escribe en 0 (que es su POR en todos los registros
  menos, quizás, `0x12`, D2).
- Huecos del mapa: `0x08`–`0x0F`, `0x1D`–`0x1F`, `0x28`–`0x2F`, `0x37`–`0x3F`,
  `0x48`–`0x4F`, `0x52`–`0xFF`.
- La descripción del mapa para `0x13` menciona "filter" (p22), pero el filtro
  está en `0x18` (D9).
- `0x10`/`0x11` es un **valor relativo** si alguna referencia (`0x40`–`0x47`)
  no es 0: "Value in highest temperature register is the greater of all
  (temperature channel value minus the channel reference temperature value)"
  (p22). Con las referencias de fábrica (0) es la temperatura del canal más
  caliente. El chip no dice **qué** canal es.
- `0x10`/`0x11` y los canales deshabilitados (`0x35`) o con falla de diodo
  (`0x0000`): si entran en el máximo, no especificado.

---

## 5. Registros de bits

Los valores de POR de cada bit salen del valor de fábrica del registro, salvo
donde se dice. `RSV` = reservado.

### Highest Temperature Enable (`0x12`, p13, p27). POR `0x0F`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado. "Powers on with a value of 0" (p27); la tabla 4 (p13) dice POR 1 (D2) | 0 |
| b3 | Remote 3 | 1 = usar el remoto 3 para la temperatura más alta | 1 |
| b2 | Remote 2 | 1 = usar el remoto 2 | 1 |
| b1 | Remote 1 | 1 = usar el remoto 1 | 1 |
| b0 | Local | 1 = usar el canal local | 1 |

### Configuration (`0x13`, p14, p28). POR `0x10`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7 | `STOP` | 0 = ADC habilitado, conversión continua; 1 = standby: ADC apagado, ~2,5 µA, bus activo, datos conservados (p9, p28). Si llega durante una conversión, termina el ciclo y actualiza los registros (p9) | 0 |
| b6 | `POR` | Escribir 1: "enter the power-on state" (p28), "resets all registers to their POR conditions and then clears itself" (p14). Se borra solo | 0 |
| b5 | `TIMEOUT` | 0 = timeout de SMBus habilitado; 1 = deshabilitado (p28) | 0 |
| b4 | `INTERRUPT/COMPARATOR` | 0 = modo interrupción; 1 = modo comparador (p28) | 1 |
| b[3:2] | `FAULT QUEUE` | Fallas consecutivas antes de marcar estado y bajar `THERM`: `00` = 1, `01` = 2, `10` = 4, `11` = 6 (p28) | `00` |
| b1 | `EXTRANGE` | 0 = formato normal (máx. +127,9375 °C); 1 = extendido (máx. +191,9375 °C) (p28; la tabla 5, p14, lo dice al revés, D3). Afecta temperaturas, umbrales y referencias | 0 |
| b0 | `ONE SHOT` | Escribir 1 arranca un ciclo de conversiones de todos los canales habilitados; "All other bits in the Configuration register are ignored"; "After the conversion, the bit automatically resets to 0"; "can only be enabled within stop mode" (p28) | 0 |

Notas:

- **Modo comparador** (fábrica): `THERM` baja cuando una medición pasa un
  umbral y sube sola cuando vuelve, con 2 °C de histéresis: "requires the
  temperature to be 2°C less than the high thermal limit and 2°C greater than
  the low thermal limit" (p12). Histéresis 2 °C típica, solo comparador (p3).
- **Modo interrupción**: `THERM` baja con una falla y queda bajo hasta que se
  lee el registro de estado correspondiente o se completa un ARA; vuelve a bajar
  al final de la conversión siguiente si la condición sigue (p11, p15). La
  interrupción no detiene las conversiones (p11).
- `ONE SHOT` con `STOP` = 0: no especificado qué pasa (solo "can only be
  enabled within stop mode"). Que "All other bits ... are ignored" quiera
  decir "no se escriben" (y la configuración queda como estaba) o "no
  importan": ambiguo (D22). Si el bit se puede leer en 1 mientras dura la
  conversión, para saber cuándo terminó: el detalle dice "After the
  conversion, the bit automatically resets to 0" (p28), que lo sugiere, pero
  no está especificado como mecanismo de espera.
- Qué pasa con `THERM`, el puntero y la dirección (`ADD`) después de `POR`: no
  especificado. *Deducción*: vuelve a modo comparador con los umbrales de
  fábrica.

### Custom Ideality Enable (`0x15`, p18, p29). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado ("N/A" en la fila de acceso) | 0 |
| b3 | Remote 3 | 0 = n = 1,008; 1 = n de `0x14` | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Reserved | Reservado | 0 |

### Custom Offset (`0x16`, p21, p29). POR `0x77`

Un campo de 8 bits sin signo con pesos b7 = 16 °C, b6 = 8, b5 = 4, b4 = 2,
b3 = 1, b2 = 0,5, b1 = 0,25, b0 = 0,125 °C; offset = −14,875 °C + valor
(tabla 14, p21). POR por bit (tabla 14): b7 0, b6 1, b5 1, b4 1, b3 0, b2 1,
b1 1, b0 1 = `0x77`.

### Custom Offset Enable (`0x17`, p21, p30). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = aplicar el offset de `0x16` al remoto 3 | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Reserved | Reservado (el canal local no tiene offset) | 0 |

### Filter Enable (`0x18`, p20, p31). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = promedio de las últimas 4 conversiones en el remoto 3 | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Reserved | Reservado (el canal local no tiene filtro) | 0 |

El mapa dice "should be disabled when not in constant conversion mode" (p23).

### Beta Compensation Enable (`0x19`, p19, p32). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = beta compensation en el remoto 3 | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Reserved | Reservado | 0 |

"it applies only to PNP transistors with their collectors grounded and their
bases and emitters connected to DXN_ and DXP_, respectively" (p19). Con beta
compensation la resistencia serie del diodo tiene que ser mínima, porque la
cancelación de resistencia serie (siempre activa, 0 a 300 Ω, p9) interfiere
(p19).

### Beta Value Channel 1/2/3 (`0x1A`/`0x1B`/`0x1C`, p20, p32–p33). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | "The bits in these locations are reserved." | 0 |
| b[3:0] | Beta Value | Código de β mínimo de la tabla 12 (sección 3) | `0x0` |

### Thermal Status, High Temperature (`0x32`, p16, p37). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = la temperatura del remoto 3 superó su umbral alto (`0x26`/`0x27`) | 0 |
| b2 | Remote 2 | ídem, umbral `0x24`/`0x25` | 0 |
| b1 | Remote 1 | ídem, umbral `0x22`/`0x23` | 0 |
| b0 | Local | ídem, canal local, umbral `0x20`/`0x21` | 0 |

### Thermal Status, Low Temperature (`0x33`, p16, p38). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = la temperatura del remoto 3 quedó por debajo del umbral bajo común (`0x30`/`0x31`) | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Local | ídem, canal local | 0 |

Comportamiento de los dos registros de estado térmico (p15):

- "Bits in the Thermal Status registers are cleared by a successful read, but
  set again after the next conversion unless the fault is corrected".
  *Deducción* sobre "cleared by a successful read": **quedan marcados hasta
  que se leen** (en los dos modos), y leerlos los borra.
- "When in comparator mode, reading the status registers has no effect on the
  THERM output state".
- En modo interrupción, leer el registro de estado suelta `THERM` aunque la
  falla siga; `THERM` vuelve a bajar al final de la conversión siguiente si
  sigue (p15).
- El fault queue (`0x13` b[3:2]) se aplica antes de marcar estos bits (p14).
- La máscara `0x34` enmascara solo el pin, no los bits de estado
  (*deducción*: "If a threshold is crossed, a bit is set in the Thermal Status
  registers ... The THERM pin is also asserted unless the channel is masked",
  p14).
- "Exceeds" y "is less than" (p16): si la comparación es estricta, no
  especificado. Si la histéresis de 2 °C del modo comparador también se aplica
  a los bits de estado, no especificado.
- Un canal deshabilitado con un bit marcado conserva el bit hasta que se lee, y
  después no vuelve a marcarse hasta que se habilite y falle (p13).

### THERM Mask (`0x34`, p15, p39). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = una falla térmica del remoto 3 no baja `THERM` | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Local | ídem, canal local | 0 |

De fábrica **nada está enmascarado** (`0x00`, p15, p24, p39), aunque p14 diga
"Alarms are masked at power-up" (D7). El datasheet recomienda enmascarar los
canales sin usar al arrancar (p45).

### Temperature Channel Enable (`0x35`, p13, p40). POR `0x0F`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 (Enable 3) | 1 = convertir y detectar falla de diodo en el remoto 3; 0 = se saltea, sin detección de falla | 1 |
| b2 | Remote 2 (Enable 2) | ídem, remoto 2 | 1 |
| b1 | Remote 1 (Enable 1) | ídem, remoto 1 | 1 |
| b0 | Local (Enable Local) | 1 = convertir el canal local | 1 |

Qué valor queda en el registro de temperatura de un canal deshabilitado (el
último medido o `0x0000`): no especificado.

### Diode Fault Status (`0x36`, p17, p41). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b[7:4] | Reserved | Reservado | 0 |
| b3 | Remote 3 | 1 = abierto o corto en el diodo del remoto 3 | 0 |
| b2 | Remote 2 | ídem, remoto 2 | 0 |
| b1 | Remote 1 | ídem, remoto 1 | 0 |
| b0 | Reserved | "Reserved. Always 0." | 0 |

- "bits in the Diode Fault Status register are cleared by a successful read,
  but set again after the next conversion if the fault is still in effect"
  (p15).
- Se marca también con β < 0,09 y beta compensation habilitada (p19).
- Un canal remoto sin usar, con DXP y DXN abiertos o unidos, marca falla de
  diodo de forma permanente (p45): en una placa con canales sin usar este
  registro nunca queda en 0.
- Si el fault queue se aplica a las fallas de diodo: no especificado.

### Manufacturer ID (`0x50`) y Revision Code (`0x51`), p44

Constantes: `0x50` = `0x4D` (`0100 1101`); `0x51` = `0x01` según el mapa y el
"Factory Default Value", `0000 0000` según la fila de bits (D1). La fila de
acceso dice R/W y "SRAM, Volatile" (D5).

---

## 6. Registros y lecturas con efecto

### 6.1 Lecturas con efecto

| Lectura | Efecto | Fuente |
|---|---|---|
| `0x32` Thermal Status, High | Borra los bits marcados. En modo interrupción, suelta `THERM` | p15 |
| `0x33` Thermal Status, Low | Ídem | p15 |
| `0x36` Diode Fault Status | Borra los bits marcados (no toca `THERM`) | p15 |
| MSB de una temperatura (`0x00`, `0x02`, `0x04`, `0x06`; quizás `0x10`) | Congela el LSB hasta que se lea o pase el timeout (~35 ms) | p9 |
| Receive byte suelto (lectura sin byte de registro, como `i2cdetect -r`) | Lee el registro que haya quedado apuntado; si es `0x32`, `0x33` o `0x36`, lo borra | p9, p10 |
| Lectura de varios bytes que incluya `0x32`, `0x33` o `0x36` | Los borra (por ejemplo, un volcado de `0x30` a `0x3F`) | p9, p15 |
| Lectura de 2 bytes (palabra) desde `0x31` o desde `0x35` | Por el autoincremento lee también `0x32` o `0x36`, y lo borra. Es lo que hace una herramienta que lee todo por palabra | p9, p15 |
| Read byte con PEC (lee un byte más) | El byte "de PEC" es el registro siguiente: desde `0x31` borra `0x32`; desde `0x32`, `0x33`; desde `0x35`, `0x36` | p9, p15 |
| Cualquier read byte, write byte o send byte | Mueve el puntero: cambia lo que lee el próximo receive byte de cualquier otro programa | p9, p10 (figura 1) |
| `0x0C` (ARA), receive byte | Solo en modo interrupción: el chip contesta con su dirección y suelta `THERM`. En `i2c-0` también contestan los LTC2975 | p11 |

### 6.2 Escrituras que mueven el pin `THERM`

| Registro | Efecto |
|---|---|
| `0x13` b4 | Pasa de comparador a interrupción o al revés: cambia cuándo baja y cuándo sube `THERM` (y si el chip contesta en `0x0C`) |
| `0x13` b[3:2] | Fault queue: cambia cuántas fallas hacen falta para bajar `THERM` |
| `0x13` b1 (`EXTRANGE`) | **Cambia el significado de todos los umbrales sin traducirlos** (p12). Con los umbrales de fábrica, pasar a extendido convierte el umbral alto `0x7F00` en +191 °C y el umbral bajo `0xC900` (−55 °C) en **+9 °C** (−55 + 64): todo canal por debajo de 9 °C marca falla baja y baja `THERM` (*deducción* sobre la regla de p12) |
| `0x13` b6 (`POR`) | Vuelve todo a fábrica: modo comparador, máscara `0x00`, umbrales de fábrica |
| `0x13` b7 (`STOP`) | Detiene las conversiones: el estado y `THERM` quedan con la última medición (*deducción*) |
| `0x20`–`0x27`, `0x30`, `0x31` | Umbrales: un valor bajo hace bajar `THERM`. El umbral bajo es común a los 4 canales |
| `0x34` | Máscara: un 0 en un canal con falla baja `THERM` |
| `0x16`, `0x17`, `0x14`, `0x15`, `0x18`, `0x19` | Cambian la medición, y por lo tanto la comparación con los umbrales (*deducción*) |
| `0x35` | Deshabilitar un canal deja de compararlo; habilitar uno sin diodo marca falla de diodo (que no baja `THERM`, p17) |

### 6.3 Escrituras que cambian la medición o las conversiones

| Registro | Efecto |
|---|---|
| `0x13` b7 `STOP` | Detiene o arranca la conversión continua |
| `0x13` b0 `ONE SHOT` | Arranca un ciclo (solo en standby) |
| `0x13` b6 `POR` | Reset de todos los registros |
| `0x13` b5 `TIMEOUT` | Deshabilitar el timeout deja al chip sin forma de soltar el bus solo si queda tirando SDA a 0 (*deducción*, sección 2) |
| `0x35` | Qué canales se convierten |
| `0x14`/`0x15` | Factor de idealidad |
| `0x16`/`0x17` | Offset |
| `0x18` | Filtro (promedio de 4) |
| `0x19` | Beta compensation (más tiempo de conversión, menor C_EXT admitido, puede marcar falla de diodo) |
| `0x12`, `0x40`–`0x47` | Solo el cálculo de `0x10`/`0x11`: **no mueven ningún pin** (*deducción*: el datasheet no las relaciona con `THERM`). Son los registros escribibles más inofensivos del chip |

### 6.4 Lo que una herramienta de depuración no debería hacer sin saberlo

- **Volcar todos los registros** con una lectura secuencial, o leer `0x32`,
  `0x33` o `0x36`: le "roba" las alarmas al firmware (las borra antes de que
  el firmware las lea) y, en modo interrupción, suelta `THERM`.
- **Lecturas sueltas** (receive byte) sin haber fijado el registro en la misma
  secuencia, con el bus tomado.
- **Leer `0x0C`**.
- **Escribir o leer con PEC**, o escribir más bytes de los que tiene el
  registro: el autoincremento escribe (o lee, y quizás borra) el registro
  siguiente (sección 2).
- **Leer por palabra** registros de un byte: una palabra desde `0x31` o `0x35`
  borra `0x32` o `0x36`.
- **Leer o escribir 2 bytes desde una dirección impar**, o usar
  `i2c_read_word`/`i2c_write_word` sin invertir los bytes.
- Escribir `0x13` con un read-modify-write sin cuidar `POR` (b6) y
  `ONE SHOT` (b0): escribir b6 = 1 resetea el chip.
- Cambiar `EXTRANGE` sin reescribir todos los umbrales y referencias.
- Escribir direcciones fuera del mapa, registros R o bits reservados (no
  especificado).
- Asumir que una temperatura de `0x0000` es una medición.

---

## 7. Lo que el driver va a necesitar

Lista para discutir. Todas con el bus tomado durante toda la secuencia
(`ideas.md` §3). "Transacción" = un `i2c_xfer`. `EXTRANGE` = `0x13` b1, que
hace falta para decodificar o codificar cualquier temperatura (ver la
sección 8 y P2).

### Mediciones (`read_`)

| Función propuesta | Qué lee | Transacciones | Notas |
|---|---|---|---|
| `read_temperature(ch)` | 2 bytes desde `0x00 + 2·ch` (ch 0 = local, 1–3 = remotos) | 1 (+1 si se lee `0x13` para `EXTRANGE`) | Una sola lectura de 2 bytes desde el MSB: coherente (p9). Bytes MSB primero. `0x0000` puede ser falla de diodo (ver abajo) |
| `read_temperatures` (los 4 canales) | 8 bytes desde `0x00` | 1 (+1 por `EXTRANGE`) | El autoincremento recorre `0x00`–`0x07`, sin huecos. Cada par es coherente; los cuatro pueden ser de ciclos distintos (*deducción*) |
| `read_highest_temperature` | 2 bytes desde `0x10` | 1 (+1 por `EXTRANGE`) | Relativo si hay referencias ≠ 0. No dice qué canal |
| `read_status` (estado térmico y de diodo) | `0x32`, `0x33`, `0x36` | 3 read byte, o 1 lectura de 5 bytes desde `0x32` (incluye `0x34` y `0x35`) | **Borra los tres registros**, y en modo interrupción suelta `THERM`. Un `read_` que borra: ver P4 |
| `read_beta(ch)` | `0x1A + ch − 1` | 1 | Solo con beta compensation; código → β por tabla |

Validez de una temperatura remota (P3). Opciones:

1. `read_temperature` no mira `0x36` y devuelve el valor tal cual; quien
   necesite validez usa `read_status`.
2. `read_temperature` lee `0x36` antes o después (+1 transacción) y da un error
   (por ejemplo `-ENODATA`) si el bit del canal está en 1. **Borra los otros
   bits de `0x36`**: si se hace, conviene que la función devuelva también los
   otros bits, o que la instancia los acumule.

### Configuración (`get_`/`set_`)

| Función propuesta | Registros | Transacciones | Notas |
|---|---|---|---|
| `get/set_high_limit(ch)` | `0x20 + 2·ch`, 2 bytes | get 1, set 1 (escritura de 3 bytes: registro, MSB, LSB), +1 por `EXTRANGE` | Una sola escritura para que el umbral no quede a medias |
| `get/set_low_limit` | `0x30`, 2 bytes | Ídem | **Uno solo para los 4 canales**: no lleva `ch` |
| `get/set_therm_mask` | `0x34` | get 1; set 1, o 2 si es por canal (leer, modificar, escribir) | Preservar b[7:4] |
| `get/set_channel_enable` | `0x35` | Ídem | |
| `get/set_mode` (comparador / interrupción), `get/set_fault_queue`, `get/set_extended_range` | `0x13` | read-modify-write: 2 | **Escribir siempre b6 = 0 y b0 = 0** en un read-modify-write de `0x13`. `set_extended_range` debería reescribir umbrales y referencias en el formato nuevo, o negarse (P2) |
| `get/set_standby` | `0x13` b7 | 2 | |
| `one_shot` | `0x13` b0 | 1 (+ espera) | Necesita esperar un ciclo. `ideas.md` §3: "Tampoco duerme por su cuenta: la espera vive en `pmbus` (`poll_byte`)"; este chip no es PMBus. Fuera del alcance hasta que haya un uso (I9) |
| `get/set_offset`, `get/set_offset_enable` | `0x16`, `0x17` | 1 / 2 | Un offset común; bits solo para remotos |
| `get/set_ideality`, `get/set_ideality_enable` | `0x14`, `0x15` | 1 / 2 | Código por tabla; ≥ `0x40` = `-EINVAL` (*recomendación*) |
| `get/set_filter`, `get/set_beta_enable` | `0x18`, `0x19` | 2 | Bits solo para remotos |
| `get/set_reference(ch)` | `0x40 + 2·ch` | 1 | Solo para la temperatura más alta |

Lo que hace hoy el firmware con este chip (qué lee, qué configura, si usa
`THERM`) no está en `ideas.md`: ver P8. Según `ideas.md` §3, la capa funcional
se arma con lo que use el ejemplo de la placa de referencia; el resto queda en
`read_value`/`write_value`.

### Cómo armar las transacciones con `i2c`

- Lectura de N bytes: `i2c_xfer(bus, addr, &reg, 1, buf, N)`. Valor de 16 bits:
  `(uint16_t)(buf[0] << 8 | buf[1])`.
- Escritura de 16 bits: `i2c_xfer(bus, addr, {reg, msb, lsb}, 3, NULL, 0)`.
- O `i2c_read_word`/`i2c_write_word` con los bytes invertidos. *Recomendación*:
  `i2c_xfer` directo, para que el orden de bytes quede escrito una sola vez en
  el driver y no dependa de recordar el swap.
- Byte: `i2c_read_byte`/`i2c_write_byte` tal cual.
- Nunca `i2c_recv_byte` ni `i2c_send_byte` en el driver.

---

## 8. Cómo encaja en el contrato de dispositivos

Se compara contra el header real del primer chip,
`device/ltc297x/include/ltc297x.h` (versión 0.1.0, en desarrollo: puede
cambiar en detalles), no contra la propuesta de la sección 9 de
`device/ltc297x/REGISTROS.md`. Lo que el header ya fija y sirve tal cual para
este chip:

- `decode(dev, reg, raw, &val)` y `encode(dev, reg, val, &raw)` reciben la
  instancia.
- `-ENODATA` existe como resultado de `decode` ("sin muestra").
- `update_reg(dev, reg, page, mask, val)` recibe la máscara del que llama, y
  "write_reg does not judge the value: the flags tell a tool what each
  register does, and the tool decides".
- `raw` es `uint32_t`, `-ERANGE` si no cabe en `size`; `-EACCES` para leer lo
  que no se lee o escribir lo que no se escribe; `-EOPNOTSUPP` para `decode`
  de un registro sin formato físico.
- `init` da `-EINVAL` para direcciones que no son de un chip (en el LTC2975,
  la global y `0x0C`).
- `test/contract.c` pide que la instancia empiece con `magic`, `bus`, `addr`
  y `model`. El MAX31730 tiene un solo modelo: `model` tendría un valor fijo
  (por ejemplo 31730); conviene guardar también `0x51` (P1). Su archivo
  `CONTRACT` llevaría `bus i2c`, `registers` y `values`, sin `block`.

### Campos

| Campo (`struct ltc297x_reg`) | MAX31730 |
|---|---|
| `name` | Nombre del datasheet (`"Remote 1 Temperature"`, `"Configuration"`) |
| `unit` | `"°C"` (temperaturas, umbrales, referencias, offset), `""` (bits, idealidad, β, identidad) |
| `code` | Dirección del registro, `0x00`–`0x51`. Para un valor de 16 bits, la del MSB |
| `size` | 1 o 2 (ver abajo); nunca 0 (no hay send byte con sentido) ni bloque |
| `pages` | 0 en todos; `page` vale 0 en cada llamada |
| `flags` | Abajo |

**Una entrada por registro de byte (46) o por valor (32)**: propuesta, **una
por valor**: 14 entradas de `size` 2 (código = MSB) y 18 de `size` 1, total 32.
Así `read_reg` de un valor de 16 bits es siempre una sola lectura coherente
desde el MSB, y no hay forma de escribir medio umbral ni de leer 2 bytes desde
una dirección impar (que además, desde `0x31` o `0x35`, borraría un registro
de estado). El costo: la herramienta no puede leer un LSB suelto, que tampoco
tiene sentido. Ver P5.

### Flags del header

Los bits por debajo de `0x01000000` son comunes a todos los chips (header y
`test/contract.c`, que se agregó mientras se revisaba este documento).

| Flag (`LTC297X_REG_*`) | ¿Aplica? | En el MAX31730 |
|---|---|---|
| `R` | Sí | Todos |
| `W` | Sí | Los R/W del mapa |
| `SEND` | No | El send byte de este chip solo mueve el puntero |
| `BLOCK` | No | No hay block read |
| `FMT_RAW` | Sí | Registros de bits e identidad: `0x12`, `0x13`, `0x15`, `0x17`–`0x19`, `0x32`–`0x36`, `0x50`, `0x51` |
| `FMT_L11`, `FMT_L16` | No | |
| `FMT_SCALED` (+ `SIGNED`) | Sí, para la temperatura | Entero con signo × 1/256 °C, más el +64 °C del formato extendido (ver abajo). Las temperaturas, `0x10`, umbrales y referencias |
| — | Falta, o va como propio del chip | Offset (`0x16`: sin signo × 0,125 °C − 14,875 °C, un corrimiento que `FMT_SCALED` no expresa), idealidad (`0x14`, tabla) y β (`0x1A`–`0x1C`, tabla). Opciones: un formato propio del chip en los bits altos de `flags`, o `FMT_RAW` y que la conversión quede en la capa funcional. A decidir con el orquestador |
| `LIVE` | Sí | Temperaturas, `0x10`, β, `0x32`, `0x33`, `0x36` |
| `EFFECT` | Sí | Umbrales, `0x13`, `0x34`, `0x35`, `0x14`–`0x19` |
| `DANGER` | Sí | `0x13` (por `POR`, `STOP`, `TIMEOUT` y `EXTRANGE`) |
| `NVM`, `NVM_WRITE` | No | Todo es volátil |
| `SLOW` | No | No hay estado ocupado |
| `READ_EFFECT` | Sí, **y es el flag central de este chip** | `0x32`, `0x33`, `0x36` (se borran al leer). La herramienta no los lee en un volcado sin pedirlo |
| `CLEARS` | No | Ninguna escritura borra estado, salvo `POR` de `0x13` (que es `DANGER`) |
| `RESERVED` | No | No hay registros reservados, solo bits reservados |
| `PAGE_ALL` | No | |

No hace falta ningún flag nuevo común.

### Resolución de los puntos que podían no encajar

| Punto | Resolución |
|---|---|
| **Orden de bytes** | `raw` es el valor numérico como lo escribe el datasheet: `MSB << 8 \| LSB`. El driver usa `i2c_xfer` por dentro; el orden del bus no aparece en la API. Sin flag |
| **`EXTRANGE` en `read_value`/`write_value`** | Leen `0x13` en la misma toma del bus y convierten con ese valor (+1 read byte). No se confía en un valor guardado |
| **`EXTRANGE` en `decode`/`encode`** | Queda abierto. `decode` y `encode` no tocan el bus, así que no pueden saber el formato vigente. Opciones: (a) usar el último `EXTRANGE` que vio la instancia (en `init`, en cada `read_value`/`write_value`, y al escribir `0x13` por la capa de registros), sabiendo que puede estar viejo si otro programa lo cambió o hubo un `POR`; (b) devolver un error definido para los registros de temperatura. Lo decide el orquestador al cerrar el contrato |
| **Sin dato** | `0x0000` no se distingue desde `raw` (es 0 °C, +64 °C en extendido, falla de diodo o "todavía no convirtió"), y saber si hay falla de diodo exige leer `0x36`, que se borra. `decode` no lo marca: la validez es asunto de la capa funcional (P3). `-ENODATA` queda libre para ella |
| **Lecturas con efecto** | `READ_EFFECT`. `read_reg` las hace igual si se las piden; la herramienta decide |
| **Bits reservados** | No van en el descriptor. `update_reg` toma la máscara del que llama, y `write_reg` no juzga el valor |
| **Tamaño de escritura** | `write_reg` toma el tamaño del descriptor, nunca del que llama (como ya hace `ltc297x`): una escritura más larga pisaría el registro siguiente |
| **Canales sin páginas, registros compartidos** | Un umbral por canal, un bit por canal, un umbral bajo, un offset y un factor de idealidad comunes: lo resuelve la capa funcional |
| **`init`** | Identificación débil (solo `0x50` = `0x4D`, P1). `init` da `-EINVAL` para `0x0C` sin tocar el bus, como `ltc297x_init` |
| **Esperas** | `ONE SHOT` necesita esperar un ciclo; el contrato no lo cubre y no hace falta mientras no haya uso (I9) |

Con esto, el chip entra en el contrato del header sin cambiarlo, con dos
cosas pendientes de decidir: qué hace `decode`/`encode` con `EXTRANGE`, y
cómo se declaran los formatos de offset, idealidad y β. Los niveles (`init`,
mapa de registros, valores físicos; sin `read_block`), `page` = 0, °C en
`float`, `init` solo con lecturas y `i2c_lock` para las secuencias encajan
tal cual.

---

## 9. Dudas y discrepancias

### 9.1 Discrepancias dentro del datasheet

Todas confirmadas en el PDF (no son de la conversión a texto). Donde dos
lugares se contradicen, **Más creíble** dice qué versión toma este documento.
D14, D23, D25 y D26 quedaron resueltas en la revisión: se conservan con su
número para no romper las referencias.

- **D1.** `0x51` Revision Code: `01` en el mapa (p24) y en "Factory Default
  Value: 01h" (p44); la fila de bits del mismo registro dice `0 0 0 0 0 0 0 0`
  (p44). **Más creíble**: `0x01` (mapa y "Factory Default", dos lugares contra
  uno). Igual no conviene compararlo en `init` (P1).
- **D2.** `0x12` Highest Temperature Enable: la tabla 4 (p13) da POR = 1 en los
  bits reservados b[7:4] (sería `0xFF`); el mapa (p22) y el detalle (p27) dicen
  `0x0F`, y el detalle, "Powers on with a value of 0" para b[7:4]. **Más
  creíble**: `0x0F` (tres lugares contra uno). En p27 esos bits reservados
  figuran R/W.
- **D3.** `0x13` b1 `EXTRANGE`: la tabla 5 (p14) dice "Set bit 1 to logic 1 to
  set ... maximum reportable temperature of +127.9375°C. Set bit 1 to logic 0
  to set ... +191.9375°C", al revés del detalle (p28). Ni p12 ni la tabla 2
  dan la polaridad del bit. **Más creíble**: 1 = extendido, por el detalle de
  p28; porque p14 dice "Bit 1 selects the extended range"; porque p12 llama
  al formato extendido "optional"; y porque los umbrales de fábrica `0x7F00` y
  `0xC900` son +127 °C y −55 °C en formato normal, con el bit en 0 de POR.
- **D4.** `0x36` Diode Fault Status: R en el mapa (p24), R/W en b[3:1] en la
  fila de acceso del detalle (p41). Qué hace una escritura: no especificado.
  **Más creíble**: R.
- **D5.** `0x50`/`0x51`: R en el mapa (p24), R/W y "SRAM, Volatile" en el
  detalle (p44). Si se pueden escribir (y si `init` podría leer un valor que
  otro escribió): no especificado. **Más creíble**: R.
- **D6.** p14: "a bit is set in the Thermal Status registers (40h through 47h)":
  los de estado son `0x32`/`0x33`; `0x40`–`0x47` son las referencias.
- **D7.** p14: "Alarms are masked at power-up", pero `0x34` THERM Mask vale
  `0x00` (nada enmascarado) al encender (p15, p24, p39), y p45 recomienda
  enmascarar los canales sin usar "immediately upon power-up". **Más
  creíble**: `0x00`; la recomendación de p45 solo tiene sentido si al
  encender no hay nada enmascarado.
- **D8.** p13: "The highest of all these values is loaded into the Reference
  Temperature register": es el Highest Temperature register (`0x10`/`0x11`).
- **D9.** Mapa, `0x13` (p22): "Standby, POR, timeout, extended range,
  comparator/interrupt mode, one-shot, and filter": no hay bit de filtro en
  `0x13`.
- **D10.** `0x14` (p28): "Customer Ideality Factor" y "See Table 8": el nombre
  es Custom Ideality Factor y la tabla es la 9.
- **D11.** `0x18` (p31): la fila de bits del Filter Enable está rotulada
  `1Ch`.
- **D12.** Tabla 9 (p17): `0x07` = "0.991", con tres decimales; los demás
  tienen cuatro. Probablemente 0,9911; irrelevante salvo para un vector de
  prueba.
- **D13.** β: p19 dice que `0x1A`–`0x1C` "contain the minimum beta values for
  the corresponding transistors"; p32–p33, "Reports the amount of beta
  compensation applied". Los códigos `0xA`–`0xE` no están definidos (p20). En
  p32 falta el nombre del registro ("if enabled from the register").
- **D14.** *Resuelta, no es discrepancia.* 100 ms máx. por canal y 350 ms
  máx. por ciclo (p3) son cotas independientes; para esperar un ciclo vale
  350 ms (sección 2). Queda como dato faltante: el tiempo del ciclo con beta
  compensation no está.
- **D15.** Timeout: p9 da "nominally 35ms" para la ventana de coherencia; la
  tabla (p4) da 25 ms mín. y 45 ms máx., sin típico.
- **D16.** Filtro (p19): "Even when enabled, averaging occurs when performing a
  one-shot conversion sequence ..., so caution should be exercised when long
  delays occur between one-shot conversions". El "Even when" no tiene sentido;
  la idea parece ser que el promedio mezcla conversiones one-shot separadas por
  mucho tiempo. El mapa dice que el filtro "should be disabled when not in
  constant conversion mode" (p23).
- **D17.** Direcciones en forma de 8 bits (tabla 17, p46; ARA "19h", p11), sin
  decirlo.
- **D18.** p8: no se convierte un canal "if the channel is not enabled in the
  Highest Temperature Enable register"; según p13 y p40, la que habilita la
  conversión es `0x35` Temperature Channel Enable, y `0x12` solo elige los
  canales de la temperatura más alta.
- **D19.** p15: "exceeded the associated threshold limit set in the associated
  Thermal High Status register" y "below the threshold limit set in the Thermal
  Low Status register": quiere decir los registros de umbral.
- **D20.** El offset "does not affect the value in the highest temperature
  registers" (p21, p30): la temperatura más alta se calcula sin offset, así que
  puede no coincidir con el máximo de lo que se lee en `0x00`–`0x07` con
  offset habilitado. No es una contradicción, pero sorprende.
- **D21.** Tabla 2 (p12): en formato normal, +128 y +150 °C dan `0x7FF0`
  (+127,9375): el formato normal satura y no cubre el rango de medición remota
  (hasta +150 °C, p1).
- **D22.** `ONE SHOT` (p14, p28): "All other bits in the Configuration register
  are ignored" no aclara si la escritura cambia los otros bits.
- **D23.** *Resuelta.* La tabla 5 (p14) lista b3 antes que b2 con los códigos
  `00`..`11`: b3 es el bit alto del fault queue.
- **D24.** "supports four standard SMBus protocols ... as well as multibyte
  reads and writes" (p9): read word y write word no se nombran (son lecturas y
  escrituras de 2 bytes).
- **D25.** *Resuelta.* Después de un read byte o write byte simple el puntero
  queda en ese mismo registro: "provided that the correct register was
  previously selected by a read-byte instruction" (p9) y "THE REGISTER
  COMMANDED BY THE LAST READ-BYTE OR WRITE-BYTE TRANSMISSION" (figura 1, p10).
- **D26.** *Resuelta* junto con D25. Lo que sí queda sin especificar: dónde
  queda el puntero después de una lectura o escritura de varios bytes.
- **D27.** Falla de diodo en formato extendido: p17 dice "0°C (0000h in normal
  format)"; la tabla 2 pone `0x0000` también en extendido, que por la regla de
  p12 sería +64 °C.
- **D28.** La falla de diodo y "antes de la primera conversión" dan el mismo
  código que una medición de 0 °C.

### 9.2 Diferencias con `ideas.md`, `bus/i2c/LEEME.md` y `i2c_check`

- **I1.** `ideas.md` §5: "Un chip SMBus suelta el bus solo al vencer su
  timeout: 25 a 35 ms en general". En el MAX31730 es **25 a 45 ms** (p4), y el
  timeout **se puede deshabilitar** (`0x13` b5 = 1): con eso el chip queda como
  un I2C puro que no se recupera solo.
- **I2.** `ideas.md` §3 y `i2c.h`: "word LSB primero". Este chip es MSB
  primero. `i2c_read_word` sirve como transporte, pero el driver tiene que
  invertir los bytes (o usar `i2c_xfer`).
- **I3.** `bus/i2c/LEEME.md`, tabla de direcciones que no se tocan: "`0x0C` ...
  el LTC2975, el MAX31730 y el EMC2305 responden ahí". El MAX31730 solo
  responde en modo interrupción (p11); con la configuración de fábrica
  (comparador), no. La decisión de no leer `0x0C` sigue siendo correcta.
- **I4.** *Sin diferencia.* `i2c_check.c` ("Receive byte reads the register
  selected last", y "same, as the datasheet says") coincide con el datasheet
  (D25): un `DIFFERS` sí sería un comportamiento distinto del documentado.
- **I5.** `ideas.md` §3: "`init` ... identifica el chip y da `-ENODEV` si no
  coincide". Con este chip la identificación es débil (solo un código de
  fabricante y una revisión con valor dudoso).
- **I6.** `ideas.md` §3: "Se da por cerrado cuando un chip que no sea PMBus
  entra sin cambiarlo". Contra el header real de `ltc297x` (sección 8), el
  MAX31730 entra sin cambiarlo; quedan dos puntos por decidir al cerrarlo:
  `decode`/`encode` con `EXTRANGE`, y cómo se declaran los formatos de offset,
  idealidad y β.
- **I7.** `ideas.md` §5, escaneo: "usar lecturas de un byte, como
  `i2cdetect -r`". En el MAX31730 una lectura suelta puede borrar un registro
  de estado (sección 6.1). `i2c_check` ya lo evita leyendo `0x50` en `0x1C`;
  un `i2cdetect -r` a mano no.
- **I8.** `ideas.md` §6 no dice qué hace el firmware con el MAX31730 (umbrales,
  modo, uso de `THERM`), a diferencia de los LTC2975.
- **I9.** `ideas.md` §3: "Tampoco duerme por su cuenta: cuando hay que esperar
  al chip, la espera vive en `pmbus` (`poll_byte`)". `ONE SHOT` requiere
  esperar hasta un ciclo de conversión, y este chip no usa `pmbus`. Si alguna
  vez se ofrece `one_shot`, no hay dónde poner la espera.

### 9.3 Preguntas para el dueño

- **P1. Identificación**: ¿`init` acepta con `0x50` == `0x4D` solo, o exige
  también `0x51` == `0x01`? El datasheet se contradice sobre `0x51` (D1), y
  `0x4D` es un código de fabricante, no de modelo. Propuesta: exigir `0x4D`,
  guardar `0x51` en la instancia sin compararlo, y documentar que `init` no
  distingue este chip de otro del mismo fabricante en la misma dirección.
- **P2. `EXTRANGE`**: ¿el firmware usa el formato extendido? Si nunca se usa,
  ¿el driver puede negarse a cambiarlo desde la capa funcional? (`read_value`
  y `write_value` leen `0x13` en cada llamada, sección 8: eso no depende de la
  respuesta.)
- **P3. Falla de diodo en `read_temperature`**: ¿la función lee `0x36` (y
  borra los bits de los otros canales para todos los demás lectores) o
  devuelve el valor crudo y la validez queda para `read_status`? ¿Qué hace el
  firmware hoy con un canal sin diodo?
- **P4. `read_status` borra**: `ideas.md` pide que "una función hace lo que dice
  su verbo". Una lectura que borra estado y, en modo interrupción, suelta
  `THERM`, ¿se llama `read_status` igual, con la advertencia en el
  comentario? ¿El firmware usa modo interrupción? ¿A qué está conectado
  `THERM` en la placa (FPGA, un corte de alimentación, nada)?
- **P5. Granularidad del descriptor**: ¿una entrada por valor (32, propuesta)
  o una por registro de byte (46)?
- **P6.** (Resuelta: `raw` es `MSB << 8 | LSB`, sección 8.)
- **P7.** (Resuelta: no hace falta cambiar decisiones de la sección 3; lo que
  queda abierto lo decide el orquestador al cerrar el contrato, sección 8.)
- **P8. Uso actual del firmware**: ¿qué registros lee y escribe hoy el firmware
  en el MAX31730? ¿Programa umbrales, máscara, modo, canales? ¿Los tres
  remotos tienen diodo en la placa de referencia?
- **P9. Canales sin usar**: si algún remoto no tiene diodo, el datasheet
  recomienda enmascararlo en `0x34` al arrancar (p45). ¿Lo hace la aplicación?
  (Es una escritura; `init` no la hace.)
- **P10. `THERM` y `ALERTB` en el mismo bus**: ¿`THERM` del MAX31730 comparte
  línea con `ALERTB` de los LTC2975? Importa si alguna vez se usa ARA.
- **P11. Dirección en la placa de prueba**: ¿en qué dirección está el MAX31730
  en la placa donde se corren las pruebas (que no es la de referencia)?
  ¿También `0x1C`?
- **P12. Herramienta**: ¿la herramienta (`board_debug`) puede hacer lecturas
  de palabra o con PEC sobre direcciones arbitrarias de este chip? Una palabra
  desde `0x31` o `0x35`, o un read byte con PEC desde `0x31`, `0x32` o `0x35`,
  borra un registro de estado (sección 6.1). Si puede, conviene que use solo
  la capa de registros con los tamaños del descriptor.

### 9.4 Qué conviene medir en la placa

Todo con lecturas, salvo donde se dice. Con el firmware detenido.

- **M1.** `0x50` y `0x51`: ¿`0x4D` y `0x01` o `0x00`? (D1). Ya lo informa
  `i2c_check` en `i2c_0.txt`: la prueba se corrió en otra placa y su resultado
  se informó, pero las salidas no están en el repositorio.
- **M2.** Confirmación de D25: un receive byte después de un read byte de
  `0x51` tiene que dar lo mismo que `0x51`. Ya lo hace `i2c_check`
  (`receive byte after revision`).
- **M3.** `i2c_read_word(0x50)`: ¿`0x014D`? Confirma el autoincremento en una
  lectura de 2 bytes. Ya está en `i2c_check` (`word at 0x50`).
- **M4.** Lectura de 2 bytes desde `0x00`, `0x02`, `0x04`, `0x06` y `0x10` con
  `i2c_xfer`: temperaturas plausibles con MSB primero. Comparar con el mismo
  dato por dos read byte separados.
- **M5.** `0x13`, `0x12`, `0x14`–`0x19`, `0x20`–`0x31`, `0x34`, `0x35`,
  `0x40`–`0x47`: la configuración que dejó el firmware (sin efecto al leer).
  ¿`EXTRANGE`? ¿modo? ¿máscara?
- **M6.** `0x36`, dos veces con más de 400 ms entre las dos: ¿qué canales tienen
  falla de diodo, y vuelve a marcarse? (Se borra al leer, pero con el firmware
  detenido no le quita nada a nadie, y se vuelve a marcar en la próxima
  conversión si la falla sigue.) Para un canal con falla, ¿la temperatura vale
  `0x0000`?
- **M7.** `0x32` y `0x33`, con las mismas precauciones: ¿hay algún umbral
  cruzado?
- **M8.** Período de actualización: leer una temperatura cada 20 ms durante
  unos segundos y ver cada cuánto cambia (estimación del ciclo, sección 2).
- **M9.** Si `THERM` se puede ver (un pin de la FPGA, un LED, un osciloscopio):
  su nivel antes y después de M7.
- **M10.** Primera escritura (con acuerdo): una referencia, por ejemplo
  `0x46`/`0x47` (Remote 3 Reference Temperature), que solo afecta `0x10`/`0x11`
  y ningún pin. Escribir 2 bytes en una transacción, leer de vuelta, restaurar
  `0x0000`. Prueba la escritura de 2 bytes con autoincremento y el orden de
  bytes, sin riesgo.
- **M11.** No medir, salvo que haga falta: lecturas fuera del mapa (`0x08`,
  `0x52`), escrituras a registros de solo lectura, `0x0C`, `POR`.

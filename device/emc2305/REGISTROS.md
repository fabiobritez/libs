# EMC2305: tabla de registros

Tabla de registros del EMC2305 sacada del datasheet, como paso previo al
driver `emc2305`. No es código: es la referencia contra la que se escribe y
se revisa el driver. Es un chip SMBus de registros de un byte, como el
MAX31730: este documento sigue la forma de `device/max31730/REGISTROS.md`.

## Fuentes y convenciones

- Datasheet de la familia EMC2301/2/3/5, **DS20006532A** (©2021, pie de
  cada página), 70 páginas: `emc2305.pdf` del repositorio de datasheets, y
  su conversión a texto `output/emc2305/emc2305.llm.md`. El informe de
  validación de la conversión marca dudosas solo las páginas de encapsulado
  (p53–p63); igual se compararon con el PDF el mapa de registros (p25–p28),
  las ecuaciones 4-2 y 4-3 y la tabla 4-7 (p16–p17), y los registros
  `20h`, `3Eh`/`3Fh`, `EFh`, `FCh`–`FFh` (p29, p47–p49). En esas páginas la
  conversión coincide con el PDF; las contradicciones de la sección 10 son
  **del datasheet**, no de la conversión.
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie. En la tabla de registros, la
  columna `Ref` dice `mapa/detalle`: la página del mapa (p25–p28) y la de la
  descripción del registro ("Register 6-n", p29–p49).
- Lo que no está en el datasheet se marca **«no especificado»**. Lo que es
  razonamiento propio va marcado *deducción*, y lo que es una propuesta,
  *recomendación*. **No se consultó código de Linux** para este documento:
  todo sale del datasheet.
- Direcciones de registro en hexadecimal (`0x30` o `30h`, como el
  datasheet). Direcciones de bus en **7 bits**; el datasheet las escribe en
  binario con el bit R/W aparte (`0101_110(r/w)`), así que no hay ambigüedad.
- Todos los registros son volátiles: el datasheet no menciona EEPROM ni
  memoria no volátil, y el bit `LOCK` "Unlock occurs on power cycle" (p48).
- Los nombres de registros y bits quedan en inglés, como en el datasheet.
- **Ventiladores: 1 a 5**, como el datasheet (`Fan 1 Setting`, `PWM1`,
  `TACH1`, bit `F1STL`). En los registros de un bit por ventilador, el bit 0
  es el ventilador 1 y el bit 4 el ventilador 5. Cada ventilador tiene un
  bloque de 16 direcciones: el ventilador *n* empieza en `0x20 + 0x10·n`
  (`0x30`, `0x40`, … `0x70`).

---

## 1. Identificación y direcciones

### Dirección

Una entrada de selección, `ADDR_SEL`, con una resistencia de *pull-up*,
**leída al encender**: "The ADDR_SEL pin decodes one of six pull-up
resistors upon device power-up" (p21). Tabla 5-1 (p21), con la dirección
pasada a 7 bits:

| Pull-up en `ADDR_SEL` | Dirección (datasheet) | 7 bits | `ADR[2:0]` en `0xFC` (p48) | Funciones adicionales |
|---|---|---|---|---|
| 4,7 kΩ ±5 % | `0101_110(r/w)` | `0x2E` | `000` | Ninguna: `CLK` es entrada o salida de reloj |
| 6,8 kΩ ±5 % | `0101_111(r/w)` | `0x2F` | `001` | Ídem |
| 10 kΩ ±5 % | `0101_100(r/w)` | `0x2C` | `010` | Ídem |
| 15 kΩ ±5 % | `0101_101(r/w)` | `0x2D` | `011` | Ídem |
| 22 kΩ ±5 % | `1001_100(r/w)` | `0x4C` | `100` | Ídem |
| 33 kΩ ±5 % | `1001_101(r/w)` | **`0x4D`** | `101` | **`CLK` decide el drive de arranque** (sección 6.7); no puede usarse como reloj |

- Con 33 kΩ en `ADDR_SEL`, "the CLK pin should be configured with a
  pull-up resistor to V_DD and should not be used" (p17): el pull-up de
  `CLK` fija el drive de arranque. Qué pasa con `USECK` o `DRECK` = 1 en ese
  caso: no especificado (sección 7.2).
- `Product Features` (`0xFC`) informa lo que el chip decodificó: `ADR[2:0]`
  (b5–b3) la dirección y `FSP[2:0]` (b2–b0) el drive de arranque (p48). Es
  una forma de confirmar la dirección sin suponerla: `0x4D` tiene que leer
  `ADR` = `101`.
- Cambiar la resistencia con el chip encendido no cambia nada hasta el
  próximo encendido (*deducción* sobre "upon device power-up", p21).
- **Alert Response Address (ARA)**: `0001_100x` = `0x0C` (p23). El chip
  contesta ahí **solo con `/ALERT` bajo**: "The SMBus client will
  acknowledge ... the ARA address if the /ALERT pin is asserted" (p22). Y al
  contestar **escribe un registro**: "Set the MASK bit to clear the /ALERT
  pin" (p23), es decir `0x20` b7 = 1, que deja `/ALERT` enmascarado para
  todo lo que venga después. Ver sección 2 y sección 7.1.
- No hay dirección global documentada.

### Variantes

El datasheet cubre cuatro modelos (p1, p11, p21, p28). La librería es solo
del **EMC2305**; lo que cambia en los otros, para que nadie los confunda:

| Modelo | Ventiladores | `Product ID` (`0xFD`) | Dirección | Encapsulado |
|---|---|---|---|---|
| **EMC2305** | **5** | **`0x34`** | Seis, por `ADDR_SEL` (tabla de arriba) | QFN-16, 4 × 4 mm |
| EMC2303 | 3 | `0x35` | Seis, por `ADDR_SEL` | QFN-12, 4 × 4 mm |
| EMC2302 | 2 | `0x36` | Fija: `0x2E` (EMC2302-1) o `0x2F` (EMC2302-2) | MSOP-10 |
| EMC2301 | 1 | `0x37` | Fija: `0x2F` | MSOP-8 |

- `Product Features` (`0xFC`) existe solo en el EMC2303 y el EMC2305
  (mapa, p28). El EMC2301 y el EMC2302 no tienen `ADDR_SEL` ni el
  decodificado de `CLK` (p1, p17).
- Qué devuelven en un EMC2301/2/3 los registros de los ventiladores que no
  tiene (por ejemplo `0x70` en un EMC2303): no especificado; *deducción*:
  "Any reads to undefined registers will return 00h" (p28) quizás se aplique.
- El mismo mapa de registros para el resto: los bits de los ventiladores 4 y
  5 en los registros comunes (`F5STL`, `PMB5x`…) dicen "depending on device
  features" (p38–p47).
- `init` rechaza con `-ENODEV` todo lo que no tenga `Product ID` = `0x34`:
  la librería no soporta los otros tres.

### Identificador

| Registro | Valor | Fuente |
|---|---|---|
| `0xFD` Product ID | `0x34` en el EMC2305 | Mapa (p28); "PID[7:2] ... Hard coded fixed value of 0011_01b" y "00 = EMC2305" (p49). **La fila de bits de p49 dice `1011 0100` = `0xB4`** (D3) |
| `0xFE` Manufacturer ID | `0x5D` | Mapa (p28); fila de bits `0101 1101` y "Hard coded fixed value of 5Dh" (p49) |
| `0xFF` Revision | `0x80` | Mapa (p28) y "Silicon Revision set to 80h" (p49); **la fila de bits dice `0000 0000`** (D3) |

- A diferencia del MAX31730, **hay un registro de modelo**: `0xFD` distingue
  el EMC2305 de los otros tres de la familia. `0x5D` es el código de
  fabricante.
- El programa de escaneo del proyecto (`bus/i2c/board/i2c_check.c`) ya lo
  identifica así: `0xFD` == `0x34`, y lee `0xFE` y `0xFF`.

### Lecturas seguras para un `init` que solo lee

1. **Todas las lecturas con byte de registro** (read byte o lecturas de
   varios bytes). Nunca un receive byte suelto: lee el registro al que
   apunte el puntero (p23), que puede ser uno de los de estado, que se
   borran al leer (`0x24`–`0x27`).
2. **No leer `0x24`–`0x27`**: "read-then-clear" (p30–p32). Tampoco
   lecturas de varios bytes que los incluyan.
3. **No leer `0x0C`** (ARA): con `/ALERT` bajo, el chip contesta y se pone
   `MASK` = 1 (p23).
4. No leer direcciones fuera del mapa: "Any reads to undefined registers
   will return 00h" (p28). No tienen efecto, pero tampoco sirven.
5. Leer un registro de 16 bits de tacómetro tiene un efecto leve: copia el
   byte bajo a un registro sombra (sección 2). `init` no lo necesita.

Lista propuesta (*recomendación*), sin efectos según el datasheet:

| Orden | Registro | Transacción | Para qué |
|---|---|---|---|
| 1 | `0xFE` Manufacturer ID | read byte | Debe ser `0x5D`; si no, `-ENODEV` |
| 2 | `0xFD` Product ID | read byte | Debe ser `0x34`; si no, `-ENODEV` |

`Revision` (`0xFF`) no hace falta: el datasheet se contradice sobre su
valor (D3) y no cambia nada de la librería.

Efecto inevitable de cualquier lectura: **reinicia el watchdog en modo
continuo**: "The timer will be reset by any access (read or write) to the
SMBus register set" (p19). Es inofensivo (sección 6.6).

*Recomendación*: que `init` rechace la dirección `0x0C` (ARA) con `-EINVAL`
sin tocar el bus, como `ltc297x_init` y `max31730_init`.

---

## 2. Protocolo

### Transacciones

"The EMC2301/2/3/5 is SMBus 2.0 compatible and supports Send Byte, Read
Byte, Block Read and Receive Byte as valid protocols ... The
EMC2301/2/3/5 also supports the I²C Block Read and Block Write protocols"
(p22). Tablas 5-3 a 5-8 (p22–p23):

| Formato | Tramas | Equivalente en `i2c` |
|---|---|---|
| Write Byte (tabla 5-3) | S, dir+W, registro, dato, P | `i2c_write_byte` |
| Block Write (tabla 5-4) | S, dir+W, registro, dato × N, P. El puntero avanza después de cada byte y pasa de `FFh` a `00h` (p22) | `i2c_xfer` con `tx` = registro + N datos |
| Read Byte (tabla 5-5) | S, dir+W, registro, Sr, dir+R, dato, NACK, P | `i2c_read_byte` |
| Block Read (tabla 5-6) | Igual, con N datos, ACK en todos menos el último; el puntero avanza y pasa de `FFh` a `00h` (p23) | `i2c_xfer` con `rx_len` = N |
| Send Byte (tabla 5-7) | S, dir+W, registro, P: "used to set the internal address register pointer" (p23) | `i2c_send_byte` |
| Receive Byte (tabla 5-8) | S, dir+R, dato, NACK, P: "when the internal register address pointer is known to be at the right location ... used for consecutive reads of the same register" (p23) | `i2c_recv_byte` |

- **Block Read y Block Write son de formato I²C, sin byte de cuenta**: "The
  Block Read and Block Write protocols are only compliant with I²C data
  formatting. They do not support SMBus formatting for Block Read and Block
  Write protocols." (p22). Una lectura de 2 bytes es un Block Read de N = 2:
  no hace falta que el adaptador haga block read de SMBus.
- **No hay PEC**: el datasheet no lo menciona (no especificado).
  *Deducción*, como en el MAX31730: con el autoincremento, un byte de PEC
  agregado a una escritura se escribiría en el registro siguiente, y en una
  lectura sería el registro siguiente (un read byte de `0x24` con PEC leería
  también `0x25`, y lo borraría). El driver no usa PEC.
- "There are no over or under bound limit checking" (p22–p23): una lectura
  o escritura de varios bytes cruza huecos del mapa sin aviso (un hueco lee
  `00h` y una escritura ahí "will not have an effect", p28).
- Frecuencia de reloj: 10 a 400 kHz (`f_SMB`, p4). "the EMC2301/2/3/5 will
  not stretch the clock signal" (p21).
- p22, 5.7 punto 3: "The client protocol will reset if both the clock and
  data lines are held high for longer than 150 µs." Eso es un bus en reposo;
  no tiene efecto visible, pero es raro (D18).

### Puntero de registro

- Lo fija el byte de registro de cualquier transacción que lo lleve (p22,
  p23).
- Avanza después de cada byte en Block Read y Block Write (p22–p23).
- Receive Byte no lo avanza (*deducción* de "consecutive reads of the same
  register", p23).
- Dónde queda después de un Read Byte o Write Byte simple: no especificado.
- Valor al encender: no especificado.
- **Una lectura suelta** (receive byte, como `i2cdetect -r`) lee el
  registro al que haya quedado apuntando la última transacción de cualquier
  maestro. Si es `0x24`–`0x27`, **borra ese estado**.

### Orden de bytes de los valores de 13 bits

Hay tres valores de 13 bits por ventilador, cada uno en dos registros
consecutivos y **justificado a la izquierda** en 16 bits: los 8 bits altos
en el byte alto y los 5 bajos en b7–b3 del byte bajo, con b2–b0 en 0
("Unimplemented bit, read as '0'", p44, p46, p47). La cuenta es
`(alto << 5) | (bajo >> 3)`, de 0 a 8191.

| Valor | Byte bajo | Byte alto | Orden en el bus (dirección par primero) |
|---|---|---|---|
| Drive Fail Band | `0x?A` | `0x?B` | **bajo, alto** |
| TACH Target | `0x?C` | `0x?D` | **bajo, alto** |
| TACH Reading | `0x?F` | `0x?E` | **alto, bajo** |

(`?` = 3 a 7, el ventilador 1 a 5; mapa p25–p28.)

- **El orden cambia entre pares**: el objetivo y la banda tienen el byte
  bajo en la dirección par; la lectura, el alto. El datasheet no lo comenta.
- Para el objetivo, el orden importa: "The Tach Target is not applied until
  the high byte is written. Once the high byte is written, the current value
  of both high and low bytes will be used as the next Tach target" (p45). Un
  Block Write de 2 bytes desde `0x?C` escribe el bajo y después el alto: el
  objetivo se aplica entero, nunca a medias.
- Para la banda de falla, si hay una regla parecida: no especificado.

### "Data Read Interlock"

"When any temperature channel high byte register is read, the
corresponding low byte is copied into an internal 'shadow' register. The
user is free to read the low byte at any time and be guaranteed that it will
correspond to the previously read high byte. Regardless if the low byte is
read or not, reading from the same high byte register again will
automatically refresh this stored low byte data." (p28).

- El chip **no tiene canales de temperatura**: el párrafo está copiado de
  otro datasheet (D5). *Deducción*: se refiere a `TACH Reading`, el único
  valor de 16 bits que cambia solo. Que se aplique también al objetivo o a
  la banda (que no cambian solos), no importa.
- Con el interlock, leer **primero el byte alto** (`0x?E`) y después el bajo
  (`0x?F`) da una cuenta coherente. Un Block Read de 2 bytes desde `0x?E`
  hace exactamente eso, en una transacción.
- Leer el bajo primero, o el bajo solo, no está protegido.
- A diferencia del MAX31730, la sombra no tiene tiempo de vencimiento: dura
  hasta la próxima lectura del byte alto.

### Timeout de bus

- "Following a 30 ms period of inactivity on the SMBus, the device will
  time-out and reset the SMBus interface." (p22). Sin mínimo ni máximo.
- **Deshabilitado de fábrica**: "The SMBus timeout feature is disabled by
  default and can be enabled via clearing the DIS_TO bit" (p22); POR de
  `0x20` = `0x40`, `DIS_TO` = 1 (p25). *Deducción*: con la configuración de
  fábrica, si el chip queda tirando de SDA no se recupera solo, como un chip
  I²C puro (`ideas.md` §5). Ver I1.

### Alerta: `/ALERT`, ARA

- `/ALERT`: drenador abierto, activo en bajo (p11, p12). Se baja "If any bit
  in the status registers is set ... (unless individually masked via the Fan
  Interrupt Enable Register)" (p29), y si `MASK` (`0x20` b7) está en 0.
- Que leer los registros de estado (que los borra) suelte `/ALERT`: no está
  dicho; *deducción* de la frase anterior: si no queda ningún bit de estado
  en 1, deja de haber motivo.
- **ARA** (`0x0C`): con `/ALERT` bajo, el chip contesta su dirección y
  después "Set the MASK bit to clear the /ALERT pin" (p23). **Una lectura en
  `0x0C` le cambia la configuración al chip** (`MASK` = 1), y todas las
  alertas siguientes quedan enmascaradas hasta que alguien escriba
  `MASK` = 0.
- Máscaras: global (`0x20` b7, de fábrica 0, sin enmascarar) y por
  ventilador (`0x29`, de fábrica `0x00`: **ningún ventilador baja `/ALERT`**,
  p33). El watchdog baja `/ALERT` siempre: no tiene máscara propia
  (sección 6.6). Si `MASK` = 1 también lo tapa: no especificado.

### Tiempos

| Parámetro | Valor | Fuente |
|---|---|---|
| Período de actualización del PID y de la rampa | 100 ms a 1600 ms (`UDT`), 400 ms de fábrica | p14–p15, p39 |
| Tiempo de spin-up | 250 ms a 2 s (`SPT`), 500 ms de fábrica | p18, p41 |
| Watchdog | 4 s sin actividad en el bus | p19 |
| Timeout de SMBus | 30 ms, deshabilitado de fábrica | p22 |
| Medición de tacómetro | "constantly updates" (p16); período de actualización de la lectura: no especificado | p16 |
| Primera medición después de encender | no especificado | — |

- El chip no tiene un estado "ocupado" ni NACK por operación en curso: no
  se describe ninguno.

---

## 3. Formatos

### Drive (`Fan n Setting`, `Fan n Minimum Drive`)

Ecuación 4-1 (p13): `Drive = (VALUE / 255) × 100 %`. Código de 8 bits sin
signo; `0x00` = 0 %, `0xFF` = 100 %, 256 pasos (p4).

| Código | Drive | Fuente |
|---|---|---|
| `0x00` | 0 % | Ecuación 4-1 |
| `0x66` | 40 % | POR de `Fan n Minimum Drive`, "66h (40%)" (p25) |
| `0xFF` | 100 % | Ecuación 4-1 |

- Codificar: `código = round(drive × 255 / 100)`. La librería admite hasta
  medio paso fuera de los extremos (*recomendación*, como `ad5593r`).
- **El drive es el del registro, no el ciclo de trabajo del pin**: con
  `PLRITY` = 1 (`0x2A`), "drive setting of 00h produces 100% duty cycle,
  drive setting of FFh produces 0% duty cycle" (p34).
- En modo directo, el registro es lo que se escribió (salvo durante una
  rampa o un spin-up, sección 6); con el algoritmo habilitado, es lo que el
  algoritmo está aplicando: "always displays the current setting of the
  respective fan driver" (p37).

### Cuenta de tacómetro (`TACH n Reading`, `TACH n Target`)

La cuenta es "the number of clocks between a user programmed number of
edges ... on the TACHx signal" (p16): un período, no una frecuencia. 13
bits, `COUNT = raw16 >> 3` (sección 2).

Ecuación 4-2 (p16):

```
RPM = (1 / poles) × (n − 1) / (COUNT × 1/m) × f_TACH × 60
    = (n − 1) × m × f_TACH × 60 / (poles × COUNT)
```

| Símbolo | Qué es | De dónde sale |
|---|---|---|
| `poles` | "number of poles on the fan (typically two)" | **Del ventilador**: el chip no lo sabe |
| `n` | "number of edges measured (typically five for a two-pole fan)" | `EDGx[1:0]` de `Fan n Configuration 1` (b4–b3): `00` = 3, `01` = 5, `10` = 7, `11` = 9 (p39) |
| `m` | "the multiplier defined by the RANGE bits" | `RNGx[1:0]` de `Fan n Configuration 1` (b6–b5): `00` = 1, `01` = 2, `10` = 4, `11` = 8 (p38) |
| `f_TACH` | "the tachometer measurement frequency (typically 32.768 kHz)" | 32 768 Hz: el reloj externo es de 32,768 kHz (p11, p18); el interno, "32 kHz" sin más precisión (p14, D10) |
| `COUNT` | "TACH Reading Register value (in decimal)" | La cuenta de 13 bits |

Ecuación 4-3 (p17), "assuming a two-pole fan, measuring five edges, with a
frequency of 32.768 kHz": `RPM = 3932160 × m / COUNT`.
(3 932 160 = 2 × 32 768 × 60.)

- **Tabla 4-7 (p16) y `EDGx` (p39) atan las aristas a los polos**: 3 aristas
  = 1 polo, 5 = 2, 7 = 3, 9 = 4. Con `EDGx` puesto para el ventilador que
  hay, `(n − 1) / poles` = 2 siempre, y la ecuación 4-2 se reduce a la 4-3.
  Si no coinciden, la lectura queda multiplicada por el "Effective TACH
  Multiplier" (0,5, 1, 1,5 o 2, "based on two pole fans", p16, p39), y "the
  TACH Target must be updated by the user to accommodate this shift" (p39).
- **El rango mínimo cierra con la ecuación 4-3**: `RNG` = `00` es "500 RPM
  minimum" (p38) y 3 932 160 × 1 / 8191 = 480 RPM, que es el mínimo de la
  tabla eléctrica ("Tachometer Range 480 RPM", p4). `RNG` = `01` (fábrica)
  da 960 RPM ("1000 RPM minimum"). *Deducción*: `m` multiplica la cuenta, y
  por debajo del mínimo del rango la cuenta queda cerca del tope (ver
  "Canal sin ventilador", abajo).
- **Contradicción** (D6): p16 dice "By default, the data represents the fan
  speed as the number of 32 kHz clock periods that occur for a single
  revolution of the fan". Una vuelta a `RPM` son `32768 × 60 / RPM`
  períodos, la mitad de lo que da la ecuación 4-3 con `m` = 1. Este
  documento sigue las ecuaciones (cierran con los mínimos de rango y con la
  tabla eléctrica), y queda para medir (M5).
- **Duda sobre `RANGE` en modo directo** (D7): la tabla 4-1 (p14) lista
  `RANGE[1:0]` solo en la columna del modo FSC ("—" en modo directo), pero
  `RNGx` "Sets the minimum fan speed measured and reported" (p38) y entra
  en la ecuación 4-2 sin condición. Si en modo directo la cuenta no se
  multiplica por `m`, toda conversión con `RNG` ≠ `00` en modo directo está
  equivocada por ese factor (×2 con el valor de fábrica). Medir (M5).
- **Canal sin ventilador**, ventilador parado o más lento que el mínimo
  del rango: qué cuenta da, el datasheet no lo especifica. **Medido** en un
  EMC2305 real (2026-11-30, M4): los cinco canales leyeron `0xFFF0` (byte
  alto `0xFF`, bajo `0xF0`: cuenta 8190), no el `0xFFF8` del POR (p25)
  que esta sección suponía antes; cuatro sin ventilador conectado, y el
  quinto, que debería tener uno, sin saber si giraba. Con `m` = 1 eso son
  480,1 RPM, y la `0.1.0` lo informaba así.
- **Regla de la librería** (criterio apoyado en esa medición, no un dato
  del datasheet): todo valor con el byte alto en `0xFF` (cuentas 8160 a
  8191) se lee como **0 RPM**, en la lectura y en el objetivo (la misma
  regla que el objetivo ya tenía, D9). Esas cuentas valen entre 480 y
  482 RPM × `m`, por debajo del mínimo de cada rango ("500 / 1000 / 2000 /
  4000 RPM minimum", p38): no se pierde ninguna velocidad especificada.
  Falta medir qué lee un canal con un ventilador girando (M5, M9) y por qué
  el byte bajo da `0xF0` (M10).
- `COUNT` = 0 no tiene velocidad (sería infinita); no especificado si
  puede pasar. La librería da `-ERANGE`.

Ejemplo del datasheet (p14, confirmado en el PDF): "if a desired RPM rate
for a 2-pole fan is 3000 RPM, then the user would input the hexadecimal
equivalent of 1296 (51h in the TACH Target Register)". **El byte alto
cierra con la ecuación 4-3 y el rango de fábrica** (D8): 3 932 160 × 2 /
3000 = 2621 (2621,44), que justificado a la izquierda es `0x51E8`: byte
alto `0x51`. El decimal no: 1296 = `0x51` × 16, el byte alto leído con otro
peso. Es un vector de prueba (3000 RPM, `m` = 2 → byte alto `0x51`) y una
evidencia a favor de la ecuación 4-3 con `m` (D6) y de que el ejemplo
aplica el `m` = 2 del rango de fábrica al objetivo (D7, en modo FSC).

### Objetivo (`TACH n Target`)

- Mismo formato y misma conversión que la lectura: el algoritmo compara la
  cuenta medida con el objetivo (p14).
- **`FFh` apaga el ventilador** con el algoritmo habilitado: "setting the
  TACH Target Register to FFh will disable the fan driver (set the fan drive
  setting to 0%)" (p45; también p14, p16). Qué quiere decir "FFh" en un
  valor de 13 bits repartido en dos registros (¿el byte alto en `FFh`?, ¿la
  cuenta entera en 8191?): no especificado (D9). El POR es `0xFFF8` (cuenta
  8191), que cumple las dos lecturas.
- "If a TACH Target setting is set above the Valid TACH Count setting, then
  that setting will be ignored and the algorithm will use the current fan
  drive setting" (p17).
- Pasar de `FFh` a una cuenta menor que `Valid TACH Count` arranca el
  spin-up (p18, p45).
- Decisión de la librería (interpretación de D9, no del datasheet): un
  objetivo con el byte alto en `0xFF` se lee como apagado, 0 RPM; 0 RPM se
  escribe como `0xFFF8` (el POR, "apagado" en cualquier lectura de D9); una
  velocidad que caiga en una cuenta de 8160 a 8190 (byte alto `0xFF`) se
  rechaza con `-ERANGE`, para no apagar un ventilador sin querer. Desde la
  `0.1.1` la lectura del tacómetro sigue la misma regla (ver "Canal sin
  ventilador", arriba).

### `Valid TACH Count` y `Drive Fail Band`

- `Valid TACH Count` (`0x?9`, 8 bits): los 8 bits altos de una cuenta de 13
  ("bit 7 4096 … bit 0 32", p43): cuenta = `valor × 32`. Es la **cuenta
  máxima** que se toma como ventilador girando; una lectura mayor es un
  ventilador detenido (p17). POR `0xF5` = 7840, es decir 1003 RPM con la
  ecuación 4-3 y `m` = 2 (el rango de fábrica).
- `Drive Fail Band` (`0x?A`/`0x?B`): una cuenta de 13 bits, como el
  objetivo; es una **banda** (una diferencia de cuentas: "target fan speed
  minus the Fan Drive Fail Band", p44), no una velocidad.
- La librería deja los dos crudos: pasar una diferencia de cuentas a RPM no
  es una conversión lineal.

### Otros códigos

| Campo | Códigos | Fuente |
|---|---|---|
| `PMBn[1:0]` frecuencia base | `00` 26,00 kHz (fábrica), `01` 19,531 kHz, `10` 4,882 kHz, `11` 2,441 kHz | Tabla 4-2 (p14), p36 ("19.53 kHz") |
| `PWM n Divide` | Divide la base por el valor; `00h` y `01h` dividen por 1 | p14, p38 |
| `UDTx[2:0]` | `000` 100 ms, `001` 200, `010` 300, `011` 400 (fábrica), `100` 500, `101` 800, `110` 1200, `111` 1600 ms | Tabla 4-3 (p14–p15), p39 |
| `ERGx[1:0]` ventana de error | `00` 0 RPM (fábrica), `01` 50, `10` 100, `11` 200 RPM | Tabla 4-4 (p15), p40 |
| `DPTx[1:0]` derivativo | `00` NONE, `01` BASIC (fábrica), `10` STEP, `11` BOTH | Tabla 4-5 (p15), p40 |
| `GDEx`, `GINx`, `GPRx` | `00` 1×, `01` 2×, `10` 4× (fábrica), `11` 8× | Tabla 4-6 (p15), p40 |
| `DFCx[1:0]` | `00` deshabilitado (fábrica), `01` 16, `10` 32, `11` 64 períodos de actualización | Tabla 4-8 (p17), p41 |
| `SPLVx[2:0]` | `000` 30 % … `111` 65 %, de a 5 %; `110` 60 % (fábrica) | Tabla 4-10 (p18), p41 |
| `SPTx[1:0]` | `00` 250 ms, `01` 500 ms (fábrica), `10` 1 s, `11` 2 s | Tabla 4-11 (p18), p41 |
| `Fan n Max Step` | Paso máximo del drive por período, en cuentas de drive (1/255) | p15, p19, p42 (D11) |
| `FSP[2:0]` | `000` 0 %, `001` 30 %, `010` 50 %, `011` 75 %, `100` 100 % | p48 |

Frecuencia de PWM = base / divisor, de 9,5 Hz (2441 Hz / 255) a 26 kHz
(p1, p14). La frecuencia de PWM no entra en ninguna conversión de la
librería.

---

## 4. Tabla completa de registros

**90 registros de un byte**, todos los del mapa (p25–p28), una fila por
dirección: 10 comunes, 15 por ventilador (75) y 5 de identificación y
bloqueo. Forman **15 valores de 13 bits** (3 por ventilador) y **60
registros de 8 bits**: 75 valores. No hay páginas.

Columnas:

- **L/E**: R = solo lectura, R/W = lectura y escritura. **El mapa no tiene
  columna de acceso**: sale de la fila de bits de cada "Register 6-n". Donde
  esa fila no tiene sentido, se tomó otra cosa y está en la sección 10
  (`0x20`, D1; lecturas de tacómetro, D2).
- **Tam.**: `1` = registro de 8 bits; `L`/`H` = byte bajo o alto de un valor
  de 13 bits (sección 2). El valor va en la dirección par, que es el byte
  bajo en la banda y el objetivo, y el alto en la lectura.
- **Formato**: `Bits` = campo de bits (sección 5); `Drive` = ecuación 4-1;
  `Tach` = cuenta de tacómetro (sección 3); `Cuenta` = cuenta sin pasar a
  RPM; `Div` = divisor; `Paso` = paso de drive; `ID` = constante.
- **POR**: el valor del mapa (p25–p28). Las filas de bits de los "Register
  6-n" dicen `-0` en casi todos los bits aunque el mapa diga otra cosa: se
  toma el mapa (D1).
- **Bloq.**: `SWL` = de solo lectura con `LOCK` = 1 (p28, p48).
- **Efectos**, abreviaturas:
  - `RO`: solo lectura.
  - `VIVO`: lo cambia el chip solo (medición, estado, el algoritmo).
  - `BORRA`: **se borra al leer** ("read-then-clear", p30–p32).
  - `CONG`: leerlo copia el byte bajo a la sombra (sección 2).
  - `VENT`: escribirlo cambia o puede cambiar el drive o la velocidad de un
    ventilador.
  - `ALERT`: escribirlo cambia cuándo baja `/ALERT` o cuándo se marca un
    estado.
  - `PIN`: escribirlo cambia cómo maneja un pin (polaridad, push-pull,
    `CLK` como salida).
  - `MODO`: escribirlo cambia el modo de control o el significado de otros
    registros (algoritmo, rango, aristas, reloj).
  - `WDT`: escribirlo cambia el watchdog, que lleva todos los ventiladores
    al 100 %.
  - `LOCK`: escribirlo bloquea registros hasta el próximo corte de
    alimentación.
  - `APLICA`: escribir este byte aplica el valor de 13 bits entero.
  - `RSV`: tiene bits sin implementar ("read as '0'").

| Dir. | Nombre | L/E | Tam. | Formato | Unidad | POR | Bloq. | Efectos | Ref |
|---|---|---|---|---|---|---|---|---|---|
| `0x20` | Configuration | R/W | 1 | Bits | — | `0x40` | SWL | VIVO (`MASK` por el ARA); ALERT; PIN; WDT; MODO; RSV b[4:2] | 25/29 |
| `0x24` | Fan Status | R | 1 | Bits | — | `0x00` | No | RO; VIVO; BORRA; RSV b[6:3] | 25/30 |
| `0x25` | Fan Stall Status | R | 1 | Bits | — | `0x00` | No | RO; VIVO; BORRA; RSV b[7:5] | 25/30 |
| `0x26` | Fan Spin Status | R | 1 | Bits | — | `0x00` | No | RO; VIVO; BORRA; RSV b[7:5] | 25/31 |
| `0x27` | Drive Fail Status | R | 1 | Bits | — | `0x00` | No | RO; VIVO; BORRA; RSV b[7:5] | 25/32 |
| `0x29` | Fan Interrupt Enable | R/W | 1 | Bits | — | `0x00` | No | ALERT; RSV b[7:5] | 25/33 |
| `0x2A` | PWM Polarity Config | R/W | 1 | Bits | — | `0x00` | No | PIN; VENT; RSV b[7:5] | 25/34 |
| `0x2B` | PWM Output Config | R/W | 1 | Bits | — | `0x00` | No | PIN; RSV b[7:5] | 25/35 |
| `0x2C` | PWM BaseF45 | R/W | 1 | Bits | — | `0x00` | No | VENT; RSV b[7:4] | 25/36 |
| `0x2D` | PWM BaseF123 | R/W | 1 | Bits | — | `0x00` | No | VENT; RSV b[7:6] | 25/36 |
| `0x30` | Fan 1 Setting | R/W | 1 | Drive | % | `0x00` | No | VENT; VIVO | 25/37 |
| `0x31` | PWM 1 Divide | R/W | 1 | Div | — | `0x01` | No | VENT | 25/38 |
| `0x32` | Fan 1 Configuration 1 | R/W | 1 | Bits | — | `0x2B` | No | MODO; VENT | 25/38 |
| `0x33` | Fan 1 Configuration 2 | R/W | 1 | Bits | — | `0x28` | SWL | VENT; RSV b7, b0 | 25/39 |
| `0x35` | Gain 1 | R/W | 1 | Bits | — | `0x2A` | SWL | VENT; RSV b[7:6] | 25/40 |
| `0x36` | Fan 1 Spin Up Configuration | R/W | 1 | Bits | — | `0x19` | SWL | VENT; ALERT | 25/41 |
| `0x37` | Fan 1 Max Step | R/W | 1 | Paso | — | `0x10` | SWL | VENT; RSV b[7:6] | 25/42 |
| `0x38` | Fan 1 Minimum Drive | R/W | 1 | Drive | % | `0x66` | SWL | VENT | 25/42 |
| `0x39` | Fan 1 Valid TACH Count | R/W | 1 | Cuenta | — | `0xF5` | SWL | VENT; ALERT | 25/43 |
| `0x3A` | Fan 1 Drive Fail Band Low Byte | R/W | L | Cuenta | — | `0x00` | SWL | ALERT; RSV b[2:0] | 25/44 |
| `0x3B` | Fan 1 Drive Fail Band High Byte | R/W | H | Cuenta | — | `0x00` | SWL | ALERT | 25/44 |
| `0x3C` | TACH 1 Target Low Byte | R/W | L | Tach | RPM | `0xF8` | No | VENT; RSV b[2:0] | 25/46 |
| `0x3D` | TACH 1 Target High Byte | R/W | H | Tach | RPM | `0xFF` | No | VENT; APLICA | 25/45 |
| `0x3E` | TACH 1 Reading High Byte | R | H | Tach | RPM | `0xFF` | No | RO; VIVO; CONG | 25/47 |
| `0x3F` | TACH 1 Reading Low Byte | R | L | Tach | RPM | `0xF8` | No | RO; VIVO; RSV b[2:0] | 25/47 |
| `0x40` | Fan 2 Setting | R/W | 1 | Drive | % | `0x00` | No | VENT; VIVO | 25/37 |
| `0x41` | PWM 2 Divide | R/W | 1 | Div | — | `0x01` | No | VENT | 25/38 |
| `0x42` | Fan 2 Configuration 1 | R/W | 1 | Bits | — | `0x2B` | No | MODO; VENT | 26/38 |
| `0x43` | Fan 2 Configuration 2 | R/W | 1 | Bits | — | `0x28` | SWL | VENT; RSV b7, b0 | 26/39 |
| `0x45` | Gain 2 | R/W | 1 | Bits | — | `0x2A` | SWL | VENT; RSV b[7:6] | 26/40 |
| `0x46` | Fan 2 Spin Up Configuration | R/W | 1 | Bits | — | `0x19` | SWL | VENT; ALERT | 26/41 |
| `0x47` | Fan 2 Max Step | R/W | 1 | Paso | — | `0x10` | SWL | VENT; RSV b[7:6] | 26/42 |
| `0x48` | Fan 2 Minimum Drive | R/W | 1 | Drive | % | `0x66` | SWL | VENT | 26/42 |
| `0x49` | Fan 2 Valid TACH Count | R/W | 1 | Cuenta | — | `0xF5` | SWL | VENT; ALERT | 26/43 |
| `0x4A` | Fan 2 Drive Fail Band Low Byte | R/W | L | Cuenta | — | `0x00` | SWL | ALERT; RSV b[2:0] | 26/44 |
| `0x4B` | Fan 2 Drive Fail Band High Byte | R/W | H | Cuenta | — | `0x00` | SWL | ALERT | 26/44 |
| `0x4C` | TACH 2 Target Low Byte | R/W | L | Tach | RPM | `0xF8` | No | VENT; RSV b[2:0] | 26/46 |
| `0x4D` | TACH 2 Target High Byte | R/W | H | Tach | RPM | `0xFF` | No | VENT; APLICA | 26/45 |
| `0x4E` | TACH 2 Reading High Byte | R | H | Tach | RPM | `0xFF` | No | RO; VIVO; CONG | 26/47 |
| `0x4F` | TACH 2 Reading Low Byte | R | L | Tach | RPM | `0xF8` | No | RO; VIVO; RSV b[2:0] | 26/47 |
| `0x50` | Fan 3 Setting | R/W | 1 | Drive | % | `0x00` | No | VENT; VIVO | 26/37 |
| `0x51` | PWM 3 Divide | R/W | 1 | Div | — | `0x01` | No | VENT | 26/38 |
| `0x52` | Fan 3 Configuration 1 | R/W | 1 | Bits | — | `0x2B` | No | MODO; VENT | 26/38 |
| `0x53` | Fan 3 Configuration 2 | R/W | 1 | Bits | — | `0x28` | SWL | VENT; RSV b7, b0 | 26/39 |
| `0x55` | Gain 3 | R/W | 1 | Bits | — | `0x2A` | SWL | VENT; RSV b[7:6] | 26/40 |
| `0x56` | Fan 3 Spin Up Configuration | R/W | 1 | Bits | — | `0x19` | SWL | VENT; ALERT | 26/41 |
| `0x57` | Fan 3 Max Step | R/W | 1 | Paso | — | `0x10` | SWL | VENT; RSV b[7:6] | 26/42 |
| `0x58` | Fan 3 Minimum Drive | R/W | 1 | Drive | % | `0x66` | SWL | VENT | 26/42 |
| `0x59` | Fan 3 Valid TACH Count | R/W | 1 | Cuenta | — | `0xF5` | SWL | VENT; ALERT | 26/43 |
| `0x5A` | Fan 3 Drive Fail Band Low Byte | R/W | L | Cuenta | — | `0x00` | SWL | ALERT; RSV b[2:0] | 26/44 |
| `0x5B` | Fan 3 Drive Fail Band High Byte | R/W | H | Cuenta | — | `0x00` | SWL | ALERT | 26/44 |
| `0x5C` | TACH 3 Target Low Byte | R/W | L | Tach | RPM | `0xF8` | No | VENT; RSV b[2:0] | 26/46 |
| `0x5D` | TACH 3 Target High Byte | R/W | H | Tach | RPM | `0xFF` | No | VENT; APLICA | 26/45 |
| `0x5E` | TACH 3 Reading High Byte | R | H | Tach | RPM | `0xFF` | No | RO; VIVO; CONG | 27/47 |
| `0x5F` | TACH 3 Reading Low Byte | R | L | Tach | RPM | `0xF8` | No | RO; VIVO; RSV b[2:0] | 27/47 |
| `0x60` | Fan 4 Setting | R/W | 1 | Drive | % | `0x00` | No | VENT; VIVO | 27/37 |
| `0x61` | PWM 4 Divide | R/W | 1 | Div | — | `0x01` | No | VENT | 27/38 |
| `0x62` | Fan 4 Configuration 1 | R/W | 1 | Bits | — | `0x2B` | No | MODO; VENT | 27/38 |
| `0x63` | Fan 4 Configuration 2 | R/W | 1 | Bits | — | `0x28` | SWL | VENT; RSV b7, b0 | 27/39 |
| `0x65` | Gain 4 | R/W | 1 | Bits | — | `0x2A` | SWL | VENT; RSV b[7:6] | 27/40 |
| `0x66` | Fan 4 Spin Up Configuration | R/W | 1 | Bits | — | `0x19` | SWL | VENT; ALERT | 27/41 |
| `0x67` | Fan 4 Max Step | R/W | 1 | Paso | — | `0x10` | SWL | VENT; RSV b[7:6] | 27/42 |
| `0x68` | Fan 4 Minimum Drive | R/W | 1 | Drive | % | `0x66` | SWL | VENT | 27/42 |
| `0x69` | Fan 4 Valid TACH Count | R/W | 1 | Cuenta | — | `0xF5` | SWL | VENT; ALERT | 27/43 |
| `0x6A` | Fan 4 Drive Fail Band Low Byte | R/W | L | Cuenta | — | `0x00` | SWL | ALERT; RSV b[2:0] | 27/44 |
| `0x6B` | Fan 4 Drive Fail Band High Byte | R/W | H | Cuenta | — | `0x00` | SWL | ALERT | 27/44 |
| `0x6C` | TACH 4 Target Low Byte | R/W | L | Tach | RPM | `0xF8` | No | VENT; RSV b[2:0] | 27/46 |
| `0x6D` | TACH 4 Target High Byte | R/W | H | Tach | RPM | `0xFF` | No | VENT; APLICA | 27/45 |
| `0x6E` | TACH 4 Reading High Byte | R | H | Tach | RPM | `0xFF` | No | RO; VIVO; CONG | 27/47 |
| `0x6F` | TACH 4 Reading Low Byte | R | L | Tach | RPM | `0xF8` | No | RO; VIVO; RSV b[2:0] | 27/47 |
| `0x70` | Fan 5 Setting | R/W | 1 | Drive | % | `0x00` | No | VENT; VIVO | 27/37 |
| `0x71` | PWM 5 Divide | R/W | 1 | Div | — | `0x01` | No | VENT | 27/38 |
| `0x72` | Fan 5 Configuration 1 | R/W | 1 | Bits | — | `0x2B` | No | MODO; VENT | 27/38 |
| `0x73` | Fan 5 Configuration 2 | R/W | 1 | Bits | — | `0x28` | SWL | VENT; RSV b7, b0 | 27/39 |
| `0x75` | Gain 5 | R/W | 1 | Bits | — | `0x2A` | SWL | VENT; RSV b[7:6] | 27/40 |
| `0x76` | Fan 5 Spin Up Configuration | R/W | 1 | Bits | — | `0x19` | SWL | VENT; ALERT | 27/41 |
| `0x77` | Fan 5 Max Step | R/W | 1 | Paso | — | `0x10` | SWL | VENT; RSV b[7:6] | 27/42 |
| `0x78` | Fan 5 Minimum Drive | R/W | 1 | Drive | % | `0x66` | SWL | VENT | 27/42 |
| `0x79` | Fan 5 Valid TACH Count | R/W | 1 | Cuenta | — | `0xF5` | SWL | VENT; ALERT | 27/43 |
| `0x7A` | Fan 5 Drive Fail Band Low Byte | R/W | L | Cuenta | — | `0x00` | SWL | ALERT; RSV b[2:0] | 28/44 |
| `0x7B` | Fan 5 Drive Fail Band High Byte | R/W | H | Cuenta | — | `0x00` | SWL | ALERT | 28/44 |
| `0x7C` | TACH 5 Target Low Byte | R/W | L | Tach | RPM | `0xF8` | No | VENT; RSV b[2:0] | 28/46 |
| `0x7D` | TACH 5 Target High Byte | R/W | H | Tach | RPM | `0xFF` | No | VENT; APLICA | 28/45 |
| `0x7E` | TACH 5 Reading High Byte | R | H | Tach | RPM | `0xFF` | No | RO; VIVO; CONG | 28/47 |
| `0x7F` | TACH 5 Reading Low Byte | R | L | Tach | RPM | `0xF8` | No | RO; VIVO; RSV b[2:0] | 28/47 |
| `0xEF` | Software Lock | R/W | 1 | Bits | — | `0x00` (mapa: `0xF8`, D4) | No | LOCK; RSV b[7:1] | 28/48 |
| `0xFC` | Product Features | R | 1 | Bits | — | según `ADDR_SEL` y `CLK` | No | RO | 28/48 |
| `0xFD` | Product ID | R | 1 | ID | — | `0x34` | No | RO | 28/49 |
| `0xFE` | Manufacturer ID | R | 1 | ID | — | `0x5D` | No | RO | 28/49 |
| `0xFF` | Revision | R | 1 | ID | — | `0x80` | No | RO | 28/49 |

Notas:

- Huecos del mapa: `0x00`–`0x1F`, `0x21`–`0x23`, `0x28`, `0x2E`–`0x2F`,
  `0x34`, `0x44`, `0x54`, `0x64`, `0x74`, `0x80`–`0xEE`, `0xF0`–`0xFB`.
  "Any reads to undefined registers will return 00h. Writes to undefined
  registers will not have an effect." (p28).
- Escribir un registro de solo lectura o un bit sin implementar: no
  especificado. *Recomendación*: la capa de registros no escribe registros
  R, `update_reg` conserva los bits tal como los leyó, y `write_reg` los
  escribe como venga el valor (los bits sin implementar valen 0 al leerse).
- Escribir un registro `SWL` con `LOCK` = 1: "made read-only" (p28). Si el
  chip da ACK y descarta, o NACK: no especificado.
- Nombres: `Fan Interrupt Enable` es "Fan Interrupt Enable Register" en el
  mapa; `Product Features` y `Product ID` llevan en el mapa el modelo entre
  paréntesis. Se acortaron.

---

## 5. Registros de bits

Valor de POR de cada bit según el valor del mapa (D1).

### Configuration (`0x20`, p29). POR `0x40`, `SWL`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7 | `MASK` | 1 = `/ALERT` enmascarado, no baja nunca; 0 = baja si hay un bit de estado en 1 (salvo máscara por ventilador en `0x29`). El ARA lo pone en 1 (p23) | 0 |
| b6 | `DIS_TO` | 1 = timeout de SMBus deshabilitado ("fully I²C compatible"); 0 = habilitado | 1 |
| b5 | `WD_EN` | 1 = watchdog continuo; 0 = solo al encender (sección 6.6) | 0 |
| b4–b2 | — | Sin implementar, se leen 0 | 0 |
| b1 | `DRECK` | 1 = `CLK` es **salida** push-pull del reloj interno; 0 = `CLK` es entrada | 0 |
| b0 | `USECK` | 1 = usar el reloj de `CLK` para el tacómetro; 0 = oscilador interno. "If the DR_EXT_CLK bit is set, then this bit is ignored" (D12: el bit se llama `DRECK`) | 0 |

### Fan Status (`0x24`, p30). POR `0x00`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7 | `WATCH` | 1 = venció el watchdog; "each fan is driven to 100% duty cycle and will remain at 100% duty cycle until they are programmed. This bit is cleared when it is read." | 0 |
| b6–b3 | — | Sin implementar | 0 |
| b2 | `DVFAIL` | 1 = algún bit de `0x27` está en 1 | 0 |
| b1 | `FNSPIN` | 1 = algún bit de `0x26` está en 1 | 0 |
| b0 | `FNSTL` | 1 = algún bit de `0x25` está en 1 | 0 |

Los cuatro bits son `RC` (read-then-clear). Que `DVFAIL`, `FNSPIN` y
`FNSTL` sean un reflejo de los otros registros y a la vez se borren al leer
`0x24` es raro; qué pasa con ellos si se lee `0x24` sin leer los otros: no
especificado.

### Fan Stall Status (`0x25`), Fan Spin Status (`0x26`), Drive Fail Status (`0x27`), p30–p32. POR `0x00`

| Bits | `0x25` | `0x26` | `0x27` | POR |
|---|---|---|---|---|
| b7–b5 | — | — | — | 0 |
| b4 | `F5STL` | `F5SPIN` | `DRVF5` | 0 |
| b3 | `F4STL` | `F4SPIN` | `DRVF4` | 0 |
| b2 | `F3STL` | `F3SPIN` | `DRVF3` | 0 |
| b1 | `F2STL` | `F2SPIN` | `DRVF2` | 0 |
| b0 | `F1STL` | `F1SPIN` | `DRVF1` | 0 |

- Stall: "tachometer count has exceeded maximum valid TACH count" (p30).
- Spin: "spin-up routine failed to start the fan" (p31).
- Drive fail: "unable to reach the commanded RPM with 100% PWM input"
  (p32).
- Los tres: "All bits are cleared upon a read if the Error condition has
  been removed." (p30–p32). *Deducción*: un bit queda en 1 hasta que se lee,
  y si la condición sigue, sigue en 1 después de leerlo.
- **Un canal sin ventilador** marca stall: en modo directo "whenever the
  TACH Reading Register value exceeds the Valid TACH Count Register setting,
  the FNSTL status bit will be set" (p17), y la medición "works
  independently of the drive settings" (p16). Salvo durante el spin-up y el
  watchdog de encendido (p17, p19).

### Fan Interrupt Enable (`0x29`, p33). POR `0x00`

b4–b0 = `F5ITEN`…`F1ITEN`: 1 = una falla (stall, spin-up, drive fail) del
ventilador baja `/ALERT`; 0 = solo se marca el estado (p33). b7–b5 sin
implementar. Las filas de cada bit dicen "1 = Fan n has an Error
condition. 0 = Fan n is operating within limits" (D13); se toma la
descripción general.

### PWM Polarity Config (`0x2A`, p34). POR `0x00`

b4–b0 = `PLRITY5`…`PLRITY1` (`PLRTYn` en el mapa): 1 = drive `00h` da 100 %
de ciclo y `FFh` 0 %; 0 = drive `00h` da 0 % y `FFh` 100 %. **Cambiarlo
invierte la velocidad del ventilador.**

### PWM Output Config (`0x2B`, p35). POR `0x00`

b4–b0 = `PMOT5`…`PMOT1` (`PMnOT` en el mapa): 1 = push-pull; 0 = drenador
abierto. **Cambiarlo cambia cómo maneja el pin**: en push-pull, el pin
maneja 0 a V_DD (3,3 V); si la placa tiene un pull-up a otra tensión (por
ejemplo 5 V en la entrada PWM del ventilador), se enfrentan (*deducción*).

### PWM BaseF45 (`0x2C`) y PWM BaseF123 (`0x2D`), p36–p37. POR `0x00`

| Registro | b7–b6 | b5–b4 | b3–b2 | b1–b0 |
|---|---|---|---|---|
| `0x2C` | — | — | `PMB5[1:0]` | `PMB4[1:0]` |
| `0x2D` | — | `PMB3[1:0]` | `PMB2[1:0]` | `PMB1[1:0]` |

Códigos en la sección 3. POR 26 kHz en todos.

### Fan n Setting (`0x?0`, p37). POR `0x00`

`FxSP[7:0]`: drive (ecuación 4-1). "While the RPM-based Fan Speed Control
algorithm is active, this register is read-only. Writing to the register
will have no effect and the data will not be stored." (p37). El POR puede
ser otro si `CLK` fija el drive de arranque (sección 6.7).

### PWM n Divide (`0x?1`, p38). POR `0x01`

`PWMxD[7:0]`: divisor de la frecuencia base; `00h` vale como `01h`. "The
duty cycle settings are not affected by these settings" (p38).

### Fan n Configuration 1 (`0x?2`, p38–p39). POR `0x2B`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7 | `ENAGx` | 1 = algoritmo de velocidad (FSC) habilitado: "Changes to Fan Setting register are ignored"; 0 = modo directo | 0 |
| b6–b5 | `RNGx[1:0]` | Rango: `00` 500 RPM mín., `m` = 1; `01` 1000, `m` = 2; `10` 2000, `m` = 4; `11` 4000, `m` = 8 | `01` |
| b4–b3 | `EDGx[1:0]` | Aristas: `00` 3 (1 polo), `01` 5 (2 polos), `10` 7 (3 polos), `11` 9 (4 polos) | `01` |
| b2–b0 | `UDTx[2:0]` | Período de actualización (sección 3) | `011` (400 ms) |

No es `SWL`: con `LOCK` = 1 se puede seguir cambiando el modo y el rango.

### Fan n Configuration 2 (`0x?3`, p39–p40). POR `0x28`, `SWL`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7 | — | Sin implementar | 0 |
| b6 | `ENRCx` | 1 = rampa en modo directo; "available only when ENAGx = 0" | 0 |
| b5 | `GHENx` | 1 = filtro de glitches en `TACHx` | 1 |
| b4–b3 | `DPTx[1:0]` | Opción de derivativo (sección 3) | `01` |
| b2–b1 | `ERGx[1:0]` | Ventana de error (sección 3) | `00` |
| b0 | — | Sin implementar | 0 |

### Gain n (`0x?5`, p40). POR `0x2A`, `SWL`

b5–b4 `GDEx`, b3–b2 `GINx`, b1–b0 `GPRx` (sección 3), `10` = 4× los tres.
b7–b6 sin implementar.

### Fan n Spin Up Configuration (`0x?6`, p41). POR `0x19`, `SWL`

| Bits | Nombre | Significado | POR |
|---|---|---|---|
| b7–b6 | `DFCx[1:0]` | Cuenta de falla de drive (sección 3) | `00` |
| b5 | `NKCKx` | 1 = sin "kick" (sin el 100 % del primer cuarto) | 0 |
| b4–b2 | `SPLVx[2:0]` | Nivel de spin-up | `110` (60 %) |
| b1–b0 | `SPTx[1:0]` | Tiempo de spin-up | `01` (500 ms) |

### Fan n Max Step (`0x?7`, p42). POR `0x10`, `SWL`

b5–b0 `FxMS[5:0]`: paso máximo del drive por período de actualización. b7–b6
sin implementar. 6 bits (0 a 63), pero p19 dice "from 1 count to 31 counts"
(D11).

### Fan n Minimum Drive (`0x?8`, p42). POR `0x66` (40 %), `SWL`

`FxMN[7:0]` (el detalle los llama `FxMS`, "Fan Drive Min Step size", D14):
el drive mínimo que usa el algoritmo, "unless the target Fan Speed is set at
FFh" (p16).

### Fan n Valid TACH Count (`0x?9`, p43). POR `0xF5`, `SWL`

`FxVT[7:0]`, pesos 4096 a 32: los 8 bits altos de una cuenta (sección 3).

### Fan n Drive Fail Band (`0x?A` bajo, `0x?B` alto; p44). POR `0x0000`, `SWL`

Alto: `FxDF[12:5]`, pesos 4096 a 32. Bajo: b7–b3 `FxDF[4:0]` (el detalle
dice `FxDF[5:0]`, D14), pesos 16 a 1; b2–b0 sin implementar. "These
registers are only used when the FSC algorithm is active." (p44).

### TACH n Target (`0x?C` bajo, `0x?D` alto; p45–p46). POR `0xFFF8`

Alto: `FxTT[12:5]`; bajo: b7–b3 `FxTT[4:0]`, b2–b0 sin implementar. Se
aplica al escribir el alto (sección 2). Las filas de bits dicen `RW-0`; el
mapa, `F8h` y `FFh` (D1).

### TACH n Reading (`0x?E` alto, `0x?F` bajo; p47). POR `0xFFF8`

Alto: `FxTR[12:5]`; bajo: b7–b3 `FxTR[4:0]` (el detalle dice `FxTR[12:5]`,
D14), b2–b0 sin implementar. Las filas de bits dicen `RW-0`, y la del byte
alto marca b2–b0 como sin implementar aunque son `FxTR7`…`FxTR5` (D2).

### Software Lock (`0xEF`, p48). POR `0x00` (D4)

b0 `LOCK`: 1 = todos los registros `SWL` pasan a solo lectura; "Unlock
occurs on power cycle". b7–b1 sin implementar. **Escribir 1 no tiene vuelta
atrás sin cortar la alimentación.**

### Product Features (`0xFC`, p48). Solo EMC2303/5

b5–b3 `ADR[2:0]` (sección 1), b2–b0 `FSP[2:0]` (sección 3). b7–b6 sin
implementar. Su valor depende de las resistencias de la placa; el mapa dice
POR `00h`, que es solo el caso de 4,7 kΩ en `ADDR_SEL`.

### Product ID (`0xFD`), Manufacturer ID (`0xFE`), Revision (`0xFF`), p49

Constantes: `0x34`, `0x5D`, `0x80` (sección 1, D3).

---

## 6. Funciones del chip

### 6.1 Modo directo

"the user directly controls the fan drive setting. Updating the Fan Driver
Setting Register ... will instantly update the PWM fan drive" (p13), con
`ENAGx` = 0. Lo que sigue activo (tabla 4-1, p14): `EDGES`, `UPDATE`, nivel y
tiempo de spin-up, `Fan Step`, `Valid TACH Count` y la lectura de tacómetro.
"Instantly" salvo:

- **Rampa** con `ENRCx` = 1: el drive cambia de a `Max Step` por período
  (p16, p19).
- **Spin-up**: "initiated in the Direct Setting mode when the setting value
  changes from 00h to anything else" (p18).
- "Whenever the Direct Setting mode is enabled, the current drive will be
  changed to what was last written into the Fan Driver Setting Register."
  (p13): al pasar de FSC a directo, el drive vuelve a lo último escrito.

### 6.2 Algoritmo de velocidad (FSC)

Con `ENAGx` = 1, el chip ajusta el drive para que la cuenta medida llegue al
objetivo (`TACH n Target`), con un PID que se actualiza cada `UDT` (p14).
"The RPM-based Fan Speed Control algorithm is disabled upon device
power-up." (p15). Pasos de programación (p15): spin-up, paso, drive mínimo,
`UDT` y `EDG`, `Valid TACH Count`, objetivo, y por último `ENAG`. Mientras
está habilitado, `Fan n Setting` es de solo lectura (p37), el drive no baja
del mínimo salvo con objetivo `FFh` (p16), y un stall se revisa en cada
actualización y dispara el spin-up (p17).

### 6.3 Spin-up

"the fan driver is set to full scale (optional) for one quarter of the total
user defined spin up time. For the remaining spin up time, the fan driver
output is set at a user-defined level" (p18). Al terminar, si la cuenta es
mayor que `Valid TACH Count`, se marca `FNSPIN` y se reintenta (p18).
Arranca: en modo directo, de `00h` a otro valor; con FSC, de objetivo `FFh`
a uno menor que `Valid TACH Count`, o cuando la lectura supera `Valid TACH
Count` (p18).

### 6.4 Rampa

"the delta from the next fan drive setting and the previous fan drive
setting is determined. If this delta is greater than the Max Step settings,
then the fan drive setting is incrementally adjusted every 100 ms to 1.6s"
(p19). Con FSC siempre; en directo con `ENRCx` = 1 (p16). Mientras dura, una
lectura de `Fan n Setting` da el valor intermedio, no el pedido (p37).

### 6.5 Falla de drive (ventilador envejecido)

Con FSC y `DFCx` ≠ `00`: si a drive máximo la velocidad no llega al
objetivo menos la banda durante 16, 32 o 64 períodos, se marca `DRVFx` y
baja `/ALERT` (p17, p44). Deshabilitado de fábrica.

### 6.6 Watchdog

"if four seconds elapse without activity detected by the host, then the
Watchdog will be triggered": `WATCH` = 1, **todos los ventiladores al
100 %** "until it is disabled", y `/ALERT` baja (p19). "When the Watchdog
timer is activated, the Fan Speed Control algorithm is automatically
disabled." (p19).

- **Al encender** (siempre): arranca solo una vez, después del encendido. Lo
  desarma escribir `Fan n Setting` o poner `ENAGx` = 1; "Writing any other
  configuration registers will not disable the Watchdog Timer upon
  power-up" (p19). *Deducción*: una lectura tampoco. Mientras está armado,
  el chip no revisa stall (p19).
- **Continuo** (`WD_EN` = 1): arranca enseguida y se reinicia con "any
  access (read or write) to the SMBus register set" (p19). **Si quien maneja
  el chip deja `WD_EN` = 1 y deja de acceder al chip (pasa, por ejemplo, al
  detener el firmware), a los 4 s de la última transacción todos los
  ventiladores pasan al 100 %**, y quedan así hasta que alguien los vuelva a
  programar (p19, p30).
- Qué cuenta como "activity": "any access ... to the SMBus register set";
  si una transacción a otra dirección del mismo bus cuenta, no especificado
  (*deducción*: no).

### 6.7 Reloj y drive de arranque

- Tacómetro con el oscilador interno (de fábrica) o con un reloj de
  32,768 kHz en `CLK` (`USECK` = 1); `CLK` puede sacar el reloj interno
  (`DRECK` = 1) para otros chips (p18, p29). Exactitud: ±1 % típ. / ±2 %
  máx. con el interno, ±0,5 % / ±1 % con uno externo (p4).
- En el EMC2303/5 con 33 kΩ en `ADDR_SEL`, el pull-up de `CLK` fija el drive
  de arranque de todos los ventiladores (tabla 4-9, p18): 4,7 kΩ 0 %,
  6,8 kΩ 30 %, 10 kΩ 50 %, 15 kΩ 75 %, 22 kΩ 100 %, 33 kΩ 0 %. "If the Fan
  Drive setting is set at a non-zero value (as determined by the CLK pin),
  then the drive setting will be set to the desired setting. The Spin Up
  Routine will not be activated. This function does not disable the Watchdog
  timer" (p19). `FSP[2:0]` (`0xFC`) dice cuál decodificó.

### 6.8 Bloqueo

`LOCK` = 1 (`0xEF`) deja de solo lectura los registros `SWL` hasta un corte
de alimentación (p28, p48): `Configuration`, `Fan n Configuration 2`,
`Gain n`, `Spin Up`, `Max Step`, `Minimum Drive`, `Valid TACH Count` y
`Drive Fail Band`. No bloquea el drive, el objetivo, el modo (`Fan n
Configuration 1`), la polaridad ni el tipo de salida.

---

## 7. Registros y operaciones con efecto

### 7.1 Lecturas con efecto

| Lectura | Efecto | Fuente |
|---|---|---|
| `0x24` Fan Status | Borra `WATCH` y los bits resumen. Quizás suelta `/ALERT` (*deducción*) | p30 |
| `0x25`, `0x26`, `0x27` | Borran los bits cuya condición ya pasó | p30–p32 |
| Lectura de varios bytes que incluya `0x24`–`0x27` | Los borra (por ejemplo un volcado de `0x20` a `0x2F`) | p23, p30–p32 |
| Byte alto de `TACH n Reading` (`0x?E`) | Copia el byte bajo a la sombra (sección 2) | p28 |
| Cualquier transacción | Reinicia el watchdog continuo | p19 |
| Cualquier transacción con byte de registro | Mueve el puntero: cambia lo que lee el próximo receive byte de cualquier otro programa | p23 |
| Receive byte suelto (`i2cdetect -r`) | Lee el registro apuntado; si es `0x24`–`0x27`, lo borra | p23 |
| `0x0C` (ARA), con `/ALERT` bajo | El chip contesta y **pone `MASK` = 1** en `0x20`: enmascara todas las alertas siguientes | p22, p23 |

### 7.2 Escrituras que mueven un ventilador o un pin

| Registro | Efecto |
|---|---|
| `Fan n Setting` | En modo directo cambia el drive (con rampa si `ENRCx` = 1; de `00h` a otro valor, spin-up). **Desarma el watchdog de encendido.** Con FSC, ninguno |
| `TACH n Target` | Con FSC cambia la velocidad; `FFh` apaga el ventilador; de `FFh` a otro valor, spin-up. Sin FSC, solo guarda el objetivo |
| `Fan n Configuration 1` b7 `ENAGx` | Cambia de modo: a FSC, el drive pasa a manejarlo el algoritmo (y desarma el watchdog de encendido); a directo, el drive vuelve a lo último escrito en `Fan n Setting` (p13) |
| `Fan n Configuration 1` b6–b3 | Cambia el significado de la lectura de tacómetro y, con FSC, la velocidad a la que lleva el objetivo |
| `0x2A` polaridad | **Invierte el drive** del ventilador |
| `0x2B` tipo de salida | Cambia cómo maneja el pin (push-pull o drenador abierto) |
| `0x2C`, `0x2D`, `PWM n Divide` | Cambian la frecuencia de PWM |
| `0x20` b1 `DRECK` | `CLK` pasa a manejar (push-pull). Con 33 kΩ en `ADDR_SEL`, `CLK` tiene un pull-up que fija el drive de arranque (p17); qué pasa al manejarlo, no especificado |
| `0x20` b0 `USECK` | Cambia el reloj del tacómetro: sin reloj en `CLK`, *deducción*, el tacómetro no mide |
| `0x20` b5 `WD_EN` | Watchdog continuo: si nadie toca el bus 4 s, todos los ventiladores al 100 % |
| `0x20` b7 `MASK`, `0x29` | Cuándo baja `/ALERT` |
| `0x20` b6 `DIS_TO` | Timeout de SMBus |
| `Configuration 2`, `Gain`, `Spin Up`, `Max Step`, `Minimum Drive`, `Valid TACH Count`, `Drive Fail Band` | Cambian la respuesta del algoritmo, la rampa, el spin-up y cuándo se marca stall o falla |
| `0xEF` `LOCK` = 1 | Bloquea los `SWL` hasta un corte de alimentación |

**Escribir `Fan n Setting` con el mismo valor que tiene**: en modo directo,
sin rampa ni spin-up en curso, el drive no cambia (*deducción*: no hay
"delta", p19, ni cambio desde `00h`, p18). Pero desarma el watchdog de
encendido si todavía estaba armado (p19). Y si hay una rampa en curso, lo
leído es el valor intermedio: reescribirlo **corta la rampa ahí** (p37,
p19).

### 7.3 Lo que una herramienta no debería hacer sin saberlo

- Volcar todos los registros con una lectura secuencial, o leer
  `0x24`–`0x27`: le borra los estados de falla a cualquier otro programa
  que los lea.
- Lecturas sueltas (receive byte), o leer `0x0C`.
- Escribir o leer con PEC, o escribir más bytes que los del registro: el
  autoincremento sigue en el registro siguiente.
- Leer `TACH n Reading` por el byte bajo primero, o escribir el objetivo
  solo por el byte alto (aplica un bajo viejo).
- Escribir `0x20` con un read-modify-write sin cuidar `DRECK` y `WD_EN`.
- Escribir `LOCK` = 1.
- Dejar de acceder al chip (detener el programa que lo maneja) sin mirar
  `WD_EN`.
- Asumir que `Fan n Setting` es el ciclo de trabajo del pin (polaridad) o
  que es lo último escrito (FSC, rampa, watchdog).

---

## 8. Lo que el driver va a necesitar

Todas con el bus tomado durante toda la secuencia (`ideas.md` §3).
"Transacción" = un `i2c_xfer`.

### Mediciones (`read_`)

| Función propuesta | Qué lee | Transacciones | Notas |
|---|---|---|---|
| `read_rpm(fan, poles)` | `Fan n Configuration 1` (rango y aristas) y 2 bytes desde `0x?E` | 2 | Ecuación 4-2 con los polos del que llama. Una sola lectura de 2 bytes desde el byte alto: coherente (sección 2). Byte alto `0xFF` (cuentas 8160 a 8191) = 0 RPM (sección 3) |
| `read_status` | `0x24`–`0x27` | 1 lectura de 4 bytes desde `0x24` | **Borra los cuatro registros** para todos. Cuatro registros seguidos, sin huecos |

### Configuración (`get_`/`set_`)

| Función propuesta | Registros | Transacciones | Notas |
|---|---|---|---|
| `get_drive(fan)` / `set_drive(fan)` | `0x?0` | 1 / 1 | Ecuación 4-1. `set` sin efecto con FSC (p37); desarma el watchdog de encendido |
| `get_target_rpm(fan, poles)` / `set_target_rpm(fan, poles)` | `0x?2` y `0x?C`–`0x?D` | 2 / 2 | El rango y las aristas se leen en la misma toma. El objetivo se escribe en una transacción de 3 bytes (registro, bajo, alto): se aplica entero |
| Habilitar FSC, rango, aristas, `UDT` | `0x?2` | — | Capa de registros |
| Frecuencia, polaridad, tipo de salida, PID, spin-up, rampa, mínimos, máscaras, watchdog, reloj, bloqueo | — | — | Capa de registros |

### Cómo armar las transacciones con `i2c`

- Lectura de N bytes: `i2c_xfer(bus, addr, &reg, 1, buf, N)`.
- Valor de 13 bits: según el par (sección 2), `raw = alto << 8 | bajo`.
  Lectura: 2 bytes desde la dirección par. Escritura: `{reg, b0, b1}` en el
  orden del bus.
- `i2c_read_word`/`i2c_write_word` no sirven tal cual: la palabra LSB
  primero coincide con el objetivo y la banda pero no con la lectura.
  *Recomendación*: `i2c_xfer` directo, con el orden escrito una vez.
- Nunca `i2c_recv_byte` ni `i2c_send_byte`.

---

## 9. Cómo encaja en el contrato de dispositivos

Contra `device/ltc297x/LEEME.md` sección 1 y `test/contract.c`. El archivo
`CONTRACT` lleva `bus i2c`, `registers` y `values`, sin `block`.

| Punto del contrato | EMC2305 |
|---|---|
| Instancia | `magic`, `bus`, `addr`; nada más |
| `page` | Siempre 0 |
| Descriptor | Una entrada **por valor**: 75 (60 de un byte y 15 de dos). `code` = la dirección par; `raw` = `alto << 8 \| bajo`, sin importar el orden del bus |
| `init` | Lee `0xFE` y `0xFD`; `-ENODEV` si no son `0x5D` y `0x34`; `-EINVAL` para `0x0C` |
| Flags comunes | `R`, `W`, `FMT_RAW`, `FMT_SCALED`, `LIVE`, `EFFECT`, `DANGER`, `READ_EFFECT`, `CONTEXT`. Ninguno con `SIGNED`, `NVM`, `NVM_WRITE`, `SLOW` ni `CLEARS` |
| Formato propio | `TACH` (`0x40`): cuenta de tacómetro ↔ RPM. Drive (`FMT_SCALED`, %) es una escala sola |
| `CONTEXT` | `TACH n Reading` y `TACH n Target`: dependen del rango (`RNGx`) de `Fan n Configuration 1` |
| `READ_EFFECT` | `0x24`–`0x27` |

### Una entrada de 2 bytes o dos de 1

Se eligió una de 2 bytes, como el MAX31730:

- `TACH n Reading`: una sola lectura de 2 bytes desde el byte alto es la
  forma coherente que pide el interlock; con dos entradas de 1 byte, una
  herramienta podría leer el bajo solo, o primero.
- `TACH n Target`: una sola escritura de 3 bytes escribe el bajo y después
  el alto, que es lo que aplica el valor (p45). Con dos entradas, escribir
  solo el alto aplicaría un bajo viejo, y solo el bajo no haría nada.
- `Drive Fail Band`: por simetría con el objetivo.

El orden del bus distinto entre pares (sección 2) queda dentro del driver.

### El valor de un tacómetro en `read_value`

La conversión necesita `m` (rango), `n` (aristas) y los polos. El chip sabe
`m` y `n`, no los polos. `read_value` y `write_value` de `TACH n Reading` y
`TACH n Target` leen `Fan n Configuration 1` en la misma toma del bus y
**suponen que `EDGx` está puesto para el ventilador** (tabla 4-7): con eso
`(n − 1) / poles` = 2 y la conversión es la ecuación 4-3,
`RPM = 3932160 × m / COUNT`. Es lo que el datasheet llama la conversión
simplificada y la configuración que recomienda. Con otro ventilador, la
velocidad real sale de la capa funcional, que recibe los polos (como `vref`
en `ad5593r`). `decode`/`encode` dan `-EOPNOTSUPP`.

Con esto el chip entra en el contrato sin cambiarlo.

---

## 10. Dudas y discrepancias

### 10.1 Discrepancias dentro del datasheet

Confirmadas en el PDF donde dice. **Más creíble** dice qué toma este
documento.

- **D1.** Valores de POR: las filas de bits de los "Register 6-n" dicen
  `-0` en todos los bits de `Configuration` (p29), `PWM n Divide` (p38),
  `Fan n Configuration 1` y `2` (p38, p39), `Gain` (p40), `Spin Up` (p41),
  `Max Step` (p42), `Minimum Drive` (p42), `Valid TACH Count` (p43) y
  `TACH n Target` (p45–p46); el mapa da `40h`, `01h`, `2Bh`, `28h`, `2Ah`,
  `19h`, `10h`, `66h`, `F5h` y `F8h`/`FFh` (p25–p28), y las tablas del
  capítulo 4 marcan "(default)" los mismos valores. **Más creíble**: el
  mapa. Además, la fila de `Configuration` dice `R-0` en los ocho bits (solo
  lectura) aunque describe bits de configuración y lo llama "software
  locked" (p29, confirmado en el PDF). **Más creíble**: R/W.
- **D2.** `TACH n Reading` (p47, confirmado en el PDF): las filas de bits
  dicen `RW-0`, y la del byte alto marca b2–b0 como `U-0` aunque son
  `FxTR7`…`FxTR5`. **Más creíble**: solo lectura (es una medición), los 8
  bits del alto implementados, POR `FFh`/`F8h` del mapa. Qué hace una
  escritura: no especificado.
- **D3.** `Product ID` (p49, confirmado): la fila de bits dice `1 0 1 1 0 1
  0 0` = `0xB4`; el texto ("0011_01b" y "00 = EMC2305") y el mapa (p28),
  `0x34`. **Más creíble**: `0x34`. `Revision` (p49, confirmado): fila de
  bits `0000 0000`, texto y mapa `80h`. **Más creíble**: `0x80`. `init` no
  lee `Revision`.
- **D4.** `Software Lock` (`0xEF`): POR `F8h` en el mapa (p28, confirmado),
  pero b7–b1 son "Unimplemented bit, read as '0'" y la fila dice `RW-0`
  (p48). **Más creíble**: `0x00`.
- **D5.** "Data Read Interlock" (p28) habla de "any temperature channel
  high byte register": el chip no mide temperaturas. **Más creíble**: se
  aplica a `TACH n Reading`.
- **D6.** p16: la cuenta es "the number of 32 kHz clock periods that occur
  for a single revolution of the fan"; las ecuaciones 4-2 y 4-3 (p16–p17)
  dan el doble con `m` = 1. **Más creíble**: las ecuaciones (cierran con
  "500 RPM minimum" de p38, con los 480 RPM de p4 y con el byte alto
  `51h` del ejemplo de p14, D8). Medir (M5).
- **D7.** Tabla 4-1 (p14): `RANGE[1:0]` aparece solo en el modo FSC, pero
  `RNGx` "Sets the minimum fan speed measured and reported" (p38) y la
  ecuación 4-2 no distingue modos. El ejemplo de p14 (D8) aplica el
  `m` = 2 de fábrica a un objetivo, es decir en modo FSC; para el modo
  directo no hay ejemplo. **No resuelto**: la librería aplica `m`
  en los dos modos; si en modo directo no se aplica, `read_rpm` da `m`
  veces más (el doble con el valor de fábrica). Medir (M5).
- **D8.** Ejemplo de p14 (confirmado en el PDF): 3000 RPM → "1296 (51h in
  the TACH Target Register)". `51h` es el byte alto de 2621 (`0x51E8`), la
  cuenta de la ecuación 4-3 con `m` = 2, el rango de fábrica; 1296 =
  `0x51` × 16 no es la cuenta. **Más creíble**: el byte alto `51h`
  (sección 3).
- **D9.** "setting the TACH Target Register to FFh will disable the fan
  driver" (p14, p16, p45): el objetivo son dos registros y 13 bits; no dice
  si es el byte alto en `FFh` o la cuenta 8191. La librería toma el byte
  alto, y desde la `0.1.1` usa la misma regla en la lectura (sección 3).
- **D10.** Reloj interno: "internal 32 kHz oscillator" (p14, p18); la
  ecuación usa `f_TACH` "typically 32.768 kHz" (p16). La frecuencia nominal
  del interno no está; solo su exactitud (±1 % típ., ±2 % máx., p4). La
  librería usa 32 768 Hz siempre.
- **D11.** `Max Step`: "the fan drive maximum step can vary from 1 count to
  31 counts" (p19); el registro tiene 6 bits, `FxMS[5:0]` (p25, p42).
- **D12.** `USECK` (p29): "If the DR_EXT_CLK bit is set": no hay un bit con
  ese nombre; *deducción*: `DRECK`.
- **D13.** `Fan Interrupt Enable` (p33): cada bit dice "1 = Fan n has an
  Error condition. 0 = Fan n is operating within limits", que es la
  descripción de un bit de estado. La descripción general del registro dice
  que es una máscara.
- **D14.** Nombres en los detalles: `Minimum Drive` con bits `FxMS`, "Fan
  Drive Min Step size" (p42); `Drive Fail Band Low` con `FxDF[5:0]` (p44);
  `TACH Reading Low` con `FxTR[12:5]` (p47); `DPT34` en el mapa del
  ventilador 3 (p26); `PLRTYn`/`PLRITYn`, `PMnOT`/`PMOTn` entre mapa y
  detalle. Ninguno cambia un valor.
- **D15.** p16: "If the Fan Speed Control Algorithm is used, the default
  settings in Register 6-14 will cause the maximum fan step settings to be
  ignored." El valor de fábrica de `DPTx` es `01` (BASIC, POR `28h`), y la
  tabla 4-5 (p15) dice que solo STEP y BOTH no se limitan por el paso
  máximo.
- **D16.** Drive de arranque: "Up to three selectable default fan speeds"
  (p1), "one of four fan speed options" (p19), y la tabla 4-9 (p18) y
  `FSP` (p48) tienen cinco (0, 30, 50, 75, 100 %).
- **D17.** Watchdog: p19 remite a "WD_EN bits in Register 6-2"; `WD_EN` es
  un bit de `Configuration`, Register 6-1 (p29).
- **D18.** p22, 5.7: "The client protocol will reset if both the clock and
  data lines are held high for longer than 150 µs": es el estado de reposo
  del bus. Probablemente copiado de la especificación SMBus (*deducción*);
  sin efecto que se vea.
- **D19.** `Fan n Setting` y `PWM n Divide`: "The contents of the register
  represent the weighting of each bit in determining the final output
  voltage" (p37, p38): el chip no tiene salida de tensión.
- **D20.** Drive Fail Band: "This circuitry is activated when the fan drive
  setting high byte is at FFh" (p44): `Fan n Setting` tiene un solo byte.
- **D21.** p22: el protocolo "Block Read" figura entre los "SMBus 2.0 ...
  valid protocols" y a la vez "They do not support SMBus formatting for
  Block Read and Block Write". **Más creíble**: formato I²C, sin byte de
  cuenta (lo dice explícitamente).

### 10.2 Diferencias con `ideas.md` y `bus/i2c`

- **I1.** `ideas.md` §5: "Un chip SMBus suelta el bus solo al vencer su
  timeout". El EMC2305 tiene el timeout **deshabilitado de fábrica**
  (`DIS_TO` = 1, p22, p25): como un chip I²C puro, no se recupera solo.
- **I2.** `bus/i2c/LEEME.md`, direcciones que no se tocan: "`0x0C` ... el
  LTC2975, el MAX31730 y el EMC2305 responden ahí". El EMC2305 contesta
  solo con `/ALERT` bajo (p22), y **contestar le escribe `MASK` = 1** (p23):
  la decisión de no leer `0x0C` es todavía más importante con este chip.
- **I3.** `i2c.h`: "Words go LSB first". Coincide con el orden del bus del
  objetivo y la banda, no con el de la lectura de tacómetro.
- **I4.** *Resuelta*: el drive va en % (ecuación 4-1) en la capa de
  valores y en la funcional, la unidad del datasheet.

### 10.3 Preguntas para el dueño

P1 a P4 eran sobre una placa y se sacaron; los números no se reutilizan.

- **P5.** 0 RPM para todo valor con el byte alto en `0xFF` (cuentas 8160
  a 8191), en la lectura y en el objetivo "apagado" (sección 3): ¿alcanza,
  o se prefiere un error (`-ENODATA`) para la lectura sin velocidad?
- **P6.** ¿Hace falta soportar EMC2301/2/3? Hoy `init` los rechaza.

### 10.4 Qué conviene medir en la placa

Todo con lecturas, salvo donde se dice. Sin otro programa usando el chip y
sabiendo `WD_EN` (6.6).

- **M1.** `0xFD`, `0xFE`, `0xFF`: ¿`0x34`, `0x5D`, `0x80`? (D3). Ya lo
  informa `i2c_check`.
- **M2.** `0xFC`: ¿`ADR` coincide con la dirección en la que contesta el
  chip (tabla 5-1)? ¿Qué `FSP`?
- **M3.** La configuración que tiene el chip: `0x20`, `0x29`–`0x2D`, y de
  cada ventilador `Configuration 1` y `2`, `Gain`, `Spin Up`, `Max Step`,
  `Minimum Drive`, `Valid TACH Count`, `Drive Fail Band`, objetivo. En los
  canales que nadie configuró, sirve además para confirmar los POR (D1).
- **M4.** *Medida* (2026-11-30, un EMC2305 real): `TACH n Reading` leyó
  `0xFFF0` (cuenta 8190) en los cinco canales, no `0xFFF8`; cuatro sin
  ventilador conectado, el quinto sin saber si giraba. De ahí la regla de
  0 RPM de la `0.1.1` (sección 3).
- **M5.** **La conversión a RPM** (D6, D7): en un ventilador con velocidad
  conocida (dato del fabricante a 100 %, o el período de `TACH` medido con
  un osciloscopio), comparar con `read_rpm`. Hacerlo en modo directo con
  `RNG` ≠ `00`, que es donde D7 cambia el resultado.
- **M6.** `0x24`–`0x27` (borran): ¿qué canales marcan stall? Un canal sin
  ventilador tendría que marcarlo siempre.
- **M7.** Período de actualización de la lectura: leer una cuenta cada
  20 ms unos segundos.
- **M8.** Primera escritura (con acuerdo): `Fan n Setting` de un ventilador
  en modo directo, con su mismo valor, sin rampa en curso.
- **M9.** `TACH n Reading` de un canal con un ventilador que se sabe
  girando: no se midió todavía. La única medición (M4) no distingue un
  ventilador parado de uno ausente, y la conversión a RPM sigue sin
  compararse con ninguna velocidad real (M5).
- **M10.** Por qué un canal sin ventilador da el byte bajo `0xF0` (cuenta
  8190) y no `0xF8` (8191, el POR): no se sabe. Ver si se repite tras un
  POR, con otro `RNG` o `EDG`, y en otro chip.

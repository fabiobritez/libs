# TPS6287Bxx: tabla de registros

Tabla de registros del regulador buck TPS6287Bxx (TPS6287B10, B15, B20, B25 y
B30) sacada del datasheet, como paso previo al driver `tps6287`. No es código:
es la referencia contra la que se escribe y se revisa el driver.

Este chip fija la tensión de núcleo de procesadores. **Una escritura
equivocada cambia una tensión real**; la sección 7 junta todo lo que tiene
efecto y los límites.

## Fuentes y convenciones

- Datasheet TI SLVSGG8E (noviembre 2023, revisado en octubre 2025),
  `~/Documents/datasheets/tps6287b20.pdf` (74 páginas), y su conversión a
  texto `~/Documents/datasheets/output/tps6287b20/tps6287b20.llm.md`. Se leyó
  la conversión entera y se comparó con el PDF (extraído con `pdftotext
  -layout`) en las páginas de opciones (p3), características eléctricas
  (p8), tensión de salida (p21–p24) y registros (p39–p44). En esas páginas
  la conversión coincide con el PDF; **cuando no coinciden, vale el PDF**.
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie.
- Lo que no está en el datasheet se marca **«no especificado»**. No se
  completó nada con lo que «suelen» hacer los reguladores con I2C.
- Se separa lo que dice el datasheet (con cita o página) de lo que es
  *deducción* (una cuenta o una inferencia a partir del texto) y de lo que es
  *recomendación* (una propuesta para el driver). Las tres palabras van en
  cursiva cuando califican una afirmación.
- Nombres de registros, bits y campos en inglés, como en el datasheet. Las
  direcciones I2C son de 7 bits.
- El datasheet tiene contradicciones internas que tocan justamente lo
  peligroso (en qué registro está `VRANGE`, la rampa por defecto, el
  soft-start por defecto). Están en la sección 11.1 con la decisión tomada en
  cada caso; en el resto del documento se marcan con su número (D1, D2...).

---

## 1. Identificación y direcciones

### Dirección

La dirección se fija **al arrancar**, con el mismo pin que fija la tensión de
arranque: no hay pines de dirección propios ni registro de dirección. El
chip lee los pines durante la inicialización (p19, p35 nota 2) y «the VSET1
and VSET2 pins also selects the I2C target address of the device» (p22).

En las variantes LA0 y HA0 la dirección depende **solo de VSET2** (pin 4);
VSET1 (pin 3) solo cambia la tensión (tablas 8-5 y 8-6, p22–p23):

| VSET2 (pin 4) | Dirección | 8 bits (W/R) |
|---|---|---|
| 6,2 kΩ a GND | `0x44` | `0x88` / `0x89` |
| Corto a GND | `0x45` | `0x8A` / `0x8B` |
| Corto a V_IN | `0x46` | `0x8C` / `0x8D` |
| 47 kΩ a V_IN | `0x47` | `0x8E` / `0x8F` |

En las JE2 el pin 3 es FSET (frecuencia), y la tabla 8-8 (p23) da la
dirección según un pin que llama «VSEL», con los mismos cuatro valores de
resistencia y las mismas cuatro direcciones (ver D7: el datasheet no dice si
«VSEL» es VSET2).

- **Direcciones posibles: `0x44`, `0x45`, `0x46` y `0x47`.** No hay otra, ni
  dirección global, ni general call documentada (no especificado). En un bus
  caben como mucho cuatro TPS6287Bxx con I2C.
- Las variantes VA0 y VA1 **no tienen I2C**: los pines 19 y 20 son VSET4 y
  VSET3 (tabla 4-3, p3; p5).
- En una configuración apilada («stacked»), solo el primario tiene I2C: «The
  SDA and SCL pins of secondary devices are not used and must be connected to
  ground» (p33, tabla 8-11 p34).
- Resistencias: 6,2 kΩ a GND o 47 kΩ a V_IN, tolerancia ±2 % (p6–p7), y
  capacidad parásita menor de 100 pF en VSET1/VSET2/FSET (p6); la nota de la
  tabla 8-8 pide menos de 30 pF y ningún camino de corriente parásito (p23,
  ver D8). La detección es un conversor «R2D» de dos pasos (p21).
- **Placa de referencia** (`ideas.md` §6: `0x44`, `0x47`, `0x46` en `/dev/i2c-1`): las
  tres están en la tabla. En LA0/HA0 eso quiere decir VSET2 = 6,2 kΩ a GND,
  47 kΩ a V_IN y corto a V_IN, respectivamente. En `i2c-1` también están el
  SX1509B (`0x3E`, `0x3F`) y el EMC2305 (`0x4D`): no se pisan con el rango
  `0x44`–`0x47`.

### Identificador

**El chip no tiene ningún registro de identidad, de fabricante ni de
revisión.** El mapa completo son cinco registros (`0x00` a `0x04`, sección
5) y ninguno identifica al chip. Tampoco hay forma de saber por I2C la
corriente nominal (B10 a B30) ni, con certeza, la variante (LA0, HA0, JE2):
ver la sección 2.

Lo que se puede comprobar leyendo, con lo que el datasheet garantiza de
verdad:

| Dato | Qué dice el datasheet | ¿Garantía de lectura? | Página |
|---|---|---|---|
| `CONTROL1` b7 (`RESET`) | «Reading this bit always returns 0.» | **Sí** | p41 |
| Direcciones no listadas | «Attempting to read data from register addresses not listed in this section results in 00h being read out.» | **Sí** | p36, p37 |
| `CONTROL2` b[7:5] | `RESERVED`, `R-0b`, «Reserved for future use. To ensure compatibility with future device variants, program these bits to 0» | **No**: dice el reset y qué escribir, no que se lean siempre 0 | p42 |
| `CONTROL3` b[7:3] | Ídem | **No** | p43 |
| `STATUS` b[7:6] | `RESERVED`, `R-0b`, «ignore these bits» | **No** | p44 |

Los tres grupos de bits reservados tienen el mismo estatus: sirven como
indicio, no como garantía. Lo mismo para `STATUS` b[7:6], que de todos modos
no se lee en `init` porque `STATUS` se borra al leerlo.

*Propuesta* para el `init` (sin escribir nada; cada lectura es un read byte
con puntero, ver sección 3):

1. La dirección tiene que estar en `0x44`–`0x47`; si no, `-ENODEV` sin tocar
   el bus.
2. Leer `0xFE` y `0xFF` y exigir `0x00` en las dos. Es lo que el datasheet
   garantiza para las direcciones no listadas (p36, p37), y son las
   direcciones donde otros chips que viven en `0x40`–`0x4F` suelen tener su
   identificador de fabricante o de dispositivo. Es una lectura: la
   advertencia de p39 («should not be modified») es sobre escrituras.
3. Leer `CONTROL1` (`0x01`) y exigir `CONTROL1 & 0x80 == 0` (garantizado,
   p41).
4. Leer `CONTROL2` (`0x02`) y `CONTROL3` (`0x03`) y exigir
   `CONTROL2 & 0xE0 == 0` y `CONTROL3 & 0xF8 == 0` (indicio: reset 0 y bits
   de solo lectura, p42–p43, pero sin garantía de lectura).
5. Leer `VSET` (`0x00`). `init` puede guardar lo leído como dato
   informativo, pero ninguna conversión lo usa después (sección 10).

Riesgos:

- **Falso negativo**: una variante futura que use los bits reservados («future
  device variants», p42–p43), o un chip que todavía está en la inicialización
  (no responde, sección 3).
- **Falso positivo realista**: un monitor de corriente o un sensor en
  `0x40`–`0x4F`. Un read byte a un registro de 16 bits devuelve su byte alto,
  y con un riel de ~0,55 V una medición puede tener ceros justo en esos
  bits. Las lecturas de `0xFE`/`0xFF` bajan ese riesgo, no lo eliminan.

Sigue siendo una identificación **débil**: no hay ningún dato que identifique
al chip, solo bits que tienen que valer 0. No hay nada mejor en el
datasheet.

### Lecturas seguras para un `init` que solo lee

| Registro | ¿Seguro? | Por qué |
|---|---|---|
| `VSET` (`0x00`) | Sí | R/W sin efecto de lectura (p40) |
| `CONTROL1` (`0x01`) | Sí | R/W sin efecto de lectura (p41) |
| `CONTROL2` (`0x02`) | Sí | Ídem (p42) |
| `CONTROL3` (`0x03`) | Sí | Ídem (p43) |
| `STATUS` (`0x04`) | **No** | Cada bit «reports whether ... occurred since the last time the STATUS register was read» y el chip lo borra al leer si la condición ya pasó (p27, p30, p44). Leerlo le roba el evento al firmware |
| `0x05`–`0xFF` | Sí, según el datasheet | Devuelven `00h` (p36, p37); son reservadas solo para escritura (p39) |
| Lectura suelta (sin puntero) | **No** | Lee el registro al que apunte el puntero interno, que puede ser `STATUS` (sección 3) |

---

## 2. Variantes de la familia

El datasheet cubre los TPS6287B10, B15, B20, B25 y B30 (p1, p3), que son
«pin-to-pin compatible» (p1) e «identical except for the current rating»
(p15).
Lo que cambia es la corriente y un sufijo de opciones de fábrica («OTP
spins», p33):

| Sufijo | I2C | Números de parte (tabla 4-1/4-2/4-3, p3; ordenables p65–p67) | Tensión de arranque | Rango (`VRANGE`) al arrancar | Dirección |
|---|---|---|---|---|---|
| LA0 | Sí | B10, B15, B20, B25, B30 | 0,4 a 0,775 V en pasos de 25 mV (VSET1 × VSET2, tabla 8-5) | `01`: 0,4–1,0375 V, 2,5 mV (p21) | Por VSET2 |
| HA0 | Sí | B10, B15, B20, B25 (no hay B30HA0) | 0,8 a 1,55 V en pasos de 50 mV (tabla 8-6) | 5 mV: 0,4–1,675 V (p21) | Por VSET2 |
| JE2 | Sí | B15, B20, B25 («Jacinto platform») | 0,8 V o 0,875 V (tabla 8-8) | 5 mV (p21) | Por «VSEL» |
| VA0 | **No** | B10, B15, B20, B25 | 0,4 a 1,675 V en pasos de 25 mV (VSET1..4, tabla 8-7) | 5 mV (p21) | — |
| VA1 | **No** | B10 | Ídem VA0 | Ídem | — |

Otras diferencias por variante, todas de fábrica:

| | LA0 | HA0 | JE2 | VA0 | VA1 |
|---|---|---|---|---|---|
| Hiccup (`HICCUPEN`) | Off | Off | Off | Off | On |
| Frecuencia | 1,5 MHz | 1,5 MHz | Por FSET: 1,5 / 2,25 / 2,5 / 3 MHz (tabla 8-2, p20) | 1,5 MHz | 1,5 MHz |
| Droop (`DROOPEN`) | Off | Off | **On** | Off | Off |
| SSC (`SSCEN`) | Off | Off | Off | Off | Off |
| «Trans. nonsync mode» | no especificado | no especificado | On | no especificado | no especificado |
| Soft-start | 1 ms (tabla 4-1) o 770 µs (p20), ver D3 | 1 ms | 1 ms | 1 ms | 1 ms |

Por corriente (B10 a B30) cambian el límite de corriente (p10), la exactitud
del droop (p9) y el ciclo de trabajo máximo del B25 y B30 (p10). Nada de
eso se ve en los registros.

**Mapa de registros**: el datasheet tiene una sola tabla de registros para
toda la familia (tabla 9-1, p39). Lo único que cambia por variante son
valores de reset («The reset value depends on the device version», p41–p43).

**Qué cubre la librería** (*recomendación*): `tps6287` = las variantes con
I2C de la familia TPS6287Bxx: B10, B15, B20, B25 y B30 en LA0, HA0 y JE2. Las
VA0/VA1 no tienen interfaz y quedan fuera por definición. El driver no puede
distinguir la variante leyendo: `VRANGE` y `DROOPEN` arrancan distinto
(`VRANGE` `01` en LA0, 5 mV en HA0/JE2; `DROOPEN` = 1 solo en JE2), pero son
R/W y alguien los pudo haber escrito. A lo sumo, `init` puede guardar lo que
leyó.

Otros chips con nombre parecido (la familia TPS6287x sin «B», por ejemplo)
**no están cubiertos por este datasheet** y no se asume que sean compatibles.
Dos restos editoriales del datasheet nombran partes que no están en las
tablas de opciones: `TPS6287B25BA0WRYUR` en la lista de componentes (p14) y
«TPS62876» en el rótulo de la figura 10-32 (p58). No cambian nada del mapa.

---

## 3. Protocolo

### Transacciones

Es I2C puro, no SMBus ni PMBus. Solo hay dos transacciones documentadas, de
un byte de dato cada una:

| Operación | Bytes en el bus | Página | En `bus/i2c` |
|---|---|---|---|
| Escritura | `S` dir+W `A` registro `A` dato `A` `P` | p37 (fig. 8-21) | `i2c_write_byte(b, addr, reg, val)` |
| Lectura | `S` dir+W `A` registro `A` `Sr` dir+R `A` dato `NA` `P` | p38 (fig. 8-22) | `i2c_read_byte(b, addr, reg, &val)` |

Las dos son exactamente las funciones SMBus byte del transporte, cada una
un solo `i2c_xfer` (escritura del registro, START repetido, lectura).

- **Cuándo se aplica una escritura**: «The device performs an update on the
  falling edge of the acknowledge signal that follows the LSB byte» (p37).
  Es inmediato; lo que tarda es la rampa de la salida (sección 4).
- **Varios bytes seguidos** (lectura o escritura con auto-incremento): **no
  especificado**. p36 dice «9-bit valid data sequences consisting of 8-bit
  data and 1-bit acknowledge can continue as long as necessary», pero es
  texto genérico del protocolo I2C y no define a qué registro va cada byte.
  La figura de HS-mode (fig. 8-23, p38) marca «(n x Bytes + Acknowledge)»
  sobre el registro y el dato, y el texto tampoco lo describe.
  *Recomendación*: un registro por transacción.
- **Lectura suelta** (dirección con R justo después del START, sin escribir
  el registro, como `i2cdetect -r`): **no especificado**. Tampoco se
  especifica a qué registro queda apuntando el chip después de una lectura,
  de una escritura o de la inicialización. *Deducción*: una lectura suelta
  puede leer `STATUS` y borrarlo. Por eso el escaneo del proyecto lee `VSET`
  con puntero (ver P10 sobre `0x45`).
- **Registros no listados**: leerlos da `00h` (p36, p37). Escribirlos: «All
  register offset addresses not listed in Table 9-1 should be considered as
  reserved locations and the register contents should not be modified»
  (p39). Si el chip da ACK o NACK a esas escrituras: no especificado.
- **PEC**: no tiene (el datasheet no lo menciona).
- **Timeout de bus**: no especificado. *Deducción*: como chip I2C puro, si
  queda tirando SDA a 0 no hay garantía de que suelte el bus solo
  (`ideas.md` §5).
- **Clock stretching**: la figura 8-20 (p37) dibuja «clock line held low while
  interrupts are serviced»; es la figura genérica del protocolo I2C. Si el
  chip estira el reloj, y cuánto: no especificado.
- **Reset del motor I2C**: «TI recommends that the I2C controller initiates
  a STOP condition on the I2C bus after the initial power up of SDA and SCL
  pullup voltages to make sure of reset of the I2C engine» (p36).

### Velocidades (p11, p35)

| Modo | f_SCL máx. | Condición |
|---|---|---|
| Standard | 100 kHz | |
| Fast | 400 kHz | |
| Fast-mode plus | 1 MHz | |
| High-speed | 3,4 MHz | C_B ≤ 100 pF |
| High-speed | 1,7 MHz | C_B ≤ 400 pF |

No hay frecuencia mínima especificada. Para HS-mode hace falta el protocolo
propio (p37): el maestro manda en F/S (≤ 400 kbps) el «HS controller code»
`00001XXX`, que ningún chip reconoce con ACK; después un START repetido, y
desde ahí hasta 3,4 Mbps. Un STOP vuelve a F/S, así que en HS se encadenan
transacciones con START repetidos. El transporte no arma ese código y no
hace falta: *recomendación*, 100 o 400 kHz, que es lo que configure el
adaptador.

Niveles (p8): V_IH de SDA y SCL ≥ 0,95 V, V_IL ≤ 0,5 V; pull-up nominal de
1,2 a 5 V (p6); SDA y SCL toleran hasta 5,5 V (p6).

### I2C con EN bajo y sin alimentación

| Estado | I2C | Registros | Página |
|---|---|---|---|
| EN bajo (standby), V_IN sobre UVLO e inicialización completa | **Funciona**: «The I2C interface is enabled as soon as the device has completed the initialization and is not affected by the state of the internal ENABLE or /SYSTEM_READY signals» | Válidos; se leen y escriben | p19, p35 |
| `SWEN` = 0, sobretemperatura u OVLO (también standby) | Funciona | Válidos | p35 |
| Durante la inicialización (unos 400 µs típicos después de cruzar UVLO) | No: el chip habilita I2C al terminar | Cargándose | p19, p35 nota 2 |
| UVLO (V_IN entre POR y UVLO) | No disponible: «If the device enters UVLO mode from POR mode, no functions are available. If the device enters UVLO mode from Standby mode, the output discharge function is available» (lo único disponible es la descarga) | Válidos («The content of the device registers is valid in UVLO mode») | p34 |
| POR (V_IN bajo el umbral de POR: 1,4 V en la columna de mínimo de p7; «1.4V (typical)» en p38) | «no functions are available» | No válidos | p7, p34, p38 |
| Sin V_IN | No especificado (si carga el bus o no) | — | — |

---

## 4. Formatos

### `VSET` y `VRANGE`

La tensión de salida es `V = 0,4 V + VSET × paso`, con el paso que fija
`VRANGE` = `CONTROL2` b[3:2] (tabla 8-3 p21, tabla 8-4 p22, p40, p42; ver
D1 sobre el registro):

| `VRANGE` | Paso | Mínimo (`VSET` = 0) | Máximo (`VSET` = 255) | Página |
|---|---|---|---|---|
| `00` | 1,25 mV | 0,4 V | 0,71875 V | p21, p42 |
| `01` | 2,5 mV | 0,4 V | 1,0375 V | p21, p42 |
| `10` | 5 mV | 0,4 V | 1,675 V | p21, p42 |
| `11` | 5 mV | 0,4 V | 1,675 V | p21, p42 |

*Deducción*: los máximos son exactamente `0,4 + 255 × paso`, así que los 256
códigos de `VSET` son válidos en los tres rangos; no hay códigos reservados.
`11` es igual a `10`.

Límites del chip sobre la salida, aparte del código: V_OUT recomendado entre
0,4 V y «1.675 V or (V_IN − 1.5 V)», lo que sea menor (p6). La exactitud de
±0,8 % vale con V_IN ≥ V_OUT + 1,6 V y droop deshabilitado (p9). VOSNS
aguanta hasta 1,8 V como máximo absoluto (p6).

**Verificación de `ideas.md` §6**:

| Afirmación | Resultado |
|---|---|
| `VSET = (V − 0,4) / paso` | **Se confirma** (tabla 8-4, p22; p40) |
| El paso es 2,5 mV con el rango de `CONTROL2[3:2]` | **Se confirma, con condición**: `VRANGE` está en `CONTROL2[3:2]` según la tabla de registros (p42) y la sección 8.5.6 (p38), aunque p21 dice `CONTROL1` (D1). El paso es 2,5 mV solo con `VRANGE` = `01`, que es el rango de arranque de las **LA0** (p21). En HA0 y JE2 arranca en 5 mV |
| Para 0,55 V, `VSET` vale 60 | **Se confirma con `VRANGE` = `01`**: 0,4 + 60 × 2,5 mV = 0,55 V. Con `10` o `11`, `VSET` = 60 da 0,70 V; con `00`, 0,475 V. Para 0,55 V hace falta 120 con `00` y 30 con `10`/`11` |

*Deducción*: en una LA0 con VSET1 = 6,2 kΩ a GND y VSET2 = 47 kΩ a V_IN,
el chip arranca en 550 mV y en `0x47` (tabla 8-5), y el `VSET` de reset
sería 60 (`0x3C`). Las otras dos direcciones de la placa de referencia no tienen 550 mV
entre sus opciones de arranque (sección 8).

Ejemplos del datasheet: los únicos códigos explícitos son los de la JE2
(tabla 8-8, p23): `VSET` = `0x50` (80) → 800 mV y `0x5F` (95) → 875 mV, que
cumplen la fórmula con paso de 5 mV (0,4 + 80 × 5 mV = 0,8 V; 0,4 + 95 × 5 mV
= 0,875 V).

**Al cambiar de rango con la salida encendida**: «every change to the
VRANGE[1:0] bits must be followed by a write to the VSET register – even if
the value of the VSET[7:0] bits does not change. This sequence is necessary
for the device to start to use the new voltage range» (p22), y «first step
to the closest output voltage value within the currently used range, then
change the VRANGE bit in the CONTROL2 register to the next VRANGE setting.
After that set the target output voltage in the VSET register» (p38), y
«The code in the VSET register must be updated to the correct value in the
new range» (p38). El mismo `VSET` vale otra tensión en otro rango: la
secuencia está en la sección 8.

### Rampa de cambio de tensión (DVS)

`VRAMP` = `CONTROL1` b[1:0] fija la pendiente cuando la salida pasa de una
tensión a otra (tabla 8-9 p24, p41):

| `VRAMP` | Pendiente | Tiempo para 50 mV (*deducción*) |
|---|---|---|
| `00` | 10 mV/µs | 5 µs |
| `01` | 5 mV/µs | 10 µs |
| `10` | 1,25 mV/µs | 40 µs |
| `11` | 0,5 mV/µs | 100 µs |

El valor por defecto está en conflicto: `00` según la tabla de registros
(p41) y `10` según la tabla 8-9 (p24). Ver D2.

Subir la tensión pide corriente extra: `I_OUT = I_OUT(DC) + C_OUT × dV/dt`, y
el total no puede pasar el límite de corriente (ecuación 2, p24).
*Deducción*: con 1000 µF de salida, 10 mV/µs son 10 A extra.

Con la salida apagada (EN bajo), un cambio de `VSET`, `VRAMP` o `SSTIME` se
usa en el próximo encendido (p23). La lista no incluye `VRANGE`; p24 sí
habla de cambiar «voltage range, voltage setpoint» por I2C antes de
habilitar (ver D10).

**Efecto sobre PG**: «During DVS activity, when the DC/DC converter
transitions from one output voltage setting to another, the output voltage
can temporarily exceed the limits of the window comparator and pull the PG
pin low» (p29), salvo con `PGBLNKDVS` = 1, que el chip trae en 0 (p43).
*Deducción*: de 0,55 a 0,60 V a 1,25 mV/µs son 40 µs, del orden del
deglitch de PG (34–46 µs, p9), así que un cambio chico ya puede bajar PG.
Si `PBUV`/`PBOV` de `STATUS` también se marcan durante un DVS: no queda
claro en la figura 8-14 (p29), es una sospecha a medir.

### Soft-start

`SSTIME` = `CONTROL2` b[1:0] fija el tiempo de la rampa de arranque, desde
que empieza a conmutar hasta el flanco de PG (p8, p20, p42). Es un tiempo,
no una pendiente:

| `SSTIME` | t_d(RAMP) mín. | típ. | máx. |
|---|---|---|---|
| `00` | 0,35 ms | 0,5 ms | 0,65 ms |
| `01` | 0,54 ms | 0,77 ms | 1,0 ms |
| `10` | 0,7 ms | 1 ms | 1,3 ms |
| `11` | 1,4 ms | 2 ms | 2,6 ms |

Reset `10` según la tabla de registros (p42) y la de características (p8,
«default»); p20 dice que en la LA0 el defecto es 770 µs (`01`). Ver D3.

Durante el soft-start el chip ignora cambios de `VSET`, `VRANGE` y `SSTIME`
hasta terminarlo, y después rampea al valor nuevo (p20, p23). Durante la
rampa de arranque el chip siempre trabaja con DCM/PFM permitido (p20).

### Otros campos con unidad física

| Campo | Valores | Página |
|---|---|---|
| `SYNC_OUT_PHASE` (`CONTROL2` b4) | 0 = 120°, 1 = 180° (solo del primario al primer secundario) | p9, p42 |
| `DROOPEN` (`CONTROL3` b2) | Con droop, la salida queda 12 mV arriba sin carga y 12 mV abajo a la corriente nominal, lineal (fig. 8-11, p25; «±12 mV», p9) | p24–p25, p43 |
| SSC (`SSCEN`) | ±10 % de f_SW, triangular, período 2048/f_SW | p10, p25 |
| Umbrales de PG (fijos) | UV: sube a 94/96/98 %, baja a 92/94/96 %; OV: sube a 104/106/108 %, baja a 102/104/106 % (mín./típ./máx. del valor nominal); deglitch 34/40/46 µs | p9 |
| Advertencia térmica (fija) | 150 °C típ., histéresis 20 °C | p8, p30 |
| Apagado térmico (fijo) | 170 °C típ., histéresis 20 °C | p8, p30 |

No hay ningún registro de medición: el chip no mide tensión, corriente ni
temperatura por I2C. `VSET` es el valor pedido, no el medido.

---

## 5. Tabla completa de registros

**5 registros**, todos los de la tabla 9-1 (p39). Todos son de 1 byte, sin
páginas.

Efectos, abreviaturas:

- `V`: cambia la tensión de salida (si la salida está encendida, con rampa).
- `ON`: enciende o apaga la salida.
- `RST`: reinicia el chip (registros a su valor de arranque, nuevo
  soft-start).
- `LEE`: leerlo tiene efecto (se borra al leer).
- `PROT`: cambia una protección o una señal de falla (hiccup, descarga, PG,
  pulldown de EN).
- `PG`: puede bajar el pin PG (p29): durante un DVS con `PGBLNKDVS` = 0, y
  siempre con el chip «disabled», «in soft start» o «in HICCUP mode». Si PG
  va a la FPGA, a un secuenciador o a un supervisor, eso dispara una
  reacción del sistema.
- `MODO`: cambia el modo de operación (PWM/PSM, SSC, fase, droop).
- `RES`: tiene bits reservados.

| Dir. | Nombre | R/W | Bytes | Formato | Unidad | Reset (y de qué depende) | Efectos | Pág. |
|---|---|---|---|---|---|---|---|---|
| `0x00` | `VSET` | R/W | 1 | Entero sin signo, `0,4 V + VSET × paso(VRANGE)` | V | `XXh`: lo fijan los pines VSET1/VSET2 al arrancar, según la variante (tablas 8-5, 8-6, 8-8; sección 8) | `V`, `PG` (DVS) | p39, p40 |
| `0x01` | `CONTROL1` | R/W | 1 | Bits | — | `2Xh`: `0x28` según la tabla de bits; `0x2A` si el defecto de `VRAMP` es `10` (D2). `HICCUPEN` depende de la variante (0 en todas las que tienen I2C) | `RST` + `PG` (b7), `ON` + `PG` (b5), `V` (b1:0, pendiente), `PROT` (b3, b2), `MODO` (b6, b4) | p39, p41 |
| `0x02` | `CONTROL2` | R/W | 1 | Bits | — | `0Xh`: LA0 `0x06` (`VRANGE` `01`, `SSTIME` `10`) o `0x05` si su `SSTIME` es `01` (D3); HA0/JE2 `0x0A` o `0x0E` (`VRANGE` `10` u `11`, D4) | `V` (b3:2, rango), `MODO` (b4), arranque (b1:0), `RES` (b7:5) | p39, p42 |
| `0x03` | `CONTROL3` | R/W | 1 | Bits | — | `0Xh`: `0x00`; JE2 `0x04` (`DROOPEN` = 1) | `V` (b2, droop), `PROT` (b1), `PG` (b0: decide si un DVS baja PG), `RES` (b7:3) | p39, p43 |
| `0x04` | `STATUS` | R | 1 | Bits (eventos) | — | `00h` | `LEE`, `RES` (b7:6) | p39, p44 |
| `0x05`–`0xFF` | (no listadas) | — | — | — | — | Se leen como `00h` | Reservadas: no escribir | p36, p37, p39 |

Notas:

- Los valores de reset de `CONTROL1`, `CONTROL2` y `CONTROL3` son
  *deducción*: el datasheet da `2Xh`/`0Xh` en el título de cada registro y el
  reset de cada bit; los bytes completos salen de juntar los bits con las
  tablas de opciones (p3). El datasheet no da los bytes.
- El reset de `VSET` para LA0 y HA0 también es *deducción* (tensión de
  arranque de la tabla y fórmula con el rango de arranque); el datasheet da
  los códigos solo para la JE2.
- Ningún registro tiene copia en memoria no volátil accesible por I2C. El
  chip carga sus valores por defecto «from nonvolatile memory» al arrancar
  (p18), pero ninguna operación documentada la escribe: **no hay forma de
  dejar un valor guardado** ni riesgo de gastar una EEPROM.

---

## 6. Registros de bits

### `VSET` (`0x00`, p40). Reset `XXh`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 7:0 | `VSET` | R/W | según pines | Tensión pedida: 0,4 V + `VSET` × 1,25 / 2,5 / 5 mV según `VRANGE` (sección 4). «The state of the VSET pin during power up determines the reset value» |

### `CONTROL1` (`0x01`, p41). Reset `2Xh`

| Bit | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 7 | `RESET` | R/W | 0 | 1 = «The device is powered down, the pin status is read and all registers are reset to their default value. The device is then powered up again starting with a soft-start cycle». 0 = sin efecto. **Siempre se lee 0** |
| 6 | `SSCEN` | R/W | 0 | Spread spectrum: 0 = apagado, 1 = encendido. Solo actúa en forced-PWM y sin reloj externo (p26) |
| 5 | `SWEN` | R/W | 1 | Habilitación por software: 0 = «Switching disabled (register values retained)», 1 = «Switching enabled (without the enable delay)». La salida conmuta solo con EN alto **y** `SWEN` = 1 (p35) |
| 4 | `FPWMEN` | R/W | 0 | 0 = power-save, 1 = forced-PWM. Es un OR con el pin MODE/SYNC: con el pin alto o con reloj, es forced-PWM igual (tabla 8-1, p18) |
| 3 | `DISCHEN` | R/W | 1 | Descarga de la salida: 0 = deshabilitada, 1 = habilitada. Actúa con EN bajo, `SWEN` = 0, apagado térmico, UVLO u OVLO; no está disponible hasta el primer encendido después de alimentar (p26) |
| 2 | `HICCUPEN` | R/W | x (0 en LA0, HA0, JE2) | 0 = modo límite de corriente, 1 = hiccup (32 ciclos en límite, 128 µs de pausa, nuevo soft-start, p27). No usar en configuración apilada |
| 1:0 | `VRAMP` | R/W | `00` (p41) o `10` (p24), D2 | Pendiente de DVS: `00` 10 mV/µs, `01` 5 mV/µs, `10` 1,25 mV/µs, `11` 0,5 mV/µs |

### `CONTROL2` (`0x02`, p42). Reset `0Xh`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 7:5 | `RESERVED` | R | 0 | «To ensure compatibility with future device variants, program these bits to 0» |
| 4 | `SYNC_OUT_PHASE` | R/W | 0 | Fase de SYNC_OUT respecto del reloj: 0 = 120°, 1 = 180° (solo primario → primer secundario) |
| 3:2 | `VRANGE` | R/W | xx (`01` LA0; 5 mV en HA0/JE2) | Rango: `00` 0,4–0,71875 V / 1,25 mV; `01` 0,4–1,0375 V / 2,5 mV; `10` y `11` 0,4–1,675 V / 5 mV. «The reset value depends on the device version». **Un cambio no se aplica hasta la próxima escritura de `VSET`** (p22) |
| 1:0 | `SSTIME` | R/W | `10` (D3) | Soft-start: `00` 0,5 ms, `01` 0,77 ms, `10` 1 ms, `11` 2 ms |

### `CONTROL3` (`0x03`, p43). Reset `0Xh`

| Bits | Campo | Tipo | Reset | Significado |
|---|---|---|---|---|
| 7:3 | `RESERVED` | R | 0 | Programar en 0 |
| 2 | `DROOPEN` | R/W | x (0 en LA0/HA0, 1 en JE2) | Droop: 0 = deshabilitado, 1 = habilitado. «Enabling droop compensation must be done while the device is disabled otherwise a transient output voltage deviation can occur» (p24) |
| 1 | `SINGLE` | R/W | 0 | 0 = pulldown de EN y SYNCOUT habilitados; 1 = deshabilitados. Con 1, «Fault conditions have no effect on the EN pin» (p18). No usar en configuración apilada |
| 0 | `PGBLNKDVS` | R/W | 0 | 0 = PG sigue a la ventana; 1 = PG en alta impedancia durante DVS (p29) |

### `STATUS` (`0x04`, p44). Reset `00h`

Todos los bits son de solo lectura y reportan si el evento ocurrió **desde la
última lectura de `STATUS`**. El chip borra el bit al leer `STATUS` solo si
la condición ya no está (hiccup y límite de corriente p27, temperatura p30).

| Bits | Campo | Reset | Significado | Cuándo se borra |
|---|---|---|---|---|
| 7:6 | `RESERVED` | 0 | «ignore these bits» | — |
| 5 | `HICCUP` | 0 | Hubo un evento de hiccup (32 ciclos seguidos en límite, con `HICCUPEN` = 1) | Al leer, si la sobrecarga ya pasó (p27) |
| 4 | `ILIM` | 0 | Hubo límite de corriente (4 o más ciclos seguidos, p27) | Al leer, si la sobrecarga ya pasó (p27) |
| 3 | `TWARN` | 0 | Hubo advertencia térmica (T_J > 150 °C típ.) | Al leer, con T_J < 130 °C típ. (p30) |
| 2 | `TSHUT` | 0 | Hubo apagado térmico (T_J > 170 °C típ.) | Al leer, con T_J < 150 °C típ. (p30) |
| 1 | `PBUV` | 0 | Hubo «power-bad» por baja tensión (salida bajo la ventana de PG) | Al leer; condición: no especificado (ver D9) |
| 0 | `PBOV` | 0 | Hubo «power-bad» por sobretensión (salida sobre la ventana de PG) | Ídem |

`PBUV` y `PBOV` salen de la ventana de PG después del deglitch y del
blanking de DVS (fig. 8-14, p29). Si el blanking (`PGBLNKDVS`) también los
enmascara, y si se marcan con la salida apagada o en soft-start: no
especificado.

*Deducción*: dos lecturas seguidas de `STATUS` separan «pasó desde la última
lectura» (primera) de «sigue pasando» (segunda), porque un bit cuya
condición sigue activa no se borra.

No hay ningún bit que diga el estado **actual** de la salida: ni el nivel
del pin EN, ni PG, ni «en rampa», ni «encendido».

---

## 7. Registros y lecturas con efecto

### 7.1 Cambian la tensión de salida

| Qué | Efecto | Cuándo y cómo |
|---|---|---|
| Escribir `VSET` | Nueva tensión: 0,4 V + `VSET` × paso del rango | Se aplica en el ACK del dato (p37); la salida rampea con la pendiente de `VRAMP` (p24). Durante un soft-start se posterga hasta terminarlo (p20). Con la salida apagada, se usa en el próximo encendido (p23). Si se escribe durante una rampa de DVS: ver D6. **Con `PGBLNKDVS` = 0 (defecto) el DVS puede bajar PG** (p29, sección 4) |
| Escribir `VRANGE` (`CONTROL2` b[3:2]) | Cambia el paso: el mismo `VSET` vale otra tensión | Se aplica recién con la próxima escritura de `VSET` (p22). Ver sección 8 |
| `VRAMP` (`CONTROL1` b[1:0]) | No mueve la tensión, pero cambia con qué pendiente se mueve la próxima vez (y la corriente extra que pide, ecuación 2) | — |
| `DROOPEN` (`CONTROL3` b2) | ±12 mV según la carga | Con la salida encendida, «a transient output voltage deviation can occur» (p24) |
| `RESET` = 1 (`CONTROL1` b7) | Apaga, relee los pines, vuelve todos los registros al valor de arranque y arranca de nuevo con soft-start. **La tensión vuelve a la de los pines** | Inmediato. «After tDelay, the I2C registers can be programmed again» (p38): t_Delay no especificado |
| `SSTIME` (`CONTROL2` b[1:0]) | Solo el próximo arranque | — |

### 7.2 Encienden o apagan la salida

| Qué | Efecto |
|---|---|
| `SWEN` = 0 | Deja de conmutar (standby); los registros se conservan. Con `DISCHEN` = 1, descarga la salida (p26, p35). **PG baja**: «the PG pin is always low ... when ... The device is disabled» (p29) |
| `SWEN` = 1 | Vuelve a conmutar si EN está alto, «without the enable delay» (p41). Si hace soft-start: no especificado (D11); si lo hace, PG sigue bajo durante el soft-start (p29) |
| `RESET` = 1 | Apaga y vuelve a arrancar (7.1). **PG baja** mientras está apagado y durante el soft-start (p29) |
| `HICCUPEN` = 1 | Ante una sobrecarga, la salida se corta 128 µs y rearranca, en ciclo (p27) |
| `SINGLE` = 0 (defecto) | Ante una falla (apagado térmico, OVLO) el chip baja el pin EN, que puede ser compartido (p18) |

El pin EN no se ve ni se maneja por I2C.

### 7.3 Cambian una protección o el modo

`DISCHEN` (descarga), `HICCUPEN` (respuesta a sobrecorriente), `SINGLE`
(pulldown de EN en falla), `PGBLNKDVS` (PG durante DVS), `FPWMEN` (PWM o
PSM; «Do not use in a stacked configuration» para PSM, tabla 8-1), `SSCEN`
(frecuencia modulada), `SYNC_OUT_PHASE` (fase del reloj de salida). Ninguno
cambia la tensión pedida.

`PGBLNKDVS` no es inocuo si alguien mira PG: con 0 (defecto) un DVS puede
bajar PG; con 1, PG queda en alta impedancia durante el DVS y deja de avisar
de una salida fuera de la ventana mientras dura (p29, p43).

### 7.4 Lecturas con efecto

| Lectura | Efecto |
|---|---|
| `STATUS` (`0x04`) | Borra los bits de eventos cuya condición ya pasó (p27, p30, p44). Otro lector (el firmware) pierde el evento |
| Lectura suelta (sin puntero) | Lee el registro al que apunte el chip; si es `STATUS`, lo borra (*deducción*, sección 3) |

Los demás registros no tienen efecto de lectura.

### 7.5 Lo que una herramienta de depuración no debería hacer sin saberlo

- Leer `STATUS`, o hacer una lectura suelta en `0x44`–`0x47`.
- Escribir `CONTROL1` con b7 = 1 (reset: la salida se apaga y vuelve a la
  tensión de los pines). *Deducción*: un read-modify-write de `CONTROL1` es
  seguro respecto de b7, porque b7 siempre se lee 0.
- Escribir `CONTROL1` con b5 = 0: apaga la salida de un procesador.
- Escribir `CONTROL2` cambiando b[3:2] sin la secuencia de la sección 8.
- Escribir `VSET` sin haber leído `VRANGE` en la misma secuencia.
- Escribir bits reservados en 1, o escribir direcciones `0x05`–`0xFF`.
- Cambiar `DROOPEN` con la salida encendida.
- Poner `VRAMP` = `00` (10 mV/µs) con mucha capacidad de salida: la
  corriente de carga del capacitor se suma a la de la carga (p24).
- Escribir `VSET`, `VRANGE` o `SSTIME` durante un soft-start: el chip
  ignora los valores nuevos hasta terminarlo (p20, p23; el datasheet lo dice
  solo de esos tres campos). *Deducción*: la relectura ya muestra el valor
  nuevo aunque la salida no llegó.
- Olvidar el pin PG: escribir `VSET` (con `PGBLNKDVS` = 0), `SWEN` = 0 o
  `RESET` = 1 pueden bajar PG (p29). Si PG va a la FPGA, a un secuenciador o
  a un supervisor, la «prueba» dispara una reacción del sistema (P11).

### 7.6 Límites absolutos para una carga de 0,55 V nominal

El datasheet no dice cuánto aguanta la carga: eso sale del datasheet del
procesador (pregunta P2). Lo que sí sale del datasheet es qué tensión pone
cada combinación. `VSET` pone más de `V_lim` cuando
`VSET > (V_lim − 0,4 V) / paso`:

| `VRANGE` | Máximo posible | `VSET` para 0,55 V | Pasa 0,60 V desde | Pasa 0,70 V desde | Pasa 0,77 V desde |
|---|---|---|---|---|---|
| `00` (1,25 mV) | 0,71875 V | 120 (`0x78`) | 161 (`0xA1`) | 241 (`0xF1`) | nunca |
| `01` (2,5 mV) | 1,0375 V | 60 (`0x3C`) | 81 (`0x51`) | 121 (`0x79`) | 149 (`0x95`) |
| `10`, `11` (5 mV) | 1,675 V | 30 (`0x1E`) | 41 (`0x29`) | 61 (`0x3D`) | 75 (`0x4B`) |

(0,77 V es solo una referencia: ×1,40 de 0,55 V, el factor que usa el
firmware para la falla OV del LTC2975 en `ideas.md` §6; no es un dato de
este chip.)

*Deducción* sobre los casos peligrosos:

- `VSET` = 60 (el valor correcto en `01`) con `VRANGE` = `10`/`11` da
  **0,70 V** (+27 %). Es lo que pasa si alguien cambia el rango y escribe
  `VSET` sin recalcular, o si el chip es una HA0/JE2 y se escribe 60
  creyendo que el paso es 2,5 mV.
- `VSET` = `0xFF` da 1,0375 V en `01` y 1,675 V en `10`/`11`.
- Un `RESET`, un ciclo de alimentación o un chip HA0/JE2 recién encendido
  ponen la tensión de los pines, que en HA0 es 0,8 V o más y en JE2 0,8 o
  0,875 V (sección 8).
- Con droop habilitado, la salida queda hasta 12 mV sobre lo pedido sin
  carga (p9, p25).
- El único rango cuyo máximo queda cerca de 0,55 V es `00` (0,71875 V): ver
  P3.

---

## 8. Secuencias

### Cambiar la tensión dentro del rango actual

1. Leer `CONTROL2` y tomar `VRANGE` (en la misma secuencia, bajo
   `i2c_lock`).
2. Calcular `VSET` con el paso de ese rango; si no entra en 0–255 o no es
   representable, no escribir.
3. Escribir `VSET`. La salida rampea a `VRAMP`.
4. *Recomendación*: no escribir otro `VSET` antes de que termine la rampa
   (|ΔV| / pendiente). Para una escritura durante una rampa, p24 solo trae
   la frase ambigua «the device ignores the changes until the ramp is
   complete», sin decir si incluye las rampas de DVS ni si el cambio se
   posterga o se pierde (D6). No hay ningún bit para saber cuándo terminó.

### Cambiar de rango

Lo que dice el datasheet (p22, p38):

1. Llevar la salida, dentro del rango actual, al valor más cercano al
   objetivo.
2. Cambiar `VRANGE` «to the next VRANGE setting».
3. Escribir `VSET` con el código del objetivo en el rango nuevo. Esta
   escritura es obligatoria aunque el código no cambie.

Lo que no dice y hace falta para hacerlo seguro:

- Qué tensión pone el chip **entre el paso 2 y el 3**. p22 da a entender que
  el rango nuevo no se usa hasta escribir `VSET`; no lo dice de forma
  explícita (D5). Mientras tanto, `CONTROL2` ya muestra el rango nuevo y un
  `decode` que lo use da una tensión que la salida no tiene.
- Si «next» quiere decir que hay que pasar de a un rango (`00` → `01` →
  `10`), o si se puede saltar de `00` a `10`.
- Si hay que esperar el fin de la rampa del paso 1 antes del paso 2.

*Recomendación* para una subida de paso (`01` → `10`) con la salida
encendida: escribir antes del cambio un `VSET` cuya tensión sea segura
interpretado en **los dos** rangos. Ejemplo, 0,55 V de `01` a `10`: escribir
`VSET` = 30 en `01` (0,475 V; en `10` también sería 0,55 V), esperar la
rampa, cambiar `VRANGE` a `10`, escribir `VSET` = 30. Así ningún orden de
aplicación pone más de 0,55 V, a costa de una bajada transitoria de 75 mV
que la carga tiene que tolerar. Es una decisión del dueño (P3); la
alternativa más simple es que el driver **no cambie de rango** con la salida
encendida.

### Encender y apagar por software

- Apagar: `CONTROL1` b5 (`SWEN`) = 0, con read-modify-write (b7 se lee 0, así
  que no dispara un reset). La salida deja de conmutar y, con `DISCHEN` = 1,
  se descarga (p26).
- Encender: `SWEN` = 1. Conmuta solo si además el pin EN está alto, no hay
  sobretemperatura y V_IN está bajo OVLO (p35). Sale sin el retardo de EN
  (p41).
- El pin EN es la otra mitad: con EN bajo el chip está apagado
  independientemente de `SWEN`, y eso no se ve por I2C.

### Qué pasa con los registros

| Evento | Registros | Página |
|---|---|---|
| EN bajo → alto | **Se conservan**. Lo escrito con EN bajo se usa al encender: «the device uses the new values the next time the user enables it» | p23, p24 |
| `SWEN` 1 → 0 → 1 | Se conservan («register values retained») | p41 |
| Apagado térmico, OVLO | *Deducción*: se conservan. El texto solo dice que son estados de standby (p35) y que el chip rearranca con soft-start (p26, p30); «register values retained» lo dice únicamente de `SWEN` (p41) | p26, p30, p35 |
| V_IN baja de UVLO pero no de POR | Se conservan; el chip **no** se reinicializa ni relee los pines | p34, p35 nota 2 |
| V_IN baja del umbral de POR (1,4 V mínimo en p7; «1.4V (typical)» en p38) | Se pierden. Al volver, el chip relee los pines y carga los valores de arranque. «Register contents remain intact as long as the input voltage remains above 1.4V» (p36) | p7, p34, p36, p38 |
| `RESET` = 1 | Todos vuelven al valor de arranque, con relectura de pines | p38, p41 |

Es decir: **solo un POR o un `RESET` vuelven a los valores de las
resistencias**. Un ciclo de EN no.

Primer arranque con `VSET` programado (D10, ambigüedad a medir): p24 dice
que si se cambia la configuración por I2C antes de habilitar, «when pulling
the EN pin high, the device starts up with the desired start-up voltage»;
p23 lo apoya («If the user changes VSET[7:0], VRAMP[1:0], or SSTIME[1:0]
while EN is low, the device uses the new values the next time the user
enables it»), y p38 también («The device starts up into the default output
voltage selected through the external VSET1 and VSET2 pins or the settings
in the VSET register»). La frase de p23 «During start-up the output voltage
ramps up to the target value set by the VSET1 and VSET2 pins before ramping
up or down to any new value programmed...», leída en contexto, habla de
escrituras hechas durante el arranque, no de las hechas antes con EN bajo.
Huecos reales: la lista de p23 para EN bajo no incluye `VRANGE` (p24 sí
habla del rango), y nada lo confirma con una medición.

*Deducción* para una variante que arranca en 0,8 V o más (HA0, JE2):
escribir `VSET` con EN bajo evitaría pasar por esa tensión **solo si alguien
maneja EN**. Con EN atado a V_IN no hay ventana: el chip conmuta a los
200 µs típicos (600 µs máx.) de cruzar UVLO, apenas termina la
inicialización, antes de que un maestro pueda escribir nada (p8, p19).

### Configuración por resistencias al arranque

Al cruzar UVLO, el chip baja EN, habilita la referencia, lee VSET1, VSET2,
VSET3, VSET4, FSET y SYNC_OUT, carga los registros, habilita I2C y suelta EN
(p19). Tarda unos 400 µs típicos (p35 nota 2). Después, con EN alto, empieza
a conmutar tras t_d(EN)1 = 200 µs típ., 600 µs máx. (EN atado a V_IN) o
t_d(EN)2 = 40 µs típ., 100 µs máx. (EN ya aplicado con V_IN presente) (p8).
SYNC_OUT con 47 kΩ a GND define un secundario de un apilamiento (p30–p31).

Tensión de arranque y dirección, LA0 (tabla 8-5, p22) y HA0 (tabla 8-6,
p22–p23). El código `VSET` de reset es *deducción* (fórmula con el rango de
arranque: `01` en LA0, 5 mV en HA0):

| VSET1 | VSET2 | Dir. | LA0 | `VSET` LA0 | HA0 | `VSET` HA0 |
|---|---|---|---|---|---|---|
| Corto a GND | Corto a GND | `0x45` | 400 mV | `0x00` | 800 mV | `0x50` |
| Corto a GND | 6,2 kΩ a GND | `0x44` | 425 mV | `0x0A` | 850 mV | `0x5A` |
| Corto a GND | 47 kΩ a V_IN | `0x47` | 450 mV | `0x14` | 900 mV | `0x64` |
| Corto a GND | Corto a V_IN | `0x46` | 475 mV | `0x1E` | 950 mV | `0x6E` |
| 6,2 kΩ a GND | Corto a GND | `0x45` | 500 mV | `0x28` | 1000 mV | `0x78` |
| 6,2 kΩ a GND | 6,2 kΩ a GND | `0x44` | 525 mV | `0x32` | 1050 mV | `0x82` |
| 6,2 kΩ a GND | 47 kΩ a V_IN | `0x47` | 550 mV | `0x3C` | 1100 mV | `0x8C` |
| 6,2 kΩ a GND | Corto a V_IN | `0x46` | 575 mV | `0x46` | 1150 mV | `0x96` |
| 47 kΩ a V_IN | Corto a GND | `0x45` | 600 mV | `0x50` | 1200 mV | `0xA0` |
| 47 kΩ a V_IN | 6,2 kΩ a GND | `0x44` | 625 mV | `0x5A` | 1250 mV | `0xAA` |
| 47 kΩ a V_IN | 47 kΩ a V_IN | `0x47` | 650 mV | `0x64` | 1300 mV | `0xB4` |
| 47 kΩ a V_IN | Corto a V_IN | `0x46` | 675 mV | `0x6E` | 1350 mV | `0xBE` |
| Corto a V_IN | Corto a GND | `0x45` | 700 mV | `0x78` | 1400 mV | `0xC8` |
| Corto a V_IN | 6,2 kΩ a GND | `0x44` | 725 mV | `0x82` | 1450 mV | `0xD2` |
| Corto a V_IN | 47 kΩ a V_IN | `0x47` | 750 mV | `0x8C` | 1500 mV | `0xDC` |
| Corto a V_IN | Corto a V_IN | `0x46` | 775 mV | `0x96` | 1550 mV | `0xE6` |

JE2 (tabla 8-8, p23; códigos dados por el datasheet):

| «VSEL» | `VSET` | Dir. | Tensión |
|---|---|---|---|
| 6,2 kΩ a GND | `0x50` | `0x44` | 800 mV |
| Corto a GND | `0x50` | `0x45` | 800 mV |
| Corto a V_IN | `0x5F` | `0x46` | 875 mV |
| 47 kΩ a V_IN | `0x50` | `0x47` | 800 mV |

*Deducción* para la placa de referencia: con LA0, las opciones de arranque de cada
dirección son `0x44` → 425/525/625/725 mV, `0x47` → 450/550/650/750 mV,
`0x46` → 475/575/675/775 mV. Solo `0x47` puede arrancar en 550 mV: o las
otras dos arrancan en 525 y 575 mV y el firmware las corrige, o el firmware
escribe `VSET` con EN bajo, o la placa no es como se supone (P1). Con HA0 o
JE2, los tres arrancarían en 0,8 V o más, sobre una carga de 0,55 V.

---

## 9. Lo que el driver va a necesitar

Las transacciones son todas `i2c_read_byte` o `i2c_write_byte`, bajo
`i2c_lock` cuando son más de una. La capa funcional **arranca solo con leer
y fijar la tensión de salida y leer el estado**:

| Función | Qué hace | Transacciones |
|---|---|---|
| `tps6287_init` | Identifica (sección 1) | 6 lecturas: `0xFE`, `0xFF`, `CONTROL1`, `CONTROL2`, `CONTROL3`, `VSET` |
| `tps6287_get_vout` | Tensión pedida, en V | 2 lecturas en la misma toma del bus: `CONTROL2` y `VSET` |
| `tps6287_set_vout` | Fija la tensión **sin cambiar de rango**; `-ERANGE` si no entra o no es representable en el rango actual | 1 lectura (`CONTROL2`) + 1 escritura (`VSET`), en la misma toma del bus |
| `tps6287_read_status` | Lee y **borra** `STATUS` | 1 lectura de `STATUS` |

Para más adelante, solo cuando un uso lo pida:

| Función | Qué hace | Transacciones |
|---|---|---|
| `tps6287_get_enable` / `tps6287_set_enable` | `SWEN` (la mitad de software del encendido) | 1 lectura / 1 lectura + 1 escritura de `CONTROL1` |
| `tps6287_get_ramp` / `tps6287_set_ramp` | `VRAMP` en mV/µs | 1 lectura / 1 lectura + 1 escritura de `CONTROL1` |
| `tps6287_get_range` | `VRANGE` (paso y máximo) | 1 lectura de `CONTROL2` |

Notas:

- Lo que reproduce al firmware de hoy (`ideas.md` §9) es probablemente solo
  `set_vout` y `get_vout`.
- `set_vout` puede bajar PG durante el DVS (sección 4): el header lo dice.
- `read_status` usa `read_` porque devuelve eventos y no configuración, pero
  **su lectura borra**: el nombre tiene que dejarlo claro en el header.
- No hay medición de tensión, corriente ni temperatura: «leer la tensión»
  es leer la pedida. La medida real está en otro chip de la placa, si lo hay.
- `set_vout` no recibe límites de la placa: los límites en % del nominal son
  de la aplicación (`ideas.md` §3). El driver solo garantiza que el código
  corresponde a la tensión pedida en el rango que el chip tiene **en ese
  momento**.
- Cambiar de rango, `RESET`, `DROOPEN` y `SINGLE` quedan fuera de la capa
  funcional (*recomendación*) y solo se alcanzan con `write_reg`.
- Después de `set_vout`, la tensión tarda |ΔV| / pendiente en llegar. El
  driver no duerme (`ideas.md` §3), y no hay bit que esperar: si hace falta
  esperar, es de la aplicación. La rampa se documenta, no se marca en el
  descriptor (sección 10).

---

## 10. Cómo encaja en el contrato de dispositivos

Descriptor: nombre, unidad, código, tamaño, máscara de páginas y flags.
Chip sin páginas: `page` = 0 siempre, `pages` = 0 en todos los descriptores.
`code` = dirección del registro, `size` = 1 en todos.

### Flags de `device/ltc297x/REGISTROS.md` §9

| Flag | ¿Aplica? | En el TPS6287 |
|---|---|---|
| `REG_R` | Sí | Los cinco |
| `REG_W` | Sí | `VSET`, `CONTROL1`, `CONTROL2`, `CONTROL3` |
| `REG_SEND` | No | No hay send byte |
| `REG_BLOCK` | No | No hay block read |
| `REG_FMT_BITS` | Sí | `CONTROL1`–`CONTROL3`, `STATUS` |
| `REG_FMT_L11`, `REG_FMT_L16` | No | No es PMBus |
| `REG_FMT_CUSTOM` | Sí | `VSET` (lineal con paso que depende de otro registro) |
| `REG_EEPROM`, `REG_EEWRITE` | No | No hay memoria no volátil accesible |
| `REG_LIVE` | Sí | `STATUS` |
| `REG_EFFECT` | Sí | `VSET`, `CONTROL1`, `CONTROL2`, `CONTROL3` |
| `REG_CLEARS` | No (por escritura) | Nada se borra escribiendo |
| `REG_SLOW` | No | No hay estado de ocupado |
| `REG_DELAYED` | No | En `VSET` el registro cambia ya y la salida llega después (rampa); no es lo que define el LTC2975 («una relectura inmediata ve el dato viejo»). La rampa se documenta (sección 4) y no lleva flag |
| `REG_READ_EFFECT` | Sí | `STATUS` |
| `REG_PAGE_ALL`, `REG_WP1`, `REG_WP2` | No | Sin páginas ni protección de escritura |
| `REG_SIGNED` | No | |
| `REG_RESERVED` | No como registro | No hay registros reservados en la tabla; los bits reservados son de solo lectura (`R`, p42–p44) |
| `REG_DANGER` | Sí | `VSET`, `CONTROL1` (`RESET`, `SWEN`), `CONTROL2` (`VRANGE`). `VSET` va porque una escritura cruda que ignore el rango es justamente el caso 60 → 0,70 V (sección 7.6) |

Con eso el descriptor no necesita campos nuevos para este chip.

### Cómo se resuelve (decisión del proyecto)

- **Ninguna conversión entre `VSET` y voltios se hace sin leer `CONTROL2` en
  la misma toma del bus.** La tensión se maneja en la capa funcional
  (`tps6287_get_vout`/`tps6287_set_vout`) y en `read_value`/`write_value` de
  `VSET`, que leen `CONTROL2` cada vez, bajo el mismo `i2c_lock` que `VSET`.
  Nada se guarda en la instancia: un rango guardado queda viejo después de un
  `RESET`, un POR o una escritura del firmware, y un `encode` con el rango
  viejo pone otra tensión.
- **Sin registro virtual** (tipo `VOUT`): inventaría un código fuera de
  `0x00`–`0x04`, y una herramienta que lo use con `write_reg` lo
  malinterpretaría.
- **Sin máscara de bits escribibles, sin máscara de peligro por bit y sin
  flag de rampa.** El read-modify-write de `CONTROL1` es seguro porque
  `RESET` se lee siempre 0 (p41); los bits reservados son de solo lectura;
  la rampa se documenta (sección 4) y el driver no duerme.
- `REG_DANGER` en `VSET`, `CONTROL1` y `CONTROL2` (tabla de arriba).

### Problema abierto: `decode`/`encode`

`decode` y `encode` no tocan el bus, y para `VSET` el resultado depende de
`VRANGE`, que está en otro registro: el mismo 60 es 0,475, 0,55 o 0,70 V.
Opciones, sin elegir (lo decide el orquestador cuando cierre el contrato con
el primer driver):

1. `decode`/`encode` de `VSET` dan `-EINVAL` (o el equivalente): la
   conversión solo existe en `read_value`/`write_value` y en la capa
   funcional, que leen el rango.
2. `decode`/`encode` reciben el rango por un parámetro extra o un contexto,
   lo que cambia la firma común a todos los chips.
3. `decode`/`encode` de `VSET` suponen un rango fijo (por ejemplo `01`) y lo
   documentan: rápido, pero da una tensión falsa con cualquier otro rango.

### Otros puntos que no encajan del todo

| Punto | Comentario |
|---|---|
| Rango pendiente: entre la escritura de `VRANGE` y la de `VSET`, `CONTROL2` dice el rango nuevo y el chip usa el viejo (D5) | Si el driver lo hace, hace las dos escrituras bajo un solo `i2c_lock` y nunca devuelve en ese estado. Un `write_reg` de `CONTROL2` suelto no puede evitarlo: por eso `REG_DANGER` |
| Campos con unidad dentro de registros de bits (`VRAMP` en mV/µs, `SSTIME` en ms) | El descriptor es por registro: `read_value` no los alcanza. Si hacen falta, van en la capa funcional |
| `STATUS` en una herramienta | `REG_READ_EFFECT`: la herramienta no lo lee en un volcado general sin confirmación |
| `init` no puede identificar con certeza | El contrato asume que `init` identifica y da `-ENODEV`; acá la identificación es débil (sección 1). No cambia el contrato |
| `pages` | 0 en todos; nada que agregar |

---

## 11. Dudas y discrepancias

### 11.1 Discrepancias dentro del datasheet

- **D1. Registro de `VRANGE`**: p21 dice «The VRANGE[1:0] bits in the
  CONTROL1 register control which range is active». La tabla de registros
  lo pone en `CONTROL2` b[3:2] (p42), igual que la sección 8.5.6 («the
  VRANGE bit in the CONTROL2 register», p38) y la descripción de `VSET` («the
  range-setting bits in the CONTROL2 register», p40). En `CONTROL1` b[1:0]
  está `VRAMP`. **Decisión: `CONTROL2` b[3:2]**, que es también lo que dice
  `ideas.md`. Escribir `CONTROL1` creyendo que es el rango cambiaría la
  pendiente.
- **D2. `VRAMP` por defecto**: `00` (10 mV/µs) en la tabla de registros
  (p41); «0b10 (default)» (1,25 mV/µs) en la tabla 8-9 (p24). El título
  `2Xh` admite los dos (`0x28` o `0x2A`). No se decide: hay que leerlo en
  la placa (M2). Es un factor 8 en la velocidad de los cambios.
- **D3. `SSTIME` por defecto en LA0**: 770 µs (`01`) según p20; 1 ms según la
  tabla 4-1 (p3), la tabla de registros (`10`, p42) y la de características
  («CONTROL2[1:0] = 10, default», p8). Leerlo (M2).
- **D4. `VRANGE` de arranque en HA0/JE2**: p21 dice «0.4 V to 1.675 V in 5-mV
  steps», que es tanto `10` como `11`. Leerlo si hay una HA0/JE2.
- **D5. Cuándo se aplica un cambio de `VRANGE`**: p22 dice que hace falta
  escribir `VSET` «for the device to start to use the new voltage range»,
  pero no qué tensión pone el chip entre las dos escrituras. Tampoco qué
  quiere decir «the next VRANGE setting» (p38).
- **D6. Escrituras durante una rampa**: p24 dice «if you change the device
  settings through I2C while the device is ramping, the device ignores the
  changes until the ramp is complete», dentro de la sección de tensión de
  arranque. No queda claro si «ramping» incluye las rampas de DVS, ni si la
  escritura se posterga (como en el soft-start, p20) o se pierde. Es la misma
  frase que cita la sección 8, paso 4.
- **D7. Pin «VSEL» de la JE2** (tabla 8-8, p23): no hay ningún pin con ese
  nombre en la tabla de pines (p4–p5). La tabla 4-2 (p3) también nombra el
  pin en singular («VSET with 6.2kΩ to GND...»). *Deducción* razonable: es
  VSET2 (pin 4), porque en la JE2 el pin 3 es FSET (p4) y no queda otro pin
  VSET. La nota de la tabla 8-8 habla de VSET1 y VSET2.
- **D8. Capacidad en los pines VSET**: 100 pF máx. en condiciones
  recomendadas (p6); menos de 30 pF en la nota de la tabla 8-8 (p23).
- **D9. Borrado de `PBUV`/`PBOV`**: para `HICCUP`, `ILIM`, `TWARN` y `TSHUT`
  el datasheet dice que se borran al leer si la condición pasó (p27, p30);
  para `PBUV` y `PBOV` solo dice «since the last time the STATUS register was
  read» (p44).
- **D10. Primer arranque con `VSET` programado** (ambigüedad, a medir): p24,
  p23 («uses the new values the next time the user enables it») y p38
  («or the settings in the VSET register») dicen que arranca en el valor
  programado con EN bajo. La frase de p23 «During start-up the output voltage
  ramps up to the target value set by the VSET1 and VSET2 pins before...»,
  leída en contexto, habla de escrituras hechas durante el arranque y no
  contradice a p24. Huecos: la lista de p23 para EN bajo no incluye
  `VRANGE` (p24 sí habla del rango), y con EN atado a V_IN no hay ventana
  para escribir antes de que conmute (sección 8).
- **D11. `SWEN` 0 → 1**: «without the enable delay» (p41). Si hace un
  soft-start nuevo o qué rampa usa: no especificado.
- **D12. Nombre del registro del reset**: p38 dice «setting the Reset bit in
  the CONTROL register»; el bit está en `CONTROL1` (p41). El t_Delay que
  menciona después no aparece en ninguna tabla.
- **D13. Pines leídos al arrancar**: p19 lista VSET1–VSET4, FSET y SYNC_OUT;
  la nota 2 de p35 lista VSET1, VSET2 y SYNC_OUT. Sin impacto en el driver.
- **D14. Errores menores**: «PFM-CCM» donde la lista dice
  pulse-frequency con corriente discontinua (p16; el resto del texto dice
  PFM-DCM); «SCCEN» por `SSCEN` (p26); «according to .» sin tabla (p22);
  la tabla 8-4 se llama «Start-Up Voltage Settings» pero es la fórmula
  general (p22); 20 µA de apagado en p19 contra 18 µA típicos en p7; «The
  three devices in this family» seguido de cinco (p15); dos restos de otras
  partes (sección 2).
- La conversión a texto coincide con el PDF en las tablas que importan
  (p3, p8, p21–p24, p39–p44). La conversión agrega descripciones de figuras
  que no son datos.

### 11.2 Diferencias con `ideas.md` y la documentación del proyecto

- `ideas.md` §6 se confirma con `VRANGE` = `01` (sección 4). Esa condición no
  está escrita en `ideas.md`: si el chip es una HA0/JE2, o si alguien cambió
  el rango, «paso 2,5 mV» y «60 = 0,55 V» son falsos.
- `ideas.md` dice «TPS6287»; el datasheet es de la familia TPS6287B**xx**.
  No se sabe qué número de parte y sufijo exactos hay en la placa (P1).
- `bus/i2c/LEEME.md` (escaneo de `i2c_check`): lee `VSET` en `0x44`, `0x46` y
  `0x47`, que es seguro. Pero `0x45` también es una dirección posible del
  TPS6287Bxx y ahí `i2c_check` hace una lectura suelta («cualquier otra»):
  si hubiera un TPS6287Bxx en `0x45`, podría leer y borrar `STATUS` (P10).
- `ideas.md` §5 dice que un chip I2C puro trabado no se recupera solo: el
  datasheet no especifica timeout, así que el TPS6287Bxx entra en esa
  categoría hasta que se mida lo contrario.

### 11.3 Preguntas para el dueño

- **P1. Número de parte exacto** de los tres reguladores de la placa de referencia (la
  marca del encapsulado dice, por ejemplo, `7B20LA0`, p65–p67). LA0, HA0 o
  JE2 cambia el rango de arranque, la tensión de arranque y si `VSET` = 60 es
  0,55 V. ¿Hay esquemático con las resistencias de VSET1/VSET2?
  **Respuesta del dueño:** la variante que se usa en general es
  `TPS6287B30LA0WRZVR`: 30 A, sufijo **LA0**. Arranca en el rango `01`
  (paso de 2,5 mV, 0,4 a 1,0375 V), donde `VSET` = 60 es 0,55 V. El driver
  se escribe y se prueba para esa variante; las HA0 y JE2 comparten el mapa
  de registros pero arrancan en otro rango y a 0,8 V o más, y no se
  probaron. Sigue sin saberse qué resistencias de VSET1/VSET2 tiene cada
  placa.
- **P2. Tensión máxima que soporta la carga** (VDDC de los DSP): el
  datasheet del regulador no la da. ¿El driver o la aplicación deben poner
  un tope de `VSET`?
- **P3. Cambio de rango**: ¿el driver lo ofrece? Propuesta: no con la salida
  encendida, y `set_vout` nunca cambia el rango. Como alternativa de
  seguridad, ¿conviene trabajar en `VRANGE` = `00` (máximo 0,71875 V,
  `VSET` = 120 para 0,55 V)? Cambiarlo es una escritura sobre una tensión
  real y es decisión del dueño.
- **P4. Identificación**: ¿se acepta una identificación débil (`0xFE` y
  `0xFF` en `00h`, `RESET` en 0 y bits reservados en 0, sección 1)? ¿`init`
  da `-ENODEV` solo por un bit reservado en 1, sabiendo que no está
  garantizado?
- **P5. Firmware actual**: ¿qué escribe hoy en cada chip (solo `VSET`?), en
  qué orden, y con EN alto o bajo? ¿Toca `CONTROL1`–`CONTROL3`?
- **P6. EN**: ¿está atado a V_IN o lo maneja algo (FPGA, otro chip)? Con EN
  fuera del bus, la librería no puede saber si la salida está encendida. Si
  está atado, una HA0/JE2 arranca en su tensión de pines sin ventana para
  escribir antes (sección 8, D10).
  **Respuesta del dueño:** depende de la placa: a veces va fijo y a veces lo
  maneja otro pin. El driver no puede suponer ninguno de los dos casos.
- **P7. Codificación de `VSET`**: ¿`encode` redondea al más cercano (como en
  `pmbus`) o hacia abajo (lo más conservador para una tensión de núcleo), o
  exige un múltiplo exacto del paso?
- **P8. `decode`/`encode` de `VSET`**: cuál de las opciones de la sección 10
  (lo decide el orquestador al cerrar el contrato).
- **P9. Esperas**: después de `set_vout`, ¿la aplicación espera la rampa
  (calculada con `VRAMP`) o no hace falta en este uso?
- **P10. `0x45` en `i2c_check`**: ¿se agrega a la tabla de lecturas seguras
  como posible TPS6287Bxx (lectura de `VSET`), para no hacer ahí una lectura
  suelta?
- **P11. PG**: ¿quién mira el PG de cada regulador (FPGA, secuenciador,
  supervisor) y qué hace si baja? Un `set_vout`, un `SWEN` = 0 o un `RESET`
  pueden bajarlo (p29).
  **Respuesta del dueño:** depende de la placa: a veces va solo a un LED y a
  veces a un LED y a un pin que lo monitorea. Qué pasa si baja es asunto de
  la aplicación, no del driver. El driver documenta qué operaciones pueden
  bajarlo.
- **P12. V_IN de los reguladores**: limita V_OUT a V_IN − 1,5 V (p6), y la
  exactitud de ±0,8 % pide V_IN ≥ V_OUT + 1,6 V (p9).
- **P13. Supervisión**: ¿el supervisor de la placa vigila estas tensiones de
  núcleo? Si lo hace, su umbral de sobretensión es el límite real de la
  sección 7.6.

### 11.4 Qué conviene medir en la placa

Todo con lecturas de un registro con puntero (`i2c_read_byte`), con el
firmware detenido, salvo donde se dice.

- **M1.** `VSET`, `CONTROL1`, `CONTROL2` y `CONTROL3` de los tres chips
  (`0x44`, `0x46`, `0x47`), recién encendida la placa y antes de que el
  firmware escriba nada si se puede, y otra vez con el firmware ya corrido.
  Da el rango real, la tensión de arranque y si el firmware cambia algo.
- **M2.** De esa lectura: `VRAMP` (`CONTROL1` b[1:0], D2), `SSTIME`
  (`CONTROL2` b[1:0], D3), `VRANGE` (D4) y `DROOPEN` (`CONTROL3` b2: 1 sugiere
  una JE2).
- **M3.** Que b7 de `CONTROL1`, b[7:5] de `CONTROL2` y b[7:3] de `CONTROL3` se
  lean en 0 (identificación propuesta).
- **M4.** Lectura de `0xFE` y `0xFF`: ¿`0x00` como dice el datasheet (p36,
  p37)?
- **M5.** Que `0x45` no responda (o qué hay ahí), con una lectura de `VSET`,
  no suelta.
- **M6.** Tensión real de cada salida con un multímetro, para comparar con
  `0,4 + VSET × paso`.
- **M7.** `STATUS` de cada chip, **solo con acuerdo** (borra eventos que el
  firmware podría querer ver): dos lecturas seguidas, para ver qué bits
  siguen activos.
- **M8.** Con acuerdo y con escrituras (cambia una tensión real): un
  `set_vout` de un paso (2,5 mV) y su vuelta, leyendo `VSET` y midiendo la
  salida. Primero con el multímetro; con osciloscopio si se quiere ver la
  rampa. Mirar también PG durante el cambio (¿baja?) y, con acuerdo,
  `STATUS` antes y después (¿marca `PBUV`/`PBOV` un DVS?). Solo después de
  responder P11.
- **M9.** Con acuerdo: si el TPS6287Bxx estira el reloj o deja el bus trabado
  ante una transacción cortada (el datasheet no lo especifica).

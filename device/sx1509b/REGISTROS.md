# SX1509B: tabla de registros

Tabla de registros del expansor de E/S SX1509B (16 líneas, I2C, con driver
de LED y motor de teclado) sacada del datasheet, como paso previo a la
librería `sx1509b`. No es código: es la referencia contra la que se escribe y
se revisa la librería.

Este chip maneja líneas digitales de la placa, y en la placa de referencia no
se sabe qué maneja cada una: **cualquier escritura puede mover un enable o un
reset real**. La sección 6 junta todo lo que tiene efecto, incluidas las
escrituras que cambian el nivel de un pin de forma no evidente.

## Fuentes y convenciones

- Datasheet Semtech SX1508B/SX1509B, **Rev 4, 26 April 2011** (pie de cada
  página), 37 páginas: `sx1509b.pdf` del repositorio de datasheets, y su
  conversión a texto `output/sx1509b/sx1509b.llm.md`. Se leyó la conversión
  entera y se comparó con el PDF (`pdftotext -layout`) en las páginas de
  reset e I2C (p12–p14), teclado e interrupciones (p14–p17), el mapa de
  registros del SX1509B (p26–p27) y su descripción (p28–p31). En esas
  páginas la conversión coincide con el PDF; las contradicciones de la
  sección 9 son **del datasheet**. Cuando no coincidan, vale el PDF.
- Las referencias `pNN` son **páginas del PDF**, que coinciden con el número
  impreso al pie (p2 es el índice, p3 está vacía en la conversión).
- El datasheet cubre dos chips: el SX1508B (8 líneas) y el SX1509B (16). Este
  documento es **solo del SX1509B**: su mapa (tablas 10 y 11, p26–p31) es
  distinto del del SX1508B (tablas 8 y 9, p22–p25). Los textos generales de
  la sección 4 del datasheet (p12–p21) muchas veces usan nombres o ejemplos
  del SX1508B (`RegData` sin banco, `RegKeyConfig`, dirección `0x20`); acá se
  traducen al SX1509B y se marca cuando la traducción es *deducción*.
- Lo que no está en el datasheet se marca **«no especificado»**. No se
  completó nada con lo que «suelen» hacer los expansores de E/S. Lo que es
  razonamiento propio va marcado *deducción*, y lo que es una propuesta,
  *recomendación*.
- Nombres de registros y bits en inglés, como en el datasheet (`RegDataA`,
  `RegMisc`). Direcciones de registro en hexadecimal. Direcciones I2C en
  **7 bits** (el datasheet también las da así, p12).
- Líneas: `IO0` a `IO15`, como `I/O[0]`…`I/O[15]` del datasheet. **Banco A**
  = `IO0`–`IO7` (alimentado por VCC1), **banco B** = `IO8`–`IO15` (VCC2)
  (tabla 2, p5; títulos de la tabla 10, p26).
- Todos los registros son volátiles: el datasheet no menciona ninguna
  memoria no volátil. Todo vuelve a su valor de reset con un POR, con
  `RegReset` y (según `RegMisc` b2) con `NRESET`.

---

## 1. Identificación y direcciones

### Dirección

Dos pines, `ADDR1` (pin 10) y `ADDR0` (pin 26), «connect to VDDM or GND»
(tabla 2, p5). Tabla 6 (p12):

| `ADDR[1:0]` | Dirección (7 bits) | Binario según la tabla |
|---|---|---|
| `00` | `0x3E` | `0111110` |
| `01` | `0x3F` | `0111111` |
| `10` | `0x70` | `1110000` |
| `11` | `0x71` | `1110001` |

- **Direcciones posibles: `0x3E`, `0x3F`, `0x70` y `0x71`.** No hay otra.
  «Any general call address will be ignored» (p13). Sin dirección global ni
  de alerta.
- Las del SX1508B son otras (`0x20`–`0x23`, tabla 6): la dirección alcanza
  para distinguir los dos modelos, si alguna vez hiciera falta.
- Que `ADDR0` es el bit bajo de `ADDR[1:0]` es *deducción* por el nombre: la
  tabla no lo dice de otra forma.
- **Placa de referencia** (`ideas.md` §6: `0x3E` y `0x3F` en `/dev/i2c-1`):
  las dos están en la tabla. *Deducción*: los dos tienen `ADDR1` = 0, y
  `ADDR0` = 0 el de `0x3E` y = 1 el de `0x3F`.
- Si los pines se muestrean solo al encender o todo el tiempo: no
  especificado.
- Fuera del datasheet (*deducción*, a tener en cuenta en un escaneo):
  `0x70`–`0x77` es el rango típico de los multiplexores I2C, donde el byte
  de registro de una lectura se toma como dato. En la placa de referencia los
  SX1509B no están ahí.

### Identificador

**El chip no tiene ningún registro de identidad, de fabricante ni de
revisión.** El mapa (tabla 10, p26–p27) no tiene ninguno, y los valores de
reset no sirven para identificar porque son configuración que el firmware
cambia.

Lo que el datasheet garantiza al leer:

| Dato | Qué dice el datasheet | ¿Garantía de lectura? | Página |
|---|---|---|---|
| `RegReset` (`0x7D`) | «Always reads 0.» | **Sí** | p31 |
| `RegClock` (`0x1E`) b7 | «Unused» | **No**: no dice qué se lee | p29 |
| `RegDebounceConfig` (`0x22`) b[7:3] | «Unused» | No | p30 |
| `RegKeyConfig1` (`0x25`) b7, b3 | b7 «Reserved», b3 «Unused» | No | p30 |
| `RegKeyConfig2` (`0x26`) b[7:6] | «Unused» | No | p30 |
| `RegTOnX`, `RegTRiseX`, `RegTFallX` b[7:5] | «Unused» | No | p30, p31 |
| Direcciones fuera del mapa (`0x6B`–`0x7C`, `0x80`–`0xFF`) | Nada | No especificado (ni el valor ni si dan ACK) | — |

*Propuesta* para el `init` (solo lecturas, cada una un read byte con byte de
registro, sección 2):

1. La dirección tiene que ser `0x3E`, `0x3F`, `0x70` o `0x71`; si no,
   `-ENODEV` (o `-EINVAL`, como decida el contrato) sin tocar el bus.
2. Leer `RegReset` (`0x7D`) y exigir `0x00` (garantizado, p31).
3. Leer `RegClock` (`0x1E`), `RegDebounceConfig` (`0x22`), `RegKeyConfig1`
   (`0x25`) y `RegKeyConfig2` (`0x26`) y exigir 0 en sus bits sin uso:
   `0x1E & 0x80`, `0x22 & 0xF8`, `0x25 & 0x88`, `0x26 & 0xC0`. Es un
   **indicio**, no una garantía (no especificado qué se lee); confirmarlo en
   la placa (M3) antes de exigirlo.
4. Opcional: leer `RegMisc` (`0x1F`) e informar autoincremento (b1) y
   autoclear (b0). Sirve para el diagnóstico, no para decidir el protocolo
   (sección 7: la librería no depende de `RegMisc`).

Es una identificación **débil**: cualquier chip que lea 0 en esas
direcciones pasa. Ver P10.

### Lecturas seguras para un `init` que solo lee

1. **Todas con byte de registro** (write del registro, START repetido, read;
   figura 9, p14). La lectura sin byte de registro no está descrita (sección
   2).
2. **No leer `RegDataB` (`0x10`) ni `RegDataA` (`0x11`)**: con `RegMisc` b0 =
   0, que es el valor de reset, leerlos borra `RegInterruptSource` (y suelta
   `NINT`) (p29: «RegInterruptSourceA/B is also automatically cleared when
   RegDataA/B is read»; p16).
3. **No leer `RegKeyData2` (`0x28`)**: «When the register is read both
   RegKeyData1 & RegKeyData2 are automatically cleared together with NINT and
   key scan continues.» (p30).
4. **Nada de lecturas de varios bytes** que crucen `0x10`, `0x11` o `0x28`:
   con el autoincremento encendido (reset) una lectura de 2 bytes desde
   `0x0F` lee también `0x10`; una desde `0x27`, `0x28`. Con el autoincremento
   apagado, una lectura de varios bytes repite el mismo registro (p14, p29).
   *Recomendación*: `init` hace solo lecturas de un byte.
5. No leer `RegTest1`/`RegTest2` (`0x7E`, `0x7F`): el datasheet solo dice
   «not to be written» (p27); que leerlos no tenga efecto no está dicho.
6. No leer direcciones fuera del mapa (no especificado).

Fuera de eso, **ninguna lectura tiene efecto documentado**: los registros de
configuración, `RegInterruptSource` y `RegEventStatus` (que se borran
escribiendo, no leyendo, p29), `RegKeyData1` (se borra cuando se lee
`RegKeyData2`, no al leerlo, p30) y `RegReset`.

**Verificación de lo que hace el escaneo del proyecto** (`bus/i2c/board/i2c_check.c`,
tabla de `bus/i2c/LEEME.md`): lee `0x00` `RegInputDisableB` con un read byte.
Es correcto: `0x00` es un registro de configuración común, sin efecto
documentado al leerlo (p28), y no es de datos. También es correcto que evite
los registros de datos: leer `0x10`/`0x11` borra `RegInterruptSource` con la
configuración de reset (p29). Dos matices: el valor leído en `0x00` no
identifica nada (es configuración; `0x00` de reset), y el borrado al leer
`RegData` depende de `RegMisc` b0, así que es condicional, pero hay que
suponerlo siempre.

---

## 2. Protocolo

### Transacciones

Esclavo I2C solamente, «comply with the Philips I2C standard Version 2.1
dated January, 2000» (p13). Direcciones de 7 bits, sin 10 bits, «not CBUS
compatible», modo estándar (100 kbit/s) o rápido (400 kbit/s) (p13).
**No es SMBus**: no hay PEC, ni timeout de bus, ni block read, ni ARA.

| Formato | Tramas (figuras 7 y 9, p13–p14) | Equivalente en `i2c` |
|---|---|---|
| Escritura | S, SA+W, A, RA, A, WD0, A, [WD1, A, …, WDn, A], P | `i2c_write_byte` (1 dato); `i2c_xfer` con `tx` = registro + N datos |
| Lectura | S, SA+W, A, RA, A, Sr, SA+R, A, RD0, [A, RD1, …, A, RDn], N, P | `i2c_read_byte` (1 dato); `i2c_xfer` con `rx_len` = N |

- «once the slave address has been sent ... any register can be written or
  read independently of each other» (p13). «The start and stop commands frame
  the data-packet and the repeat start condition is allowed if necessary.»
  (p13).
- Una lectura con STOP y START en vez de Sr: *deducción*, está permitida,
  porque p13 dice que el START repetido es opcional («the repeat start
  condition is allowed if necessary»). La librería usa siempre Sr, que es
  lo que hace `i2c_xfer`.
- **PEC**: no existe. Un byte de más en una escritura se escribe en el
  registro siguiente (o en el mismo, sin autoincremento); en una lectura, lee
  el siguiente. No usar nunca PEC ni lecturas o escrituras más largas que el
  registro.
- Clock stretching: el datasheet no dice que lo haga (las notas 5 y 6 de p9
  son texto de la especificación I2C). No especificado.

### Puntero de registro y autoincremento

- El byte RA de cada transacción fija el registro (p13).
- **Autoincremento**: `RegMisc` (`0x1F`) b1. «0: ON. When several consecutive
  data are read/written, register address is incremented. 1: OFF. ...
  register address is kept fixed.» (p29). De reset: **encendido**. Vale para
  escrituras (p13) y lecturas (p14).
- Con el autoincremento apagado, una escritura de N bytes escribe N veces el
  mismo registro, y una lectura de N bytes lee N veces el mismo (que, si es
  `RegData`, lo borra).
- Qué pasa al autoincrementar sobre el hueco `0x6B`–`0x7C`, o al pasar de
  `0x7F`: no especificado. *Recomendación*: no cruzar huecos.
- Dónde queda el puntero al terminar una transacción, y su valor después de
  un POR o un reset: no especificado.
- **El protocolo depende de un registro escribible.** Cualquiera (el
  firmware, una herramienta) puede apagar el autoincremento, y una lectura de
  2 bytes cambia de significado. *Recomendación*: la librería usa **solo
  transacciones de un byte de dato**, que significan lo mismo con
  cualquier valor de `RegMisc` b1.

### Lectura suelta (sin byte de registro)

El datasheet describe solo la lectura con RA (figura 9). **Una lectura sin
byte de registro (receive byte, como `i2cdetect -r`) no está descrita**: no
especificado qué devuelve. *Deducción*: si el chip devuelve el registro al
que quedó apuntando, una lectura suelta después de que alguien leyó
`RegDataA` lee `RegDataA` otra vez y **borra `RegInterruptSourceA`**; después
de leer `RegKeyData2`, borra el dato de teclado. El firmware y una
herramienta en el mismo bus son, para esto, dos maestros. Es la razón por la
que el escaneo del proyecto no hace lecturas sueltas en `0x3E`/`0x3F`: la
decisión es correcta aunque el datasheet no lo diga (I2).

### Pares A/B (registros de 16 bits)

Cada función por línea tiene **dos registros de 8 bits**: el del banco B y,
en la dirección siguiente, el del banco A (`0x00` B, `0x01` A, …, `0x10`
`RegDataB`, `0x11` `RegDataA`; tabla 10, p26). Casi siempre el B queda en
una dirección par, pero no en todos: `RegDebounceEnableB`/`A` están en
`0x23`/`0x24` y `RegHighInputB`/`A` en `0x69`/`0x6A`. Lo que vale siempre es
A = B + 1. El datasheet los llama
«8-bits registers» (p13) y no define ningún valor de 16 bits.

- Una lectura de 2 bytes desde la dirección par (con autoincremento) da
  primero B y después A. Si se arma un valor de 16 bits con el bit n = `IOn`,
  es `(B << 8) | A`: **el primer byte es el alto**, al revés de
  `i2c_read_word`/`i2c_write_word`, que arman la palabra LSB primero
  (`bus/i2c/include/i2c.h`). Con `i2c_read_word` sale `(A << 8) | B`.
- Una lectura o escritura de 2 bytes desde una dirección **impar** mezcla dos
  funciones (`0x0F` `RegDirA` + `0x10` `RegDataB`).
- **Simultaneidad**: si una lectura de 2 bytes muestrea los dos bancos al
  mismo tiempo, no especificado. En escritura, la figura 8 (p13) muestra la
  salida cambiando `t_PV` después del ACK del byte de dato: *deducción*, en
  una escritura de 2 bytes el banco B cambia un byte (unos 22 µs a 400 kHz)
  antes que el A. **Una escritura de 16 bits no es atómica en los pines.**
- Excepciones al par B/A:
  - Sensibilidad (`0x14`–`0x17`): **cuatro** registros, de `IO15`–`IO12` a
    `IO3`–`IO0`, dos bits por línea.
  - Traductor de nivel (`0x1C`, `0x1D`): dos registros, dos bits por **par**
    de líneas (`IOn` del A con `IOn+8` del B).
  - `RegKeyConfig1`/`2`, `RegKeyData1`/`2`: no son por banco.

### Velocidad y tiempos de bus

Tabla 5 (p9):

| Parámetro | Mín. | Máx. |
|---|---|---|
| `f_SCL` | — | 400 kHz |
| `t_HD;STA`, `t_SU;STA`, `t_HIGH`, `t_SU;STO` | 0,6 µs | — |
| `t_LOW`, `t_BUF` | 1,3 µs | — |
| `t_HD;DAT` | 0 | 0,9 µs |
| `t_SU;DAT` | 100 ns | — |
| `t_r`, `t_f` | 20 + 0,1·C_b ns | 300 ns |
| `C_b` | — | 400 pF |
| `t_SP` (spikes filtrados) | — | 50 ns |

- Nota 4 (p9): «A device must internally provide a hold time of at least
  300ns for the SDA signal».
- Frecuencia mínima: no especificada. El chip no tiene timeout de bus
  (*deducción*: no se menciona en ningún lado).
- Niveles de SDA/SCL referidos a VDDM (p8).

### Bus trabado y reset

**El chip puede dejar el bus trabado y no se recupera solo**: no tiene
timeout de SMBus (no especificado, coincide con `ideas.md` §5). Formas de
sacarlo, ninguna por software sobre el mismo bus:

| Medio | Qué hace | Fuente | Sirve con el bus trabado |
|---|---|---|---|
| POR (VDDM) | Reset completo. Comportamiento indefinido hasta `V_POR` (0,8 V típ.); listo después de `t_RESET` (2,5 ms máx.). Un apagón breve entre `V_DROPL` (0,2 V) y `V_DROPH` (VDDM − 1 V) **puede** resetear o no; por debajo de `V_DROPL`, resetea | p8, p12 (figura 6) | Sí, si la placa puede cortar VDDM |
| `NRESET` bajo ≥ `t_PULSE` (200 ns mín.) con `RegMisc` b2 = 0 (reset) | «Equivalent to POR» (p29). «Chip can be accessed normally again after NRESET rising edge.» (p12) | p8, p12, p29 | Sí, si `NRESET` va a un pin que la placa maneja |
| `NRESET` bajo con `RegMisc` b2 = 1 | «Reset PWM/Blink/Fade counters (not user programmed values)» (p29). Si reinicia la interfaz I2C: no especificado (*deducción*: no; ver D11) | p29 | Probablemente no |
| `RegReset` (`0x7D`): `0x12` y después `0x34` | «will reset the device (same as POR)» (p31); «reset all registers to their default values» (p12) | p12, p31 | **No**: necesita el bus |
| 9 pulsos de SCL del maestro | «Bus clear» de la especificación I2C (NXP UM10204), **no está en este datasheet** | — | Depende del adaptador |

- `NRESET` «must be connected to VDDM (or greater) either directly (if not
  used), or via a resistor» (p12). En la placa de referencia: no se sabe
  (P3).
- **`RegMisc` b2 cambia lo que hace `NRESET`**, y «This bit is can only be
  reset manually or by POR, not by NRESET.» (p29). Con b2 = 1, un `NRESET`
  ya no devuelve las líneas a entrada ni vuelve la configuración a su valor
  de reset: si el firmware o la placa cuentan con `NRESET` para dejar los
  pines en un estado seguro, ese bit lo anula.
- Si `RegReset` (equivalente a POR) borra también `RegMisc` b2: *deducción*,
  sí («same as POR»), pero el texto de b2 nombra solo «manually or by POR».
- Tiempo después de `RegReset` hasta que el chip vuelve a responder: no
  especificado. *Recomendación*: tratarlo como `t_RESET` (2,5 ms).
- Si durante `t_RESET` el chip da NACK o responde: no especificado.
- «a sharp rise in VDDM (> 1V/us) may induce a circuit reset» (p12).

### Tiempos

| Parámetro | Valor | Fuente |
|---|---|---|
| `t_PV`: salida válida después del ACK de la escritura de `RegData` | 425 ns máx. | p8, figura 8 (p13) |
| `t_IV`: `NINT` válido después del cambio de la entrada | 4 µs máx. | p8 |
| `t_IR`: `NINT` liberado después de borrar `RegInterruptSource` | 4 µs máx. | p8 |
| `t_RESET`: fin del reset de encendido | 2,5 ms máx. | p8 |
| `t_PULSE`: pulso de `NRESET` | 200 ns mín. | p8 |
| `f_OSC` interno | 1,3 / 2 / 2,6 MHz (mín./típ./máx.) | p9 |
| `f_OSC` externo por OSCIO (40–60 % de ciclo) | 2,6 MHz máx. | p9 |
| Tiempo de arranque del oscilador interno | no especificado | — |
| Tiempo después de `RegReset` | no especificado | — |
| Retardos del traductor de nivel | Solo en curvas (figura 12, p16) | p15–p16 |

Todos los tiempos que dependen de `f_OSC` (antirrebote, barrido de teclado,
LED) están dados a 2 MHz; con el oscilador interno (1,3 a 2,6 MHz) varían
entre −23 % y +54 % (*deducción*: escalan con 2 MHz/`f_OSC`; 2 / 2,6 =
0,77 y 2 / 1,3 = 1,54).

---

## 3. Tabla completa de registros

**110 registros de 8 bits**, todos los del mapa del SX1509B (tabla 10,
p26–p27), una fila por dirección: `0x00`–`0x68` (105), `0x69`–`0x6A` (2) y
`0x7D`–`0x7F` (3). Contados sobre la conversión y comparados fila por fila
con el PDF. De ellos, 41 son de E/S, interrupciones, reloj, antirrebote y
teclado (`0x00`–`0x28`), 64 son del driver de LED (`0x29`–`0x68`), 2 de
entrada alta, 1 de reset y 2 de prueba. No hay páginas. Huecos: `0x6B`–`0x7C`
y `0x80`–`0xFF`.

Columnas:

- **L/E**: el datasheet **no tiene columna de acceso** en ninguna tabla. Lo
  que va acá sale del texto de cada registro: `R/W` = configuración (se
  escribe y, *deducción*, se lee lo escrito); `R/W1C` = se lee, y escribir 1
  borra el bit; `R` = solo informa (*deducción*: no hay texto sobre
  escribirlo); `W` = `RegReset` («Always reads 0»); `—` = prueba, «not to be
  written». Ver D12.
- **Tam.**: 1 en todos.
- **Formato**: `Bits` = un bit por línea; `Par` = dos bits por línea o por
  par de líneas; `Campos` = campos distintos (sección 4); `Int` = intensidad
  del LED (0–255); `T` = tiempo codificado del LED, que depende de `ClkX`;
  `Clave` = dato del teclado; `Cmd` = comando.
- **Reset**: valor de la tabla 10 («Default»).
- **Efectos**:
  - `PIN`: escribirlo puede cambiar **el nivel o el estado eléctrico** de una
    línea de E/S, en el momento.
  - `PIN*`: lo cambia solo si la línea ya tiene el driver de LED, el teclado
    o el traductor encendidos.
  - `IN`: cambia solo cómo se lee una entrada (umbral, buffer, filtro): no
    mueve el pin, pero cambia lo que leen `RegData` y las interrupciones.
  - `NINT`: puede bajar o soltar el pin `NINT`.
  - `LEE-BORRA`: **leerlo borra estado** y suelta `NINT`.
  - `W1C`: escribir 1 en un bit lo borra.
  - `BORRA-EV`: escribirlo borra bits de `RegEventStatus` (cambio de
    sensibilidad, p29).
  - `OSC`: arranca o detiene `f_OSC` o `ClkX`.
  - `OSCIO`: cambia lo que hace el pin OSCIO (entrada o salida).
  - `PROTO`: cambia el protocolo I2C o lo que hace `NRESET`.
  - `RESET`: resetea el chip.
  - `VIVO`: cambia solo (pines, eventos, teclado).
  - `LED`, `KEY`: parámetro del driver de LED o del teclado.
  - `RSV`: tiene bits sin uso o reservados.
  - `TEST`: «not to be written».
- **Ref**: `mapa/detalle`: página de la tabla 10 (p26–p27) y de la tabla 11
  (p28–p31).

| Dir. | Nombre | L/E | Tam. | Formato | Reset | Efectos | Ref |
|---|---|---|---|---|---|---|---|
| `0x00` | RegInputDisableB | R/W | 1 | Bits | `0x00` | IN (1 = buffer de entrada apagado) | 26/28 |
| `0x01` | RegInputDisableA | R/W | 1 | Bits | `0x00` | IN | 26/28 |
| `0x02` | RegLongSlewB | R/W | 1 | Bits | `0x00` | PIN (flancos de las salidas; D5) | 26/28 |
| `0x03` | RegLongSlewA | R/W | 1 | Bits | `0x00` | PIN (flancos) | 26/28 |
| `0x04` | RegLowDriveB | R/W | 1 | Bits | `0x00` | PIN (`IOL` a la mitad; de `IOH` no dice nada) | 26/28 |
| `0x05` | RegLowDriveA | R/W | 1 | Bits | `0x00` | PIN (`IOL` a la mitad) | 26/28 |
| `0x06` | RegPullUpB | R/W | 1 | Bits | `0x00` | PIN (nivel de una línea sin manejar) | 26/28 |
| `0x07` | RegPullUpA | R/W | 1 | Bits | `0x00` | PIN | 26/28 |
| `0x08` | RegPullDownB | R/W | 1 | Bits | `0x00` | PIN | 26/28 |
| `0x09` | RegPullDownA | R/W | 1 | Bits | `0x00` | PIN | 26/28 |
| `0x0A` | RegOpenDrainB | R/W | 1 | Bits | `0x00` | PIN (push-pull ↔ drenador abierto en salidas) | 26/28 |
| `0x0B` | RegOpenDrainA | R/W | 1 | Bits | `0x00` | PIN | 26/28 |
| `0x0C` | RegPolarityB | R/W | 1 | Bits | `0x00` | PIN (**invierte una salida**); cambia lo que se lee | 26/28 |
| `0x0D` | RegPolarityA | R/W | 1 | Bits | `0x00` | PIN; cambia lo que se lee | 26/28 |
| `0x0E` | RegDirB | R/W | 1 | Bits | `0xFF` (todas entradas) | PIN (**0 = salida**: empieza a manejar el pin) | 26/28 |
| `0x0F` | RegDirA | R/W | 1 | Bits | `0xFF` | PIN | 26/28 |
| `0x10` | RegDataB | R/W | 1 | Bits | `0xFF`* | PIN (escribe el latch de salida); **lee los pines**, no el latch; VIVO; **LEE-BORRA** (`RegInterruptSourceB`, si `RegMisc` b0 = 0); NINT | 26/28 |
| `0x11` | RegDataA | R/W | 1 | Bits | `0xFF`* | PIN; lee los pines; VIVO; **LEE-BORRA** (`RegInterruptSourceA`); NINT | 26/28 |
| `0x12` | RegInterruptMaskB | R/W | 1 | Bits | `0xFF` (todo enmascarado) | NINT (0 = la línea interrumpe) | 26/28 |
| `0x13` | RegInterruptMaskA | R/W | 1 | Bits | `0xFF` | NINT | 26/28 |
| `0x14` | RegSenseHighB | R/W | 1 | Par (`IO15`–`IO12`) | `0x00` | NINT; BORRA-EV | 26/28 |
| `0x15` | RegSenseLowB | R/W | 1 | Par (`IO11`–`IO8`) | `0x00` | NINT; BORRA-EV | 26/28 |
| `0x16` | RegSenseHighA | R/W | 1 | Par (`IO7`–`IO4`) | `0x00` | NINT; BORRA-EV | 26/28 |
| `0x17` | RegSenseLowA | R/W | 1 | Par (`IO3`–`IO0`) | `0x00` | NINT; BORRA-EV | 26/28–29 |
| `0x18` | RegInterruptSourceB | R/W1C | 1 | Bits | `0x00` | VIVO; W1C (también borra `RegEventStatusB`); NINT (sube cuando A y B quedan en 0, D8) | 26/29 |
| `0x19` | RegInterruptSourceA | R/W1C | 1 | Bits | `0x00` | VIVO; W1C; NINT | 26/29 |
| `0x1A` | RegEventStatusB | R/W1C | 1 | Bits | `0x00` | VIVO; W1C (también borra `RegInterruptSourceB` «if relevant»); NINT | 26/29 |
| `0x1B` | RegEventStatusA | R/W1C | 1 | Bits | `0x00` | VIVO; W1C; NINT | 26/29 |
| `0x1C` | RegLevelShifter1 | R/W | 1 | Par (pares `IO7`/`IO15`–`IO4`/`IO12`) | `0x00` | PIN (una línea pasa a copiar a la otra); `11` reservado | 26/29 |
| `0x1D` | RegLevelShifter2 | R/W | 1 | Par (pares `IO3`/`IO11`–`IO0`/`IO8`) | `0x00` | PIN; `11` reservado | 26/29 |
| `0x1E` | RegClock | R/W | 1 | Campos | `0x00` (oscilador apagado, OSCIO entrada) | OSC; OSCIO (puede volverlo salida o GPO); PIN* (arrancar el reloj arranca LED y teclado ya configurados); RSV b7 | 26/29 |
| `0x1F` | RegMisc | R/W | 1 | Campos | `0x00` | OSC (`ClkX`); LED (lineal/log); **PROTO** (autoincremento, función de `NRESET`); cambia si leer `RegData` borra | 26/29 |
| `0x20` | RegLEDDriverEnableB | R/W | 1 | Bits | `0x00` | PIN* (la salida pasa a PWM si `ClkX` corre) | 26/29 |
| `0x21` | RegLEDDriverEnableA | R/W | 1 | Bits | `0x00` | PIN* | 26/30 |
| `0x22` | RegDebounceConfig | R/W | 1 | Campos | `0x00` (0,5 ms) | IN; RSV b[7:3] | 26/30 |
| `0x23` | RegDebounceEnableB | R/W | 1 | Bits | `0x00` | IN | 26/30 |
| `0x24` | RegDebounceEnableA | R/W | 1 | Bits | `0x00` | IN | 26/30 |
| `0x25` | RegKeyConfig1 | R/W | 1 | Campos | `0x00` | KEY (auto sleep, tiempo por fila); RSV b7, b3 | 26/30 |
| `0x26` | RegKeyConfig2 | R/W | 1 | Campos | `0x00` (teclado apagado) | KEY; **PIN** (enciende el barrido: maneja `IO0`… como filas); NINT; RSV b[7:6] | 26/30 |
| `0x27` | RegKeyData1 | R | 1 | Clave (columna) | `0xFF` | VIVO; se borra al leer `RegKeyData2` | 26/30 |
| `0x28` | RegKeyData2 | R | 1 | Clave (fila) | `0xFF` | VIVO; **LEE-BORRA** (borra `RegKeyData1` y `RegKeyData2`, suelta `NINT`, sigue el barrido) | 26/30 |
| `0x29` | RegTOn0 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/30 |
| `0x2A` | RegIOn0 | R/W | 1 | Int | `0xFF` | LED; PIN* | 26/30 |
| `0x2B` | RegOff0 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 26/31 |
| `0x2C` | RegTOn1 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/30 |
| `0x2D` | RegIOn1 | R/W | 1 | Int | `0xFF` | LED; PIN* | 26/30 |
| `0x2E` | RegOff1 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 26/31 |
| `0x2F` | RegTOn2 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/30 |
| `0x30` | RegIOn2 | R/W | 1 | Int | `0xFF` | LED; PIN* | 26/30 |
| `0x31` | RegOff2 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 26/31 |
| `0x32` | RegTOn3 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/30 |
| `0x33` | RegIOn3 | R/W | 1 | Int | `0xFF` | LED; PIN* | 26/30 |
| `0x34` | RegOff3 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 26/31 |
| `0x35` | RegTOn4 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/30 |
| `0x36` | RegIOn4 | R/W | 1 | Int | `0xFF` | LED; PIN* | 26/30 |
| `0x37` | RegOff4 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 26/31 |
| `0x38` | RegTRise4 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 26/31 |
| `0x39` | RegTFall4 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x3A` | RegTOn5 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x3B` | RegIOn5 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x3C` | RegOff5 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x3D` | RegTRise5 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x3E` | RegTFall5 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x3F` | RegTOn6 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x40` | RegIOn6 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x41` | RegOff6 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x42` | RegTRise6 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x43` | RegTFall6 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x44` | RegTOn7 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x45` | RegIOn7 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x46` | RegOff7 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x47` | RegTRise7 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x48` | RegTFall7 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x49` | RegTOn8 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x4A` | RegIOn8 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x4B` | RegOff8 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x4C` | RegTOn9 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x4D` | RegIOn9 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x4E` | RegOff9 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x4F` | RegTOn10 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x50` | RegIOn10 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x51` | RegOff10 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x52` | RegTOn11 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x53` | RegIOn11 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x54` | RegOff11 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x55` | RegTOn12 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x56` | RegIOn12 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x57` | RegOff12 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x58` | RegTRise12 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x59` | RegTFall12 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x5A` | RegTOn13 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x5B` | RegIOn13 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x5C` | RegOff13 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x5D` | RegTRise13 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x5E` | RegTFall13 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x5F` | RegTOn14 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x60` | RegIOn14 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x61` | RegOff14 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x62` | RegTRise14 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x63` | RegTFall14 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x64` | RegTOn15 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/30 |
| `0x65` | RegIOn15 | R/W | 1 | Int | `0xFF` | LED; PIN* | 27/30 |
| `0x66` | RegOff15 | R/W | 1 | Campos (T + Int) | `0x00` | LED; PIN* | 27/31 |
| `0x67` | RegTRise15 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x68` | RegTFall15 | R/W | 1 | T | `0x00` | LED; PIN*; RSV b[7:5] | 27/31 |
| `0x69` | RegHighInputB | R/W | 1 | Bits | `0x00` | IN (VIH máx. 5,5 V; sube VCCx mín. a 1,65 V) | 27/31 |
| `0x6A` | RegHighInputA | R/W | 1 | Bits | `0x00` | IN | 27/31 |
| `0x7D` | RegReset | W | 1 | Cmd | `0x00` («Always reads 0») | **RESET** con `0x12` y después `0x34` | 27/31 |
| `0x7E` | RegTest1 | — | 1 | — | `0x00` | **TEST**: «not to be written»; sin descripción | 27/— |
| `0x7F` | RegTest2 | — | 1 | — | `0x00` | **TEST** | 27/— |

\* «Bits set as output take "1" as default value.» (nota de la tabla 10,
p27). `0xFF` es el valor del latch de salida; **leer `RegData` da el nivel de
los pines** («Read: Data seen at the IOs, independent of the direction
configured», p28), así que después de un reset se lee lo que tengan los pines,
no `0xFF`.

Notas:

- **El chip no tiene ningún registro que devuelva el latch de salida.**
  `RegData` se escribe en el latch y se lee de los pines. Consecuencias en la
  sección 6.
- Lo que el datasheet **no** dice para ningún registro: qué pasa al escribir
  un bit «Unused» o «Reserved», al escribir `RegKeyData1`/`2`, al escribir en
  `RegTest1`/`2` (solo que no se haga), ni al leer o escribir fuera del mapa.
  *Recomendación*: la capa de registros escribe los bits sin uso en 0 (su
  valor de reset en todos los registros).
- Los registros de LED de una línea **existen siempre** (no hay huecos por
  línea sin función): las líneas `IO0`–`IO3` y `IO8`–`IO11` tienen `TOn`,
  `IOn` y `Off`; `IO4`–`IO7` y `IO12`–`IO15` además `TRise` y `TFall`
  (sección 4).
- El SX1508B pone en `0x00` otro registro (`RegInputDisable`, un solo banco,
  p22): un driver que confunda los dos modelos escribe registros equivocados
  desde `0x00`.

---

## 4. Registros de bits

### Mapeo entre bit y línea

| Registros (un bit por línea) | Bit n del registro `…B` | Bit n del registro `…A` |
|---|---|---|
| `RegInputDisable`, `RegLongSlew`, `RegLowDrive`, `RegPullUp`, `RegPullDown`, `RegOpenDrain`, `RegPolarity`, `RegDir`, `RegData`, `RegInterruptMask`, `RegInterruptSource`, `RegEventStatus`, `RegLEDDriverEnable`, `RegDebounceEnable`, `RegHighInput` | `IO(8+n)` | `IOn` |

Fuente: los títulos «I/O[15-8] (Bank B)» e «I/O[7-0] (Bank A)» (tabla 10,
p26). Que dentro del banco B el bit 0 sea `IO8` y el 7 `IO15` no está dicho
con esas palabras; lo confirman `RegSenseHighB` («Edge sensitivity of
RegData[15]» en b[7:6], p28) y el ejemplo de `RegKeyData1` («11011111 =>
IO13», b5 = `IO13`, p30).

Tabla por línea, para la librería (*deducción* de las tablas 10 y 11):

| Línea | Banco | Bit | `RegData`, `RegDir`, … | Sensibilidad (registro, bits) | Traductor (registro, bits, par) | LED (`TOn`/`IOn`/`Off`/`TRise`/`TFall`) |
|---|---|---|---|---|---|---|
| `IO0` | A | 0 | impar (`0x11`, …) | `0x17` b[1:0] | `0x1D` b[1:0], con `IO8` | `0x29`/`0x2A`/`0x2B`/—/— |
| `IO1` | A | 1 | impar | `0x17` b[3:2] | `0x1D` b[3:2], con `IO9` | `0x2C`/`0x2D`/`0x2E`/—/— |
| `IO2` | A | 2 | impar | `0x17` b[5:4] | `0x1D` b[5:4], con `IO10` | `0x2F`/`0x30`/`0x31`/—/— |
| `IO3` | A | 3 | impar | `0x17` b[7:6] | `0x1D` b[7:6], con `IO11` | `0x32`/`0x33`/`0x34`/—/— |
| `IO4` | A | 4 | impar | `0x16` b[1:0] | `0x1C` b[1:0], con `IO12` | `0x35`/`0x36`/`0x37`/`0x38`/`0x39` |
| `IO5` | A | 5 | impar | `0x16` b[3:2] | `0x1C` b[3:2], con `IO13` | `0x3A`/`0x3B`/`0x3C`/`0x3D`/`0x3E` |
| `IO6` | A | 6 | impar | `0x16` b[5:4] | `0x1C` b[5:4], con `IO14` | `0x3F`/`0x40`/`0x41`/`0x42`/`0x43` |
| `IO7` | A | 7 | impar | `0x16` b[7:6] | `0x1C` b[7:6], con `IO15` | `0x44`/`0x45`/`0x46`/`0x47`/`0x48` |
| `IO8` | B | 0 | par (`0x10`, …) | `0x15` b[1:0] | `0x1D` b[1:0], con `IO0` | `0x49`/`0x4A`/`0x4B`/—/— |
| `IO9` | B | 1 | par | `0x15` b[3:2] | `0x1D` b[3:2], con `IO1` | `0x4C`/`0x4D`/`0x4E`/—/— |
| `IO10` | B | 2 | par | `0x15` b[5:4] | `0x1D` b[5:4], con `IO2` | `0x4F`/`0x50`/`0x51`/—/— |
| `IO11` | B | 3 | par | `0x15` b[7:6] | `0x1D` b[7:6], con `IO3` | `0x52`/`0x53`/`0x54`/—/— |
| `IO12` | B | 4 | par | `0x14` b[1:0] | `0x1C` b[1:0], con `IO4` | `0x55`/`0x56`/`0x57`/`0x58`/`0x59` |
| `IO13` | B | 5 | par | `0x14` b[3:2] | `0x1C` b[3:2], con `IO5` | `0x5A`/`0x5B`/`0x5C`/`0x5D`/`0x5E` |
| `IO14` | B | 6 | par | `0x14` b[5:4] | `0x1C` b[5:4], con `IO6` | `0x5F`/`0x60`/`0x61`/`0x62`/`0x63` |
| `IO15` | B | 7 | par | `0x14` b[7:6] | `0x1C` b[7:6], con `IO7` | `0x64`/`0x65`/`0x66`/`0x67`/`0x68` |

Fórmulas (*deducción*): para la línea `n`, registro de un bit por línea =
dirección del B + (`n` < 8 ? 1 : 0), bit = `n` % 8; sensibilidad =
`0x17 − n/4`, bits `2·(n%4)+1 : 2·(n%4)`.

Funciones del driver de LED por línea (tabla 3, p6; tabla 2, p5): todas
tienen PWM y parpadeo; `IO4`–`IO7` y `IO12`–`IO15` además fundido
(«Breathe»). Teclado: filas = `IO0`–`IO7`, columnas = `IO8`–`IO15` (tabla 3,
p6; `RegKeyConfig2`, p30).

### Registros de un bit por línea

| Registro | 0 | 1 | Notas | Página |
|---|---|---|---|---|
| `RegInputDisable` | Buffer de entrada encendido | Apagado («input actually not being used or LED connection») | Qué se lee en `RegData` y si hay eventos con el buffer apagado: no especificado | p28 |
| `RegLongSlew` | «Increased slew rate is disabled» | «enabled» | Solo salidas. Qué quiere decir (flancos más lentos o más rápidos): D5 | p28 |
| `RegLowDrive` | Corriente normal | «Reduced drive ... IOL specifications are divided by 2» | Solo salidas. Qué pasa con `IOH`: no especificado | p28 |
| `RegPullUp` | Sin pull-up | Pull-up | R_PULL = 42 kΩ típ. (sin mín./máx., D4) | p9, p28 |
| `RegPullDown` | Sin pull-down | Pull-down | Pull-up y pull-down a la vez: no especificado | p28 |
| `RegOpenDrain` | Push-pull | Drenador abierto | Solo salidas | p28 |
| `RegPolarity` | `RegData[x] = IO[x]` | `RegData[x] = !IO[x]` | «for both input and output configured IOs» | p28 |
| `RegDir` | **Salida** | Entrada (reset) | | p28 |
| `RegData` | Escritura: nivel de salida | Lectura: nivel de los pines | «independent of the direction configured» | p28 |
| `RegInterruptMask` | La línea interrumpe | No interrumpe (reset) | «[input-configured] IO» | p28 |
| `RegInterruptSource` | Sin interrupción | Interrupción de esta línea | W1C; `NINT` sube cuando todos los bits están en 0 | p29 |
| `RegEventStatus` | Sin evento | Hubo un flanco según `RegSense` | «Event status of all IOs» (también enmascaradas, *deducción*); W1C; se borra solo al cambiar la sensibilidad | p29 |
| `RegLEDDriverEnable` | Driver de LED apagado | Encendido | «[output-configured] IO» | p29–p30 |
| `RegDebounceEnable` | Sin antirrebote | Con antirrebote | «[input-configured] IO» | p30 |
| `RegHighInput` | VIH máx. 3,6 V, VCCx mín. 1,2 V | VIH máx. 5,5 V, VCCx mín. 1,65 V | «[input-configured] IO» | p31 |

### `RegSenseHighB`/`LowB`/`HighA`/`LowA` (`0x14`–`0x17`, p28–p29). Reset `0x00`

Dos bits por línea («Edge sensitivity of RegData[15]», «…[14]», etc., uno por
línea): `00` ninguno, `01`
subida, `10` bajada, `11` los dos. La sensibilidad es sobre `RegData`, es
decir **después de la polaridad** (*deducción*: con `RegPolarity` = 1,
«subida» es una bajada del pin).

| Registro | b[7:6] | b[5:4] | b[3:2] | b[1:0] |
|---|---|---|---|---|
| `0x14` RegSenseHighB | `IO15` | `IO14` | `IO13` | `IO12` |
| `0x15` RegSenseLowB | `IO11` | `IO10` | `IO9` | `IO8` |
| `0x16` RegSenseHighA | `IO7` | `IO6` | `IO5` | `IO4` |
| `0x17` RegSenseLowA | `IO3` | `IO2` | `IO1` | `IO0` |

### `RegLevelShifter1`/`2` (`0x1C`, `0x1D`, p29). Reset `0x00`

Dos bits por par: `00` apagado, `01` A→B, `10` B→A, `11` «Reserved».

| Registro | b[7:6] | b[5:4] | b[3:2] | b[1:0] |
|---|---|---|---|---|
| `0x1C` RegLevelShifter1 | `IO7`/`IO15` | `IO6`/`IO14` | `IO5`/`IO13` | `IO4`/`IO12` |
| `0x1D` RegLevelShifter2 | `IO3`/`IO11` | `IO2`/`IO10` | `IO1`/`IO9` | `IO0`/`IO8` |

### `RegClock` (`0x1E`, p29). Reset `0x00`

| Bits | Campo | Valores | Reset |
|---|---|---|---|
| b7 | Unused | — | 0 |
| b[6:5] | Fuente de `f_OSC` | `00` apagado («LED driver, keypad engine and debounce features are disabled»); `01` reloj externo por OSCIN; `10` oscilador interno de 2 MHz; `11` reservado | `00` |
| b4 | Función de OSCIO | 0 = entrada (OSCIN); 1 = salida (OSCOUT) | 0 |
| b[3:0] | Salida OSCOUT | `0x0`: «0Hz, permanent "0" logical level (GPO)»; `0xF`: «permanent "1" logical level (GPO)»; otro: `f_OSCOUT = f_OSC / 2^(RegClock[3:0] − 1)` | `0x0` |

*Deducción*: con b4 = 0, b[3:0] no tiene efecto. Con b4 = 1 y b[3:0] = 1 a
14, OSCOUT va de `f_OSC` (2 MHz) a `f_OSC`/8192 (244 Hz a 2 MHz).

### `RegMisc` (`0x1F`, p29). Reset `0x00`

| Bits | Campo | Valores | Reset |
|---|---|---|---|
| b7 | Modo del LED, banco B (`IO15`–`IO12`, con fundido) | 0 lineal, 1 logarítmico | 0 |
| b[6:4] | Reloj del driver de LED `ClkX`, común a todas las líneas | 0: apagado, «LED driver functionality is disabled for all IOs»; otro: `ClkX = f_OSC / 2^(RegMisc[6:4] − 1)` (1 → 2 MHz … 7 → 31,25 kHz a 2 MHz) | `000` |
| b3 | Modo del LED, banco A (`IO7`–`IO4`) | 0 lineal, 1 logarítmico | 0 |
| b2 | Función de `NRESET` | 0 = «Equivalent to POR»; 1 = «Reset PWM/Blink/Fade counters (not user programmed values)». «can only be reset manually or by POR, not by NRESET» | 0 |
| b1 | Autoincremento del registro | 0 = encendido; 1 = apagado (registro fijo) | 0 |
| b0 | Autoclear de `NINT` al leer `RegData` | 0 = encendido: «RegInterruptSourceA/B is also automatically cleared when RegDataA/B is read»; 1 = apagado: hay que borrar a mano | 0 |

### `RegDebounceConfig` (`0x22`, p30). Reset `0x00`

b[7:3] Unused. b[2:0] tiempo de antirrebote, común a todas las líneas:
`000` 0,5 ms, `001` 1 ms, `010` 2 ms, `011` 4 ms, `100` 8 ms, `101` 16 ms,
`110` 32 ms, `111` 64 ms, cada uno «x 2MHz/fOSC».

### `RegKeyConfig1` (`0x25`, p30). Reset `0x00`

| Bits | Campo | Valores |
|---|---|---|
| b7 | Reserved | — |
| b[6:4] | Auto Sleep («no key press within this time will set keypad engine to sleep») | `000` apagado; `001` 128 ms, `010` 256 ms, `011` 512 ms, `100` 1 s, `101` 2 s, `110` 4 s, `111` 8 s (× 2 MHz/`f_OSC`) |
| b3 | Unused | — |
| b[2:0] | Tiempo de barrido por fila («must be set above debounce time») | `000` 1 ms … `111` 128 ms, potencias de 2 (× 2 MHz/`f_OSC`) |

### `RegKeyConfig2` (`0x26`, p30). Reset `0x00`

| Bits | Campo | Valores |
|---|---|---|
| b[7:6] | Unused | — |
| b[5:3] | Filas (salidas) **y encendido del barrido** | `000` barrido apagado; `001` 2 filas `IO[0:1]`; … `111` 8 filas `IO[0:7]` (k filas para el código k − 1) |
| b[2:0] | Columnas (entradas) | `000` 1 columna `IO[8]`; … `111` 8 columnas `IO[8:15]` (k + 1 columnas para el código k) |

No hay configuración de una sola fila.

### `RegKeyData1`/`2` (`0x27`, `0x28`, p30). Reset `0xFF`

Activos en bajo. `RegKeyData1` = columna: «RegKeyData1=11011111 => IO13 has
generated NINT»; b n = `IO(8+n)`. `RegKeyData2` = fila: «RegKeyData2=11111110
=> IO0»; b n = `IOn`. Leer `RegKeyData2` borra los dos y `NINT`, y el barrido
sigue. *Deducción*: hay que leer primero `RegKeyData1` y después
`RegKeyData2`; al revés, la columna ya está borrada.

### Registros del driver de LED (p30–p31)

`ClkX` de `RegMisc` b[6:4], en Hz. Fórmulas textuales del datasheet:

| Registro | Bits | Valor |
|---|---|---|
| `RegTOnX` | b[7:5] Unused; b[4:0] | 0: «Infinite (Static mode, TOn directly controlled by RegData, Cf §4.8.2)»; 1–15: `TOnX = 64 · RegTOnX · (255/ClkX)`; 16–31: `TOnX = 512 · RegTOnX · (255/ClkX)` |
| `RegIOnX` | b[7:0] | Lineal: `IOnX = RegIOnX`; logarítmico (solo líneas con fundido): `IOnX = f(RegIOnX)` (tabla 7, p19–p20) |
| `RegOffX` | b[7:3] | 0: «Infinite (Single shot mode, TOff directly controlled by RegData, Cf §4.8.3)»; 1–15: `TOffX = 64 · RegOffX[7:3] · (255/ClkX)`; 16–31: `512 · …` |
| `RegOffX` | b[2:0] | Intensidad apagada: lineal `IOffX = 4 · RegOff[2:0]` (0 a 28); logarítmico `f(4 · RegOffX[2:0])` |
| `RegTRiseX` | b[7:5] Unused; b[4:0] | 0: sin fundido; 1–15: `TRiseX = (RegIOnX − 4·RegOffX[2:0]) · RegTRiseX · (255/ClkX)`; 16–31: `16 · (…) · RegTRiseX · (255/ClkX)` |
| `RegTFallX` | b[7:5] Unused; b[4:0] | Igual que `TRise`, para la bajada |

Valores de ejemplo con `ClkX` = 2 MHz (*deducción*, cuenta sobre las
fórmulas): `TOn` código 1 = 8,16 ms, 15 = 122 ms, 16 = 1,04 s, 31 = 2,02 s.
`TRise` con `IOn` = 255, `IOff` = 0: código 1 = 32,5 ms, 15 = 488 ms, 16 =
8,3 s, 31 = 16,1 s. El período del PWM: no especificado (*deducción*: 255
ciclos de `ClkX`, por el factor 255/ClkX; unos 7,8 kHz con `ClkX` = 2 MHz).
Resolución: «Intensity Control (256-step PWM)» (p1). Si el código 255 es
100 % (siempre encendido) o 255/256: no especificado.

### `RegReset` (`0x7D`, p31). Reset `0x00`

«Writing consecutively 0x12 and 0x34 will reset the device (same as POR).
Always reads 0.» Secuencia en la sección 6.4.

---

## 5. Funciones del chip

Para cada función: qué registros, y en qué orden. Las direcciones de los
registros de un bit por línea son las del banco que corresponda (sección 4).
Un «leer-modificar-escribir» toca solo el bit de la línea y conserva los
demás; en `RegData` eso tiene problemas propios (sección 6.2).

### E/S digital

**Estado de reset**: todas entradas (`RegDir` = `0xFF`), sin pull-up ni
pull-down, buffer de entrada encendido, push-pull configurado (sin efecto en
entradas), polaridad normal, latch de salida en 1 (tabla 10, p26–p27; «at
power-on configured as an input», tabla 2, p5). Es decir: **al encender y
después de cualquier reset, todas las líneas quedan en alta impedancia**, y
su nivel lo fija lo que haya afuera.

Entrada:

1. `RegDir` bit = 1 (ya lo es de reset).
2. Si hace falta: `RegPullUp` o `RegPullDown`; `RegPolarity`;
   `RegHighInput` si la entrada puede pasar de 3,6 V (con VCCx ≥ 1,65 V,
   p9 nota 8); `RegDebounceEnable` (necesita `f_OSC`).
3. `RegInputDisable` bit = 0 (ya lo es de reset).
4. Leer `RegData` del banco: **borra `RegInterruptSource` del banco** si
   `RegMisc` b0 = 0.

Salida push-pull (*recomendación* de orden, para no generar un pulso):

1. `RegData` bit = nivel deseado. **Si el chip guarda en el latch lo escrito
   en una línea que todavía es entrada: no especificado** («Write: Data to be
   output to the output-configured IOs», p28). Si no lo guarda, en el paso 3
   la línea sale con el valor que tenía el latch (1 de reset). Medirlo antes
   de usar esto en una línea real (M10).
2. `RegOpenDrain` bit = 0 (ya lo es de reset); `RegLowDrive`,
   `RegLongSlew` si hace falta.
3. `RegDir` bit = 0: desde acá el chip maneja el pin.

Salida de drenador abierto: igual, con `RegOpenDrain` bit = 1 en el paso 2
(y opcional `RegPullUp`). Un 1 en `RegData` suelta la línea; un 0 la tira a
GND.

Volver a entrada: `RegDir` bit = 1. La línea queda en alta impedancia (más
el pull que tenga).

Escribir una salida: `RegData` del banco. El datasheet no tiene registros
de «set» ni «clear» por bit: se escribe el banco entero. La capa funcional lo
hace sin leer antes, con el valor que arma la aplicación (sección 7).

Corriente: `IOL` 15 mA máx. (VCCx ≥ 2 V) u 8 mA (< 2 V); `IOH` 8 mA u 2 mA;
«No Total Sink Current Limit» (p1). `RegLowDrive` divide por 2 `IOL` («IOL
specifications are divided by 2», p28); de `IOH` no dice nada.

### Interrupciones

`NINT` es de drenador abierto, activo en bajo («Open Drain Active Low
Interrupt Output (NINT)», p1; la tabla 2 de p5 dice solo «Active low
interrupt output»), y necesita
pull-up externo (figura 19, p32, lo dibuja como opcional).

Configuración (§4.6, p16–p17):

1. La línea como entrada (`RegDir` = 1). `RegInterruptMask` es solo para
   «[input-configured] IO» (p28).
2. `RegSense…` de la línea: subida, bajada o los dos. **Cambiar la
   sensibilidad borra los bits de esa línea en `RegEventStatus`** (p29).
3. `RegInterruptMask` bit = 0.

*Recomendación* de orden: sensibilidad antes que máscara; y borrar
`RegInterruptSource` (escribiendo 1) justo después de desenmascarar, por si
quedó algo de antes. Si desenmascarar una línea con un evento ya registrado
en `RegEventStatus` baja `NINT`: no especificado.

Atención:

- `NINT` = (condición de las líneas) OR (condición del teclado): «NINT =
  "user defined condition occurred" OR "keypad engine condition occurred"»
  (p17).
- `t_IV` 4 µs máx. del flanco a `NINT` (p8).
- Leer qué línea fue: `RegInterruptSourceB` y `…A` (`0x18`, `0x19`). Leerlos
  no borra nada.
- `RegEventStatus` registra flancos de **todas** las líneas («Event status of
  all IOs», p29), también las enmascaradas (*deducción*).
- Si las interrupciones necesitan `f_OSC`: *deducción*, no (el datasheet
  dice que `f_OSC` lo necesitan «the LED driver, keypad engine and debounce
  features», p17). Con antirrebote encendido, sí, indirectamente.

Cómo se borran (p16, p29):

| Medio | Qué borra | Fuente |
|---|---|---|
| Escribir 1 en bits de `RegInterruptSourceB`/`A` | Esos bits de `RegInterruptSource` y de `RegEventStatus`. `NINT` sube cuando no queda ninguno | p29 |
| Escribir `0xFF` en `RegInterruptSource` | Todo (en el SX1509B, los dos registros: *deducción*, el texto de p16 es del SX1508B) | p16 |
| Escribir 1 en bits de `RegEventStatusB`/`A` | Esos bits de `RegEventStatus` y de `RegInterruptSource` «if relevant» | p29 |
| **Leer `RegDataB`/`A`** con `RegMisc` b0 = 0 (reset) | `RegInterruptSource` (¿del mismo banco o de los dos? ¿y `RegEventStatus`?: D8) | p16, p29 |
| Cambiar la sensibilidad de una línea | Sus bits de `RegEventStatus` (de `RegInterruptSource`: no especificado) | p29 |
| Leer `RegKeyData2` | La interrupción del teclado | p30 |

`t_IR` 4 µs máx. de borrar a que `NINT` suba (p8).

### Antirrebote

1. `RegClock` b[6:5] ≠ `00` (con el oscilador apagado, «debounce features
   are disabled», p29).
2. `RegDebounceConfig` b[2:0]: tiempo común a todas las líneas (0,5 a 64 ms
   × 2 MHz/`f_OSC`).
3. `RegDebounceEnable` bit = 1 en las entradas que hagan falta.

«the change of the input value is accepted only if the input value is
identical at two consecutive sampling times» (p14). Afecta lo que leen
`RegData` y las interrupciones (*deducción*).

### Traductor de nivel

Copia una línea de un banco a la del otro, sin el procesador (§4.5.3, p15):

1. `RegDir`: la línea de origen como entrada y la de destino como salida
   (*deducción*: el texto solo dice «RegLevelShifter (and RegDir)»).
2. `RegLevelShifter1`/`2`: `01` A→B o `10` B→A para el par. `11` reservado.
3. Opcional: `RegPolarity` («polarity inversion can also be combined with
   level shifting», p16), `RegHighInput` en el origen.

Ancho de pulso mínimo: `t_LevelShiftMin` = retardo de entrada + núcleo +
salida, solo en curvas (figura 12, p16). Si necesita `f_OSC`: *deducción*,
no (no figura entre lo que lo necesita, p17). Qué pasa en la línea de destino
si está configurada como entrada, o si se escribe su `RegData`: no
especificado.

### Reloj y oscilador

`RegClock` (`0x1E`, p17, p29):

- `f_OSC` lo necesitan el driver de LED, el teclado y el antirrebote (p17).
  De reset está **apagado** (consumo: 1 µA típ. apagado, 365 µA típ. con el
  interno, p7).
- Encender el interno: `RegClock` b[6:5] = `10`, conservando b4 y b[3:0]
  (leer-modificar-escribir). Si OSCIO no se usa, `0x40`.
- Reloj externo: b[6:5] = `01` con b4 = 0 (OSCIO entrada). Hasta 2,6 MHz,
  40–60 % de ciclo (p9).
- OSCIO como salida: b4 = 1 y b[3:0] el divisor, o `0x0`/`0xF` para usarlo
  como salida digital fija (GPO). Varios chips sincronizados comparten
  `f_OSC` por OSCIO (§4.8.6, p20): uno con OSCOUT y los otros con OSCIN.
- **Pasar OSCIO a salida cuando afuera hay otra salida (el OSCOUT de otro
  chip, un oscilador) es un cortocircuito entre dos salidas** (*deducción*).
  En la placa de referencia no se sabe a qué va OSCIO (P4).
- Tiempo de arranque del oscilador: no especificado.

### Driver de LED (PWM, parpadeo, fundido)

Tutorial del datasheet (§4.8.7, p20–p21), para la conexión típica (LED y
resistencia de VBAT a la línea, §6.2, p32):

1. `RegInputDisable` bit = 1.
2. `RegPullUp` bit = 0.
3. `RegOpenDrain` bit = 1.
4. `RegDir` bit = 0 — «by default RegData is set high => LED OFF».
5. `RegClock`: encender el oscilador.
6. `RegMisc`: `ClkX` (b[6:4] ≠ 0) y, si hace falta, el modo lineal o
   logarítmico del banco (b3, b7). Leer-modificar-escribir: `RegMisc` tiene
   también el autoincremento y la función de `NRESET`.
7. `RegLEDDriverEnable` bit = 1.
8. `RegTOn`, `RegIOn`, `RegOff`, `RegTRise`, `RegTFall` de la línea.
9. `RegData` bit = 0 → «LED driver started».

Modos (§4.8.2–§4.8.4, p18–p19):

| Modo | Condición | Qué hace |
|---|---|---|
| Estático | `TOn` = 0 | `RegData` = 0: intensidad `IOn`; = 1: `IOff`. Con fundido si la línea lo tiene y `TRise`/`TFall` ≠ 0 |
| Disparo único | `TOn` ≠ 0, `TOff` = 0 | Cada bajada de `RegData`: sube a `IOn`, queda `TOn`, baja a `IOff` y queda ahí |
| Parpadeo | `TOn` ≠ 0, `TOff` ≠ 0 | Mientras `RegData` = 0, ciclo `TRise`, `TOn`, `TFall`, `TOff`. Al volver `RegData` a 1, termina la rampa en curso y queda en la intensidad mínima: la figura 17 lo dice con «When RegData(X) is cleared, the LED will complete any current ramp, and then stay at minimum intensity», y señala con eso el tramo en que `RegData` **vuelve a 1** («cleared» se refiere a soltar el control activo en bajo, no a escribir 0) |

- Con `ClkX` apagado (reset), el driver no funciona aunque esté habilitado
  (p17, p29). Qué hace el pin en ese caso: no especificado.
- «for inverse polarity RegData control must be inverted (does not invert the
  polarity of the IO signal itself)» (p18). Es una ambigüedad: ver D14.
- Sincronizar varios chips: compartir `f_OSC` por OSCIO, unir los `NRESET`,
  `RegMisc` b2 = 1 en todos, y un pulso de `NRESET` resetea los contadores
  (§4.8.6, p20).

### Motor de teclado

El procedimiento del datasheet (§4.5.2, p14–p15) es para un teclado de 4×4
en el SX1508B. Traducido al SX1509B (*deducción*; filas en el banco A,
columnas en el banco B, tabla 3 p6 y `RegKeyConfig2` p30), para R filas y C
columnas:

1. `RegDirA`: filas como salidas (bits `IO0`… en 0); `RegOpenDrainA`: filas
   de drenador abierto (bits en 1); `RegDirB`: columnas como entradas;
   `RegPullUpB`: pull-up en las columnas.
2. `RegClock`: encender el oscilador (**el procedimiento del datasheet no lo
   dice**, pero con `f_OSC` apagado el teclado está deshabilitado, p29; D6).
3. `RegDebounceEnableB` en las columnas, `RegDebounceConfig`.
4. `RegKeyConfig1`: tiempo por fila **mayor que el antirrebote** («Make sure
   that scan interval is set to higher value than the debounce time», p14) y
   auto sleep.
5. `RegKeyConfig2`: filas (R − 1) y columnas (C − 1). **Esta escritura
   arranca el barrido**: las filas pasan a la secuencia «ZZZ0, ZZ0Z, Z0ZZ,
   0ZZZ» (p14) en un bucle infinito.
6. Con una tecla: `NINT` baja, el barrido se detiene, y la coordenada queda
   en `RegKeyData1` (columna) y `RegKeyData2` (fila), activas en bajo.
7. Leer `RegKeyData1` y después `RegKeyData2`: se borran, `NINT` sube y el
   barrido sigue con la fila siguiente. Una tecla apretada se repite
   («fast AAAAAA sequence is a long press», p15).

Atención: el teclado usa `NINT` además de las interrupciones de las líneas
(p17); y una escritura de `RegKeyConfig2` con `RegClock` apagado deja el
barrido armado: **empieza recién cuando alguien encienda el oscilador**
(*deducción*).

---

## 6. Registros y lecturas con efecto

### 6.1 Lecturas con efecto

| Lectura | Efecto | Fuente |
|---|---|---|
| `RegDataB` (`0x10`) | Con `RegMisc` b0 = 0 (reset): borra `RegInterruptSourceB` (quizás también el A, D8) y puede soltar `NINT` | p16, p29 |
| `RegDataA` (`0x11`) | Ídem, `RegInterruptSourceA` | p16, p29 |
| `RegKeyData2` (`0x28`) | Borra `RegKeyData1` y `RegKeyData2`, suelta `NINT` y **reanuda el barrido del teclado** | p30 |
| Lectura de varios bytes que incluya `0x10`, `0x11` o `0x28` | Los lee y los borra (por ejemplo, un volcado de `0x00` a `0x7F`, o 2 bytes desde `0x0F` o `0x27`) | p14, p29, p30 |
| Lectura de varios bytes con el autoincremento apagado | Lee N veces el mismo registro: si es `RegData`, lo borra igual | p29 |
| Lectura suelta (sin byte de registro) | No especificado; *deducción*: lee el registro apuntado, que puede ser uno de los de arriba | — |
| Cualquier transacción | Mueve el puntero interno (*deducción*): cambia lo que leería una lectura suelta de otro programa | p13 |

Nada más tiene efecto al leerse según el datasheet. `RegInterruptSource` y
`RegEventStatus` se pueden leer sin borrarlos.

### 6.2 Escrituras que cambian el nivel de un pin (las evidentes y las que no)

Las evidentes: `RegDir` (una entrada pasa a salida y empieza a manejar el
pin) y `RegData` (el nivel de una salida). Las que no lo son:

| Escritura | Por qué cambia un pin | Fuente |
|---|---|---|
| **Leer-modificar-escribir de `RegData`** para cambiar *una* línea | Se lee el **nivel de los pines**, no el latch (p28), y se escribe en el latch de **todas** las líneas del banco. Cambia otra salida cuando su pin no está en el nivel de su latch: una salida de drenador abierto en 1 que otro dispositivo tira a 0 (se lee 0, se escribe 0, y ahora el chip la tira a 0 de verdad); una salida sobrecargada o en corto; una línea con el driver de LED (se lee la forma de onda del PWM y se escribe un 0 o un 1 en su control de encendido); una línea con el buffer de entrada apagado (qué se lee: no especificado). **El caso más común**: en cada línea que es entrada, el leer-modificar-escribir copia al latch el nivel que tenía el pin en ese momento (si el chip guarda lo escrito en una entrada, D9); si después esa línea pasa a salida, sale con ese nivel, no con el de reset ni con lo último que se escribió a propósito. Además, **con `RegMisc` b0 = 0, la lectura borra las interrupciones del banco** | p28 («Write: Data to be output to the output-configured IOs», «Read: Data seen at the IOs, independent of the direction configured»), p29, *deducción* |
| `RegDir` = 0 | La línea sale con el valor que tenga el latch: el de reset (1), lo último escrito a propósito, o **el nivel que tenía el pin cuando alguien hizo un leer-modificar-escribir de `RegData` con la línea en entrada** (fila anterior). Si el chip guarda lo escrito con la línea en entrada: no especificado (D9, M10) | p27, p28 |
| `RegPolarity` | Con la línea como salida, **invierte el pin** en el momento («RegData[x] = !IO[x] (for both input and output configured IOs)») | p28 |
| `RegOpenDrain` | Una salida en 1 push-pull pasa a soltada (queda al nivel del pull) o al revés | p28 |
| `RegPullUp`, `RegPullDown` | Cambian el nivel de una línea que nadie maneja: una entrada, o una salida de drenador abierto en 1. Si esa línea va a un enable con resistencia débil o sin resistencia, se mueve | p28 |
| `RegLowDrive` | Con la mitad de corriente, una salida cargada puede bajar de nivel lógico | p28 |
| `RegLevelShifter1`/`2` | La línea de destino pasa a copiar a la de origen | p15, p29 |
| `RegLEDDriverEnable` | Con `ClkX` corriendo, la salida pasa a PWM/parpadeo según los registros de LED | p17 |
| `RegMisc` b[6:4] (`ClkX`) y `RegClock` b[6:5] (`f_OSC`) | **Arrancan lo que estaba configurado y quieto**: drivers de LED habilitados y barrido de teclado; apagarlos los congela (estado del pin: no especificado) | p17, p29 |
| Registros de LED (`0x29`–`0x68`) | Cambian la forma de onda de una línea con el driver habilitado. `IOff` ≠ 0 hace que «apagado» no sea 0 | p30–p31 |
| `RegKeyConfig2` b[5:3] ≠ 0 | Las líneas `IO0`… pasan a filas de barrido (0 o Z, en bucle) | p14, p30 |
| `RegClock` b4 y b[3:0] | **OSCIO** pasa a salida (reloj o nivel fijo) | p29 |
| `RegReset` (`0x12`, `0x34`) | Todo a reset: **todas las salidas pasan a alta impedancia**, sin pulls; LED y teclado apagados; OSCIO entrada | p12, p31 |
| `RegMisc` b2 | Cambia lo que hace un `NRESET` de la placa: con 1, el pulso ya no devuelve las líneas a entrada | p29 |
| Escrituras de varios bytes | Con el autoincremento encendido, el byte de más va al registro siguiente: 2 bytes a `RegDirA` (`0x0F`) escriben también `RegDataB` (`0x10`); 2 bytes a `RegReset` escriben `0x34` en `RegTest1`. Con el autoincremento apagado, se repite el mismo registro | p13, p29 |
| `RegTest1`/`2` | «not to be written»: efecto no especificado | p27 |

Escrituras que mueven `NINT` (otra salida del chip): `RegInterruptMask`,
`RegSense…` (borra eventos), `RegInterruptSource` y `RegEventStatus`
(escribir 1 suelta `NINT`), `RegKeyConfig2`, `RegReset`. `RegMisc` b0 no
lo mueve por sí solo: decide si una lectura posterior de `RegData` borra
(p29).

### 6.3 Escrituras que solo cambian cómo se lee una entrada

`RegInputDisable`, `RegHighInput`, `RegDebounceEnable`,
`RegDebounceConfig`, y `RegPolarity` en entradas. No mueven el pin, pero
cambian lo que leen `RegData` y las interrupciones. **Excepción**
(*sospecha*, D27): si la línea es el origen de un par del traductor de nivel,
cambian lo que copia la línea de destino, y entonces sí pueden mover un pin
(con `RegPolarity` seguro, p16). `RegHighInput` = 1 sube
el VCCx mínimo a 1,65 V (p31): con un banco a menos de 1,65 V, la entrada
queda fuera de especificación.

### 6.4 Reset por software

Secuencia: dos escrituras de un byte, **dos transacciones**:

1. Write byte `0x7D` ← `0x12`.
2. Write byte `0x7D` ← `0x34`.

- «Writing consecutively 0x12 and 0x34» (p12, p31). *Deducción*: tienen que
  ser dos transacciones de un byte: una sola escritura de 2 bytes con el
  autoincremento encendido escribiría `0x34` en `RegTest1` (`0x7E`). Con el
  autoincremento apagado, una escritura de 2 bytes funcionaría, pero la
  librería no debe depender de eso.
- Si otra transacción en medio (una lectura, una escritura a otro registro)
  rompe la secuencia, y si `0x12` sola deja algo «armado» indefinidamente
  (una escritura posterior de `0x34`, mucho después, resetea): no
  especificado. *Recomendación*: las dos escrituras bajo un solo `i2c_lock`,
  sin nada en medio.
- Qué deja: «same as POR» (p31), «reset all registers to their default
  values» (p12): todas las líneas entradas sin pull, latch en 1, interrupciones
  enmascaradas y borradas, oscilador apagado, LED y teclado apagados,
  autoincremento encendido, autoclear encendido, `RegMisc` b2 = 0
  (*deducción* por «same as POR», D10).
- Espera después: no especificada (sección 2).

### 6.5 Lo que una herramienta de depuración no debería hacer sin saberlo

- **Volcar todos los registros con una lectura secuencial**, o leer
  `0x10`, `0x11` o `0x28`: le borra las interrupciones y el dato de teclado
  al firmware, suelta `NINT` y reanuda el barrido.
- **Lecturas sueltas** sin fijar el registro.
- **Leer o escribir por palabra** (`i2c_read_word`/`i2c_write_word`): el
  orden es B primero, al revés de la palabra LSB primero; desde una dirección
  impar mezcla dos funciones; y depende del autoincremento.
- **Escribir más bytes que el registro**, o con PEC.
- **Leer-modificar-escribir de `RegData`** para «cambiar un solo bit»
  (sección 6.2).
- **`update_reg` sobre `RegInterruptSource` o `RegEventStatus`**: lee los
  bits en 1 y los vuelve a escribir en 1, y así **borra todas** las
  interrupciones pendientes, no solo las de la máscara.
- Escribir `RegDir`, `RegPolarity`, `RegOpenDrain`, los pulls o el traductor
  sin saber qué maneja cada línea en la placa (P1).
- Escribir `RegClock` (OSCIO, P4), `RegMisc` (protocolo, `NRESET`) o
  `RegKeyConfig2`.
- Escribir `0x12` en `RegReset` «para probar», o cualquier cosa en
  `RegTest1`/`2`.
- Asumir que lo que se lee de `RegData` es lo que se escribió.

---

## 7. Lo que la librería va a necesitar

Capa funcional mínima, para discutir. Todas con el bus tomado durante toda
la secuencia (`ideas.md` §3). «Transacción» = un `i2c_xfer`. Línea =
`0`…`15` (`IOn`); el banco y el bit salen de la sección 4.

**Regla de transporte** (*recomendación*): solo transacciones de **un byte de
dato** (`i2c_read_byte`, `i2c_write_byte`). Funcionan igual con el
autoincremento encendido o apagado, nunca arrastran a `RegData` o
`RegKeyData2`, y no necesitan leer `RegMisc`. El costo (dos transacciones en
vez de una para los dos bancos) es chico frente al riesgo.

**Decisión del proyecto: las funciones que escriben no leen antes.**
`docs/DESIGN.md` («Un `set_` valida sus argumentos y escribe; no consulta
antes el estado del chip»). Las escrituras de la capa funcional son **por
banco entero (8 líneas) o por las 16 líneas**, y el valor completo lo arma la
aplicación, que es la que sabe qué quiere en cada línea. Lo mismo para
dirección, pull-up, pull-down y drenador abierto. Leer una línea o las 16 sí
es una función (`read_`), con su advertencia: puede borrar interrupciones.
Quien quiera cambiar un solo bit de un registro de configuración tiene
`update_reg` en la capa de registros, que es explícitamente un
leer-modificar-escribir (con los riesgos de la sección 6.2 si es `RegData`).

| Función propuesta | Registros | Transacciones | Efecto y notas |
|---|---|---|---|
| `read_line(line, &level)` | `RegData` del banco | 1 read byte | **Borra `RegInterruptSource` del banco** si `RegMisc` b0 = 0 (D8). Da el nivel del pin (tras la polaridad), también si la línea es salida, no el latch |
| `read_lines(&value16)` | `RegDataB`, `RegDataA` | 2 read byte | Mismo efecto, en los dos bancos. `value16` = `(B << 8) \| A`, bit n = `IOn`. **No es una foto simultánea** de los 16 pines (dos lecturas separadas) |
| `set_bank(bank, value8)` | `RegData` del banco | 1 write byte | Escribe el latch de las 8 líneas. Sin lectura previa: no borra interrupciones ni copia niveles de pines al latch |
| `set_lines(value16)` | `RegDataB`, `RegDataA` | 2 write byte | Ídem, los dos bancos. B cambia antes que A (no es atómico en los pines, sección 2) |
| `get_direction(&out16)` | `RegDirB`, `RegDirA` | 2 read byte | Sin efecto. Bit en 1 = salida en la API o en 0 como el chip: a decidir; *recomendación*: bit en 1 = salida, para que coincida con «output» del nombre |
| `set_direction(out16)` (y por banco) | `RegDirB`, `RegDirA` | 2 write byte | Una línea que pasa a salida sale con el latch que haya (sección 6.2): la aplicación escribe antes `RegData` con `set_lines` |
| `get/set_pull_up(value16)`, `get/set_pull_down(value16)` (y por banco) | `RegPullUp…`, `RegPullDown…` | 2 por registro | Escriben el valor completo. Una línea con los dos en 1: no especificado (D19); *recomendación*: la capa funcional no ofrece una función que escriba los dos, y la aplicación cuida no dejarlos juntos |
| `get/set_open_drain(value16)` (y por banco) | `RegOpenDrain…` | 2 | |
| `soft_reset()` | `RegReset` | 2 write byte | Las dos bajo el mismo lock, nada en medio. Sin espera (la librería no duerme; la espera es de la aplicación) |

**Atomicidad.** El chip no tiene escrituras por bit. Con escrituras de banco
completo la capa funcional no hace ningún leer-modificar-escribir; lo que
tiene que ser atómico (con el bus tomado, que ya da el mutex recursivo de
`i2c`) son las secuencias de varias escrituras (`set_lines`, los `set_` de
16 líneas, `soft_reset`) y `update_reg` de la capa de registros. `ideas.md`
§1: el firmware y `board_debug` nunca corren a la vez, así que no hay otro
maestro mientras se respete eso.

**Cambiar una sola salida** queda resuelto por la decisión de arriba: la
aplicación lleva el valor de las 8 o 16 líneas y escribe el banco. Opciones
descartadas: leer-modificar-escribir sobre los pines dentro de un `set_`
(lee pines y no el latch, borra interrupciones, choca con `DESIGN.md`) y una
copia del latch en la instancia (no se puede sembrar sin efecto y queda vieja).

Si la aplicación usa `NINT`, conviene que ponga `RegMisc` b0 = 1 (autoclear
apagado) al configurar el chip: así `read_line`, `read_lines`, `update_reg`
de `RegData` y una herramienta no le roban interrupciones. Es una escritura
de la aplicación, no de `init`.

Cómo armar las transacciones con `i2c`:

- Leer un registro: `i2c_read_byte(bus, addr, reg, &v)`.
- Escribir: `i2c_write_byte(bus, addr, reg, v)`.
- Nunca `i2c_read_word`/`i2c_write_word`, `i2c_recv_byte`,
  `i2c_send_byte` ni `i2c_read_block`.

Lo que hace hoy el firmware con estos dos chips no está en `ideas.md` (P6).
Según `ideas.md` §9, la capa funcional sale del fragmento de
`examples/reference/` que reproduzca eso; la tabla de arriba es el mínimo
para discutir, y el resto queda en la capa de registros.

---

## 8. Cómo encaja en el contrato

Contra el contrato de `device/ltc297x/LEEME.md` sección 1 y
`test/contract.c`.

- **`CONTRACT`**: `bus i2c` y `registers`. Sin `values` (la tabla de niveles
  de `ideas.md` §3 no pone al SX1509B ahí, y no hay magnitudes físicas que lo
  pidan) ni `block`.
- **Instancia**: `magic`, `bus`, `addr`. Un solo modelo en las direcciones
  `0x3E`/`0x3F`/`0x70`/`0x71`; no hace falta `model`. Si se quisiera guardar
  algo leído en `init` (por ejemplo `RegMisc`), es informativo.
- **`init`**: solo lecturas, las de la sección 1. Identificación débil.
- **`page`** = 0 siempre; `pages` = 0 en todos los descriptores.

### Granularidad: 110 registros de 8 bits

*Propuesta*: **una entrada por registro de 8 bits, `size` = 1, `code` = la
dirección**, 110 entradas, con el nombre del datasheet (`RegDataB`) o su
forma de identificador (`REG_DATA_B`, como hace `max31730` con los suyos).
Razones:

- El datasheet los define como registros de 8 bits (p13) y no tiene valores
  de 16 bits.
- Una entrada de 16 bits necesita una lectura de 2 bytes, que **depende de
  `RegMisc` b1**: con el autoincremento apagado lee dos veces el banco B. Sería
  un registro cuyo protocolo depende de otro registro, cosa que el contrato
  no tiene.
- Una escritura de 16 bits **no es atómica en los pines** (sección 2), así
  que no gana nada.
- Una lectura de 16 bits de `RegData` borraría las interrupciones de los dos
  bancos: con entradas de 8 bits, la herramienta borra solo lo que lee.
- El valor de 16 bits (`(B << 8) | A`) es útil para la aplicación: va en la
  capa funcional (`read_lines`), hecho con dos lecturas de un byte.

### Flags

| Flag | Registros |
|---|---|
| `R` | Todos. `RegReset` lee 0, sin efecto. `RegTest1`/`2` también (leerlos no está prohibido; un volcado igual los saltea por `DANGER`, *recomendación*) |
| `W` | Todos los de configuración, `RegData`, `RegInterruptSource`, `RegEventStatus`, `RegReset` y `RegTest1`/`2` (estos con `DANGER`, abajo). No: `RegKeyData1`/`2` (*deducción*: solo informan) |
| `FMT_RAW` | Todos (sin nivel `values`) |
| `LIVE` | `RegDataB`/`A`, `RegInterruptSourceB`/`A`, `RegEventStatusB`/`A`, `RegKeyData1`/`2` |
| `READ_EFFECT` | `RegDataB`/`A` (aunque el efecto depende de `RegMisc` b0: el flag es fijo y va siempre) y `RegKeyData2`. **No** `RegKeyData1`: leerlo no cambia el estado del chip (p30). Leer `RegKeyData2` sin haber leído antes `RegKeyData1` pierde la columna: eso va en el comentario, no en un flag |
| `CLEARS` | `RegInterruptSourceB`/`A`, `RegEventStatusB`/`A` (escribir 1 borra), `RegSense…` (borra eventos), `RegReset`. Un `update_reg` sobre `RegInterruptSource` o `RegEventStatus` reescribe los unos leídos y **borra todo lo pendiente**, no solo lo de la máscara |
| `EFFECT` | Todo lo que tiene `PIN`, `PIN*`, `NINT`, `OSC`, `OSCIO`, `PROTO` o `RESET` en la sección 3, `RegHighInput` (cambia la tolerancia de la entrada) y `RegKeyConfig1` (con el motor de teclado encendido cambia el tiempo con que se manejan las filas). No: `RegInputDisable`, `RegDebounce…` (solo `IN`) |
| `DANGER` | `RegReset`, y `RegTest1`/`2` («not to be written», p27: los reservados del fabricante llevan `DANGER` por definición del contrato). Los registros que mueven un pin (`RegDir`, `RegData`, pulls, polaridad, drenador abierto, traductor de nivel, reloj, LED, teclado) llevan `EFFECT` y no `DANGER`, igual que la tensión de salida en las otras librerías: escribirlos es el uso normal del chip (decisión del proyecto) |
| `SEND`, `BLOCK`, `FMT_L11`, `FMT_L16`, `PAGE_ALL` | No (no es PMBus) |
| `FMT_SCALED`, `SIGNED`, `CONTEXT` | No (sin `values`). Si alguna vez hiciera falta convertir tiempos de LED, dependen de `ClkX` (`RegMisc`) y, `TRise`/`TFall`, de `RegIOn` y `RegOff`: serían `CONTEXT` con tres registros |
| `NVM`, `NVM_WRITE`, `SLOW` | No: nada no volátil, nada que deje el chip ocupado |

### Lo que no entra sin forzar

| Punto | Comentario |
|---|---|
| **Registros que se borran escribiendo 1** (`RegInterruptSource`, `RegEventStatus`) | Entran con `CLEARS`, sin flag propio. La única trampa es la de `update_reg` (tabla de flags) |
| **`RegData` asimétrico** | `write_reg` escribe el latch y `read_reg` lee los pines: no es el mismo dato. `update_reg` de `RegData` es un leer-modificar-escribir sobre los pines, con los riesgos de la sección 6.2. El contrato no lo puede expresar; va en el comentario del header y en `LEEME.md` |
| **`READ_EFFECT` condicional** | El efecto de leer `RegData` depende de `RegMisc` b0. El flag es fijo: va siempre |
| **Reset de dos escrituras** | Con la capa de registros son dos `write_reg` de `RegReset`; la herramienta tiene que hacerlos con el bus tomado. La capa funcional (`soft_reset`) lo resuelve |
| **Protocolo que depende de `RegMisc` b1** | Con `size` = 1 y transacciones de un byte, no afecta a la librería. Afecta a una herramienta que haga lecturas de varios bytes por su cuenta |
| **`init` sin identidad** | El contrato espera que `init` identifique y dé `-ENODEV`. Acá solo hay indicios (sección 1). No cambia el contrato |
| **Bits sin uso** | No van en el descriptor; `update_reg` usa la máscara del que llama |

Fuera de eso, el chip entra en el contrato tal cual: `init`, mapa de
registros, `page` = 0, `0` o `-errno`, `i2c_lock` para las secuencias.

---

## 9. Dudas y discrepancias

### 9.1 Ambigüedades y contradicciones del datasheet

Confirmadas en el PDF.

- **D1.** El texto general (§4, p12–p21) está escrito para el SX1508B:
  «RegData», «RegKeyConfig = 0x7D», «RegKeyData[7:4]», el ejemplo de la
  figura 8 (dirección `0100000` = `0x20` y registro `0x08`, que en el SX1509B
  es `RegPullDownB`). Al usarlo en el SX1509B hay que traducir nombres y
  direcciones.
- **D2.** `RegMisc` b2 remite a «§4.3.1 and §4.8.5» (p29); la sincronización
  de varios chips es §4.8.6.
- **D3.** Nombres que no coinciden con el mapa: «RegInputBufferDisable»
  (p32), «RegDebounce register» (p14), «RegPullup» (p14), y en los textos
  generales los nombres sin banco (`RegDir`, `RegData`) del SX1508B.
- **D4.** R_PULL: «Programmable pull-up/down resistors for IO[0-7]», 42 kΩ
  típ., sin mínimo ni máximo (p9). Para `IO8`–`IO15` del SX1509B: no
  especificado (probablemente copiado del SX1508B).
- **D5.** `RegLongSlew`: el nombre sugiere flancos largos (más lentos) y el
  texto dice «Enables increased slew rate» (p28). No queda claro si 1 hace
  los flancos más lentos o más rápidos. No hay tiempos de flanco en la tabla
  5.
- **D6.** El procedimiento de teclado (§4.5.2, p14) no enciende el
  oscilador, pero `RegClock` = `00` «LED driver, keypad engine and debounce
  features are disabled» (p29). Hace falta `RegClock`.
- **D7.** `RegKeyData1` «is automatically cleared when RegKeyData2 is read»
  (p30): qué valor queda («cleared» = `0xFF`, su reset, o `0x00`) no está
  dicho; tampoco qué pasa si se lee `RegKeyData2` sin haber leído
  `RegKeyData1`.
- **D8.** Autoclear: «RegInterruptSourceA/B is also automatically cleared
  when RegDataA/B is read» (p29). No dice si leer `RegDataA` borra solo
  `RegInterruptSourceA` o los dos, ni si borra también `RegEventStatus`
  (escribir `RegInterruptSource` sí lo borra). §4.6 (p16) habla de «reading
  RegData register», de un solo banco. Y `NINT` «goes back high» cuando
  «all bits are cleared» (p29): todos los de los dos registros
  (*deducción*).
- **D9.** `RegData`: el reset `1111 1111*` es el latch, pero lo que se lee
  son los pines. Si el chip guarda lo escrito en `RegData` para una línea que
  es entrada («Data to be output to the output-configured IOs», p28): no
  especificado. Decide si hay un pulso al pasar una línea a salida.
- **D10.** `RegReset`: «consecutively» no aclara si en una o en dos
  transacciones, ni si se permite otro acceso en medio. «same as POR» (p31)
  contra «reset all registers to their default values» (p12): si es igual a
  un POR completo (por ejemplo, si borra `RegMisc` b2, cuyo texto solo admite
  «manually or by POR»), queda implícito.
- **D11.** `NRESET` con `RegMisc` b2 = 1 resetea solo los contadores del LED;
  si resetea también la interfaz I2C (lo que haría falta para destrabar un
  bus): no especificado.
- **D12.** Ninguna tabla tiene columna de acceso (R, W, R/W). Los tipos de la
  sección 3 son *deducción* del texto. En particular, qué hace escribir
  `RegKeyData1`/`2` o un bit en 0 en `RegInterruptSource`/`RegEventStatus`
  (*deducción*: nada).
- **D13.** No hay forma de leer el latch de salida (sección 6.2).
- **D14.** Polaridad y LED: «for inverse polarity RegData control must be
  inverted (does not invert the polarity of the IO signal itself)» (p18).
  Es una ambigüedad más que una contradicción: p28 define la relación para
  la E/S digital («RegData[x] = !IO[x] (for both input and output configured
  IOs)»), y p18 dice que con el driver de LED la polaridad invierte el
  control (`RegData`) pero no la señal. Qué hace exactamente en una línea
  con driver de LED (por ejemplo, si invierte el PWM): no especificado.
- **D15.** `NRESET`: con b2 = 0 es «Equivalent to POR», pero «Chip can be
  accessed normally again after NRESET rising edge» (p12), sin el `t_RESET`
  de 2,5 ms del POR. No queda claro si hay espera después de `NRESET`.
- **D16.** `RegInterruptMask` dice «[input-configured] IO»: qué pasa con una
  salida desenmascarada (si sus flancos interrumpen): no especificado.
  `RegEventStatus` dice «all IOs».
- **D17.** Buffer de entrada apagado (`RegInputDisable` = 1): qué se lee en
  `RegData` y si hay eventos: no especificado.
- **D18.** Tabla de máximos absolutos (p7): tiene VDDM y VCC1-2, pero **no la
  tensión máxima en las líneas de E/S**; solo VIH máx. 5,5 V con
  `RegHighInput` y 3,6 V sin él (p7, nota 8 de p9).
- **D19.** Pull-up y pull-down a la vez en una línea: no especificado.
- **D20.** §4.8.2 «Static Mode» empieza con «Only mode available for non
  blinking capable IOs» (p18): en el SX1509B todas las líneas tienen parpadeo (tabla 3); la frase
  es del SX1508B.
- **D21.** El PWM es de «256-step» (p1), pero su período y si `IOn` = 255
  es 100 %: no especificados.
- **D22.** Ningún tiempo de arranque del oscilador interno ni de espera
  después de `RegReset`.
- **D23.** Cambiar la sensibilidad borra los bits de `RegEventStatus`
  (p29); si borra también los de `RegInterruptSource` (y suelta `NINT`): no
  especificado.
- **D24.** Comportamiento del puntero: dónde queda al final de una
  transacción, al encender, y al autoincrementar sobre un hueco o pasar de
  `0x7F`: no especificado. La lectura sin byte de registro tampoco está
  descrita.
- **D25.** Brown-out entre `V_DROPL` y `V_DROPH`: «a reset may occur» (p12):
  después de una caída de VDDM el chip puede haber vuelto a reset (todas las
  líneas en entrada) sin que nadie lo note. No hay ningún bit que indique
  «hubo un reset».
- **D26.** Teclado: p15 dice que leer el dato borra «(same behavior as
  reading RegData)», pero p30 describe el borrado al leer `RegKeyData2` como
  incondicional. Si ese borrado depende también de `RegMisc` b0 (autoclear),
  como el de `RegData`: no queda claro. La librería lo trata como
  incondicional (`READ_EFFECT` siempre).
- **D27.** *Sospecha* sobre el traductor de nivel: en la línea de origen de
  un par, los registros de entrada (`RegInputDisable`, `RegHighInput`,
  `RegPolarity`) cambian lo que copia la línea de destino, así que también
  pueden mover un pin. La combinación con polaridad está en p16 («polarity
  inversion can also be combined with level shifting»); el efecto de
  `RegInputDisable` y `RegHighInput` en el traductor no está especificado.

### 9.2 Diferencias con `ideas.md` y la documentación del proyecto

- **I1.** `ideas.md` §5: «un chip I2C puro (Si5351, SX1509B, EEPROM) que
  queda tirando SDA a 0 no se recupera solo». Coincide: el datasheet no
  tiene timeout de bus. Formas de recuperarlo: `NRESET` (si la placa lo
  maneja y `RegMisc` b2 = 0), un corte de VDDM, o los 9 pulsos de SCL de la
  especificación I2C (no están en este datasheet). `RegReset` no sirve:
  necesita el bus.
- **I2.** `bus/i2c/LEEME.md` dice que una lectura suelta «lee el registro que
  haya quedado apuntado, que puede borrarse al leerlo (... `RegData` del
  SX1509B ...)». Para el SX1509B eso es *deducción*: el datasheet no describe
  la lectura sin byte de registro. La decisión (no hacerla) es correcta igual.
- **I3.** El escaneo (`i2c_check`) lee `0x00` como lectura sin efecto: se
  confirma (sección 1). Lo que lee es configuración, no identidad («presence
  only», como ya informa).
- **I4.** El escaneo evita `RegData` porque leerlo borra interrupciones: se
  confirma, con el matiz de que depende de `RegMisc` b0 (reset = borra).
  También hay que evitar `RegKeyData2` (`0x28`), que el escaneo no lee.
- **I5.** `ideas.md` §3: «`init` ... identifica el chip y da `-ENODEV` si no
  coincide». Con este chip solo hay indicios (sección 1).
- **I6.** `ideas.md` §3 e `i2c.h`: «word LSB primero». Un par B/A leído de una
  vez sale B primero, y además depende del autoincremento: la librería no usa
  palabras.
- **I7.** `ideas.md` §5, escaneo: «usar lecturas de un byte, como
  `i2cdetect -r`». En las direcciones de un SX1509B, una lectura suelta podría
  borrar interrupciones (I2). Si el escaneo alguna vez prueba `0x70`/`0x71`
  como posibles SX1509B con un read byte con registro, ahí puede haber
  multiplexores (fuera del datasheet, sección 1).

### 9.3 Preguntas para el dueño

- **P1. Qué maneja cada línea.** Para cada uno de los dos chips (`0x3E` y
  `0x3F`), qué hay en cada una de las 16 líneas: nombre de red, si es entrada
  o salida, activa en alto o en bajo, qué pasa si cambia (un enable de
  alimentación, un reset, un LED, una entrada de estado), si tiene
  resistencia externa, y qué nivel es el seguro. **Esa configuración no se
  conoce, y no hace falta para escribir la librería.** Quien corra las
  pruebas en el laboratorio la tiene que buscar en el firmware **antes de
  cualquier prueba que escriba**; y solo se prueba lo que una placa
  existente usa (ninguna función ni registro se prueba en una línea cuyo uso
  no se conozca).
- **P2. `NINT`.** ¿Está conectado? ¿A qué (la FPGA, un pin del HPS)? ¿Los
  dos chips comparten la línea? ¿El firmware usa interrupciones o solo
  consulta?
- **P3. `NRESET`.** ¿Va fijo a VDDM o a un pin que la placa maneja? ¿Los dos
  chips lo comparten? Es la única forma de destrabar el bus sin cortar la
  alimentación.
- **P4. OSCIO.** ¿Está conectado a algo? ¿Los dos chips lo comparten? (Pasar
  OSCIO a salida con otra salida afuera es un cortocircuito.)
- **P5. Tensiones.** ¿VDDM, VCC1 y VCC2 de cada chip? ¿Hay entradas que
  puedan pasar de 3,6 V (`RegHighInput`)? ¿Algún banco por debajo de 1,65 V?
- **P6. Uso actual del firmware.** ¿Qué escribe al arrancar (direcciones,
  niveles, pulls, polaridad)? ¿Usa el driver de LED, el teclado, el traductor
  de nivel o el antirrebote? ¿Cambia `RegMisc` (autoincremento, autoclear,
  `NRESET`)? ¿Usa lecturas o escrituras de 2 bytes? ¿Hace un `RegReset`?
- **P7.** (Resuelta: las escrituras de la capa funcional son por banco o
  por las 16 líneas, sin leer antes; sección 7.)
- **P8. SX1508B.** ¿La librería es solo del SX1509B, o conviene prever el
  SX1508B (mismo datasheet, otro mapa, direcciones `0x20`–`0x23`)? Ningún
  chip de la lista lo usa.
- **P9.** (Resuelta: `RegTest1`/`2` van en la tabla con `DANGER`.)
- **P10. Identificación en `init`.** ¿Alcanza con la dirección y
  `RegReset` = 0, o se exigen también los bits sin uso en 0 (después de M3)?
- **P11.** (Resuelta: `RegKeyData1` no lleva `READ_EFFECT`.)
- **P12.** (Resuelta: sin flag propio; `CLEARS` alcanza.)
- **P13. Línea apagada.** Después de un reset (POR, `NRESET`, brown-out) todas
  las líneas quedan en alta impedancia: ¿la placa tiene resistencias que
  dejen cada enable en su estado seguro? Importa para saber si un
  `soft_reset` es inofensivo o apaga algo.

### 9.4 Qué conviene medir en la placa

Todo con lecturas de un byte con byte de registro, con el firmware detenido,
salvo donde se dice.

- **M1.** Configuración que dejó el firmware: read byte de `0x00`–`0x0F`,
  `0x12`–`0x27`, `0x29`–`0x6A` y `0x7D`, en los dos chips. **Sin** `0x10`,
  `0x11`, `0x28`, `0x7E`, `0x7F`. Da direcciones, pulls, polaridad,
  máscaras, reloj, LED y teclado: responde buena parte de P6.
- **M2.** `RegMisc` (`0x1F`): ¿autoincremento y autoclear en su valor de
  reset? ¿`NRESET` como POR?
- **M3.** Indicios de identidad: `0x7D` = `0x00`; bits sin uso de `0x1E`,
  `0x22`, `0x25`, `0x26` y b[7:5] de los `RegTOn`/`RegTRise`/`RegTFall` en 0.
- **M4.** `RegInterruptSource` y `RegEventStatus` (`0x18`–`0x1B`): ¿hay
  eventos pendientes? Leerlos no los borra.
- **M5.** `RegData` (`0x11` y después `0x10`): nivel de los 16 pines. Tiene
  efecto (borra `RegInterruptSource` con autoclear encendido): hacerlo
  después de M4 y volver a leer `0x18`/`0x19` para ver **qué borró leer
  `0x11` solo** (responde D8 si había algo pendiente).
- **M6.** Comparar el nivel de cada salida (`RegDir` = 0 en M1) con lo que se
  espera de la placa (P1): una salida cuyo pin no coincide con su función es
  candidata al problema de leer-modificar-escribir.
- **M7.** Lectura de 2 bytes desde `0x00` (si M2 dio autoincremento
  encendido): tiene que dar `0x00` y `0x01` de M1. Confirma el
  autoincremento sin tocar registros con efecto.
- **M8.** Read byte de `0x00` seguido de una lectura suelta: ¿da lo mismo?
  Confirma si la lectura sin registro lee el puntero (D24). Bajo riesgo
  porque el puntero quedó en `0x00`; hacerlo solo con el firmware detenido.
- **M9.** No medir, salvo que haga falta: direcciones fuera del mapa
  (`0x6B`–`0x7C`), `0x7E`/`0x7F`, `0x28`.
- **M10.** Primera escritura (con acuerdo, y solo en una línea que P1 diga
  que está libre y sin nada conectado): con la línea como entrada, escribir
  su bit de `RegData` en 0, pasarla a salida y medir el pin (¿sale en 0 o en
  1?). Responde D9 y dice si la aplicación puede pasar una línea a salida sin pulso escribiendo antes `RegData`. Restaurar `RegDir` y
  `RegData`.
- **M11.** Con acuerdo, en una línea libre: un bit en 1 de `RegPullUp` y
  leer `RegData`, para confirmar el mapeo bit-línea de la sección 4 en el
  banco B (`IO8` = b0 de `0x10`).

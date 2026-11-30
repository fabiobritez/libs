# ADS7953: interfaz SPI y tramas de comando

Descripción de la interfaz del ADC ADS7953 (16 canales, 12 bits, 1 MSPS, SPI)
sacada del datasheet, como paso previo a la librería `ads7953`. No es código:
es la referencia contra la que se escribe y se revisa la librería.

El archivo se llama `REGISTROS.md` como en los demás chips, pero este chip
**no tiene registros que se lean**. Toda la comunicación son tramas de 16
ciclos de reloj: en cada una el chip recibe una palabra de comando por SDI y
al mismo tiempo devuelve por SDO una palabra con el resultado de una
conversión. Su configuración interna (modo, rango, GPIO, alarmas,
secuencias) se escribe y no se puede leer de vuelta.

Es el primer chip SPI del proyecto. La sección 9 dice cómo encaja en el
contrato de dispositivos y la sección 10 explica por qué en el nodo donde
está el chip las tramas tienen que ir como palabras de 16 bits.

## Fuentes y convenciones

- Datasheet TI **SLAS605C** (junio 2008, revisado en julio 2018), familia
  ADS79xx (ADS7950 a ADS7961), 87 páginas: `ads7953.pdf` del repositorio de
  datasheets, y su conversión a texto `output/ads7953/ads7953.llm.md`. Se leyó
  la conversión entera y se compararon con el PDF (`pdftotext -layout`) las
  páginas de tiempos (p17), descripción (p28), tablas de tramas (p33, p36,
  p37, p40, p41, p43, p45) y la historia de revisiones (p2–p4). Las figuras
  1 y 2 (p18) se miraron como imagen. **Cuando no coinciden, vale el PDF.**
- **La conversión a texto perdió la tabla 3** (programación del registro de
  Auto-1, p37): en el `.llm.md` aparece solo el título. Su contenido sale del
  PDF (sección 4.5). En las demás páginas comparadas la conversión coincide.
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie.
- Lo que no está en el datasheet se marca **«no especificado»**. No se
  completó nada con lo que «suelen» hacer los ADC SAR con SPI.
- Se separa lo que dice el datasheet (con cita o página) de lo que es
  *deducción* (una cuenta o una inferencia a partir del texto o de una
  figura) y de lo que es *recomendación* (una propuesta para la librería).
- Nombres de bits y campos en inglés, como en el datasheet: `DI15`–`DI00` son
  los bits que entran por SDI (`DI15` primero), `DO15`–`DO00` los que salen
  por SDO (`DO15` primero). Una palabra de 16 bits se escribe en hexadecimal
  con `DI15` como bit más alto: `0x1200` = `0001 0010 0000 0000`.
- **Datos informados** (por quien leyó el código del firmware y los headers
  de hardware; **no son una medición**). En este documento se citan como
  «dato informado»:
  - en todas las placas que tienen el chip, el firmware lo usa en
    `/dev/spidev2.0`, que es un bloque SPI de la FPGA (`altera_avalon_spi`,
    driver `spi_altera`) dedicado al ADC. El número de nodo lo fija el device
    tree de cada placa y puede cambiar: lo pasa la aplicación, nunca la
    librería;
  - **el ancho de palabra lo fija la FPGA: 16 bits de datos**, y el software
    no lo cambia. El driver `spi_altera` de Linux 4.1 no compara el
    `bits_per_word` pedido con el ancho del bloque;
  - con palabras de 16 bits, una trama es una palabra del hardware y el chip
    select queda bajo durante los 16 bits;
  - la velocidad también la fija la FPGA: 20 MHz en casi todas las placas,
    128 kHz en una. El `speed_hz` que pide el software no la cambia;
  - con palabras de 16 bits, `spidev` interpreta el buffer como `uint16_t`
    en el orden de la CPU (little endian en este ARM) y el ADC recibe la
    palabra con el MSB primero. El firmware pone el byte bajo en la posición
    0 del buffer;
  - el firmware usa `cs_change` = 0 y una palabra por transferencia; en modo
    manual repite la misma trama tres veces, porque el dato sale dos tramas
    después de pedir el canal.
- En este documento **una trama es una llamada de transferencia con una sola
  palabra de 16 bits** (`DI15` en el bit 15 de lo que se manda, `DO15` en el
  bit 15 de lo que vuelve). La librería `spi` está agregando esa función
  (palabras `uint16_t`, una transferencia por llamada); la forma exacta de
  la API es de esa librería.
- Las discrepancias del datasheet están en la sección 11.1 (D1, D2...), las
  preguntas para el dueño en la 11.3 (P1...) y lo que conviene medir en la
  11.4 (M1...).

---

## 1. Familia e identificación

### Miembros de la familia

El datasheet cubre doce chips compatibles pin a pin (tabla de comparación,
p5):

| Canales | 12 bits | 10 bits | 8 bits |
|---|---|---|---|
| 16 | **ADS7953** | ADS7957 | ADS7961 |
| 12 | ADS7952 | ADS7956 | ADS7960 |
| 8 | ADS7951 | ADS7955 | ADS7959 |
| 4 | ADS7950 | ADS7954 | ADS7958 |

Qué cambia entre ellos, todo con la misma interfaz y las mismas tramas:

| Qué | Cómo cambia | Pág. |
|---|---|---|
| Canales | 16 / 12 / 8 / 4. El campo de canal es siempre de 4 bits | p5, p33 |
| Resolución | 12 / 10 / 8 bits. La palabra de salida siempre tiene 16 bits; el dato empieza siempre en `DO11` (sección 3) | p28, p18–p19 |
| Registro de Auto-1 | Un bit por canal: 16 / 12 / 8 / 4 bits usados (tabla 4) | p37 |
| Último canal de Auto-2 por defecto | `F` / `B` / `7` / `3` | p30 |
| Grupos de alarma | 4 / 3 / 2 / 1 grupos de 4 canales (tabla 12) | p43 |
| Umbrales de alarma | 10 bits comparados con los 10 bits altos del resultado (12 bits), con los 10 bits (10 bits) o `DI09`–`DI02` con los 8 bits (8 bits) | p45 |
| Encapsulado | 16 y 12 canales: TSSOP de 38 pines o VQFN de 32 (RHB). 8 y 4 canales: TSSOP de 30 o VQFN de 24 (RGE) | p1, p5 |
| Grado | `SB` y `S` en el número de parte (`ADS7953SBDBT`, `ADS7953SDBT`): cambian linealidad y códigos sin falta (12 bits sin códigos faltantes en SB, 11 en S) | p12, p56 en adelante |
| GPIO | 4 en TSSOP (`GPIO0`–`GPIO3`), 1 en VQFN (`GPIO0`) | p1, p42 |

Hay versiones automotrices `-Q1` de todos (p66), fuera de este datasheet.

### No hay identidad

El chip **no tiene registro de identidad, de fabricante ni de revisión**, ni
ninguna trama que devuelva algo propio del modelo. Lo único que sale por SDO
es, en cada trama, la dirección de un canal (o el estado de los GPIO) y un
resultado de conversión (sección 3). *Deducción*: desde el bus, un ADS7953
no se distingue de un ADS7952 o de un ADS7957 (cambian solo el número de
canales y la alineación del dato), ni con certeza de un MISO que no tiene
nada conectado. El modelo lo declara la aplicación.

### Comprobar que hay un chip que responde

**La única trama que no cambia nada de la configuración es la de «continuar
en el modo actual»**: `DI15`–`DI12` = `0000`, con el resto en cero
(`0x0000`). Tabla 7 (p41): «The device continues to operate in the selected
mode. [...] The device ignores data on DI11-DI00 and continues operating as
per the previous settings. This feature is provided so that SDI can be held
low when no changes are required in the Mode Control Register settings.»
Es una palabra de 16 bits en cero.

Qué hace y qué devuelve:

- **En modo manual** el chip «continues with the last selected channel»
  (p41): convierte otra vez el mismo canal. La respuesta tiene en `DO15`–`DO12`
  la dirección de ese canal (o el estado de `GPIO3`–`GPIO0` si alguien dejó
  `DI04` = 1, sección 3) y en `DO11`–`DO00` el resultado.
- **En Auto-1 o Auto-2** «the channel counter increments normally» (p41): no
  cambia configuración, pero **avanza la secuencia**. El que use la secuencia
  después ve que se «saltearon» canales.
- Toda trama, también esta, **inicia una conversión** (p28), actualiza las
  salidas GPO con el mismo valor que ya tenían (p42) y, si las alarmas están
  activas, mueve los pines de alarma (p28).
- **Excepción importante**: si el chip quedó a mitad de una secuencia de
  programación (sección 4.5 o 4.8), `0x0000` **no es «continuar»**: es el dato
  de esa secuencia. Después de la primera trama de programación de Auto-1,
  `0x0000` deshabilita todos los canales de Auto-1; dentro de una secuencia de
  alarmas, escribe el umbral bajo del primer canal del grupo en 0 y la
  secuencia sigue. *Deducción* de las tablas 3 y 13 (p37, p45). Ese estado
  queda si un programa se cortó a mitad de una secuencia.
- Recién encendido, **la primera trama tiene SDO inválido** (figura 49, p31) y
  hay hasta una conversión inválida después del encendido o de un reset (p13).

**Lo que esto permite comprobar es poco.** *Deducción*: con tramas `0x0000`
en modo manual, todas las respuestas tienen el mismo nibble alto y un dato
plausible. Pero un MISO pegado a 0 devuelve `0x0000` (canal 0, código 0) y uno
pegado a 1 devuelve `0xFFFF` (canal 15, código `0xFFF`, o los cuatro GPIO en
1): las dos cosas son respuestas válidas de un chip. **Con tramas que no
cambian nada no se puede distinguir un chip de un MISO al aire.** SDO queda
en alta impedancia entre tramas (p28), así que lo que se lee sin chip depende
de si la línea tiene pull-up o pull-down en la placa (P4).

Una comprobación real necesita cambiar de canal, que es escribir el registro
de control de modo (sección 4.1), aunque sin tocar nada persistente: dos
tramas de modo manual con `DI11` = 0 a dos canales distintos, y ver aparecer
esos canales en el nibble alto dos tramas después (sección 7). Tampoco esto
identifica el modelo, y una línea pegada no produce dos canales distintos en
el orden pedido. Por decisión del proyecto, esa comprobación la hace el
programa de placa, no `init` (sección 8). Qué cambia: el chip queda **en modo manual** (si estaba en Auto-1 o
Auto-2, sale) y **con el último canal pedido**. Rango, apagado, GPIO,
alarmas y registros de secuencia no cambian (tabla 1, p33).

---

## 2. La interfaz SPI

### Modo: CPOL = 0, CPHA = 0

**El datasheet no nombra un modo SPI ni habla de CPOL y CPHA.** Lo que dice:

- SDI: «SDI data is latched on every rising edge of SCLK starting with the
  1st clock» (p28).
- SDO: «The falling edge of CS clocks out DO15 [...], and remaining address
  bits are clocked out on every falling edge of SCLK until the third falling
  edge. The conversion result MSB is clocked out on the 4th SCLK falling edge
  and LSB on the 15th/13th/11th falling edge respectively for 12/10/8-bit
  devices. On the 16th falling edge of SCLK, SDO goes to the 3-state
  condition.» (p28)
- Figura 2 (p18, diagrama de tiempos de la interfaz para 12 bits): SCLK está
  **bajo** entre el flanco de bajada de CS y el primer flanco de subida
  (`t_su1`), y vuelve a quedar bajo después del flanco de bajada 16. Los
  pulsos de SCLK fuera de la trama están dibujados en línea de puntos
  (indiferentes).

*Deducción*: es **modo 0** (CPOL = 0, CPHA = 0): reloj en reposo bajo, el
primer bit (`DO15`) ya está en SDO antes del primer flanco, los dos lados
leen en el flanco de subida y cambian en el de bajada. Con 16 ciclos hay 16
flancos de subida (16 bits leídos de cada lado) y el 16.º flanco de bajada
pone SDO en alta impedancia. Ningún otro modo encaja: en modo 1 el maestro
cambia MOSI en el mismo flanco en que el chip lo lee; en modos 2 y 3 el chip
vería un flanco de bajada antes del primer flanco de subida y adelantaría
`DO14`. Es lo que ya dice `bus/spi/LEEME.md`.

### Trama

| Qué | Valor | Fuente |
|---|---|---|
| Largo | **16 ciclos de SCLK** por trama, una trama por cada flanco de bajada de CS | p28, figura 2 (p18) |
| Inicio | «Each frame begins with the falling edge of CS. With the falling edge of CS, the input signal from the selected channel is sampled, and the conversion process is initiated.» | p28 |
| Fin | «CS can be asserted (pulled high) only after 16 clocks have elapsed» (lo dice dos veces; «asserted» quiere decir subir CS) | p28 |
| Orden de bits | MSB primero en SDO y SDI («Data format MSB first», p13; figura 2) | p13, p18 |
| SDO entre tramas | Alta impedancia desde el 16.º flanco de bajada (`t_d3`) y desde que sube CS (`t_d4`) | p17, p28 |
| Conversión | Empieza en el flanco de bajada de CS y termina en el 16.º flanco de bajada de SCLK («The conversion ends on the 16th falling edge of SCLK») | p28 |
| Cambio de canal del multiplexor | En el **segundo flanco de bajada** de SCLK de cada trama | p28, p29 |
| Adquisición | Empieza en el 14.º flanco de subida de SCLK y termina en el flanco de bajada de CS de la trama siguiente | p28, figura 1 (p18) |

**Una trama es una llamada con una sola palabra de 16 bits.** En el nodo
del chip el bloque de la FPGA es de 16 bits (dato informado): una palabra es
una trama y el chip select queda bajo durante sus 16 bits. **Nunca varias
palabras en una misma transferencia**: el bloque mantendría el chip select
bajo durante todas, y el chip vería una sola «trama» de 32, 48... ciclos,
que es justo lo que no admite (una trama empieza en cada bajada de CS, p28).
Qué hace con más de 16 ciclos, no especificado. Una secuencia de varias
tramas son varias llamadas, con el chip select tomado por `spi_lock`
(sección 7). Por qué no sirven las palabras de 8 bits en este nodo: sección
10.

### Tiempos (tabla de requisitos, p17)

Para +VBD (tensión de E/S) de 1,8 V / 3 V / 5 V. Nota (1) de p17: «1.8V
specifications apply from 1.7 V to 1.9 V, 3 V specifications apply from 2.7
V to 3.6 V, 5 V specifications apply from 4.75 V to 5.25 V». Nota (2): con
50 pF de carga.

| Símbolo | Qué | 1,8 V | 3 V | 5 V |
|---|---|---|---|---|
| `t_conv` | Conversión | máx. 16 SCLK | máx. 16 SCLK | máx. 16 SCLK |
| `t_q` | Silencio mínimo desde SDO en alta impedancia hasta la próxima conversión | mín. 40 ns | mín. 40 ns | mín. 40 ns |
| `t_d1` | CS bajo a `DO15` válido | máx. 38 ns | máx. 27 ns | máx. 17 ns |
| `t_su1` | CS bajo al primer flanco de subida de SCLK | mín. 8 ns | mín. 6 ns | mín. 4 ns |
| `t_d2` | Flanco de bajada de SCLK al bit siguiente válido en SDO | máx. 35 ns | máx. 27 ns | máx. 17 ns |
| `t_h1` | Retención de SDO después del flanco de bajada | mín. 7 ns | mín. 5 ns | mín. 3 ns |
| `t_d3` | 16.º flanco de bajada a SDO en alta impedancia | máx. 26 ns | máx. 22 ns | máx. 13 ns |
| `t_su2` | SDI válido antes del flanco de subida | mín. 2 ns | mín. 3 ns | mín. 4 ns |
| `t_h2` | SDI retenido después del flanco de subida | mín. 12 ns | mín. 10 ns | mín. 6 ns |
| `t_w1` | CS alto | mín. 20 ns | mín. 20 ns | mín. 20 ns |
| `t_d4` | CS alto a SDO en alta impedancia | máx. 24 ns | máx. 21 ns | máx. 12 ns |
| `t_wh`, `t_wl` | SCLK alto, SCLK bajo | mín. 20 ns | mín. 20 ns | mín. 20 ns |
| — | Frecuencia de SCLK | máx. 20 MHz | máx. 20 MHz | máx. 20 MHz |

El encabezado de la tabla dice «All specifications typical» aunque las
columnas son mínimo y máximo (D11).

Otros tiempos (características eléctricas, p12–p13):

| Qué | Valor | Pág. |
|---|---|---|
| `f_SCLK` | máx. 20 MHz (condiciones recomendadas) | p10 |
| Conversión | máx. 800 ns con SCLK de 20 MHz (= 16 SCLK) | p12 |
| Adquisición | **mín. 325 ns** | p12 |
| Velocidad máxima de muestreo | 1 MHz con SCLK de 20 MHz | p12 |
| Encendido (power-up time) | máx. 1 µs | p13 |
| Conversiones inválidas después de encender o de un reset | máx. 1 | p13 |
| SCLK mínima | **No especificada.** El chip usa SCLK para convertir (p1, «It uses SCLK for conversion») | — |

### La velocidad máxima según la tensión

La frecuencia máxima es 20 MHz para las tres tensiones de E/S (p17), y SCLK
necesita al menos 20 ns alto y 20 ns bajo. En el nodo del chip la velocidad
la fija la FPGA: 20 MHz en casi todas las placas y 128 kHz en una (dato
informado); la librería no la elige.

Nota de cuenta (*deducción*, D12; no es un problema conocido, el firmware ya
trabaja así): en modo 0 el maestro lee SDO en el flanco de subida, medio
período después del flanco de bajada en que el chip cambió el bit. A 20 MHz
con 50 % de ciclo eso son 25 ns, y `t_d2` máximo es 35 ns a 1,8 V y 27 ns a
3 V (17 ns a 5 V), con 50 pF. Con los valores máximos del datasheet el margen
a 20 MHz es negativo salvo a 5 V; los valores típicos no están publicados.

### Adquisición, conversión y velocidad real

- La adquisición del canal que se va a muestrear dura desde el 14.º flanco de
  subida de una trama hasta el flanco de bajada de CS de la siguiente, y
  tiene que ser de **al menos 325 ns** (p12, p28). A 20 MHz, del flanco 14 al
  final de la trama hay unos 125 ns: hacen falta unos 200 ns más con CS alto
  entre tramas (*deducción*). Por eso el máximo es 1 MSPS: 800 ns de trama
  más unos 200 ns entre tramas.
- Con `spidev` cada trama es un `ioctl`, y entre dos tramas pasan decenas
  de microsegundos. La adquisición sobra. *Deducción*.
- El multiplexor cambia en el segundo flanco de bajada de la trama N + 1 y
  el canal se muestrea en la bajada de CS de la trama N + 2: el canal nuevo
  tiene **casi una trama** (más el tiempo con CS alto) para asentarse
  (figura 1, p18). Con fuente de más de 50 Ω y MXO unido a AINP el
  asentamiento empeora (p46, p48): es un tema de hardware, no del driver.

### Qué pasa si CS sube a mitad de una trama

**No especificado.** El datasheet solo dice que CS «can be asserted (pulled
high) only after 16 clocks have elapsed» (p28), sin decir qué hace el chip si
no se cumple: si toma la parte del comando que ya recibió, si la descarta, qué
pasa con la conversión que estaba en curso (que necesita los 16 ciclos), ni
qué sale por SDO en la trama siguiente. En el nodo del chip no pasa: con
palabras de 16 bits el bloque de la FPGA mantiene CS durante los 16 bits
(dato informado). Nota en la sección 10.

### Latencia: el dato sale dos tramas después

«The command to select channel 4 (CH4) is issued in the Nth frame and the
data corresponding to CH4 is available in the (N + 2)th frame.» (p33,
figura 51). En detalle (figura 50, p32; figura 1, p18):

| Trama | Qué hace el chip |
|---|---|
| N | Recibe por SDI «canal c». Por SDO sale el resultado de la conversión que empezó al comienzo de N |
| N + 1 | En el 2.º flanco de bajada el multiplexor pasa a c; la adquisición de c empieza en el 14.º flanco de subida (p28) y dura hasta la bajada de CS de N + 2 |
| N + 2 | En el flanco de bajada de CS se muestrea c y se convierte; **por SDO sale el resultado de c** mientras se convierte |

El datasheet llama a esto «Zero Latency» (p1): el resultado de cada
conversión sale en la misma trama en que se convierte. La latencia de dos
tramas es entre **pedir** un canal y recibirlo.

Cada campo de la palabra de comando tiene su propia latencia (sección 4.9).

---

## 3. La palabra de salida (SDO)

Formato para el ADS7953 (12 bits), en toda trama (p28; tablas 1, 2 y 5, p33,
p36, p40):

| Bits | Con `DI04` = 0 (por defecto) | Con `DI04` = 1 |
|---|---|---|
| `DO15`–`DO12` | Dirección del canal convertido en esta trama (`DO15` es el MSB) | `GPIO3`, `GPIO2`, `GPIO1`, `GPIO0` (en ese orden, `DO15` = `GPIO3`) |
| `DO11`–`DO00` | Resultado de 12 bits, `DO11` = MSB, binario directo | Igual |

- **Qué decide el nibble alto** es el bit `DI04` del registro de control de
  modo, escrito en una trama **anterior**: «if GPI read is enabled by writing
  DI04=1 in the previous frame» (cita textual de p28; p42 dice lo mismo con
  otras palabras: «if GPI is read enabled by writing DI04 = 1 during the
  previous frame»). Ese bit persiste hasta que se
  vuelva a escribir con `DI11` = 1 (sección 4.1). La librería no puede
  leerlo: si otro lo dejó en 1, el nibble alto no es el canal.
- Con `DI04` = 1 se ven «both input and output» (tablas 1, 2, 5): los pines
  configurados como salida muestran el valor que se les escribió. En el
  encapsulado VQFN solo existe `GPIO0` (nota (1) de las tablas); qué devuelven
  los bits de los GPIO que no existen, no especificado.
- El estado de los GPI se toma en el flanco de bajada de CS de la misma trama
  (p28, figura 1).
- En la tabla 1 (p33) los bits figuran como «DOI5, DOI4, DOI3, DOI2»: es
  `DO15`–`DO12` mal escrito (las tablas 2 y 5 dicen `DO15`–`DO12`; D2).
- Con la palabra de 16 bits que devuelve la transferencia: canal =
  `palabra >> 12`; código = `palabra & 0x0FFF`.
- Ejemplo: palabra `0x54D2`: canal 5, código `0x4D2` = 1234.

### Entre miembros de la familia

| Resolución | Dato en SDO | Bits que sobran | Pág. |
|---|---|---|---|
| 12 bits | `DO11`–`DO00` | — | p28, figura 2 (p18) |
| 10 bits | `DO11`–`DO02` (LSB en el 13.º flanco de bajada) | `DO01`–`DO00`: la figura 3 los nombra («DO-1», «DO-0») pero no dice su contenido | p28, figura 3 (p19) |
| 8 bits | `DO11`–`DO04` (LSB en el 11.º flanco de bajada) | `DO03`–`DO00`: la figura 4 los nombra pero no dice su contenido | p28, figura 4 (p19) |

El nibble alto es igual en los tres. Las tablas 9 y 10 (p41, p42) dan el
código de 10 y 8 bits alineado a la derecha (`3FF`, `FF`), que es el valor
del código y no su posición en la palabra (D9). *Deducción*: en 10 bits el
código es `(palabra >> 2) & 0x3FF`; en 8 bits, `(palabra >> 4) & 0xFF`.

---

## 4. Las tramas de comando (SDI)

La configuración del chip vive en dos clases de registros internos, de solo
escritura (p30): el **registro de control de modo** («Mode Control
Register»: modo de secuencia, canal, rango, apagado, lectura de GPIO, salidas
GPO) y los **registros de programa** («Program Registers»: secuencia de
Auto-1, último canal de Auto-2, alarmas, función de los GPIO). Cuál se escribe
lo dicen los cuatro bits altos de la palabra.

### 4.0 Los códigos de `DI15`–`DI12`

| `DI15`–`DI12` | Trama | Tramas que ocupa | Sección | Pág. |
|---|---|---|---|---|
| `0000` | Continuar en el modo actual | 1 | 4.4 | p41 |
| `0001` | Modo manual | 1 | 4.1 | p33 |
| `0010` | Modo Auto-1 | 1 | 4.2 | p36 |
| `0011` | Modo Auto-2 | 1 | 4.3 | p40 |
| `0100` | Programación de GPIO (y reset) | 1 | 4.7 | p43 |
| `1000` | Programación del registro de Auto-1 | 2 | 4.5 | p37 |
| `1001` | Programación del registro de Auto-2 | 1 | 4.6 | p41 |
| `1100`–`1111` | Programación de alarmas del grupo `bb` (`11bb`) | 2 a 9 | 4.8 | p43–p45 |
| `0101`, `0110`, `0111`, `1010`, `1011` | **No definidos**: qué hace el chip, no especificado. No mandarlos nunca | — | — | — |

Esta tabla vale **solo cuando el chip no está dentro de una secuencia de
programación**. La segunda trama de Auto-1 y las tramas 2 en adelante de las
alarmas usan los 16 bits como dato, y sus cuatro bits altos no son un código
(secciones 4.5 y 4.8). *Deducción*: una herramienta que decodifique un log de
tramas tiene que seguir el estado, no mirar cada palabra suelta.

Durante cualquier trama de programación el chip sigue en su modo y SDO es
válido, pero no se puede cambiar el rango ni escribir los GPO: «The device
continues its operation in selected mode during programming. SDO is valid,
however it is not possible to change the range or write GPIO data into the
device during programming.» (notas de las figuras 54, 57, 58 y 59, p37–p44).

### 4.1 Modo manual (`0001`). Tabla 1, p33

Plantilla: `0001 P cccc R D G gggg` = `0x1000 | P<<11 | c<<7 | R<<6 | D<<5 | G<<4 | g`.

| Bits | Campo | Reset | Valores | Significado |
|---|---|---|---|---|
| `DI15`–`DI12` | Modo | `0001` | `0001` | Selecciona el modo manual |
| `DI11` | Programar (P) | 0 | 1 | «Enables programming of bits DI06-00» |
| | | | 0 | «Device retains values of DI06-00 from the previous frame» |
| `DI10`–`DI07` | Canal (c) | `0000` | `0000`–`1111` | «the address of the next channel to be selected in the next frame. DI10: MSB and DI07: LSB». **Se toma siempre, con `DI11` en 0 o en 1** |
| `DI06` | Rango (R) | 0 | 0 | Rango 1: 0 a V_REF |
| | | | 1 | Rango 2: 0 a 2 × V_REF |
| `DI05` | Apagado (D) | 0 | 0 | Funcionamiento normal |
| | | | 1 | «Device powers down on 16th SCLK falling edge» (de la trama siguiente, D5) |
| `DI04` | GPIO en SDO (G) | 0 | 0 | `DO15`–`DO12` = dirección del canal |
| | | | 1 | `DO15`–`DO12` = `GPIO3`–`GPIO0` |
| `DI03`–`DI00` | Datos GPO (g) | `0000` | bit a bit | Valor de salida de `GPIO3`–`GPIO0` (`DI03` = `GPIO3`). «Device will ignore the data for the channel which is configured as input» |

Con `DI11` = 0 se conservan `DI06`–`DI00` (rango, apagado, GPIO en SDO, datos
GPO). El canal **no** se conserva: es el campo que siempre se escribe.

Efecto: deja el chip en modo manual (si estaba en Auto-1 o Auto-2, sale; la
transición dura una trama, figura 50, p32) y elige el canal que se va a
muestrear dos tramas después.

Tramas útiles:

| Trama | Qué hace |
|---|---|
| `0x1000 \| c<<7` | Manual, canal c, **sin tocar nada más** (`DI11` = 0). Canal 0 `0x1000`, 2 `0x1100`, 3 `0x1180`, 4 `0x1200`, 5 `0x1280`, 15 `0x1780` |
| `0x1800 \| c<<7` | Manual, canal c, rango 1, sin apagado, nibble = canal, GPO en 0 |
| `0x1840 \| c<<7` | Ídem con rango 2 |

### 4.2 Modo Auto-1 (`0010`). Tabla 2, p36

Plantilla: `0010 P X ddd R D G gggg` = `0x2000 | P<<11 | X<<10 | R<<6 | D<<5 | G<<4 | g`.

| Bits | Campo | Reset | Valores | Significado |
|---|---|---|---|---|
| `DI15`–`DI12` | Modo | `0001` | `0010` | Selecciona Auto-1 |
| `DI11` | Programar (P) | 0 | 1 | «Enables programming of bits DI10-00» |
| | | | 0 | «Device retains values of DI10-00 from previous frame» |
| `DI10` | Reiniciar secuencia (X) | 0 | 1 | «The channel counter is reset to the lowest programmed channel in the Auto-1 Program Register» |
| | | | 0 | «The channel counter increments every conversion (No reset)» |
| `DI09`–`DI07` | — | `000` | `xxx` | No importan |
| `DI06` | Rango | 0 | 0 / 1 | Rango 1 / rango 2 (como en manual) |
| `DI05` | Apagado | 0 | 0 / 1 | Normal / se apaga en el 16.º flanco de bajada |
| `DI04` | GPIO en SDO | 0 | 0 / 1 | Nibble alto = canal / GPIO |
| `DI03`–`DI00` | Datos GPO | `0000` | bit a bit | Como en manual |

Con `DI11` = 0 se conservan `DI10`–`DI00` (D7: qué significa conservar
`DI10`).

Efecto: el chip recorre en orden ascendente los canales habilitados en el
registro de Auto-1 (sección 4.5), un canal por trama, y vuelve al primero
después del último (p29, p35). Al entrar desde otro modo, el chip empieza por
el canal habilitado más bajo con cualquier valor de `DI10`: «DI10 = x, Device
automatically resets channel to lowest number in Auto-1 sequence» (figura 52,
p34) y «Entering Auto-1 mode from any other mode also causes the device to
restart from the first enabled channel» (p35). El primer dato de la
secuencia sale dos tramas después del pedido (figura 53, p35).

### 4.3 Modo Auto-2 (`0011`). Tabla 5, p40

Plantilla: `0011 P X ddd R D G gggg` = `0x3000 | P<<11 | X<<10 | R<<6 | D<<5 | G<<4 | g`.

| Bits | Campo | Reset | Valores | Significado |
|---|---|---|---|---|
| `DI15`–`DI12` | Modo | `0001` | `0011` | Selecciona Auto-2 |
| `DI11` | Programar | 0 | 1 / 0 | Programa `DI10`–`DI00` / «retains values of DI10-00 from the previous frame» |
| `DI10` | Reiniciar secuencia | 0 | 1 | «Channel number is reset to Ch-00» |
| | | | 0 | «Channel counter increments every conversion.(No reset)» |
| `DI09`–`DI07` | — | `000` | `xxx` | No importan |
| `DI06` | Rango | 0 | 0 / 1 | Rango 1 / rango 2 |
| `DI05` | Apagado | 0 | 0 / 1 | Normal / se apaga en el 16.º flanco de bajada |
| `DI04` | GPIO en SDO | 0 | 0 / 1 | Nibble alto = canal / GPIO |
| `DI03`–`DI00` | Datos GPO | `0000` | bit a bit | Como en manual |

Efecto: recorre del canal 0 al último canal del registro de Auto-2
(sección 4.6), ambos incluidos, y vuelve al 0 (p30, p39). Entrar desde otro
modo empieza siempre por el canal 0 (figura 55, p38; p39).

### 4.4 Continuar en el modo actual (`0000`). Tabla 7, p41

Plantilla: `0x0000`.

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI12` | `0001` | `0000` | El chip sigue en el modo que tiene. En Auto-1 y Auto-2 el contador avanza; en manual «it continues with the last selected channel» |
| `DI11`–`DI00` | todo 0 | cualquiera | «Device ignores these bits when DI15-12 is set to 0000 logic state» |

No escribe nada: todo `DI11`–`DI00` se ignora, así que se conserva todo.
*Recomendación*: mandar siempre `0x0000`. Fuera de una secuencia de
programación, es la trama inocua (sección 1).

### 4.5 Programación del registro de Auto-1 (`1000` + una trama). Tabla 3 y tabla 4, p37

«Auto-1 Program Register programming requires two CS frames for complete
programming. In the first CS frame the device enters the Auto-1 register
programming sequence and in the second frame it programs the Auto-1 Program
Register.» (p37). La tabla 3 sale del PDF: la conversión a texto la perdió.

**Trama 1** (`0x8000`):

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI12` | NA | `1000` | «Device enters Auto-1 program sequence. Device programming is done in the next frame.» |
| `DI11`–`DI00` | NA | — | No importan |

**Trama 2** (la máscara, los 16 bits):

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI00` | **todo 1** (`0xFFFF`) | 1 | El canal entra en la secuencia. «DI15 → Ch15, DI14 → Ch14 … DI00 → Ch00» |
| | | 0 | El canal se saltea |

Tabla 4 (p37): en 16 canales se usan los 16 bits; en 12 canales `DI11`–`DI00`
(`DI15`–`DI12` = X); en 8, `DI07`–`DI00`; en 4, `DI03`–`DI00`. El registro
vuelve a `FFFF`/`FFF`/`FF`/`F` al encender o con un reset (p30).

- En la trama 2 los bits `DI15`–`DI12` son canales, no un código: la máscara
  `0x1000` (solo el canal 12) se parece a «modo manual» pero no lo es.
- No hay bit de «programar»: la trama 2 escribe la máscara entera.
- Efecto en Auto-1: «modifying the contents of the Auto-1 mode program
  register while operating in Auto-1 mode causes the device to scan for the
  next enabled channel» (p35). Fuera de Auto-1, solo cambia la secuencia
  para la próxima vez que se entre.
- Una máscara toda en 0: qué hace Auto-1, no especificado.
- Persiste «until the device is powered down, reset, or reprogrammed» (p30).
  Salir y volver a Auto-1 no la toca.

### 4.6 Programación del registro de Auto-2 (`1001`). Tabla 6, p41

Una sola trama: «Unlike Auto-1 Program Register programming, Auto-2 Program
Register programming requires only 1 CS frame» (p40). Plantilla:
`0x9000 | a<<6`.

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI12` | NA | `1001` | «Auto-2 program register is selected for programming» |
| `DI11`–`DI10` | NA | — | No importan |
| `DI09`–`DI06` | NA (`F` según p30, D6) | `aaaa` | «the address of the last channel in the scanning sequence. [...] the channel counter starts at CH-00 and increments every frame until it equals "aaaa". The channel counter roles over to CH-00 in the next frame.» |
| `DI05`–`DI00` | NA | — | No importan |

- Ejemplos: último canal 15 → `0x93C0`; último canal 2 → `0x9080`.
- Efecto en Auto-2: «modifying the contents of the for Auto-2 program
  register while operating in Auto-2 also causes the device to scan for
  restart from CH0» (p39).
- Un último canal mayor que el número de canales del chip (no aplica al
  ADS7953): no especificado.

### 4.7 Programación de GPIO (`0100`). Tabla 11, p43

Una trama. Plantilla: `0x4000 | RST<<9 | PD<<8 | RNG<<7 | AL<<4 | dir`.

| Bits | Reset | Valores | Significado |
|---|---|---|---|
| `DI15`–`DI12` | NA | `0100` | «Device selects GPIO Program Registers for programming» |
| `DI11`–`DI10` | `00` | `00` | «Do not program these bits to any logic state other than '00'» |
| `DI09` | 0 | 1 | **Reset**: «Device resets all registers in the next CS frame to the reset state shown in the corresponding tables (it also resets itself).» |
| | | 0 | Normal |
| `DI08` | 0 | 1 | `GPIO3` pasa a ser la entrada de apagado (`PD`, activa baja) |
| | | 0 | `GPIO3` sigue siendo GPIO. «Program 0 for QFN packaged devices» |
| `DI07` | 0 | 1 | `GPIO2` pasa a ser la entrada de rango (alto = rango 2, bajo = rango 1, p7) |
| | | 0 | `GPIO2` sigue siendo GPIO. «Program 0 for QFN» |
| `DI06`–`DI04` | `000` | `000` | `GPIO1` y `GPIO0` siguen siendo GPIO |
| | | `xx1` | `GPIO0` = salida de alarma «high or low», activa alta. `GPIO1` sigue siendo GPIO |
| | | `010` | `GPIO0` = alarma alta, activa alta. `GPIO1` sigue siendo GPIO |
| | | `100` | `GPIO1` = alarma baja, activa alta. `GPIO0` sigue siendo GPIO. No permitido en QFN |
| | | `110` | `GPIO1` = alarma baja y `GPIO0` = alarma alta. No permitido en QFN |
| `DI03` | 0 | 1 / 0 | `GPIO3` salida / entrada. En QFN, programar 1 |
| `DI02` | 0 | 1 / 0 | `GPIO2` salida / entrada. En QFN, programar 1 |
| `DI01` | 0 | 1 / 0 | `GPIO1` salida / entrada. En QFN, programar 1 |
| `DI00` | 0 | 1 / 0 | `GPIO0` salida / entrada |

- `DI03`–`DI00` valen solo para los GPIO sin función asignada por
  `DI08`–`DI04` («The following settings are valid for GPIO which are not
  assigned a specific function through bits DI08..04», p43).
- No hay bit de «programar»: la trama escribe todo el registro.
- **Al encender todos los GPIO son entradas y sin función** (reset `0`). Un
  GPIO que pasa a salida empieza a manejar el pin con el valor de
  `DI03`–`DI00` del registro de control de modo (*deducción*: la tabla 11 no
  lo dice; los datos GPO viven en el registro de control de modo, sección
  4.1, y su reset es 0).
- **Trama de reset**: `0x4200` (`DI09` = 1, el resto con su valor de reset).
  El chip vuelve a su estado de encendido «in the next CS frame» (D10).
- Los códigos `011`, `101` y `111` de `DI06`–`DI04` caen en `xx1`; qué hace
  `GPIO1` con `101` y `111`, no queda claro (D8).
- Cómo se combina `DI06` (rango por software) con `GPIO2` como entrada de
  rango, no especificado (D8).

### 4.8 Programación de alarmas (`11bb` + hasta 8 tramas). Tablas 12 y 13, p43–p45

Cada canal tiene un umbral alto y uno bajo. Los canales van en grupos de
cuatro (tabla 12, p43): grupo 0 = canales 0–3, grupo 1 = 4–7, grupo 2 =
8–11, grupo 3 = 12–15 (los cuatro en el ADS7953). «Each alarm group requires 9
CS frames for programming their respective alarm thresholds. In the first
frame the device enters the programming sequence and in each subsequent
frame it programs one of the registers from the group. The device offers a
feature to program less than eight registers in one programming sequence.
The device exits the alarm threshold programming sequence in the next frame
after it encounters the first 'Exit Alarm Program' bit high.» (p43)

**Trama 1** (`0xC000 | bb<<12`: grupo 0 `0xC000`, 1 `0xD000`, 2 `0xE000`, 3 `0xF000`):

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI12` | NA | `11bb` | «Device enters 'alarm programming sequence' for group bb» |
| `DI11`–`DI00` | NA | — | No importan (la tabla dice «DI11-14», D3) |

**Tramas 2 en adelante** (`cc<<14 | H<<13 | E<<12 | umbral`):

| Bits | Reset | Valor | Significado |
|---|---|---|---|
| `DI15`–`DI14` | NA | `cc` | Dos bits bajos del canal: se programa el canal `bbcc` |
| `DI13` | NA | 1 / 0 | Umbral alto / umbral bajo |
| `DI12` | NA | 0 | La secuencia sigue en la trama siguiente |
| | | 1 | «Exit Alarm Programming in the next frame. Note: If the alarm programming sequence is not terminated using this feature then the device will remain in the alarm programming sequence state and all SDI data will be treated as alarm thresholds.» |
| `DI11`–`DI10` | NA | `xx` | No importan |
| `DI09`–`DI00` | todo 1 (alto), todo 0 (bajo) | umbral | «The 10-bit alarm threshold is compared with the upper 10-bit word of the 12-bit conversion result. The device sets off an alarm when the conversion result is higher (High Alarm) or lower (Low Alarm) than this number.» |

- Ejemplo: grupo 1 (`0xD000`), después canal 5 (`cc` = `01`), umbral alto
  `0x200`, y salir: `0x4000 | 0x2000 | 0x1000 | 0x200` = `0x7200`. Esa palabra,
  fuera de la secuencia, sería un código no definido (`0111`): de nuevo, el
  significado depende del estado.
- La trama con `DI12` = 1 también escribe su umbral, y la siguiente ya es una
  trama normal (*deducción* de «exits [...] in the next frame» y de la cuenta
  de 9 tramas = 1 de entrada + 8 umbrales, p43; figura 59, p44).
- **Si nunca llega `DI12` = 1, el chip queda en la secuencia** y toda trama
  posterior, de cualquier programa, se toma como umbral.
- Umbral en LSB de 12 bits: 0 a 4092 (p13), o sea umbral × 4. *Deducción*:
  hay alarma alta si `(código >> 2) > umbral_alto` y baja si `(código >> 2) <
  umbral_bajo`. Con los valores de reset (`0x3FF` y `0`) ninguna de las dos
  comparaciones puede darse: **las alarmas de fábrica no disparan nunca**.
- La alarma se activa «on the 12th falling edge of SCLK in the same frame
  when a data conversion is in progress» y se borra «on the 10th falling edge
  of SCLK in the next frame» (p28). *Deducción*: es un pulso por trama, no
  un estado que quede retenido; solo se ve en un pin si `GPIO0`/`GPIO1` tiene
  la función de alarma (sección 4.7).

### 4.9 Cuándo se aplica cada campo

| Campo | Escrito en la trama N, se aplica... | Pág. |
|---|---|---|
| Canal (manual) | Multiplexor en N + 1, muestreo al comienzo de N + 2, dato en SDO de N + 2 | p32, p33 |
| Rango (`DI06`) | Al canal que se adquiere en N + 1, o sea al resultado que sale en N + 2: «Range: As programmed in 'frame n-1'. Applies to channel selected for acquisition in current frame.» | p32 |
| GPIO en SDO (`DI04`) | Al nibble alto de SDO desde N + 1 | p28, p42 |
| Datos GPO (`DI03`–`DI00`) | Pines en el flanco de bajada de CS de N + 1 | p28, p42, figura 1 |
| Apagado (`DI05` = 1) | En el 16.º flanco de bajada de N + 1 | p28, p29 (D5) |
| Encendido (`DI05` = 0 después de apagado) | En el flanco de bajada de CS siguiente; hasta 1 µs y una conversión inválida | p28, p13 |
| Modo Auto-1 / Auto-2 | Primer canal de la secuencia en el multiplexor en N + 1, su dato en N + 2 | p34, p35, p38, p39 |
| Reset (`0x4200`) | «in the next CS frame» | p43 |

---

## 5. Efectos

### 5.1 Tramas que cambian configuración persistente

Todo es volátil: dura hasta que se reprograma, hasta un reset (`0x4200`) o
hasta que se corta la alimentación (p30). No hay memoria no volátil.

| Trama | Qué cambia | Riesgo |
|---|---|---|
| Manual, Auto-1 o Auto-2 con `DI11` = 1 | Rango (`DI06`), apagado (`DI05`), GPIO en SDO (`DI04`), salidas GPO (`DI03`–`DI00`). Quedan así para todas las tramas siguientes con `DI11` = 0 o `0000` | Un rango distinto cambia la conversión de todos los códigos; `DI05` = 1 apaga el chip; `DI03`–`DI00` mueve pines si hay GPIO como salida; `DI04` = 1 cambia el significado del nibble alto |
| Auto-1 o Auto-2 (con cualquier `DI11`) | El modo de secuencia | Un programa que esperaba modo manual recibe otros canales |
| Programación de Auto-1 (`0x8000` + máscara) | Qué canales recorre Auto-1 | Solo importa si alguien usa Auto-1 |
| Programación de Auto-2 (`0x9000 \| a<<6`) | Último canal de Auto-2 | Solo importa si alguien usa Auto-2 |
| Programación de GPIO (`0x4000 \| ...`) | Dirección de los pines, función de apagado (`GPIO3`), de rango (`GPIO2`) y de alarma (`GPIO0`, `GPIO1`), y el reset (`DI09`) | **Mueve pines de la placa**: un GPIO que pasa a salida maneja el pin; `GPIO3` como `PD` con el pin en bajo **apaga el chip al instante** (p28); `GPIO2` como rango hace que el rango lo decida un pin |
| Programación de alarmas (`0xC000`–`0xF000` + umbrales) | Umbrales de alarma | Si `GPIO0`/`GPIO1` tienen la función de alarma, cambia cuándo se activan esos pines |
| Reset (`0x4200`) | **Todo** vuelve al estado de encendido | Borra la configuración que haya puesto otro programa |

### 5.2 Tramas que solo eligen el canal siguiente

| Trama | Qué cambia | Qué no cambia |
|---|---|---|
| Manual con `DI11` = 0 (`0x1000 \| c<<7`) | El canal que se muestrea dos tramas después, y el modo pasa a manual | Rango, apagado, GPIO en SDO, GPO, registros de programa |

Es «solo el canal» si el chip ya estaba en modo manual. Si estaba en Auto-1
o Auto-2, además lo saca de ese modo (sección 1).

### 5.3 Tramas inocuas

| Trama | Condición | Lo que igual hace |
|---|---|---|
| `0x0000` (continuar) | El chip no está a mitad de una secuencia de programación | Una conversión; en Auto-1/Auto-2 avanza el contador; GPO refrescados con el mismo valor; pulsos de alarma si están configuradas |

No hay ninguna trama sin ningún efecto: toda trama convierte (p28).

### 5.4 Estado de encendido y cómo volver a él

Al encender o después de un reset (p29, p30, p31, tablas 1 a 13):

| Qué | Estado |
|---|---|
| Modo | Manual |
| Canal | 0 |
| Rango | 1 (0 a V_REF) |
| Apagado | No |
| Nibble alto de SDO | Dirección de canal (`DI04` = 0) |
| Datos GPO | `0000` |
| GPIO | Los cuatro como entradas, sin función especial (`0x4000` sin bits) |
| Registro de Auto-1 | `0xFFFF` (todos los canales) |
| Último canal de Auto-2 | 15 (`F`) |
| Umbrales | Altos en `0x3FF`, bajos en `0x000` (no disparan) |
| Primera trama | SDO inválido; hasta una conversión inválida |

Se vuelve a ese estado:

1. Cortando la alimentación (fuera del alcance de la librería).
2. Con la trama de reset `0x4200`, que actúa «in the next CS frame» (p43).
   Qué hace el chip con el contenido de esa trama siguiente, no especificado
   (D10). *Recomendación*: que la trama siguiente sea `0x0000` y que su
   respuesta se descarte, igual que la de la trama posterior (conversión
   inválida).

Si el chip pudiera estar a mitad de una secuencia de programación (sección
1), un `0x4200` suelto podría ser tomado como máscara de Auto-1 o como umbral.
*Deducción*: la secuencia `0x1000`, `0x4200`, `0x0000` lo lleva al estado de
encendido desde cualquier estado:

- normal: `0x1000` elige el canal 0 en manual; `0x4200` resetea;
- esperando la máscara de Auto-1: `0x1000` es la máscara (solo el canal 12) y
  `0x4200` ya es una trama normal, que resetea;
- dentro de una secuencia de alarmas: `0x1000` escribe el umbral bajo del
  primer canal del grupo en 0 con `DI12` = 1 (salir), y `0x4200` ya es normal.

Es una escritura que borra todo lo configurado: no es para `init` ni para
una lectura (sección 8).

### 5.5 Lo que una herramienta no debería mandar sin saberlo

- Cualquier trama de programación de GPIO (`0x4xxx`): mueve pines, puede
  apagar el chip (`DI08` con `GPIO3` en bajo) o resetearlo (`DI09`).
- `DI05` = 1 con `DI11` = 1: apaga el chip, y las tramas siguientes con
  `DI11` = 0 o `0000` lo mantienen apagado.
- `DI11` = 1 con `DI03`–`DI00` en cualquier valor, si hay GPIO como salida.
- Una trama de entrada a una secuencia (`0x8000`, `0xC000`–`0xF000`) sin las
  tramas que la completan: deja al chip tomando la trama siguiente, de
  cualquiera, como dato.
- Los códigos no definidos (`0101`, `0110`, `0111`, `1010`, `1011`).
- Más de 16 ciclos o menos de 16 ciclos con CS bajo: varias palabras en una
  transferencia, o palabras de 8 bits en el nodo del chip (sección 10).

---

## 6. Formatos

Resultado en binario directo (tabla 8, p41):

| Descripción | Rango 1 | Rango 2 | Código |
|---|---|---|---|
| LSB | V_REF / 4096 | 2 × V_REF / 4096 | — |
| Fondo de escala | V_REF − 1 LSB | 2 × V_REF − 1 LSB | `FFF` |
| Media escala | V_REF / 2 | V_REF | `800` |
| Media escala − 1 LSB | V_REF / 2 − 1 LSB | V_REF − 1 LSB | `7FF` |
| Cero | 0 V | 0 V | `000` |

Conversión: **V = código × k × V_REF / 4096**, con k = 1 en rango 1 y k = 2
en rango 2. Es la tensión ideal que la tabla 8 asocia a cada código; si es el
borde o el centro del escalón, el datasheet no lo dice. No necesita `libm`.

Ejemplos (calculados):

| V_REF | Rango | LSB | `0x001` | `0x4D2` (1234) | `0x800` | `0xFFF` |
|---|---|---|---|---|---|---|
| 2,5 V | 1 | 610,35 µV | 0,61 mV | 0,753174 V | 1,25 V | 2,499390 V |
| 2,5 V | 2 | 1,2207 mV | 1,22 mV | 1,506348 V | 2,5 V | 4,998779 V |
| 2,048 V | 1 | 500 µV | 0,5 mV | 0,617 V | 1,024 V | 2,0475 V |
| 3,0 V | 1 | 732,42 µV | 0,73 mV | 0,903809 V | 1,5 V | 2,999268 V |

Lo que el chip no sabe y la aplicación tiene que saber:

- **V_REF**: es externa (pin REFP, p6, p29), entre 2 y 3 V (p10, p13). El
  chip no la mide ni la informa. La librería no la puede conocer: la pasa la
  aplicación; qué V_REF tiene cada placa se busca en el firmware (sección
  11.3).
- **El rango con que se hizo cada conversión**: depende de `DI06` escrito dos
  tramas antes (sección 4.9) o, si `GPIO2` es la entrada de rango, del nivel
  de ese pin. No se puede leer del chip. Si nadie escribió nunca `DI11` = 1
  ni programó `GPIO2`, es el rango 1 (estado de encendido).
- **El rango 2 solo vale «while 2xV_REF ≤ +VA»** (p12): con V_REF de 2,5 V
  hace falta +VA ≥ 5 V. *Deducción*: con +VA = 3,3 V ningún V_REF permitido
  (mínimo 2 V) cumple esa condición, así que el rango 2 no se puede usar
  entero; además la entrada no puede pasar de +VA + 0,3 V (máximos absolutos,
  p10). Hace falta conocer +VA (P3).
- **Qué hay entre el pin y la magnitud medida** (divisores, sensores,
  amplificador entre MXO y AINP): eso convierte voltios en la unidad de la
  placa, y es de la aplicación (`ideas.md` §3).
- Rango de entrada absoluto: −0,2 V a V_REF + 0,2 V en rango 1, −0,2 V a 2 ×
  V_REF + 0,2 V en rango 2 (p12). Fuera de 0 a fondo de escala, el código se
  satura en `000` o `FFF` (*deducción*; el datasheet no lo dice).

---

## 7. Secuencias

Reglas comunes (*recomendación*, sobre `bus/spi/LEEME.md`):

- **Cada trama es una llamada con una sola palabra de 16 bits**, nunca
  varias palabras por transferencia: el chip necesita una bajada de CS por
  trama, y el bloque de la FPGA mantiene CS bajo durante toda la
  transferencia (sección 2).
- **Toda secuencia de varias tramas va entera bajo `spi_lock`** (pedir el
  canal y leer dos tramas después): si otro hilo mete una trama en el medio,
  cambia el canal elegido o avanza la secuencia, y el dato que se devuelve es
  de otro canal. Con Go, la secuencia entera en una sola función C.
- Antes de la primera trama, bajo el mismo lock, `spi_set_mode(dev, 0)`: el
  modo es estado del nodo. En el bloque de la FPGA el modo es fijo; si el
  nodo informa 0, la llamada no escribe nada (`bus/spi/LEEME.md`).
- **Control del nibble**: con `DI04` = 0, comprobar en cada respuesta que el
  nibble alto sea el canal pedido. Comprueba que la respuesta corresponde al
  canal pedido: detecta una trama ajena metida en la secuencia, un `DI04` = 1
  que dejó otro, una latencia distinta de la esperada o un orden de bytes
  equivocado. **No prueba que el chip esté presente**: con la línea de datos
  pegada a 0, pedir el canal 0 devuelve canal 0 y código 0, y pasa el
  control.

### Leer un canal en modo manual

| Trama | SDI | Qué devuelve SDO |
|---|---|---|
| 1 | `0x1000 \| c<<7` (manual, canal c, `DI11` = 0) | Dato de lo que estaba elegido antes: se descarta |
| 2 | `0x0000` (sigue con c) | Dato de lo que se eligió antes de la trama 1: se descarta |
| 3 | `0x0000` (sigue con c) | **Dato del canal c**: nibble alto = c |

Tres tramas; el dato sale en la tercera. Las tramas 2 y 3 pueden repetir
`0x1000 | c<<7` con el mismo resultado: es lo que hace el firmware, que
repite la misma trama tres veces (dato informado). `0x0000` es equivalente en
modo manual y no escribe nada; las dos formas sirven.

El chip queda en modo manual con el canal c elegido. Rango, apagado, GPIO y
registros de programa no cambian.

### Leer varios canales seguidos

Lo más corto es el modo manual encadenando los pedidos: para K canales
`c0`…`cK−1`, **K + 2 tramas**:

| Trama | SDI | SDO |
|---|---|---|
| 1 | manual `c0` | se descarta |
| 2 | manual `c1` | se descarta |
| i + 1 (i ≥ 2) | manual `ci` | dato de `c(i−2)` |
| K + 1 | `0x0000` | dato de `c(K−2)` |
| K + 2 | `0x0000` | dato de `c(K−1)` |

Ejemplo, canales 4, 7 y 9 (figura 51, p33): tramas `0x1200`, `0x1380`,
`0x1480`, `0x0000`, `0x0000`; los datos salen en las tramas 3, 4 y 5.

Auto-1 y Auto-2 no son más cortos para una lectura aislada: hay que programar
el registro (1 o 2 tramas), entrar en el modo (1 trama) y esperar dos tramas,
y cambian configuración persistente que después no se puede devolver
(sección 5.1). Convienen para muestrear todo el tiempo, no para una lectura
pedida por la aplicación (*deducción*).

### Dejar el chip como estaba

**No se puede en general**: el estado del chip no se lee, así que la librería
no sabe cómo estaba. Lo que sí garantiza una lectura manual con `DI11` = 0:

- no cambia nada persistente (rango, apagado, GPIO, alarmas, registros de
  Auto-1 y Auto-2);
- deja el modo en manual y el último canal leído como canal elegido.

Si antes estaba en modo manual, la diferencia es solo el canal elegido, que
un programa en modo manual vuelve a escribir en cada trama. Si estaba en
Auto-1 o Auto-2, el que lo sabe (la aplicación) lo devuelve mandando otra
vez esa trama de modo con `DI11` = 0; la secuencia empieza de nuevo desde su
primer canal (p35, p39), así que la posición dentro de la secuencia se
pierde.

---

## 8. Lo que la librería va a necesitar

### Capa funcional mínima, para discutir

| Función | Qué hace | Tramas (todas bajo `spi_lock`) |
|---|---|---|
| `ads7953_read_code(dev, channel, &code)` | Código de 12 bits de un canal | 3 (sección 7) |
| `ads7953_read_codes(dev, channels, n, codes)` | Códigos de n canales en orden | n + 2 |
| `ads7953_code_to_volts(code, vref, range, &volts)` | Función pura: código a voltios (sección 6) | ninguna |

- `channel` de 0 a 15; fuera de eso `-EINVAL` sin tocar el bus.
- Si el nibble alto de una respuesta no es el canal esperado, error
  (`-EIO` o el que decida el proyecto) y las salidas no cambian. Ese control
  supone `DI04` = 0 (abajo) y dice que la respuesta es del canal pedido, no
  que haya un chip (sección 7).
- No hay `read_volts` que hable con el chip: los voltios dependen de V_REF y
  del rango, que el chip no informa. **Decisión del proyecto**: el rango y la
  tensión de referencia no se guardan en la instancia ni se leen del chip; los
  pasa la aplicación a la función pura que convierte un código a voltios, que
  se prueba en el PC con los ejemplos de la sección 6.
- Configuración (rango, apagado, GPIO, alarmas, Auto-1/Auto-2): fuera de la
  capa mínima hasta que un uso real la pida (`ideas.md` §3).

**Decisión pendiente: `DI11` en las tramas de lectura** (P2). Con `DI11` = 1,
los demás bits de la trama (rango, apagado, GPIO en SDO, salidas GPO) **se
escriben en cada lectura**. Qué valor de `DI11` usa el firmware no sale del
dato informado (solo dice que repite la misma trama tres veces): lo busca en
el firmware quien corra las pruebas, y la librería reproduce eso.

1. **`DI11` = 0** (*recomendación*, la más simple): la lectura solo elige
   canal y no escribe nada más, que es lo que dice su verbo `read_`. A cambio
   la librería confía en que nadie dejó `DI04` = 1 (si lo hizo, el control del
   nibble falla y la lectura da error, que es el resultado correcto) y no
   sabe el rango: lo sabe la aplicación. Mientras nadie escriba `DI11` = 1 ni
   programe `GPIO2`, es el rango 1 y `DI04` = 0 (estado de encendido).
2. **`DI11` = 1 en el primer pedido**, con rango, `DI05` = 0, `DI04` = 0 y los
   GPO puestos por la aplicación: la librería fija el rango y el formato de
   SDO en cada lectura. A cambio **cada lectura escribe los GPO**: si un GPIO
   es salida y la aplicación no pasó su valor, lo cambia. Y despierta un chip
   que otro apagó.

### `init` en un chip donde toda trama escribe algo

La regla del proyecto es que `init` solo lee, identifica y da `-ENODEV` si no
coincide (`ideas.md` §3). En este chip no hay trama que solo lea: toda trama
manda 16 bits por SDI que el chip interpreta. Opciones:

| Opción | Qué hace `init` | Qué escribe | Qué identifica |
|---|---|---|---|
| A | Valida argumentos, guarda el bus, pone `magic`. **No manda tramas** | Nada (ni al chip ni al nodo) | Nada: nunca da `-ENODEV` |
| B | A + N tramas `0x0000` | Nada de configuración si el chip no está a mitad de una secuencia; avanza el contador si está en Auto; convierte | Casi nada: un MISO pegado a 0 o a 1 pasa igual (sección 1) |
| C | A + tramas de modo manual con `DI11` = 0 a dos canales pares distintos, y control del nibble dos tramas después (sección 7) | El canal elegido, y saca al chip de Auto-1/Auto-2 | Que hay algo que responde como un chip de la familia en modo 0, con la latencia y el orden de bits esperados. No el modelo |

**Decisión del proyecto: A.** `init` no emite ninguna trama y nunca da
`-ENODEV`: no hay forma de identificar el chip. Razones: el motivo de
«`init` solo lee» es descubrir chips en direcciones desconocidas sin escribir
a ciegas; en SPI no hay direcciones que descubrir (el chip select lo fija el
hardware) y la aplicación declara qué chip hay en cada nodo. B promete una
identificación que no da. C escribe, y saca al chip del modo en que lo dejó
otro programa. **La comprobación de que el chip responde como se espera (C)
la hace el programa de placa**, en un nivel con acuerdo. `spi_set_mode` no va
en `init` sino al comienzo de cada secuencia (sección 7).

---

## 9. Cómo encaja en el contrato de dispositivos

**Decisión del proyecto**: `init(dev, bus)` con `struct spi *bus`, sin
dirección; `CONTRACT` con solo `bus spi`, sin niveles; `init` no emite
tramas y nunca da `-ENODEV` (sección 8); rango y V_REF los pasa la
aplicación a la conversión, sin guardarlos en la instancia. Lo que sigue son
las razones.

### Qué aplica

| Elemento del contrato | ¿Aplica? | En el ADS7953 |
|---|---|---|
| `ads7953_version()` | Sí | Igual que en todos |
| `ads7953_init(...)` | Sí, con otra firma | Ver abajo |
| Instancia declarada por la aplicación, con `unsigned magic` | Sí | `magic` lo pone `init`; sin él, toda función da `-EINVAL` |
| Campo de bus | Sí, de otro tipo | `struct spi *bus` |
| Campo `unsigned addr` | **No** | En SPI el chip lo elige el nodo (`spidev2.0` es un chip select); no hay dirección |
| `0` o `-errno`, salidas sin cambio en error, error del transporte sin cambios | Sí | Igual |
| Nivel `registers` | **No** | No hay registros que se lean (`ideas.md` §3 ya lo prevé) |
| Nivel `values` | **No** | `decode` necesitaría V_REF y rango, que no están en ningún registro; la conversión es una función pura de la capa funcional |
| Nivel `block` | No | Solo PMBus |
| Flags de descriptor | No | No hay descriptores |

Firma:

```c
int ads7953_init(struct ads7953 *dev, struct spi *bus);
```

Archivo `CONTRACT`:

```
bus spi
```

sin ningún nivel. `test/contract.c` tendría que aceptar `bus spi`: comprobar
`version`, `init(dev, bus)` con instancia en cero y con `NULL` (`-EINVAL`, sin
tocar el bus), y los campos `magic` y `bus`. Es lo que
`device/ltc297x/LEEME.md` §1 ya anticipa: «lo que se sabe que va a necesitar
revisión es la firma de `init` de un chip SPI o MMIO».

### Por qué no `init(dev, bus, addr)` con `addr` = 0

Conservar el parámetro uniformaría la lista de argumentos, pero el tipo del
bus ya cambia (`struct spi *` en vez de `struct i2c *`), así que una tabla de
funciones común a todos los chips no sale igual. Un `addr` que siempre vale 0
es un parámetro que miente. Si una herramienta necesita «a qué está
conectado», lo saca del nodo que abrió.

### Por qué no un nivel `registers` de solo escritura

Se podría describir el registro de control de modo, los de Auto-1 y Auto-2,
el de GPIO y los 32 umbrales como «registros» con `_REG_W` y sin `_REG_R`.
No conviene (*recomendación*):

- `read_reg` daría siempre error, y `update_reg` (leer, cambiar, escribir) no
  se puede hacer;
- los umbrales y la máscara de Auto-1 no son una escritura: son secuencias de
  varias tramas con estado, y una cortada deja al chip tomando datos ajenos
  (sección 4.0);
- el registro de control de modo se escribe en cada trama de lectura: como
  «registro» no tiene un valor estable que una herramienta pueda mostrar.

La salida de escape para una herramienta sería una función que manda una
trama cruda y devuelve la respuesta, fuera del contrato y marcada como
peligrosa, o directamente la transferencia de una palabra de `spi`.

### Otros puntos que no encajan del todo

| Punto | Comentario |
|---|---|
| `init` no identifica | El contrato supone que `init` da `-ENODEV`; acá no puede (sección 8). No cambia la firma, cambia la promesa |
| Configuración que no se lee | Para otros chips, «nada se guarda en la instancia» funciona porque el registro se lee en la misma toma del bus. Acá no hay qué leer. Decidido: el rango y V_REF no van en la instancia; los pasa la aplicación a la conversión. Si algún día la librería ofreciera `set_range`, el rango vigente lo recordaría la aplicación |
| Estado entre tramas | El chip recuerda el canal elegido y el modo entre llamadas. Dos funciones seguidas sin lock pueden intercalar tramas de otro hilo; por eso cada función toma `spi_lock` durante toda su secuencia (sección 7) |

---

## 10. Palabras de 16 bits: el riesgo de usar palabras de 8

### En el nodo del chip no hay «entre bytes»

Según el dato informado, el chip está en un bloque SPI de la FPGA
(`altera_avalon_spi`, driver `spi_altera`) configurado con **16 bits de
datos**, que el software no cambia. Con palabras de 16 bits una trama es una
palabra del hardware y el chip select queda bajo durante los 16 bits: la
pregunta de si un controlador sube el chip select entre los dos bytes de una
trama no se plantea en este nodo.

### El riesgo real: mandar palabras de 8 bits

El driver `spi_altera` de Linux 4.1 no compara el `bits_per_word` pedido con
el ancho del bloque (dato informado). Con palabras de 8 bits, **cada byte
sale como una trama de 16 bits propia**: una transferencia de 2 bytes son dos
tramas, cada una con su bajada de CS.

Qué recibiría el chip (*deducción*): el driver arma con un byte la palabra que
el bloque desplaza. Si los 8 bits altos de esa palabra van en 0 (es lo que
hace la escritura de una palabra de un byte en el `spi_altera` de 4.1;
confirmarlo en el fuente antes de apoyarse en esto), un byte `b` llega al
chip como la trama `0x00bb`:

- **Cada mitad es «continuar»** (`DI15`–`DI12` = `0000`), y el chip ignora
  `DI11`–`DI00` (tabla 7, p41). El comando `0x1200` (manual, canal 4) llega
  como `0x0012` y `0x0000`: dos tramas de continuar. **El chip nunca cambia de
  canal ni de configuración**; en modo manual convierte siempre el último
  canal elegido, y en Auto-1/Auto-2 avanza dos canales por llamada.
- Lo que vuelve: por cada trama el driver guarda solo el byte bajo de la
  respuesta, `DO07`–`DO00`. Los dos bytes de `rx` son los bits bajos de **dos
  conversiones distintas**, sin el nibble de canal. Una librería que armara
  `(rx[0] << 8) | rx[1]` tomaría como «canal» los bits 7 a 4 de la primera
  conversión: un dato equivocado sin ningún error. El control del nibble lo
  detectaría casi siempre, pero coincide por azar una de cada 16 veces.
- Si el driver o el bloque pusieran el byte en la mitad alta (`0xbb00`), cada
  byte sería un comando: `0x12` → `0x1200` (manual, canal 4, completo) pero
  `0x80` → `0x8000` (**entrar a programar Auto-1**), y el byte siguiente, de
  cualquier programa, se tomaría como máscara. No es lo que se espera en este
  nodo, pero muestra por qué un byte suelto nunca es una trama segura.

Conclusión (*recomendación*): **en este nodo la librería usa solo la
transferencia de palabras de 16 bits**, una palabra por llamada (sección 2).
La función de 8 bits de `spi` no se usa con este chip.

Orden de bytes: con palabras de 16 bits, `spidev` toma el buffer como
`uint16_t` en el orden de la CPU (little endian en este ARM) y el ADC recibe
el MSB primero (dato informado; el firmware pone el byte bajo en la posición
0 del buffer). Con una función de `spi` que reciba `uint16_t`, el driver del
chip no maneja bytes: pasa la palabra tal cual.

### Nota: chip select a mitad de trama en otro controlador

Solo importaría si el chip se conectara a otro controlador (por ejemplo uno
que suba CS entre palabras de 8 bits). El datasheet no dice qué hace el chip
con una trama de menos de 16 ciclos (sección 2). Dos posibilidades, sin forma
de elegir por el datasheet: que descarte la trama incompleta, o que tome los
bits recibidos como comando, con lo que cada byte sería un comando aparte y
un segundo byte `0x80` sería «entrar a programar Auto-1». En cualquier caso,
el segundo byte devolvería otra vez el nibble del canal (cada bajada de CS
empieza una trama, p28). No hace falta una prueba para distinguirlas mientras
el chip esté en el bloque de 16 bits.

---

## 11. Dudas y discrepancias

### 11.1 Discrepancias y huecos del datasheet

- **D1. Flanco de muestreo.** p28: «With the falling edge of CS, the input
  signal from the selected channel is sampled». p33 (texto de la figura 51):
  «On the rising edge of CS of the (N+2)th frame, the input signal for CH4 is
  sampled», y «the SDI command is parsed and on the rising edge of CS of the
  (N+1)th frame», frase incompleta. La figura 51 (p33) también marca
  «Sample» en la **subida** de CS, igual que su texto. La bajada la marcan la
  figura 1 (p18), el texto de p28 y los diagramas de flujo de p32, p34 y p38
  («Samples and converts channel selected in 'frame n-1'» al entrar cada
  trama por la bajada de CS). **Decisión: bajada de CS** (p28, figura 1,
  diagramas de flujo). No cambia la latencia de dos tramas.
- **D2. Tabla 1 (p33)**: «DOI5, DOI4, DOI3, DOI2» por `DO15`–`DO12` (tablas 2 y
  5 lo escriben bien).
- **D3. Tabla 13 (p45)**: en la trama 1 dice «DI11-14 Do not care»; debería
  ser `DI11`–`DI00`.
- **D4. Referencias a tablas equivocadas en los diagramas de flujo**: figura 54
  (p37) dice «as per tables 4,5» por 3 y 4; figura 58 (p42) «Refer table 9»
  por la 11; figura 59 (p44) «as per table 8» por la 13.
- **D5. Cuándo se apaga con `DI05` = 1**: p28 y p29 dicen «on the 16th falling
  edge of SCLK in the next data frame»; las tablas 1, 2 y 5 solo «on 16th SCLK
  falling edge». Se toma la trama siguiente (p28). Qué devuelve SDO con el
  chip apagado, no especificado; para despertarlo hace falta escribir `DI05`
  = 0 con `DI11` = 1, y se despierta «on the CS falling edge» siguiente (p28,
  p29).
- **D6. Reset del registro de Auto-2**: p30 dice que `DI09`–`DI06` vuelven a
  `F` (16 canales); la tabla 6 (p41) pone «NA» en la columna de reset.
- **D7. `DI11` = 0 en Auto-1 y Auto-2** conserva «DI10-00», incluido `DI10`
  (reiniciar la secuencia). Si el último `DI11` = 1 tenía `DI10` = 1, no queda
  claro si cada trama con `DI11` = 0 reinicia la secuencia otra vez.
  Tampoco qué es «the previous frame» cuando la trama anterior fue de
  programación, de continuar o de otro modo (en manual `DI10` es un bit del
  canal). *Deducción*: se conserva el último valor escrito con `DI11` = 1 en
  el registro de control de modo. Medir antes de usar Auto con `DI11` = 0.
- **D8. Registro de GPIO**: `xx1` en `DI06`–`DI04` incluye `101` y `111`, que
  también tienen el bit de «GPIO1 alarma baja»; la tabla dice para `xx1` que
  `GPIO1` sigue siendo GPIO. Tampoco se dice cómo se combinan `DI06` (rango por
  software) y `GPIO2` como entrada de rango, ni qué devuelve un GPIO de salida
  en SDO con `DI04` = 1 cuando el pin está forzado desde afuera.
- **D9. Tabla 9 (p41)**: da el fondo de escala de 10 bits como `0011 1111
  1111`, alineado a la derecha, mientras p28 y la figura 3 ponen el dato de 10
  bits en `DO11`–`DO02`. Es el valor del código, no su posición. Qué salen en
  `DO01`–`DO00` (10 bits) y `DO03`–`DO00` (8 bits), no especificado. No afecta
  al ADS7953.
- **D10. Reset por `DI09`**: «resets all registers in the next CS frame». Si
  la trama siguiente se interpreta (antes o después del reset) y si su SDO es
  válido, no especificado. Hasta una conversión inválida después de un reset
  (p13).
- **D11. Tabla de tiempos (p17)**: el encabezado dice «All specifications
  typical» pero las columnas son mínimo y máximo, y la historia de revisiones
  (p4) cambió `t_su1` y `t_su2` de máximo a mínimo. Se toman como mínimos y
  máximos.
- **D12. Nota de cuenta, margen a 20 MHz** (*deducción*, no es una duda
  grave): `t_d2` máximo (35 ns a 1,8 V, 27 ns a 3 V) supera el medio período
  de 20 MHz (25 ns). El firmware ya trabaja a 20 MHz en casi todas las placas
  (dato informado), así que en la práctica alcanza; queda como dato si alguna
  vez aparecen bits corridos.
- **D13. Referencia**: p29 dice «can operate with an external 2.5-V ±10-mV
  reference»; las condiciones recomendadas y las características (p10, p13)
  admiten 2 a 3 V, y la nota (6) de p13 dice que debajo de 2,4 V empeora el
  ruido. Las características están medidas con V_REF = 2,5 V ± 0,1 V (p12).
- **D14. El datasheet no nombra el modo SPI** (CPOL/CPHA): se deduce de la
  figura 2 (sección 2).
- **D15. No especificado**, sin más: qué hace el chip con CS alto antes de 16
  ciclos o con más de 16 ciclos; los códigos `0101`, `0110`, `0111`, `1010` y
  `1011`; la SCLK mínima; una máscara de Auto-1 en cero; qué hay en SDO
  mientras el chip está apagado; si la conversión satura fuera de rango;
  cuánto tarda en estabilizarse un cambio de rango.
- **Conversión a texto**: perdió la tabla 3 (p37). Las demás tablas
  comparadas coinciden con el PDF. Las descripciones de figuras del `.llm.md`
  no son datos.

### 11.2 Diferencias con la documentación del proyecto

- **`bus/spi/LEEME.md`, ancho del bloque de la FPGA**: dice «Altera, el ancho
  del IP tiene que ser 8 bits para que una palabra sea un byte». Según el
  dato informado, el bloque del ADC es de 16 bits. Para este chip hace falta
  la transferencia de palabras de 16 bits (sección 10), que la librería `spi`
  está agregando.
- **`bus/spi/LEEME.md`, ejemplo de `-x`**: manda `1280`, `1180`, `1280`,
  `1280` como tramas de 2 bytes con palabras de 8 bits en `spidev2.0`. Con
  el bloque de 16 bits, cada byte sale como una trama propia (sección 10):
  ocho tramas de «continuar» (si los bits altos van en 0), y las respuestas
  son bytes bajos de ocho conversiones. No escribe nada, pero tampoco prueba
  lo que dice: los nibbles 5 y 3 no van a aparecer. Hay que rehacerlo con
  palabras de 16 bits. Además usa canales impares; con palabras de 16 bits da
  igual, pero un segundo byte `0x80` suelto es «entrar a programar Auto-1»
  en cualquier esquema donde un byte llegue como comando: canales pares
  (`0x1200`, `0x1100`) son más seguros en una prueba.
- **`bus/spi/LEEME.md`** describe bien el modo (0), la latencia (N + 2) y el
  significado de `DI04`: coincide con este documento. «Una trama de 16 SCLK
  [...] es exactamente un `spi_xfer` de 2 bytes» deja de valer en este nodo.
- **`ideas.md` §1**: dice «`spidev2.0` (Altera, modo 0, 20 MHz)». El dato
  informado agrega que es un bloque dedicado al ADC, de 16 bits, y que una
  placa va a 128 kHz.
- **`ideas.md` §3**: «`init` solo lee: identifica el chip y da `-ENODEV`» no
  se puede cumplir con este chip; el proyecto decidió un `init` sin tramas
  (sección 8).
- **`device/ltc297x/LEEME.md` §1**: el contrato pide `struct i2c *bus` y
  `unsigned addr` «con `bus pmbus` o `bus i2c`»; para `bus spi` queda
  `struct spi *bus` sin `addr` (sección 9).

### 11.3 Preguntas para el dueño

Ya no son preguntas (dato informado, sección «Fuentes»): el nodo
(`spidev2.0`, lo pasa la aplicación), el ancho de palabra (16 bits) y la
velocidad (la fija la FPGA). Decididos por el proyecto: `init` y contrato
(secciones 8 y 9).

**Qué mide cada canal, qué referencia y qué rango usa cada placa no se
conoce, y no hace falta para escribir la librería.** Lo busca en el firmware
quien corra las pruebas en el laboratorio, y **solo se prueba lo que una
placa existente usa**. Lo mismo para lo que dependa de la placa en las
preguntas de abajo.

- **P1. Encapsulado y grado.** ¿TSSOP (4 GPIO) o VQFN (1 GPIO)? ¿Grado SB o
  S? Cambia qué GPIO existen.
- **P2. `DI11` en las lecturas.** ¿El firmware manda sus tramas de lectura
  con `DI11` = 0 (solo elige canal) o con `DI11` = 1 (escribe además rango,
  apagado, GPIO en SDO y salidas GPO en cada lectura)? ¿Con qué rango?
  La librería reproduce lo que hace el firmware (sección 8). Lo busca en el
  firmware quien corra las pruebas.
- **P3. Alimentaciones.** +VA y +VBD del chip. +VA decide si el rango 2 sirve
  (sección 6); +VBD, la nota de margen a 20 MHz (D12).
- **P4. Pull-up o pull-down en SDO.** SDO queda en alta impedancia entre
  tramas (p28). ¿La línea de datos de salida del chip tiene pull-up o
  pull-down en la placa? Decide qué se lee sin chip (`0x0000`, `0xFFFF` o
  cualquier cosa) y, con eso, qué puede y qué no puede detectar el programa
  de placa (sección 1).
- **P5. GPIO y alarmas.** ¿El firmware programa el registro de GPIO o las
  alarmas? ¿Algún GPIO es salida, `PD` (`GPIO3`), entrada de rango (`GPIO2`) o
  alarma hacia la FPGA? ¿Deja `DI04` = 1? ¿Usa Auto-1 o Auto-2?
- **P6. Reset.** ¿Puede la librería ofrecer el reset (`0x4200`), o el estado
  del chip es solo del firmware?

### 11.4 Qué conviene medir en la placa

Todo lo que emite tramas, con acuerdo, con el firmware detenido y en un
nodo donde se sabe que hay un ADS7953, con la transferencia de palabras de
16 bits.

- **M1.** `spi_check` sin opciones: modo, velocidad y driver del nodo, para
  comparar con el dato informado.
- **M2.** Tramas `0x0000` (no cambian nada fuera de una secuencia de
  programación): el nibble alto tiene que ser constante. Es un primer
  indicio; no distingue un chip de una línea pegada (P4).
- **M3.** Dos canales pares en modo manual con `DI11` = 0, por ejemplo
  `0x1200`, `0x1200`, `0x1200`, `0x1100`, `0x1100`, `0x1100`, `0x0000`,
  `0x0000`: el nibble alto de las respuestas 3 a 8 tiene que ser 4, 4, 4, 2,
  2, 2 (latencia de dos tramas). Confirma modo, palabra de 16 bits, orden de
  bits y latencia. Deja el chip en modo manual en el canal 2.
- **M4.** Un canal con una tensión conocida, si la placa tiene uno: confirma
  V_REF, rango y la fórmula de la sección 6.
- **M5.** Con un analizador lógico, si hay uno a mano: CS bajo durante los
  16 ciclos de una palabra y alto entre palabras, SCLK real y reposo bajo.

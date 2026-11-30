# Si5351: tabla de registros

Tabla de registros del Si5351A/B/C en 10-MSOP y 20-QFN, sacada del
datasheet y de la nota de aplicación AN619, como paso previo al driver
`si5351`. No es código: es la referencia contra la que se escribe y se
revisa el driver.

## Fuentes y convenciones

- **Datasheet** Si5351A/B/C-B, Rev. 1.3 (27 de agosto de 2021), 47 páginas:
  `si5351.pdf` del repositorio de datasheets y su conversión
  `output/si5351/si5351.llm.md`. Citado **DS pNN**. El datasheet **no trae
  el mapa de registros**: remite a la AN619 (DS p26).
- **AN619**, "Manually Generating an Si5351 Register Map for 10-MSOP and
  20-QFN Devices", Rev. 0.8 (23 de septiembre de 2021), 63 páginas: `an619.pdf`.
  Citada **AN pNN**. Texto sacado con `pdftotext -layout`; las tablas de bits
  que salieron desalineadas se compararon con el PDF (registros 92 y 187).
- Las páginas son las del PDF, que en los dos documentos coinciden con el
  número impreso al pie.
- **No se usó otra fuente.** El código de Linux (`clk-si5351`) no se
  consultó para este documento.
- Lo que no está en ninguno de los dos se marca **«no especificado»**. Lo que
  es razonamiento propio va marcado *deducción*, y una decisión de la
  librería, **criterio de la librería** (para que el dueño la confirme).
- Registros en **decimal**, como la AN619 (`registro 177`), con el
  hexadecimal al lado cuando ayuda (`0xB1`). Direcciones de bus en 7 bits.
- Nombres de registros y bits en inglés, como la AN619.
- **Fuera de alcance**: el Si5351 en 16-QFN, que tiene otro mapa (AN1234,
  AN p1), y el Si5350 (configurado por pines).

---

## 1. Identificación y direcciones

### Variantes y encapsulados

| Variante | Referencia | Salidas | Notas | Ref |
|---|---|---|---|---|
| Si5351A | Solo cristal (`XA`/`XB`) | 3 (10-MSOP) u 8 (20-QFN) | Dos PLL, A y B | DS p1, p4; AN p1 |
| Si5351B | Cristal + VCXO (pin `VC`) | 8 (20-QFN) | El VCXO es el PLLB | DS p1, p4; AN p1, p9 |
| Si5351C | Cristal + `CLKIN` | 8 (20-QFN) | Cada PLL toma el cristal o `CLKIN`; pin `INTR` | DS p1, p4, p17; AN p3 |

- El 10-MSOP existe **solo en Si5351A** y saca `CLK0`–`CLK2` (DS p34). Los
  registros de `CLK3`–`CLK7` existen igual (es el mismo mapa); la AN619 pide
  apagarlos (`CLKx_PDN` = 1) al programar a mano un 10-MSOP en blanco
  (AN p6, p22–p26).
- Cristal de 25 o 27 MHz (DS p10, tabla 6). `CLKIN` de 10 a 100 MHz
  (DS p10). Salidas de 2,5 kHz a 200 MHz (DS p10, tabla 7).
- **Piezas preprogramadas de fábrica**: con ClockBuilder Pro se encarga
  una pieza con una configuración propia, identificada por un código de
  cinco caracteres en el número de parte (DS p4, p34). Esa configuración vive
  en la NVM (OTP) y se copia a la RAM al encender (DS p20). La librería no
  distingue una pieza en blanco de una preprogramada: lee lo que hay en RAM.

### Dirección

"The 7-bit device (slave) address of the Si5351 consist of a 6-bit fixed
address plus a user selectable LSB bit" (DS p18, figura 6): `110000x`.

| `A0` | Dirección | Quién tiene el pin |
|---|---|---|
| 0 (o sin pin) | **`0x60`** | Todos: "If a part does not have the A0 pin, the default address is 0x60" |
| 1 | `0x61` | Solo Si5351A 20-QFN (y 16-QFN, fuera de alcance) |

(DS p18.) El pin `A0` no tiene pull interno documentado: "Input pins are not
internally pulled up" (DS p29, nota de la tabla de pines del Si5351C).

### Identificador

**El Si5351 no tiene registro de identificación**: ni fabricante, ni modelo,
ni variante (A/B/C), ni encapsulado. Lo único fijo que se puede leer es el
registro 0:

- `REVID[1:0]` (bits 1:0): "Revision number of the device" (AN p14). Los
  valores no están listados (D20).
- bit 2: "Reserved. Leave as default" (AN p14), con "Reset value = 0000 0000"
  para todo el registro (AN p13).

### Lecturas seguras para un `init` que solo lee

Ninguna lectura tiene efecto documentado: no hay registros que se borren al
leerse (los "sticky" del registro 1 se borran **escribiendo** un 0, AN p15).
La AN619 sí dice que durante la inicialización "It is not recommended to read
or write registers in RAM through the I2C interface until initialization is
complete" (AN p13), y que el bit `SYS_INIT` del registro 0 lo indica.

**Criterio de la librería** (`init`): una sola lectura de un byte del
registro 0.

- Si no contesta: el error del bus (un NACK).
- Si `SYS_INIT` = 1: `-EAGAIN` (el chip todavía copia la NVM; probar de
  nuevo). La instancia no cambia.
- Si no: 0. **`init` no identifica el chip y nunca da `-ENODEV`**: solo
  comprueba que algo contesta en esa dirección y que, si es un Si5351,
  terminó de inicializar. No se usa el bit 2 reservado: "Leave as default"
  no garantiza el valor que se lee, y la revisión 0.7 de la AN619 cambió la
  descripción de este registro (AN p62). Qué chip hay en qué dirección lo
  sabe la aplicación.

No se lee ningún registro reservado (D19).

---

## 2. Protocolo

### Transacciones (DS p18–p19)

- Esclavo I²C de 7 bits, 100 kbps o 400 kbps (DS p18). Registros de un
  byte; dirección de registro de 8 bits.
- Escritura: `S, addr+W, reg, dato, P`. **Ráfaga** con autoincremento:
  `S, addr+W, reg, dato, dato+1, ..., P` (DS p19, figura 7).
- Lectura en dos tramos: escritura de la dirección de registro y después
  lectura; la figura 8 dibuja un STOP entre los dos (`... Reg Addr, A, P`
  y `S, addr+R, ...`). Ráfaga de lectura con autoincremento (DS p19).
  *Deducción*: `i2c_xfer` hace escritura y lectura con START repetido, sin
  STOP; el datasheet no dice que el chip lo rechace, y el bus I²C lo
  permite (UM10204, que el DS cita en p11). A confirmar en la placa (M8).
- Sin PEC ni byte de cantidad.
- Pull-up de SDA y SCL a `VDD`, de al menos 1 kΩ (DS p18, p27).
- **Timeout**: la tabla 9 trae `T_TO` 25–35 ms con la condición "Timeout
  Enabled" (DS p11), y el texto dice "SDA timeout is supported for
  compatibility with SMBus interfaces" (DS p19). Ningún registro de la
  AN619 lo habilita: no se sabe si está activo (D17).

### Autoincremento a través de registros reservados

Una ráfaga que cruce un hueco del mapa (por ejemplo de 92 a 149) leería o
escribiría registros no documentados: **no especificado**. El driver solo
hace ráfagas dentro de tramos documentados y contiguos: `15`–`92` (todos
documentados) y los bloques de un divisor.

---

## 3. Tabla completa de registros

**108 registros** documentados en la AN619 (mapa en AN p10–p12, detalle en
AN p13–p61). Todos de 8 bits, todos volátiles (RAM; la NVM es OTP y no se
escribe por I²C, DS p20).

Columnas:

- **Identificador**: el nombre del descriptor en la librería. Regla: el
  título de la AN619 en mayúsculas, con cada tramo de otros caracteres
  cambiado por `_` (`CLK0 Control` → `CLK0_CONTROL`). Donde el título se
  repite (los parámetros de divisores, de spread spectrum y del VCXO), el
  identificador son los campos del registro, del bit alto al bajo, sin
  `Reserved` ni `Unused`, con el bloque una sola vez y el rango de bits
  (`MSNA_P3_15_8`, `MS0_R0_DIV_DIVBY4_P1_17_16`).
- **L/E**: `R` solo lectura, `R/W` lectura y escritura, según la fila
  `Type` de cada registro.
- **Reset**: "Reset value" de la AN619. **Al encender, la RAM toma lo que
  tiene la NVM** (DS p20): en una pieza preprogramada esos valores son los de
  la pieza, no estos (D10).
- **Efectos** (abreviaturas):
  - `VIVO`: lo cambia el chip solo (estado; un bit que se borra solo).
  - `BORRA`: escribirlo borra estado (los bits sticky).
  - `INTR`: escribirlo cambia cuándo baja el pin `INTR` (Si5351C).
  - `RELOJ`: escribirlo cambia la frecuencia, la fase, la fuente, el
    encendido, la habilitación, la polaridad o el manejo de una salida o de
    un PLL. **Estos relojes pueden alimentar a toda la placa.**
  - `SALIDA`: escribirlo habilita, deshabilita o apaga una salida, o cambia
    qué hace el pin de una salida deshabilitada o quién la controla.
  - `RESET`: escribir un 1 resetea un PLL (sus salidas se cortan o
    saltan).
  - `RSV`: tiene bits reservados (sección 4 dice qué escribir).
  - `FIJO`: la AN619 pide escribir un valor fijo en algunos bits.
- **Ref**: página de la AN619 del detalle del registro.

| Reg. | Hex | Identificador | Nombre (AN619) | L/E | Reset | Efectos | Ref |
|---|---|---|---|---|---|---|---|
| 0 | `0x00` | `DEVICE_STATUS` | Device Status | R | `0x00` | VIVO; RSV b2 | 13 |
| 1 | `0x01` | `INTERRUPT_STATUS_STICKY` | Interrupt Status Sticky | R/W | `0x00` | VIVO; BORRA; INTR; RSV b[2:0] | 15 |
| 2 | `0x02` | `INTERRUPT_STATUS_MASK` | Interrupt Status Mask | R/W | `0x00` | INTR; RSV b[2:0] | 16 |
| 3 | `0x03` | `OUTPUT_ENABLE_CONTROL` | Output Enable Control | R/W | `0x00` | SALIDA | 17 |
| 9 | `0x09` | `OEB_PIN_ENABLE_CONTROL_MASK` | OEB Pin Enable Control Mask | R/W | `0x00` | SALIDA | 17 |
| 15 | `0x0F` | `PLL_INPUT_SOURCE` | PLL Input Source | R/W | `0x00` | RELOJ; RSV b[5:4], b[1:0] | 18 |
| 16 | `0x10` | `CLK0_CONTROL` | CLK0 Control | R/W | `0x00` | SALIDA; RELOJ | 19 |
| 17 | `0x11` | `CLK1_CONTROL` | CLK1 Control | R/W | `0x00` | SALIDA; RELOJ | 20 |
| 18 | `0x12` | `CLK2_CONTROL` | CLK2 Control | R/W | `0x00` | SALIDA; RELOJ | 21 |
| 19 | `0x13` | `CLK3_CONTROL` | CLK3 Control | R/W | `0x00` | SALIDA; RELOJ | 22 |
| 20 | `0x14` | `CLK4_CONTROL` | CLK4 Control | R/W | `0x00` | SALIDA; RELOJ | 23 |
| 21 | `0x15` | `CLK5_CONTROL` | CLK5 Control | R/W | `0x00` | SALIDA; RELOJ | 24 |
| 22 | `0x16` | `CLK6_CONTROL` | CLK6 Control | R/W | `0x00` | SALIDA; RELOJ (también `FBA_INT`) | 25 |
| 23 | `0x17` | `CLK7_CONTROL` | CLK7 Control | R/W | `0x00` | SALIDA; RELOJ (también `FBB_INT`) | 26 |
| 24 | `0x18` | `CLK3_0_DISABLE_STATE` | CLK3–0 Disable State | R/W | `0x00` | SALIDA | 27 |
| 25 | `0x19` | `CLK7_4_DISABLE_STATE` | CLK7–4 Disable State | R/W | `0x00` | SALIDA | 27 |
| 26 | `0x1A` | `MSNA_P3_15_8` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 28 |
| 27 | `0x1B` | `MSNA_P3_7_0` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 28 |
| 28 | `0x1C` | `MSNA_P1_17_16` | Multisynth NA Parameters | R/W | `xx` | RELOJ; RSV b[7:2] | 28 |
| 29 | `0x1D` | `MSNA_P1_15_8` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 29 |
| 30 | `0x1E` | `MSNA_P1_7_0` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 29 |
| 31 | `0x1F` | `MSNA_P3_P2_19_16` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 29 |
| 32 | `0x20` | `MSNA_P2_15_8` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 30 |
| 33 | `0x21` | `MSNA_P2_7_0` | Multisynth NA Parameters | R/W | `xx` | RELOJ | 30 |
| 34 | `0x22` | `MSNB_P3_15_8` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 30 |
| 35 | `0x23` | `MSNB_P3_7_0` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 31 |
| 36 | `0x24` | `MSNB_P1_17_16` | Multisynth NB Parameters | R/W | `xx` | RELOJ; RSV b[7:2] | 31 |
| 37 | `0x25` | `MSNB_P1_15_8` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 31 |
| 38 | `0x26` | `MSNB_P1_7_0` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 32 |
| 39 | `0x27` | `MSNB_P3_P2_19_16` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 32 |
| 40 | `0x28` | `MSNB_P2_15_8` | Multisynth NB Parameters | R/W | `xx` | RELOJ | 32 |
| 41 | `0x29` | `MSNB_P2_7_0` | Multisynth NB Parameters | R/W | (sin dato) | RELOJ | 33 |
| 42 | `0x2A` | `MS0_P3_15_8` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 33 |
| 43 | `0x2B` | `MS0_P3_7_0` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 33 |
| 44 | `0x2C` | `MS0_R0_DIV_DIVBY4_P1_17_16` | Multisynth0 Parameters | R/W | `xx` | RELOJ; RSV b7 | 34 |
| 45 | `0x2D` | `MS0_P1_15_8` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 34 |
| 46 | `0x2E` | `MS0_P1_7_0` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 35 |
| 47 | `0x2F` | `MS0_P3_P2_19_16` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 35 |
| 48 | `0x30` | `MS0_P2_15_8` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 35 |
| 49 | `0x31` | `MS0_P2_7_0` | Multisynth0 Parameters | R/W | `xx` | RELOJ | 36 |
| 50 | `0x32` | `MS1_P3_15_8` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 36 |
| 51 | `0x33` | `MS1_P3_7_0` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 36 |
| 52 | `0x34` | `MS1_R1_DIV_DIVBY4_P1_17_16` | Multisynth1 Parameters | R/W | `xx` | RELOJ; RSV b7 | 37 |
| 53 | `0x35` | `MS1_P1_15_8` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 37 |
| 54 | `0x36` | `MS1_P1_7_0` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 38 |
| 55 | `0x37` | `MS1_P3_P2_19_16` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 38 |
| 56 | `0x38` | `MS1_P2_15_8` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 38 |
| 57 | `0x39` | `MS1_P2_7_0` | Multisynth1 Parameters | R/W | `xx` | RELOJ | 39 |
| 58 | `0x3A` | `MS2_P3_15_8` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 39 |
| 59 | `0x3B` | `MS2_P3_7_0` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 39 |
| 60 | `0x3C` | `MS2_R2_DIV_DIVBY4_P1_17_16` | Multisynth2 Parameters | R/W | `xx` | RELOJ; RSV b7 | 40 |
| 61 | `0x3D` | `MS2_P1_15_8` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 40 |
| 62 | `0x3E` | `MS2_P1_7_0` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 41 |
| 63 | `0x3F` | `MS2_P3_P2_19_16` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 41 |
| 64 | `0x40` | `MS2_P2_15_8` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 41 |
| 65 | `0x41` | `MS2_P2_7_0` | Multisynth2 Parameters | R/W | `xx` | RELOJ | 42 |
| 66 | `0x42` | `MS3_P3_15_8` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 42 |
| 67 | `0x43` | `MS3_P3_7_0` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 42 |
| 68 | `0x44` | `MS3_R3_DIV_DIVBY4_P1_17_16` | Multisynth3 Parameters | R/W | `xx` | RELOJ; RSV b7 | 43 |
| 69 | `0x45` | `MS3_P1_15_8` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 43 |
| 70 | `0x46` | `MS3_P1_7_0` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 44 |
| 71 | `0x47` | `MS3_P3_P2_19_16` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 44 |
| 72 | `0x48` | `MS3_P2_15_8` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 44 |
| 73 | `0x49` | `MS3_P2_7_0` | Multisynth3 Parameters | R/W | `xx` | RELOJ | 45 |
| 74 | `0x4A` | `MS4_P3_15_8` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 45 |
| 75 | `0x4B` | `MS4_P3_7_0` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 45 |
| 76 | `0x4C` | `MS4_R4_DIV_DIVBY4_P1_17_16` | Multisynth4 Parameters | R/W | `xx` | RELOJ; RSV b7 | 46 |
| 77 | `0x4D` | `MS4_P1_15_8` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 46 |
| 78 | `0x4E` | `MS4_P1_7_0` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 47 |
| 79 | `0x4F` | `MS4_P3_P2_19_16` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 47 |
| 80 | `0x50` | `MS4_P2_15_8` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 47 |
| 81 | `0x51` | `MS4_P2_7_0` | Multisynth4 Parameters | R/W | `xx` | RELOJ | 48 |
| 82 | `0x52` | `MS5_P3_15_8` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 48 |
| 83 | `0x53` | `MS5_P3_7_0` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 48 |
| 84 | `0x54` | `MS5_R5_DIV_DIVBY4_P1_17_16` | Multisynth5 Parameters | R/W | `xx` | RELOJ; RSV b7 | 49 |
| 85 | `0x55` | `MS5_P1_15_8` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 49 |
| 86 | `0x56` | `MS5_P1_7_0` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 50 |
| 87 | `0x57` | `MS5_P3_P2_19_16` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 50 |
| 88 | `0x58` | `MS5_P2_15_8` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 50 |
| 89 | `0x59` | `MS5_P2_7_0` | Multisynth5 Parameters | R/W | `xx` | RELOJ | 51 |
| 90 | `0x5A` | `MS6_P1_7_0` | Multisynth6 Parameters | R/W | `xx` | RELOJ | 51 |
| 91 | `0x5B` | `MS7_P1_7_0` | Multisynth7 Parameters | R/W | `xx` | RELOJ | 51 |
| 92 | `0x5C` | `CLOCK_6_AND_7_OUTPUT_DIVIDER` | Clock 6 and 7 Output Divider | R/W | `xx` | RELOJ; RSV b7, b3 | 52 |
| 149 | `0x95` | `SSC_EN_SSDN_P2_14_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 53 |
| 150 | `0x96` | `SSDN_P2_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 53 |
| 151 | `0x97` | `SSC_MODE_SSDN_P3_14_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 53 |
| 152 | `0x98` | `SSDN_P3_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 54 |
| 153 | `0x99` | `SSDN_P1_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 54 |
| 154 | `0x9A` | `SSUDP_11_8_SSDN_P1_11_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 54 |
| 155 | `0x9B` | `SSUDP_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 54 |
| 156 | `0x9C` | `SSUP_P2_14_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ; RSV b7 | 55 |
| 157 | `0x9D` | `SSUP_P2_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 55 |
| 158 | `0x9E` | `SSUP_P3_14_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ; RSV b7 | 55 |
| 159 | `0x9F` | `SSUP_P3_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 56 |
| 160 | `0xA0` | `SSUP_P1_7_0` | Spread Spectrum Parameters | R/W | `xx` | RELOJ | 56 |
| 161 | `0xA1` | `SS_NCLK_SSUP_P1_11_8` | Spread Spectrum Parameters | R/W | `xx` | RELOJ; FIJO b[7:4] = `0000` | 56 |
| 162 | `0xA2` | `VCXO_PARAM_7_0` | VCXO Parameter | R/W | `xx` | RELOJ | 56 |
| 163 | `0xA3` | `VCXO_PARAM_15_8` | VCXO Parameter | R/W | `xx` | RELOJ | 57 |
| 164 | `0xA4` | `VCXO_PARAM_21_16` | VCXO Parameter | R/W | `xx` | RELOJ; FIJO b[7:6] = `00` | 57 |
| 165 | `0xA5` | `CLK0_INITIAL_PHASE_OFFSET` | CLK0 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 57 |
| 166 | `0xA6` | `CLK1_INITIAL_PHASE_OFFSET` | CLK1 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 58 |
| 167 | `0xA7` | `CLK2_INITIAL_PHASE_OFFSET` | CLK2 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 58 |
| 168 | `0xA8` | `CLK3_INITIAL_PHASE_OFFSET` | CLK3 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 58 |
| 169 | `0xA9` | `CLK4_INITIAL_PHASE_OFFSET` | CLK4 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 59 |
| 170 | `0xAA` | `CLK5_INITIAL_PHASE_OFFSET` | CLK5 Initial Phase Offset | R/W | `0x00` | RELOJ; FIJO b7 = 0 | 59 |
| 177 | `0xB1` | `PLL_RESET` | PLL Reset | R/W | `0x00` | VIVO (se borra solo); RESET; RSV b6, b[4:0] | 60 |
| 183 | `0xB7` | `CRYSTAL_INTERNAL_LOAD_CAPACITANCE` | Crystal Internal Load Capacitance | R/W | `11xx xxxx` | RELOJ; FIJO b[5:0] = `010010` | 60 |
| 187 | `0xBB` | `FANOUT_ENABLE` | Fanout Enable | R/W | `xx` | RELOJ; RSV b5, b[3:0] | 61 |

Notas:

- **No están en la tabla** (no son descriptores): los registros 4–8, 10–14,
  171–176, 178–182, 184–186 y 188–255, que el mapa marca "Reserved"
  (AN p10–p12), y 93–148, que el mapa **no menciona** (salta de 92 a 149,
  AN p11). Qué dan al leerse y qué hace una escritura: no especificado
  (D19). El driver no los toca.
- El registro 41 no trae "Reset value" en su detalle (AN p33); los demás
  parámetros dicen `xxxx xxxx`.
- Escribir un bit reservado con otro valor que el "default": no
  especificado. La capa de registros escribe lo que le dan; `update_reg`
  conserva los bits fuera de la máscara tal como los leyó.

---

## 4. Detalle de bits

Los valores de reset son los de la AN619 (ver D10).

### Registro 0, Device Status (AN p13–p14). R

| Bit | Nombre | Significado |
|---|---|---|
| 7 | `SYS_INIT` | 1: el chip está copiando la NVM a RAM e inicializando; "not operational until initialization is complete". 0: listo |
| 6 | `LOL_B` | 1: PLLB sin enganche ("Si5351A/C only", D1) |
| 5 | `LOL_A` | 1: PLLA sin enganche |
| 4 | `LOS_CLKIN` | 1: pérdida de señal en `CLKIN` (Si5351C) |
| 3 | `LOS_XTAL` | 1: pérdida de señal del cristal |
| 2 | — | Reservado, "Leave as default" (reset 0) |
| 1:0 | `REVID[1:0]` | Revisión del dispositivo (valores no listados, D20) |

En el Si5351C, `SYS_INIT`, `LOL_x` y `LOS_x` bajan el pin `INTR` salvo que
estén enmascarados (registro 2).

### Registro 1, Interrupt Status Sticky (AN p15). R/W

`SYS_INIT_STKY` (b7), `LOL_B_STKY` (b6), `LOL_A_STKY` (b5), `LOS_CLKIN_STKY`
(b4), `LOS_XTAL_STKY` (b3): cada uno se pone en 1 cuando su bit del registro
0 sube, y "remains high until cleared. **Writing a 0 to this register bit
will cause it to clear**". b[2:0] reservados, "Leave as default". Qué hace
escribir un 1: no especificado (D18).

### Registro 2, Interrupt Status Mask (AN p16). R/W

`SYS_INIT_MASK` (b7), `LOL_B_MASK` (b6), `LOL_A_MASK` (b5), `LOS_CLKIN_MASK`
(b4), `LOS_XTAL_MASK` (b3): 1 = esa condición no baja `INTR` (Si5351C only).
b[2:0] reservados. Su único efecto documentado es sobre `INTR`.

### Registro 3, Output Enable Control (AN p17). R/W

`CLKx_OEB` en el bit x: **0 = salida habilitada, 1 = deshabilitada**. Una
salida deshabilitada queda en el estado de su `CLKx_DIS_STATE`
(registros 24–25), salvo que ese campo diga "never disabled". El pin `OEB`
también deshabilita (registro 9).

### Registro 9, OEB Pin Enable Control Mask (AN p17). R/W

`OEB_MASKx` en el bit x: 0 = el pin `OEB` controla `CLKx`; 1 = no lo
controla. (La tabla del detalle llama al campo `OEB_CLKx`.)

### Registro 15, PLL Input Source (AN p18). R/W

| Bits | Nombre | Significado |
|---|---|---|
| 7:6 | `CLKIN_DIV[1:0]` | División de `CLKIN` antes de los PLL: `00` ÷1, `01` ÷2, `10` ÷4, `11` ÷8. La entrada del PLL tiene que quedar entre 10 y 40 MHz (D6) |
| 5:4 | — | Reservados |
| 3 | `PLLB_SRC` | 0: cristal; 1: `CLKIN` (Si5351C) |
| 2 | `PLLA_SRC` | 0: cristal; 1: `CLKIN` (Si5351C) |
| 1:0 | — | Reservados |

### Registros 16–23, CLKx Control (AN p19–p26). R/W

| Bits | Nombre | Significado |
|---|---|---|
| 7 | `CLKx_PDN` | 1: driver de la salida apagado |
| 6 | `MSx_INT` (16–21) | 1: Multisynth x en modo entero. Solo con un divisor **entero par** ("Not valid for odd integers", AN p20); la fase inicial necesita modo fraccional |
| 6 | `FBA_INT` (22) | 1: el divisor de realimentación del PLLA en modo entero; "fractional mode is necessary when spread spectrum is specified" (AN p25) |
| 6 | `FBB_INT` (23) | Ídem para el PLLB (AN p26) |
| 5 | `MSx_SRC` | 0: Multisynth x toma el PLLA; 1: el PLLB (Si5351A/C) o el VCXO (Si5351B). En el 23 el mapa dice `MS6_SRC` (D2): es `MS7_SRC` |
| 4 | `CLKx_INV` | 1: salida invertida |
| 3:2 | `CLKx_SRC[1:0]` | Fuente de la salida, tabla de abajo |
| 1:0 | `CLKx_IDRV[1:0]` | Corriente de salida: `00` 2 mA, `01` 4 mA, `10` 6 mA, `11` 8 mA |

`CLKx_SRC`:

| Valor | CLK0, CLK4 | CLK1–CLK3 | CLK5–CLK7 |
|---|---|---|---|
| `00` | Cristal (sin PLL ni Multisynth) | Cristal | Cristal |
| `01` | `CLKIN` (sin PLL ni Multisynth) | `CLKIN` | `CLKIN` |
| `10` | **Reservado**, "Do not select this option" | Multisynth 0 | Multisynth 4 |
| `11` | Multisynth x | Multisynth x | Multisynth x |

(AN p19–p26; AN p5, sección 4.2.1.) La salida pasa después por su divisor
`Rx` (figura 2, AN p4), cualquiera sea la fuente: "XO, CLKIN, or a divided
version of either" (AN p5).

### Registros 24–25, Disable State (AN p27). R/W

Dos bits por salida (24: `CLK3`..`CLK0` en b[7:6]..b[1:0]; 25: `CLK7`..`CLK4`):
`00` baja, `01` alta, `10` alta impedancia, **`11` nunca se deshabilita**.

### Registros 26–41: divisor de realimentación de cada PLL (AN p28–p33)

Ver sección 5. En 28 y 36, b[7:4] "Unused" y b[3:2] "Reserved. Leave as
default, 0" (D14).

### Registros 42–89: Multisynth 0 a 5 (AN p33–p51)

Bloque de 8 registros por Multisynth, el *x* empieza en `42 + 8·x`. Ver
sección 5. El tercer registro de cada bloque (44, 52, …, 84) trae además el
divisor de salida `Rx_DIV[2:0]` (b[6:4]) y `MSx_DIVBY4[1:0]` (b[3:2]); b7
"Unused".

### Registros 90–92: Multisynth 6 y 7 (AN p51–p52)

90: `MS6_P1[7:0]`; 91: `MS7_P1[7:0]`: el divisor directamente ("This 8-bit
number is the Multisynth6 divide ratio"), par y ≥ 6. 92: `R7_DIV[2:0]`
(b[6:4]) y `R6_DIV[2:0]` (b[2:0]); b7 y b3 reservados (D3).

### Registros 149–161, spread spectrum del PLLA (AN p53–p56)

| Reg. | Contenido |
|---|---|
| 149 | b7 `SSC_EN` (1 habilita; OR con el pin `SSEN` en A/B); b[6:0] `SSDN_P2[14:8]` |
| 150 | `SSDN_P2[7:0]` |
| 151 | b7 `SSC_MODE` (0 down, 1 center); b[6:0] `SSDN_P3[14:8]` |
| 152 | `SSDN_P3[7:0]` |
| 153 | `SSDN_P1[7:0]` |
| 154 | b[7:4] `SSUDP[11:8]`; b[3:0] `SSDN_P1[11:8]` |
| 155 | `SSUDP[7:0]` |
| 156 | b7 sin uso; b[6:0] `SSUP_P2[14:8]` |
| 157 | `SSUP_P2[7:0]` |
| 158 | b7 sin uso; b[6:0] `SSUP_P3[14:8]` |
| 159 | `SSUP_P3[7:0]` |
| 160 | `SSUP_P1[7:0]` |
| 161 | b[7:4] `SS_NCLK[3:0]`: "**Must write 0000b**"; b[3:0] `SSUP_P1[11:8]` |

### Registros 162–164, VCXO (Si5351B, AN p56–p57)

`VCXO_Param[21:0]`: 162 bits 7:0, 163 bits 15:8, 164 b[5:0] bits 21:16; 164
b[7:6] "Only write 00b".

### Registros 165–170, fase inicial de CLK0–CLK5 (AN p57–p59)

b7 reservado, "Only write 0"; b[6:0] `CLKx_PHOFF[6:0]`: "one LSB equivalent
to a time delay of Tvco/4" (D8).

### Registro 177, PLL Reset (AN p60). R/W, reset `0x00`

| Bit | Nombre | Significado |
|---|---|---|
| 7 | `PLLB_RST` | "Writing a 1 to this bit will reset PLLB. This is a self clearing bit." |
| 6 | — | Reservado, "Leave as default" |
| 5 | `PLLA_RST` | Ídem para el PLLA |
| 4:0 | — | Reservados, "Leave as default" |

El datasheet escribe `0xAC` para resetear los dos (DS p21): pone además
b3 y b2 (D5).

### Registro 183, Crystal Internal Load Capacitance (AN p60). R/W, reset `11xx xxxx`

b[7:6] `XTAL_CL[1:0]`: `00` reservado ("Do not select this option"), `01`
6 pF, `10` 8 pF, `11` 10 pF (default). b[5:0]: "should be written to
010010b" (D16).

### Registro 187, Fanout Enable (AN p61). R/W, reset `xxxx xxxx`

b7 `CLKIN_FANOUT_EN`, b6 `XO_FANOUT_EN`, b4 `MS_FANOUT_EN` (fanout de
`CLKIN`, del cristal, y de Multisynth 0 y 4, a los multiplexores de salida):
"Set this bit to 1b" en los tres. b5 reservado; b[3:0] reservados sin
descripción en la tabla de funciones (D15).

---

## 5. Parámetros de varios registros

### Divisor de realimentación (MSNA, MSNB) y Multisynth 0–5

Los dos usan la misma codificación de `a + b/c` (AN p3, p5):

```
P1[17:0] = 128·a + floor(128·b/c) − 512
P2[19:0] = 128·b − c·floor(128·b/c)
P3[19:0] = c
```

Y, *deducción* algebraica de esas ecuaciones (la AN619 no la escribe):
`a + b/c = (P1 + 512 + P2/P3) / 128`.

Ubicación en el bloque de 8 registros (base `B` = 26 para MSNA, 34 para
MSNB, `42 + 8·x` para MSx):

| Registro | Bits | Contenido |
|---|---|---|
| `B` | 7:0 | `P3[15:8]` |
| `B+1` | 7:0 | `P3[7:0]` |
| `B+2` | 1:0 | `P1[17:16]` (MSx: además `Rx_DIV` en 6:4 y `DIVBY4` en 3:2) |
| `B+3` | 7:0 | `P1[15:8]` |
| `B+4` | 7:0 | `P1[7:0]` |
| `B+5` | 7:4 / 3:0 | `P3[19:16]` / `P2[19:16]` |
| `B+6` | 7:0 | `P2[15:8]` |
| `B+7` | 7:0 | `P2[7:0]` |

(AN p10–p11, p28–p51.) `c` va de 1 a 1 048 575 (20 bits; "8 + 1/1,048,575",
AN p2).

### Rangos de `a + b/c`

| Divisor | Rango válido | Ref |
|---|---|---|
| Realimentación (PLL) | **15 a 90** ("15 + 0/1,048,575 and 90") | AN p3 |
| Multisynth 0–5 | **4, 6, 8**, y fraccional de **8 + 1/1 048 575 a 2048** | AN p2, p5 (D12) |
| Multisynth 6–7 | **Enteros pares de 6 a 254** | AN p2, p4, p51 (D11) |
| `Rx` | 1, 2, 4, …, 128 (`Rx_DIV` = log2) | AN p6, p34 |

### Modos enteros

- `FBx_INT` = 1: solo con `a + b/c` entero par (AN p3); nunca con spread
  spectrum en el PLLA.
- `MSx_INT` = 1: solo con divisor entero par (AN p20); nunca con fase
  inicial (AN p5, p9).
- Con un divisor fraccional o impar, el bit tiene que estar en 0 (*deducción*
  de "Not valid for odd integers" y "If a + b/c is an even integer, integer
  mode may be enabled").

### División por 4 (Multisynth 0–5)

Para 150 MHz < f ≤ 200 MHz: `MSx_P1` = 0, `MSx_P2` = 0, `MSx_P3` = 1,
`MSx_INT` = 1, `MSx_DIVBY4[1:0]` = `11`, y el PLL a `4·f` (AN p5). `DIVBY4`:
`11` = ÷4, `00` = otro divisor (AN p34); `01` y `10` no están definidos.

### Divisores 6 y 8

Son válidos (AN p2) y la AN619 no dice cómo se codifican: *deducción*, con la
ecuación general y `b` = 0: 6 → `P1` = 256, 8 → `P1` = 512, `P2` = 0, `P3` = 1.

### Multisynth 6 y 7

`MSx_P1` = el divisor, directo (AN p5, p51). Sin `P2`, `P3`, `INT` ni
`DIVBY4`: "Multisynths 6 and 7 inherently operate in integer mode" (AN p5).

### Spread spectrum, VCXO, fase

Ecuaciones en AN p7–p9 (no las usa el driver, quedan en la capa de
registros):

- Down spread: `SSUDP = floor(fPFD / (4·31500))`,
  `SSDN = 64·(a+b/c)·amp / ((1+amp)·SSUDP)`, `SSDN_P1 = floor(SSDN)`,
  `SSDN_P2 = 32767·(SSDN − SSDN_P1)`, `SSDN_P3 = 32767`; `SSUP` = 0, 0, 1.
- Center spread: con 128 en lugar de 64, y `SSUP` con `(1 − amp)`.
- VCXO: `c` del PLLB = 10⁶; `VCXO_Param = 1,03·(128·a + b/10⁶)·APR`.
- Fase: `CLKx_PHOFF = Round(retardo · 4 · fVCO)`; solo con Multisynth
  fraccional (divisor > 8) y `MSx_INT` = 0.

---

## 6. Ecuaciones de frecuencia y rangos

```
fVCO  = fREF · (a + b/c)              fREF = fXTAL, o fCLKIN / CLKIN_DIV
fMS   = fVCO / (a + b/c)              (Multisynth; 4 con DIVBY4)
fCLKx = fFUENTE / 2^Rx_DIV            fFUENTE = fMS de la fuente, fXTAL o fCLKIN
```

(AN p2, p3, p5; figura 2 en AN p4.)

| Magnitud | Rango | Ref |
|---|---|---|
| Cristal | 25 a 27 MHz | DS p10, p11 |
| `CLKIN` | 10 a 100 MHz | DS p10 |
| Entrada del PLL (después de `CLKIN_DIV`) | 10 a 40 MHz (D6) | AN p3, p18 |
| VCO | **600 a 900 MHz** | AN p2 |
| Salida | **2,5 kHz a 200 MHz** (D7) | DS p1, p10 |
| Salida con Multisynth fraccional | hasta 150 MHz; de 150 a 200 MHz, ÷4 | AN p5 |
| Frecuencias únicas por encima de 112,5 MHz | Como mucho dos a la vez | DS p10, p16; AN p2 |
| Transición de frecuencia de salida | ≤ 10 µs | DS p9 |

- **Spread spectrum** solo en salidas del PLLA; **VCXO** solo del PLLB
  (AN p1, p2).
- En el Si5351C, si se usan el cristal y `CLKIN` a la vez, un PLL para cada
  uno (AN p2).
- **El chip no conoce la frecuencia de su cristal ni la de `CLKIN`**: la
  librería las recibe como argumento.
- En el Si5351B, una salida del VCXO tiene la frecuencia que dan sus
  registros solo con `VC` en el centro; el pin la corre (DS p9, p16). La
  librería informa la nominal.

---

## 7. Registros y operaciones con efecto

### 7.1 Lecturas

Ninguna lectura tiene efecto documentado. No hay registros que se borren al
leer.

### 7.2 Escrituras que cambian relojes

Casi todo el mapa escribible cambia un reloj (columna `Efectos`):

- **Registro 3** (`CLKx_OEB`): deshabilita o habilita salidas. El datasheet
  describe sin glitches la habilitación por el pin `OEB` (DS p17); por el
  registro, no especificado.
- **Registro 9**: le da o le quita al pin `OEB` el control de cada salida.
- **Registros 16–23**: `PDN` apaga el driver; `SRC`, `MSx_SRC` cambian la
  fuente; `INV` invierte; `IDRV` cambia la corriente; `MSx_INT`/`FBx_INT`
  cambian el modo del divisor.
- **Registros 15, 26–92**: cambian la frecuencia de un PLL o de una salida.
  "Glitchless frequency changes" (DS p1) y `T_FREQ` ≤ 10 µs (DS p9) hablan
  de las salidas; qué pasa con una salida mientras se escriben a medias los
  8 registros de un divisor: no especificado. El driver escribe cada bloque
  en una sola ráfaga.
- **Registros 149–170, 183, 187**: spread spectrum, VCXO, fase, carga del
  cristal (cambia la frecuencia del oscilador) y fanout.

### 7.3 Reset de PLL (registro 177)

Escribir 1 en `PLLA_RST` o `PLLB_RST` resetea ese PLL; el bit vuelve solo a
0 (AN p60). Lo que pasa con las salidas durante el reset y cuánto tarda en
volver a enganchar: no especificado (*deducción*: sus salidas se cortan o
saltan hasta que engancha; `LOL_x` lo indica).

**Criterio de la librería**: `si5351_reset_pll` hace un leer-modificar-
escribir del registro 177: conserva los bits reservados como los leyó
("Leave as default", AN p60), pone en 1 el del PLL pedido y en 0 el del otro.
No escribe el `0xAC` del datasheet (D5).

### 7.4 Procedimiento de carga del datasheet (figura 10, DS p21)

1. Deshabilitar las salidas: registro 3 = `0xFF`.
2. Apagar todos los drivers: registros 16–23 = `0x80`.
3. Poner las máscaras de interrupción (registro 2).
4. Escribir la configuración nueva: registros 15–92 y 149–170 ("This step
   also powers up the output drivers").
5. Reset de los dos PLL: registro 177 = `0xAC`.
6. Habilitar las salidas que correspondan (registro 3).

Es el procedimiento para cargar **una configuración entera**. La AN619 no
pide un reset de PLL después de cambiar un divisor de realimentación;
el datasheet lo hace en el paso 5. *Recomendación*: después de cambiar un
PLL, resetearlo (`si5351_reset_pll`).

### 7.5 Lo que una herramienta no debería hacer sin saberlo

- Escribir cualquier registro `RELOJ`, `SALIDA` o `RESET` con el chip
  alimentando a otros: **puede detener o cambiar el reloj de toda la
  placa**.
- Escribir 1 en los bits sticky del registro 1 (no especificado, D18).
- Escribir valores reservados: `CLKx_SRC` = `10` en `CLK0`/`CLK4`,
  `XTAL_CL` = `00`, `DIVBY4` `01`/`10`, bits "FIJO" con otro valor.

---

## 8. Lo que usa el driver

| Función | Transacciones |
|---|---|
| `init` | `R(0)` |
| `read_status` | `R(0)` |
| `get_output_enable` | `R(3)` |
| `set_output_enable` | `R(3)`, `W(3)` |
| `get_pll_freq`, `get_output_freq` | `R78(15)`: una ráfaga de los registros 15 a 92 |
| `set_pll_freq` | `R78(15)`; con divisor fraccional o impar, `W(22 o 23)` (`FBx_INT` = 0) **antes** del bloque; `W8(26 u 34)` |
| `set_output_freq` (CLK0–5) | `R78(15)`; con divisor fraccional o impar, `W(16 + x)` (`MSx_INT` = 0) antes del bloque; `W8(42 + 8·x)`; con ÷4, `W(16 + x)` (`MSx_INT` = 1) después |
| `set_output_freq` (CLK6–7) | `R78(15)`, `W(90 o 91)`, `W(92)` |
| `reset_pll` | `R(177)`, `W(177)` |

(`R(n)` = lectura de un byte del registro n; `R78(15)` = lectura de 78 bytes
desde el 15; `W8(n)` = escritura de 8 bytes desde el n en una ráfaga.)

Todas con el bus tomado durante la secuencia (`i2c_lock`).

---

## 9. Contradicciones y vacíos

- **D1.** `LOL_B` "Si5351A/C only" (AN p13), pero en el Si5351B el PLLB es el
  VCXO (AN p9). Qué marca `LOL_B` en un Si5351B: no especificado. La
  librería lo informa como lo lee.
- **D2.** El mapa pone `MS6_SRC` en el bit 5 del registro 23 (AN p10); el
  detalle dice `MS7_SRC` (AN p26). Se toma el detalle.
- **D3.** Registro 92: la tabla de bits pone `R6_DIV[2:0]` en D2–D0 y
  reservado D3; la tabla de funciones dice "1:0 R6_DIV[2:0]" (AN p52, visto
  en el PDF). Se toman los bits 2:0.
- **D4.** Registro 22: la función de `CLK6_PDN` se titula "Clock 7 Power
  Down" (AN p25). Errata; el texto habla de `CLK6`.
- **D5.** Registro 177: la AN619 dice b6 y b[4:0] reservados, "Leave as
  default", reset `0x00` (AN p60); el datasheet escribe `0xAC` (DS p21), que
  pone en 1 los bits 3 y 2. La librería conserva lo que lee (sección 7.3).
  Medir (M2).
- **D6.** Entrada del PLL: 10–40 MHz en la AN619 (AN p3, p18); "A divider at
  the input stage limits the PLL input frequency to 30 MHz" en el datasheet
  (DS p15). La librería no valida la frecuencia de referencia: solo los
  rangos de los divisores y del VCO.
- **D7.** Salida mínima: 2,5 kHz (DS p1, p10; AN p2) y "down to 8kHz" con el
  divisor R (AN p6). Además, 600 MHz / 2048 / 128 = 2,29 kHz. La librería
  toma 2,5 kHz, la del datasheet.
- **D8.** Fase: la ecuación da `CLKx_PHOFF[4:0]` (AN p9) y el registro tiene
  7 bits, `[6:0]` (AN p57–p59). El datasheet da 333 ps por paso (DS p9), que
  es `Tvco/4` solo con el VCO a 750 MHz. Sin función propia.
- **D9.** `CLKx_SRC` = `01` "connects CLKx directly to the CLKIN input"
  (AN p19): no dice si pasa por `CLKIN_DIV`. La figura 1 del datasheet
  dibuja el divisor antes de la matriz de los PLL (DS p14). **Criterio de la
  librería**: esa salida vale `fCLKIN / Rx`, sin `CLKIN_DIV`. Medir (M6).
- **D10.** La AN619 da valores de reset (`0x00` en casi todos los de
  control), pero al encender la RAM toma la NVM (DS p20). Además, `IDRV` =
  `00` es 2 mA (AN p19) y el datasheet habla de "default high drive
  strength" (DS p10, p25). Los valores reales después del encendido son los
  de la pieza: se leen (M3).
- **D11.** Multisynth 6 y 7: "even integers between 6 and 254 inclusive"
  (AN p2, p4) y "even integers greater than or equal to 6" (AN p51). Con 8
  bits el máximo par es 254: coinciden.
- **D12.** "Valid Multisynth divider ratios are 4, 6, 8, and any fractional
  value between 8 + 1/1,048,575 and 2048" (AN p2), pero la sección 4.1.2
  da solo el rango fraccional para f ≤ 150 MHz y la 4.1.3 el ÷4 para
  150–200 MHz (AN p5). Cómo se codifican 6 y 8 no está escrito (sección 5).
- **D13.** `MS0_INT` no dice "Not valid for odd integers" (AN p19); `MS1_INT`
  a `MS5_INT` sí (AN p20–p24). Se aplica a los seis.
- **D14.** Registros 28 y 36: el mapa dice "Reserved" en b[7:2] (AN p10);
  el detalle, "Unused" en b[7:4] y "Reserved, leave as default, 0" en
  b[3:2] (AN p28, p31).
- **D15.** Registro 187: b[3:0] reservados sin fila en la tabla de funciones
  (AN p61, visto en el PDF); reset `xxxx xxxx`. "Set this bit to 1b" en los
  bits 7, 6 y 4 no dice si es un requisito para que funcionen las fuentes
  `00`, `01` y `10` de `CLKx_SRC`.
- **D16.** Registro 183: el datasheet ofrece carga interna de 0, 6, 8 o
  10 pF (DS p15); la AN619 marca `00` como reservado (AN p60). Y "Bits 5:0
  should be written to 010010b" con reset `11xx xxxx`.
- **D17.** Timeout de I²C: `T_TO` 25–35 ms "Timeout Enabled" (DS p11) y "SDA
  timeout is supported" (DS p19), sin registro que lo habilite. `ideas.md`
  §5 cuenta al Si5351 entre los chips que no se recuperan solos.
- **D18.** Registro 1: "Writing a 0 ... will cause it to clear"; qué hace
  escribir un 1, no especificado.
- **D19.** Registros 93–148: el mapa no los menciona; 4–8, 10–14, 171–176,
  178–182, 184–186 y 188–255 son "Reserved". Leerlos: no especificado.
- **D20.** `REVID[1:0]`: sin valores listados (AN p14).
- **D21.** Lectura con START repetido: la figura 8 dibuja un STOP entre la
  escritura del registro y la lectura (DS p19). `i2c_xfer` usa START
  repetido (sección 2).
- **D22.** VCXO: "Feedback B Multisynth divider ratio must be set such that
  the denominator, c ... is fixed to 106" (AN p9) es 10⁶ (corregido en la
  lista de cambios de la AN619, AN p62); el texto de AN p3 también dice
  "c = 106".

---

## 10. Qué conviene medir en hardware

Todo con lecturas, salvo donde se dice. Sin otro programa usando el chip.

- **M1.** Registro 0: `SYS_INIT` = 0, el valor del bit 2 reservado (la
  librería no lo usa) y el de `REVID`.
- **M2.** Registro 177: ¿qué tienen los bits reservados? ¿`0x00` (AN619) o
  `0x0C` (lo que deja el `0xAC` del datasheet)?
- **M3.** La configuración que trae la pieza (registros 15–92, 149–170, 177,
  183, 187): fuente de cada PLL, divisores, `Rx`, fuentes y encendido de
  cada salida. En una pieza preprogramada, es su configuración de fábrica.
- **M4.** Registro 183 b[5:0] (¿`010010`?) y registro 187 (¿bits 7, 6 y 4 en
  1?). Bits reservados de 1, 2, 28, 36, 44…84 (b7), 92, 161, 164, 165–170.
- **M5.** Que la ráfaga de 78 bytes (15–92) da lo mismo que las 78 lecturas
  de un byte.
- **M6.** **La frecuencia de cada salida** que calcula la librería con la
  frecuencia del cristal (y de `CLKIN`), contra un frecuencímetro u
  osciloscopio en el pin. Valida la decodificación de los divisores y, si
  alguna salida toma `CLKIN` directo, D9.
- **M7.** Registro 1 (sticky): qué condiciones quedaron marcadas desde el
  encendido o la última limpieza.
- **M8.** Lectura con START repetido (D21): la prueba entera lo usa.
- **M9.** (Con acuerdo) Reescribir el registro 2 con su mismo valor: la
  primera escritura al chip, en el único registro cuyo efecto documentado
  es solo el pin `INTR` (sección 4).

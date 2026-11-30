# LTC2975 (y LTC2972): tabla de registros

Tabla de comandos PMBus del LTC2975 sacada del datasheet, como paso previo al
driver `ltc297x`. Las secciones 1 a 10 son **del LTC2975**; las diferencias
del LTC2972 están todas en la sección 11. No es código: es la referencia contra la que se escribe y se
revisa el driver.

## Fuentes y convenciones

- **LTC2975**: datasheet Rev. D (06/22), `~/Documents/datasheets/ltc2975.pdf`
  (108 páginas), y su conversión a texto
  `~/Documents/datasheets/output/ltc2975/ltc2975.llm.md`. Se leyó la conversión
  entera y se confirmó en el PDF todo lo que estaba dudoso (tablas partidas,
  superíndices, columnas MIN/TYP/MAX). **Cuando no coinciden, vale el PDF** y
  se anota en la sección 10.
- Las referencias `pNN` son **páginas del PDF**, que en este datasheet
  coinciden con el número impreso al pie. En la tabla de comandos, la columna
  `Ref` dice `resumen/detalle`: la página de la tabla resumen (p25 a p30) y la
  página de la descripción detallada (la columna `REF PAGE` del datasheet).
- **LTC2972**: datasheet oficial Rev. C (04/21), `~/Documents/datasheets/ltc2972.pdf`
  (112 páginas), y `~/Documents/datasheets/output/ltc2972/ltc2972.llm.md`. Sus
  páginas se citan como `p72-NN`. Ver la sección 11.
- La conversión `ltc2975.llm.md` se regeneró el 2026-11-29 (después de la
  primera versión de este documento): los números de línea cambiaron, pero las
  referencias de este archivo son a páginas del PDF y no se ven afectadas.
- Lo que no está en el datasheet se marca **"no especificado"**. No se completó
  nada con lo que "suelen" hacer los chips PMBus.
- Los valores por defecto son los que el chip trae de fábrica (lo que dice el
  datasheet). En la placa manda lo que haya guardado en la EEPROM de cada
  chip: no hay que suponer que coinciden.
- Los nombres de comandos, bits y campos quedan en inglés, como en el
  datasheet.

---

## 1. Identificación y direcciones

### Dirección

Dirección de 7 bits = `MFR_I2C_BASE_ADDRESS` + N, con N de 0 a 8 según los
pines ternarios ASEL1 y ASEL0 (a V_DD33, a GND o al aire) (p21, p23 tabla 3):

| ASEL1 | ASEL0 | N | Dirección (base de fábrica `0x5C`) | 8 bits (W) |
|---|---|---|---|---|
| L | L | 0 | `0x5C` | `0xB8` |
| L | NC | 1 | `0x5D` | `0xBA` |
| L | H | 2 | `0x5E` | `0xBC` |
| NC | L | 3 | `0x5F` | `0xBE` |
| NC | NC | 4 | `0x60` | `0xC0` |
| NC | H | 5 | `0x61` | `0xC2` |
| H | L | 6 | `0x62` | `0xC4` |
| H | NC | 7 | `0x63` | `0xC6` |
| H | H | 8 | `0x64` | `0xC8` |
| X | X | — | `0x5B` global | `0xB6` |
| X | X | — | `0x0C` Alert Response | `0x19` (R) |

H = a V_DD33, NC = al aire, L = a GND.

- Rango posible con la base de fábrica: `0x5C` a `0x64`. La base se puede
  escribir con cualquier valor de 7 bits (`MFR_I2C_BASE_ADDRESS`, p33, se guarda
  en EEPROM), así que en general el rango es `base` a `base + 8`.
- Las direcciones de la placa de referencia (`0x5C`, `0x5F`, `0x62`, y `0x5E` como
  alternativa) caen todas en la tabla: `0x5C` = (L,L), `0x5F` = (NC,L),
  `0x62` = (H,L), `0x5E` = (L,H). **El datasheet no decide cuál es la del
  chip C.** Se puede saber leyendo el chip: `MFR_PADS` b[9:6] devuelve el
  estado detectado de ASEL1 y ASEL0 (p69), y `MFR_I2C_BASE_ADDRESS` la base:
  dirección = base + N. Las dos son lecturas no paginadas.
- **Global `0x5B`**: "The LTC2975 always responds to its global address and the
  SMBus Alert Response address regardless of the state of its ASEL pins and the
  MFR_I2C_BASE_ADDRESS register" (p21). El datasheet solo dice eso. *Deducción*:
  si los tres LTC2975 de la placa de referencia responden en `0x5B`, una escritura a esa
  dirección les llega a los tres a la vez, y una lectura con más de un chip
  respondiendo es una colisión en el bus (no especificado qué pasa). El
  driver no tiene que usar `0x5B`.
- **Alert Response `0x0C`**: el chip la soporta (`CAPABILITY` b[4], p83). El
  datasheet no describe qué devuelve ni si leerla suelta `ALERTB`; por el
  protocolo SMBus ARA, leerla puede ser una lectura con efecto. Un escaneo del
  bus ve respuestas en `0x0C` y `0x5B` aunque no haya un chip "ahí".
- **Escaneo con lectura de un byte**: `ideas.md` §5 recomienda escanear con
  lecturas de un byte, como `i2cdetect -r` (dirección con R = 1 justo después
  del START, sin byte de comando). El datasheet da justamente eso como ejemplo
  de comando mal formado: `Status_cml_pmbus_fault` (b1 de `STATUS_CML`) "...
  Example: An address byte with read =1 received immediately after a START"
  (p68), y toda falla baja `ALERTB` (p60). Un escaneo así deja una falla CML
  y `ALERTB` bajo en cada LTC2975 del bus hasta el próximo `CLEAR_FAULTS`.
  Ver I10.
- **Precaución de diseño (p103)**: el rango no puede pisar otras direcciones
  del bus ni las globales.

### Identificador

- `MFR_SPECIAL_ID` (`0xE7`, read word, no paginado): "This register contains the
  manufacturer ID for the LTC2975. Always returns 0x0226." (p84). La tabla
  resumen (p29) también dice `0x0226`.
- **El datasheet no dice qué bits identifican al chip.** La máscara `0xFFF0`
  (que da `0x0220`) que usa `ideas.md` no sale del datasheet: es la del driver
  de Linux (`drivers/hwmon/pmbus/ltc2978.c`: `LTC2978_ID_MASK 0xfff0`,
  `LTC2975_ID 0x0220`, `LTC2972_ID 0x0310`, consultado en GitHub, rama
  `master`). El historial de revisiones del datasheet (Rev. A, p107) dice
  "Updated MFR_SPECIAL_ID value": el valor cambió alguna vez, lo que sugiere
  que el nibble bajo es una revisión del silicio. Es una deducción, no un
  dato. Ver pregunta P5. El LTC2972 devuelve `0x0310` (p72-88), así que la
  máscara `0xFFF0` distingue los dos chips (sección 11.1).
- Otros datos de identidad que se pueden comparar: `CAPABILITY` = `0xB0`
  (fijo, p83), `PMBUS_REVISION` = `0x11` (fijo, p84), `VOUT_MODE` = `0x13`
  (fijo, p52; pero es paginado, ver abajo).

### Lecturas seguras para un `init` que solo lee

Requisitos que salen del datasheet:

1. **No leer nada paginado.** Una lectura paginada usa el `PAGE` que haya
   quedado, y "Reading any paged PMBus register with PAGE = 0xFF returns
   unpredictable data and will trigger a CML fault" (p31). `init` no escribe
   `PAGE`, así que no puede saber en qué página está.
2. **Leer `MFR_COMMON` primero.** Si el chip está ocupado, cualquier otro
   comando (también una lectura) recibe NACK, **crea una falla BUSY y baja
   `ALERTB`** (p22, p48, p70): una lectura "inocente" deja estado en el chip.
   `MFR_COMMON` "can always be read and will never NACK a byte read request
   even if the part is busy" (p48).
   **Esto no garantiza que `init` no deje una falla BUSY.** El chip se pone
   ocupado por su cuenta: la tabla 1 (p22) incluye "Internal Fault Log 20ms",
   que ocurre cuando un canal se apaga por falla con `fault_log_enable` = 1
   (p76). Entre la lectura de `MFR_COMMON` que dice "libre" y el comando
   siguiente, el chip puede empezar ese guardado y dar NACK igual. Regla
   propuesta: si `init` recibe NACK en una lectura después de un
   `MFR_COMMON` "libre", vuelve a leer `MFR_COMMON`; si ahora dice ocupado, da
   `-EBUSY` (o espera), no `-ENODEV`. La librería solo ve el `errno` del
   adaptador y no distingue un NACK en la dirección de uno en el byte de
   comando; por eso la regla es releer `MFR_COMMON`, que responde siempre
   (*recomendación*). Ver I11.
3. No leer comandos cuya lectura tiene efecto (sección 6.4): `MFR_FAULT_LOG`,
   `MFR_EE_DATA`, `MFR_DATA_PLUS0/1`.

Lista propuesta, todas no paginadas y sin efecto según el datasheet:

| Orden | Comando | Para qué |
|---|---|---|
| 1 | `MFR_COMMON` (`0xEF`, byte) | Ocupado (b6), `ALERTB` (b7), pin WP (b0). Si b6 = 0, no seguir |
| 2 | `MFR_SPECIAL_ID` (`0xE7`, word) | Identidad (`0x0226`) |
| 3 | `CAPABILITY` (`0x19`, byte) | Debe ser `0xB0` |
| 4 | `PMBUS_REVISION` (`0x98`, byte) | Debe ser `0x11` |
| opcional | `MFR_PADS` (`0xE5`, word) y `MFR_I2C_BASE_ADDRESS` (`0xE6`, byte) | Confirmar que la dirección usada es base + N |
| opcional | `MFR_CONFIG_ALL_LTC2975` (`0xD1`, word) | `pec_en`, timeout largo (no es necesario para identificar) |

`STATUS_CML` (`0x7E`) también es no paginado y de solo lectura, pero no sirve
para identificar.

---

## 2. Protocolo

### Transacciones

Comandos SMBus soportados, según la lista de p21: Write Byte, Write Word,
Send Byte, Read Byte, Read Word, Block Read y Alert Response Address. "All
transactions support PEC (packet error check) and GCP (group command
protocol). The Block Read supports 255 bytes of returned data." (p21). Las
palabras van LSB primero (figuras 4, 6, 9, 10, p23–p24). No hay block write ni
process call. El chip trabaja hasta 400 kHz (`f_SCL` 10 a 400 kHz, p9).

El datasheet pide que el maestro pueda escribir el byte de comando sin STOP y
hacer START repetido para la lectura (p21): es lo que hace `i2c_xfer`.

### PEC

- Respuesta a la pregunta de la sección 5 de `ideas.md`: **sí, el chip acepta
  PEC con `pec_en` en 0.** `MFR_CONFIG_ALL_LTC2975` b[2]
  `Mfr_config_all_pec_en`: "0: PEC is accepted but not required. 1: PEC is
  enabled." (p45). Además, en `STATUS_CML` b[5]: "PEC checking is always
  active in the LTC2975. Any extra byte received before a STOP will set
  Status_cml_pec_fault unless the extra byte is a matching PEC byte." (p68).
- Lo que **no** dice el datasheet: qué hace el chip con `pec_en` = 1 ante una
  escritura sin PEC (`ideas.md` y `bus/pmbus/LEEME.md` dicen que la ignora en
  silencio; el datasheet solo dice "PEC is enabled"), ni si con `pec_en` = 1
  una lectura en la que el maestro no lee el byte de PEC es un error. Ver
  P6 y la lista de mediciones.
- PEC malo recibido: marca `Status_cml_pec_fault` (b[5] de `STATUS_CML`) y, como
  toda falla, baja `ALERTB` (p60, p68). Que el comando se descarte es lo
  esperable, pero el datasheet no lo dice explícitamente para el LTC2975.
- `CAPABILITY` b[7] = 1 ("Packet Error Checking is supported. Reading the
  Mfr_config_all_pec_en bit will indicate whether PEC is currently required",
  p83).
- `MFR_EE_UNLOCK` tiene su propio modo de PEC ("PEC allowed" o "PEC required")
  para el acceso directo a EEPROM (p47).

### Ocupado

- **Qué comandos ponen el chip ocupado** (p22, tablas 1 y 2; los tiempos son
  típicos, medidos desde el STOP del comando hasta el START del siguiente):

  | Comando | Tiempo típico | Fuente |
  |---|---|---|
  | `STORE_USER_ALL` | `t_MASS_WRITE`: 440 ms típ., **4100 ms máx.** (0 °C < T_J < 85 °C) | p22, p9 |
  | `RESTORE_USER_ALL` | 30 ms | p22 |
  | `MFR_FAULT_LOG_CLEAR` | 175 ms | p22 |
  | `MFR_FAULT_LOG_STORE` | 20 ms | p22 |
  | Fault log interno (al apagarse un canal por falla) | 20 ms | p22 |
  | `MFR_FAULT_LOG_RESTORE` | 2 ms | p22 |
  | `MFR_EE_ERASE` | "Consult Factory" en la tabla; "approximately 400ms" en p48 | p22, p48 |
  | `MFR_EE_DATA` (escritura) | "Consult Factory"; "typically 0.17ms" por palabra en p48 | p22, p48 |
  | `IOUT_CAL_GAIN`, `MFR_IIN_CAL_GAIN` | < 500 µs | p22 |
  | `MFR_DATA_PLUS0`, `MFR_DATA_PLUS1`, `IOUT_OC_FAULT_LIMIT`, `MFR_CONFIG` (sic), `IOUT_UC_FAULT_LIMIT`, `TON_RISE`, `VOUT_OV_FAULT_LIMIT`, `VOUT_UV_FAULT_LIMIT`, `MFR_DAC` | < 50 µs | p22 |

  Solo `STORE_USER_ALL` tiene un máximo especificado. Los demás son típicos:
  **no hay máximo** para ningún comando de RAM ni para `RESTORE_USER_ALL`.
- `CLEAR_FAULTS` no pone el chip ocupado: "The LTC2975 will accept commands
  while it is completing this command but the affected status flags will not
  be cleared for up to 500µs." (p22).
- **Cómo responde ocupado**: "If another command is issued while the device is
  busy, the address byte will be ACKed, the command byte will be NACKed, and
  ALERTB will be asserted low." (p22). `MFR_COMMON` "will NACK the command byte
  and set Status_byte_busy and Status_word_busy when it receives a command that
  it cannot immediately process" (p70). Es decir: el NACK llega en el **byte de
  comando**, no en la dirección, y el intento **deja marcado** `STATUS_BYTE` b7
  / `STATUS_WORD` b7 y `ALERTB` bajo.
- **Cómo saber si está ocupado**: `MFR_COMMON` (`0xEF`) b[6]
  `Mfr_common_busyb`: 1 = disponible, 0 = ocupado (p70). "MFR_COMMON is a
  special command that may always be read even when the part is busy" (p22).
  El datasheet recomienda un lazo de espera sobre ese bit antes de cada send
  byte, write byte y write word (p22).
- Nota 9 (p10): "The LTC2975 will not acknowledge any PMBus commands, except for
  MFR_COMMON, when a STORE_USER_ALL command is being executed."
- Durante el acceso directo a EEPROM (`MFR_EE_*`): b6 de `MFR_COMMON` en 0,
  NACK a todo lo demás, `ALERTB` bajo si llega otro comando (p48).
- Hay otro tiempo que no es "ocupado" pero importa: `MFR_CLEAR_ENERGY` se puede
  aplicar con hasta `t_UPDATE_ADC` de demora (p51), y `t_OFF_MIN` = 100 ms
  (típ.) entre un apagado y un encendido por `OPERATION` o por pin CONTROL
  (p10, p36, p37).

### Timeout de SMBus

`t_TIMEOUT_BUS` (p10), "Time Allowed to Complete any PMBus Command After Which
Time SDA Will Be Released and Command Terminated":

| `Mfr_config_all_longer_pmbus_timeout` | Típ. | Máx. |
|---|---|---|
| 0 | 25 ms | 35 ms |
| 1 (×8) | 200 ms | 280 ms |

No hay mínimo especificado (la conversión a texto corrió la columna y parecía
que 25 era el mínimo; en el PDF 25 está en TYP). **El valor de fábrica de
`MFR_CONFIG_ALL_LTC2975` es `0x0F7B`, que tiene b[1] = 1: de fábrica el
timeout es el largo (200 a 280 ms)**, no 25 a 35 ms. Lo que valga en la placa
depende de su EEPROM.

El datasheet recomienda el timeout largo para leer el fault log (p21, p45,
p76).

### Bloques: leer de más o de menos

- `MFR_EIN` (`0xC0`): 12 bytes de datos (p49). `MFR_FAULT_LOG` (`0xEE`): 255
  bytes (p76; cuenta `0xFF` según p34).
- **Leer de más**: el datasheet no dice qué devuelve el LTC2975 en un block
  read directo más allá de la cuenta, ni si marca `STATUS_CML`. Lo único
  relacionado: por Command Plus, "Block reads beyond the end of buffer return
  zeros" (p34). `STATUS_CML` b[1] es el cajón de sastre para "illegally formed
  I2C/SMBus commands" (p68). **No especificado; medir** (`pmbus_check -m`).
- **Leer de menos**: tampoco especificado como falla CML. Sí tiene un efecto
  documentado en el fault log: el byte 255 "must be read to clear
  Mfr_fault_log_status_ram" (p83), y ese bit "is cleared only by a successful
  execution of an MFR_FAULT_LOG command" (p76). Un `MFR_FAULT_LOG` cortado
  deja la RAM del fault log trabada.
- `MFR_EIN`: "Once the block read starts, MFR_EIN updates are suspended until
  the block read completes" (p49). Qué pasa si no se completa: no especificado.
- Escribir de más: "Any extra byte received before a STOP will set
  Status_cml_pec_fault unless the extra byte is a matching PEC byte" (p68).

### Qué marca cada error en `STATUS_CML` (`0x7E`, p68)

| Bit | Nombre | Cuándo |
|---|---|---|
| b7 | `Status_cml_cmd_fault` | "An illegal or unsupported command fault has occurred" |
| b6 | `Status_cml_data_fault` | "Illegal or unsupported data received" |
| b5 | `Status_cml_pec_fault` | PEC malo, o un byte de más antes del STOP que no es un PEC correcto |
| b4 | `Status_cml_memory_fault` | "A fault has occurred in the EEPROM" |
| b3 | `Status_cml_processor_fault` | No soportado, siempre 0 |
| b2 | Reservado | Siempre 0 |
| b1 | `Status_cml_pmbus_fault` | Otra falla de comunicación ("catch all ... Example: An address byte with read = 1 received immediately after a START"): **un receive byte, como el de `i2cdetect -r`, lo marca** |
| b0 | `Status_cml_unknown_fault` | No soportado, siempre 0 |

Casos que el datasheet nombra sin decir qué bit marcan:

- Lectura paginada con `PAGE` = `0xFF`: "will trigger a CML fault" (p31).
- Escritura con `PAGE` = `0xFF` a un comando que no lo soporta: "will be
  ignored and generate a CML fault" (p31).

Casos sin especificar: escritura a un comando protegido por `WRITE_PROTECT`,
escritura a un comando de solo lectura, tamaño de dato equivocado (byte en un
comando word), block read de más o de menos, ocupado (marca `STATUS_BYTE` b7,
no se dice nada de `STATUS_CML`).

`STATUS_CML` es no paginado y sus bits quedan hasta un `CLEAR_FAULTS` (p65).

---

## 3. Formatos

| Formato | Definición (p30) | Comandos |
|---|---|---|
| **L11** (Linear_5s_11s) | `Y · 2^N`, N = b[15:11] con signo (5 bits), Y = b[10:0] con signo (11 bits). Ej.: `0xD280` = 640 · 2^−6 = 10 | `VIN_ON`, `VIN_OFF`, `IOUT_CAL_GAIN`, `IOUT_OC_FAULT_LIMIT`, `IOUT_OC_WARN_LIMIT`, `IOUT_UC_FAULT_LIMIT`, `OT_*`/`UT_*` límites, `VIN_OV_*`/`VIN_UV_*` límites, `TON_DELAY`, `TON_RISE`, `TON_MAX_FAULT_LIMIT`, `TOFF_DELAY`, `READ_VIN`, `READ_IIN`, `READ_IOUT`, `READ_TEMPERATURE_1/2`, `READ_POUT`, `READ_PIN`, `MFR_T_SELF_HEAT`, `MFR_IOUT_CAL_GAIN_TAU_INV`, `MFR_IOUT_CAL_GAIN_THETA`, `MFR_IIN_PEAK/MIN`, `MFR_PIN_PEAK/MIN`, `MFR_IOUT_PEAK/MIN`, `MFR_RETRY_DELAY`, `MFR_RESTART_DELAY`, `MFR_VIN_PEAK/MIN`, `MFR_TEMPERATURE_1_PEAK/MIN`, `MFR_POWERGOOD_ASSERTION_DELAY`, `MFR_WATCHDOG_T_FIRST`, `MFR_WATCHDOG_T`, `MFR_IIN_CAL_GAIN`, `MFR_VOUT_DISCHARGE_THRESHOLD`, `MFR_TEMP_1_OFFSET` |
| **L16** (Linear_16u) | `Y · 2^N`, Y = b[15:0] sin signo, N = `Vout_mode_parameter`, "hardwired to −13". Ej.: `0x9800` = 38912 · 2^−13 = 4,75 | `VOUT_COMMAND`, `VOUT_MAX`, `VOUT_MARGIN_HIGH`, `VOUT_MARGIN_LOW`, `VOUT_OV_FAULT_LIMIT`, `VOUT_OV_WARN_LIMIT`, `VOUT_UV_WARN_LIMIT`, `VOUT_UV_FAULT_LIMIT`, `POWER_GOOD_ON`, `POWER_GOOD_OFF`, `READ_VOUT`, `MFR_VOUT_PEAK`, `MFR_VOUT_MIN` |
| **Reg** | Campo de bits | Ver la sección 5 |
| **CF** | Propio del fabricante | Ver abajo |

- **`VOUT_MODE`** (`0x20`, R byte, paginado) = `0x13`: b[7:5]
  `Vout_mode_type` = `000` (lineal), b[4:0] `Vout_mode_parameter` = `0x13` =
  −13 en complemento a dos de 5 bits (p52). Es fijo en el silicio: el driver
  puede usar −13 sin leerlo. LSB de L16: 2^−13 V = 122,07 µV (coincide con
  `N_ADC` = 122 µV/LSB, p6).
- Las tolerancias de los valores que el chip limita internamente: el registro
  devuelve "what was last written and does not reflect internal limiting"
  (p50, p53, p57, p58, p59, p63). Lo que se lee de vuelta no es
  necesariamente lo que el chip usa.

### Formatos propios

| Comando | Formato | Unidad | Fuente |
|---|---|---|---|
| `MFR_READ_IOUT` (`0xBB`) | Entero de 16 bits **con signo**, `Y · 2,5 mA`. Satura en ±81,92 A | mA (2,5 mA/LSB) | p73 |
| `MFR_IOUT_SENSE_VOLTAGE` (`0xFA`) | Entero de 16 bits **sin signo**, `Y · 0,025 · 2^−13` V (≈ 3,05 µV/LSB). Valor absoluto, sin corrección de temperatura | V | p74 |
| `MFR_TEMP_1_GAIN` (`0xF8`) | Entero de 16 bits sin signo, `Y · 2^−14` (sin unidad). Ej.: `0x4000` = 1,0. **El PDF escribe "Y · 2^14" en la fórmula** y 2^−14 en el ejemplo y en el resumen; vale 2^−14 | — | p55, p30 |
| `MFR_IIN_CAL_GAIN_TC` (`0xC3`) | Entero de 16 bits con signo, `Y` ppm/°C. Ej.: `0x0F3C` = 3900 | ppm/°C | p51 |
| `MFR_IOUT_CAL_GAIN_TC` (`0xF6`) | Igual que el anterior | ppm/°C | p54 |
| `MFR_DAC` (`0xE0`) | b[9:0] código del DAC de 10 bits, b[15:10] = 0. El datasheet lo clasifica `Reg`, no `CF` (p29, p52); va acá solo porque es un entero | código | p52 |
| `MFR_EIN` (`0xC0`) | Bloque de 12 bytes: `Energy_value[47:0]` (bytes 0–5, LSB primero, entero sin signo, mJ) y `Energy_time[47:0]` (bytes 6–11, ms) | mJ, ms | p49–p50 |
| Fault log `SharedTime` | 41 bits, LSB = 200 µs | 200 µs | p77 |

Valores especiales de L11 que aparecen como "vacío" en los picos y mínimos
(p72–p75): `0x7C00` = −1024 · 2^15 = −2^25 (pico sin muestras), `0x7BFF` =
1023 · 2^15 ≈ 2^25 (mínimo sin muestras). Decodificados son ±3,3·10^7: el driver
tiene que reconocerlos.

---

## 4. Tabla completa de comandos

**130 comandos**, todos los de la tabla resumen (p25–p30), una fila por
código. Se contaron con un script sobre la conversión y se compararon fila
por fila con el PDF. Aparte, hay dos registros que **no son comandos**:
`MFR_STATUS_PLUS0` (`0x2C`) y `MFR_STATUS_PLUS1` (`0x2D`), que solo se leen
por Command Plus (p34); van al final de esta sección.

Columnas:

- **Trans.**: R/W byte, R/W word, R byte, R word, send byte, R block.
- **B**: bytes de dato (sin cuenta ni PEC). Send byte = 0.
- **Pág.**: Y = paginado (0 a 3), N = no.
- **EE**: Y = se guarda en EEPROM con `STORE_USER_ALL` (columna EEPROM del
  datasheet).
- **Defecto**: valor de fábrica; `NA` = no aplica o no especificado (así figura
  en el datasheet).
- **Efectos**, abreviaturas:
  - `RO`: solo lectura.
  - `SAL`: cambia, o puede cambiar, una salida (habilitación de un canal,
    tensión servo, DAC, pines PWRGD/FAULTB/AUXFAULTB/ALERTB).
  - `PROT`: cambia una protección (umbral o respuesta de falla); un valor malo
    puede apagar un canal o dejarlo sin protección.
  - `OCU(t)`: deja el chip ocupado ese tiempo típico (tabla 1/2, p22).
  - `EE`: escribe la EEPROM.
  - `BORRA`: borra estado o historia.
  - `LEE*`: la lectura tiene efecto.
  - `VIVO`: valor medido, cambia solo.
  - `FF`: acepta `PAGE` = `0xFF`.
  - `wp1`: escribible aun con protección nivel 1; `wp2`: escribible con nivel
    2 (pin WP alto o `WRITE_PROTECT` = `0x40`). Toda otra escritura queda
    bloqueada con cualquier nivel de protección (p32).
  - Todo comando, también una lectura, recibe NACK si el chip está ocupado
    (menos `MFR_COMMON`): no se repite en cada fila.

| Código | Nombre | Trans. | B | Pág. | Formato | Unidad | Defecto | EE | Efectos | Ref |
|---|---|---|---|---|---|---|---|---|---|---|
| `0x00` | PAGE | R/W byte | 1 | N | Reg | — | `0x00` | N | Elige canal para lo paginado; volátil; wp1 | 25/31 |
| `0x01` | OPERATION | R/W byte | 1 | Y | Reg | — | `0x00` | Y | SAL (encender, apagar, margen); PROT (margen «ignore faults» deja el canal sin supervisión OV, p88); FF; wp2 | 25/36 |
| `0x02` | ON_OFF_CONFIG | R/W byte | 1 | Y | Reg | — | `0x1E` | Y | SAL (decide si el canal enciende); FF | 25/37 |
| `0x03` | CLEAR_FAULTS | send byte | 0 | Y | — | — | NA | — | BORRA status, ALERTB, picos y mínimos (efecto hasta 500 µs después, p22); FF; wp2 | 25/65 |
| `0x10` | WRITE_PROTECT | R/W byte | 1 | N | Reg | — | `0x00` | Y | Bloquea escrituras; wp1 | 25/32 |
| `0x15` | STORE_USER_ALL | send byte | 0 | N | — | — | NA | — | EE; OCU(440 ms, máx. 4100 ms); wp1 | 25/46 |
| `0x16` | RESTORE_USER_ALL | send byte | 0 | N | — | — | NA | — | SAL y PROT (pisa toda la RAM con la EEPROM, incluidos `MFR_I2C_BASE_ADDRESS` y `WRITE_PROTECT`; `MFR_DAC` indefinido con `dac_mode` = `10`, p38); OCU(30 ms) | 25/46 |
| `0x19` | CAPABILITY | R byte | 1 | N | Reg | — | `0xB0` | N | RO | 25/83 |
| `0x20` | VOUT_MODE | R byte | 1 | Y | Reg | — | `0x13` | N | RO; fijo | 25/52 |
| `0x21` | VOUT_COMMAND | R/W word | 2 | Y | L16 | V | 1,0 `0x2000` | Y | SAL (objetivo del servo); mueve el umbral de descarga (p52); por encima de `VOUT_MAX` marca `Status_vout_max_warn` y baja ALERTB (p60, p67) | 25/52 |
| `0x24` | VOUT_MAX | R/W word | 2 | Y | L16 | V | 4,0 `0x8000` | Y | PROT (tope de lo que se puede comandar) | 25/52 |
| `0x25` | VOUT_MARGIN_HIGH | R/W word | 2 | Y | L16 | V | 1,05 `0x219A` | Y | SAL si el canal está en margen alto; por encima de `VOUT_MAX`: `Status_vout_max_warn` (p67) | 25/52 |
| `0x26` | VOUT_MARGIN_LOW | R/W word | 2 | Y | L16 | V | 0,95 `0x1E66` | Y | SAL si el canal está en margen bajo | 25/52 |
| `0x35` | VIN_ON | R/W word | 2 | N | L11 | V | 10,0 `0xD280` | Y | SAL (umbral para habilitar) | 25/48 |
| `0x36` | VIN_OFF | R/W word | 2 | N | L11 | V | 9,0 `0xD240` | Y | SAL (debajo apaga todo) | 25/48 |
| `0x38` | IOUT_CAL_GAIN | R/W word | 2 | Y | L11 | mΩ | 1,0 `0xBA00` | Y | PROT (escala los umbrales OC/UC, p53); cambia `READ_IOUT`; OCU(<500 µs) | 25/53 |
| `0x40` | VOUT_OV_FAULT_LIMIT | R/W word | 2 | Y | L16 | V | 1,1 `0x2333` | Y | PROT; OCU(<50 µs) | 25/60 (det. 52) |
| `0x41` | VOUT_OV_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0x80` | Y | PROT | 25/60 |
| `0x42` | VOUT_OV_WARN_LIMIT | R/W word | 2 | Y | L16 | V | 1,075 `0x2266` | Y | Aviso (ALERTB, p60); con `servo_on_warn` = 1 y `servo_continuous` = 0 dispara un nuevo servo (SAL, p38, p88) | 25/52 |
| `0x43` | VOUT_UV_WARN_LIMIT | R/W word | 2 | Y | L16 | V | 0,925 `0x1D9A` | Y | Aviso (ALERTB, p60); con `servo_on_warn` = 1 y `servo_continuous` = 0 dispara un nuevo servo (SAL, p38, p88) | 25/52 |
| `0x44` | VOUT_UV_FAULT_LIMIT | R/W word | 2 | Y | L16 | V | 0,9 `0x1CCD` | Y | PROT (también TON_MAX y PWRGD); OCU(<50 µs) | 25/52 |
| `0x45` | VOUT_UV_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0x7F` | Y | PROT | 26/60 |
| `0x46` | IOUT_OC_FAULT_LIMIT | R/W word | 2 | Y | L11 | A | 10,0 `0xD280` | Y | PROT; OCU(<50 µs) | 26/53 |
| `0x47` | IOUT_OC_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0x00` | Y | PROT | 26/61 |
| `0x4A` | IOUT_OC_WARN_LIMIT | R/W word | 2 | Y | L11 | A | 5,0 `0xCA80` | Y | Aviso (ALERTB, p60) | 26/53 |
| `0x4B` | IOUT_UC_FAULT_LIMIT | R/W word | 2 | Y | L11 | A | −1,0 `0xB400` | Y | PROT (debe ser negativo); OCU(<50 µs) | 26/53 |
| `0x4C` | IOUT_UC_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0x00` | Y | PROT | 26/61 |
| `0x4F` | OT_FAULT_LIMIT | R/W word | 2 | Y | L11 | °C | 65,0 `0xEA08` | Y | PROT | 26/55 |
| `0x50` | OT_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0xB8` | Y | PROT | 26/62 |
| `0x51` | OT_WARN_LIMIT | R/W word | 2 | Y | L11 | °C | 60,0 `0xE3C0` | Y | Aviso (ALERTB, p60) | 26/55 |
| `0x52` | UT_WARN_LIMIT | R/W word | 2 | Y | L11 | °C | 0 `0x8000` | Y | Aviso (ALERTB, p60) | 26/55 |
| `0x53` | UT_FAULT_LIMIT | R/W word | 2 | Y | L11 | °C | −5,0 `0xCD80` | Y | PROT | 26/55 |
| `0x54` | UT_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0xB8` | Y | PROT | 26/62 |
| `0x55` | VIN_OV_FAULT_LIMIT | R/W word | 2 | N | L11 | V | 15,0 `0xD3C0` | Y | PROT | 26/48 |
| `0x56` | VIN_OV_FAULT_RESPONSE | R/W byte | 1 | N | Reg | — | `0x80` | Y | PROT | 26/62 |
| `0x57` | VIN_OV_WARN_LIMIT | R/W word | 2 | N | L11 | V | 14,0 `0xD380` | Y | Aviso (ALERTB, p60) | 26/48 |
| `0x58` | VIN_UV_WARN_LIMIT | R/W word | 2 | N | L11 | V | 0 `0x8000` | Y | Aviso (ALERTB, p60) | 26/48 |
| `0x59` | VIN_UV_FAULT_LIMIT | R/W word | 2 | N | L11 | V | 0 `0x8000` | Y | PROT | 26/48 |
| `0x5A` | VIN_UV_FAULT_RESPONSE | R/W byte | 1 | N | Reg | — | `0x00` | Y | PROT | 26/62 |
| `0x5E` | POWER_GOOD_ON | R/W word | 2 | Y | L16 | V | 0,96 `0x1EB8` | Y | SAL (PWRGD) | 26/52 |
| `0x5F` | POWER_GOOD_OFF | R/W word | 2 | Y | L16 | V | 0,94 `0x1E14` | Y | SAL (PWRGD, si `pwrgd_off_uses_uv` = 0) | 26/52 |
| `0x60` | TON_DELAY | R/W word | 2 | Y | L11 | ms | 1,0 `0xBA00` | Y | SAL (secuencia); límite interno 655 ms | 26/57 |
| `0x61` | TON_RISE | R/W word | 2 | Y | L11 | ms | 10,0 `0xD280` | Y | SAL (secuencia); PROT (UV y UC ignorados durante `TON_RISE`, p44); OCU(<50 µs) | 27/57 |
| `0x62` | TON_MAX_FAULT_LIMIT | R/W word | 2 | Y | L11 | ms | 15,0 `0xD3C0` | Y | PROT; 0 = sin límite | 27/57 |
| `0x63` | TON_MAX_FAULT_RESPONSE | R/W byte | 1 | Y | Reg | — | `0xB8` | Y | PROT | 27/63 |
| `0x64` | TOFF_DELAY | R/W word | 2 | Y | L11 | ms | 1,0 `0xBA00` | Y | SAL (secuencia); PROT con `Mfr_track_en` (UV y UC ignorados durante `TOFF_DELAY`, p41) | 27/57 |
| `0x78` | STATUS_BYTE | R byte | 1 | Y | Reg | — | NA | N | RO; se borra con CLEAR_FAULTS | 27/66 |
| `0x79` | STATUS_WORD | R word | 2 | Y | Reg | — | NA | N | RO; ídem | 27/66 |
| `0x7A` | STATUS_VOUT | R byte | 1 | Y | Reg | — | NA | N | RO; ídem | 27/67 |
| `0x7B` | STATUS_IOUT | R byte | 1 | Y | Reg | — | NA | N | RO; ídem | 27/67 |
| `0x7C` | STATUS_INPUT | R byte | 1 | N | Reg | — | NA | N | RO; ídem | 27/67 |
| `0x7D` | STATUS_TEMPERATURE | R byte | 1 | Y | Reg | — | NA | N | RO; ídem | 27/68 |
| `0x7E` | STATUS_CML | R byte | 1 | N | Reg | — | NA | N | RO; ídem | 27/68 |
| `0x80` | STATUS_MFR_SPECIFIC | R byte | 1 | Y | Reg | — | NA | N | RO; bits pegajosos y no pegajosos | 27/68 |
| `0x88` | READ_VIN | R word | 2 | N | L11 | V | NA | N | RO; VIVO | 27/71 |
| `0x89` | READ_IIN | R word | 2 | N | L11 | A | NA | N | RO; VIVO | 27/71 |
| `0x8B` | READ_VOUT | R word | 2 | Y | L16 | V | NA | N | RO; VIVO | 27/71 |
| `0x8C` | READ_IOUT | R word | 2 | Y | L11 | A | NA | N | RO; VIVO | 27/72 |
| `0x8D` | READ_TEMPERATURE_1 | R word | 2 | Y | L11 | °C | NA | N | RO; VIVO | 27/72 |
| `0x8E` | READ_TEMPERATURE_2 | R word | 2 | N | L11 | °C | NA | N | RO; VIVO | 27/72 |
| `0x96` | READ_POUT | R word | 2 | Y | L11 | W | NA | N | RO; VIVO | 27/73 |
| `0x97` | READ_PIN | R word | 2 | N | L11 | W | NA | N | RO; VIVO | 27/71 |
| `0x98` | PMBUS_REVISION | R byte | 1 | N | Reg | — | `0x11` | N | RO | 27/84 |
| `0xB0` | USER_DATA_00 | R/W word | 2 | N | Reg | — | NA | Y | «Manufacturer reserved for LTpowerPlay» (p27); recomendación: no escribir | 27/84 |
| `0xB1` | USER_DATA_01 | R/W word | 2 | Y | Reg | — | NA | Y | «Manufacturer reserved for LTpowerPlay» (p27); recomendación: no escribir | 27/84 |
| `0xB2` | USER_DATA_02 | R/W word | 2 | N | Reg | — | NA | Y | "OEM Reserved" | 27/84 |
| `0xB3` | USER_DATA_03 | R/W word | 2 | Y | Reg | — | `0x0000` | Y | Borrador, sin efecto eléctrico | 27/84 |
| `0xB4` | USER_DATA_04 | R/W word | 2 | N | Reg | — | `0x0000` | Y | Borrador, sin efecto eléctrico | 27/84 |
| `0xB5` | MFR_LTC_RESERVED_1 | R/W word | 2 | Y | Reg | — | NA | Y | «Manufacturer reserved» (p84); recomendación: no escribir | 27/84 |
| `0xB6` | MFR_INFO | R word | 2 | N | Reg | — | NA | N | RO | 27/84 |
| `0xB8` | MFR_T_SELF_HEAT | R word | 2 | Y | L11 | °C | NA | N | RO; VIVO (0 a 50 °C) | 28/55 |
| `0xB9` | MFR_IOUT_CAL_GAIN_TAU_INV | R/W word | 2 | Y | L11 | — | 0,0 `0x8000` | Y | PROT (cambia `MFR_T_SELF_HEAT` y con eso `T_CORRECTION` de los umbrales OC/UC, p53, p56) | 28/55 |
| `0xBA` | MFR_IOUT_CAL_GAIN_THETA | R/W word | 2 | Y | L11 | °C/W | 0,0 `0x8000` | Y | PROT (ídem, p53, p56) | 28/55 |
| `0xBB` | MFR_READ_IOUT | R word | 2 | Y | CF | 2,5 mA | NA | N | RO; VIVO | 28/72 (det. 73) |
| `0xBC` | MFR_LTC_RESERVED_2 | R/W word | 2 | Y | Reg | — | NA | N | «Manufacturer reserved» (p84); recomendación: no escribir | 28/84 |
| `0xBD` | MFR_EE_UNLOCK | R/W byte | 1 | N | Reg | — | NA | N | Abre la EEPROM; secuencia; wp1 | 28/47 |
| `0xBE` | MFR_EE_ERASE | R/W byte | 1 | N | Reg | — | NA | N | EE: **borra toda la EEPROM de usuario**; OCU(≈400 ms) | 28/47 |
| `0xBF` | MFR_EE_DATA | R/W word | 2 | N | Reg | — | NA | N | EE; LEE* (puntero); OCU(0,17 ms/palabra) | 28/47 |
| `0xC0` | MFR_EIN | R block | 12 | N | Reg (CF) | mJ, ms | NA | N | RO; VIVO; congela la copia durante la lectura | 28/49 |
| `0xC1` | MFR_EIN_CONFIG | R/W byte | 1 | N | Reg | — | `0x00` | Y | BORRA energía y tiempo al escribir (p49); `hd` = 1 lleva `t_UPDATE_ADC` de 190 a 500 ms (p6), lo que hace más lentas las fallas y avisos medidos por ADC (deducción) | 28/50 |
| `0xC2` | MFR_SPECIAL_LOT | R byte | 1 | Y | Reg | — | NA | Y | RO | 28/84 |
| `0xC3` | MFR_IIN_CAL_GAIN_TC | R/W word | 2 | N | CF | ppm/°C | `0x0000` | Y | Cambia la medición de entrada | 28/51 |
| `0xC4` | MFR_IIN_PEAK | R word | 2 | N | L11 | A | NA | N | RO; se borra (sección 6.3) | 28/72 |
| `0xC5` | MFR_IIN_MIN | R word | 2 | N | L11 | A | NA | N | RO; ídem | 28/72 |
| `0xC6` | MFR_PIN_PEAK | R word | 2 | N | L11 | W | NA | N | RO; ídem | 28/72 |
| `0xC7` | MFR_PIN_MIN | R word | 2 | N | L11 | W | NA | N | RO; ídem | 28/72 |
| `0xC8` | MFR_COMMAND_PLUS | R/W word | 2 | N | Reg | — | no especificado | N | Puntero indirecto; habilita "poke"; wp2 | 28/33 |
| `0xC9` | MFR_DATA_PLUS0 | R/W word | 2 | N | Reg | — | no especificado | N | LEE* (avanza); escritura = poke a cualquier registro; OCU(<50 µs) | 28/33 |
| `0xCA` | MFR_DATA_PLUS1 | R/W word | 2 | N | Reg | — | no especificado | N | Ídem para el host 1 | 28/33 |
| `0xCC` | MFR_CLEAR_ENERGY | send byte | 0 | N | — | — | NA | — | BORRA energía y tiempo (hasta `t_UPDATE_ADC` de demora); wp2 | 28/51 |
| `0xD0` | MFR_CONFIG_LTC2975 | R/W word | 2 | Y | Reg | — | `0x0080` | Y | SAL (modo del DAC, servo, pin CONTROL del canal, VOUT_EN); PROT (resolución y rango del supervisor OV/UV, b10); OCU(<50 µs)? | 28/38 |
| `0xD1` | MFR_CONFIG_ALL_LTC2975 | R/W word | 2 | N | Reg | — | `0x0F7B` | Y | SAL (polaridad de CONTROL0–3, b9/b8/b5/b4: puede encender o apagar canales al cambiarla, deducción; `vin_share_enable` b3 apaga todo con SHARE_CLK bajo; `pwrgd_off_uses_uv` b11 cambia PWRGD; AUXFAULTB b0); PROT (`vin_on_clr_faults_en`); `pec_en` = 1 deja sin escrituras a quien no use PEC; timeout; fault log (p45) | 28/44 |
| `0xD2` | MFR_FAULTB0_PROPAGATE | R/W byte | 1 | Y | Reg | — | `0x00` | Y | SAL (FAULTB0) | 28/64 |
| `0xD3` | MFR_FAULTB1_PROPAGATE | R/W byte | 1 | Y | Reg | — | `0x00` | Y | SAL (FAULTB1) | 29/64 |
| `0xD4` | MFR_PWRGD_EN | R/W word | 2 | N | Reg | — | `0x0000` | Y | SAL (pin PWRGD) | 29/58 |
| `0xD5` | MFR_FAULTB0_RESPONSE | R/W byte | 1 | N | Reg | — | `0x00` | Y | PROT (qué canales apaga FAULTB0) | 29/64 |
| `0xD6` | MFR_FAULTB1_RESPONSE | R/W byte | 1 | N | Reg | — | `0x00` | Y | PROT (ídem FAULTB1) | 29/64 |
| `0xD7` | MFR_IOUT_PEAK | R word | 2 | Y | L11 | A | NA | N | RO; se borra (sección 6.3) | 29/74 |
| `0xD8` | MFR_IOUT_MIN | R word | 2 | Y | L11 | A | NA | N | RO; ídem | 29/75 |
| `0xD9` | MFR_CONFIG2_LTC2975 | R/W byte | 1 | N | Reg | — | `0x00` | Y | SAL (AUXFAULTB ante OV/OC) | 29/40 |
| `0xDA` | MFR_CONFIG3_LTC2975 | R/W byte | 1 | N | Reg | — | `0x00` | Y | SAL (AUXFAULTB ante UC; tracking: secuencia de apagado); PROT (con `track_en`, UV y UC ignorados en `TOFF_DELAY`, p41) | 29/41 |
| `0xDB` | MFR_RETRY_DELAY | R/W word | 2 | N | L11 | ms | 200 `0xF320` | Y | PROT; límite 13,1 s, paso 200 µs | 29/63 |
| `0xDC` | MFR_RESTART_DELAY | R/W word | 2 | N | L11 | ms | 400 `0xFB20` | Y | SAL (reinicio por CONTROL); 0 = deshabilitado | 29/58 |
| `0xDD` | MFR_VOUT_PEAK | R word | 2 | Y | L16 | V | NA | N | RO; se borra (sección 6.3) | 29/74 |
| `0xDE` | MFR_VIN_PEAK | R word | 2 | N | L11 | V | NA | N | RO; ídem | 29/74 |
| `0xDF` | MFR_TEMPERATURE_1_PEAK | R word | 2 | Y | L11 | °C | NA | N | RO; ídem | 29/74 |
| `0xE0` | MFR_DAC | R/W word | 2 | Y | Reg | código | NA (p51: `0x0000`) | N | SAL directa (con DAC manual); OCU(<50 µs) | 29/52 |
| `0xE1` | MFR_POWERGOOD_ASSERTION_DELAY | R/W word | 2 | N | L11 | ms | 100 `0xEB20` | Y | SAL (PWRGD); límite 13,1 s | 29/59 |
| `0xE2` | MFR_WATCHDOG_T_FIRST | R/W word | 2 | N | L11 | ms | 0 `0x8000` | Y | SAL (watchdog); 0 = deshabilitado | 29/59 |
| `0xE3` | MFR_WATCHDOG_T | R/W word | 2 | N | L11 | ms | 0 `0x8000` | Y | SAL; escribir ≠ 0 reinicia el watchdog | 29/59 |
| `0xE4` | MFR_PAGE_FF_MASK | R/W byte | 1 | N | Reg | — | `0x0F` | Y | Qué canales atiende `PAGE` = `0xFF` (decide a qué canales llega un `OPERATION` global); wp2 | 29/32 |
| `0xE5` | MFR_PADS | R word | 2 | N | Reg | — | NA | N | RO; VIVO | 29/69 |
| `0xE6` | MFR_I2C_BASE_ADDRESS | R/W byte | 1 | N | Reg | — | `0x5C` | Y | **Cambia la dirección del chip** | 29/33 |
| `0xE7` | MFR_SPECIAL_ID | R word | 2 | N | Reg | — | `0x0226` | Y | RO | 29/84 |
| `0xE8` | MFR_IIN_CAL_GAIN | R/W word | 2 | N | L11 | mΩ | 1,0 `0xBA00` | Y | OCU(<500 µs); cambia la medición de entrada | 29/50 |
| `0xE9` | MFR_VOUT_DISCHARGE_THRESHOLD | R/W word | 2 | Y | L11 | — (× VOUT_COMMAND) | 2,0 `0xC200` | Y | SAL (puede impedir el encendido; marca `Status_mfr_discharge` y baja ALERTB, p52) | 29/52 |
| `0xEA` | MFR_FAULT_LOG_STORE | send byte | 0 | N | — | — | NA | — | EE; OCU(20 ms); traba el fault log en EEPROM | 29/75 |
| `0xEB` | MFR_FAULT_LOG_RESTORE | send byte | 0 | N | — | — | NA | — | OCU(2 ms); traba la RAM del fault log | 29/76 |
| `0xEC` | MFR_FAULT_LOG_CLEAR | send byte | 0 | N | — | — | NA | — | EE; BORRA el fault log en EEPROM; OCU(175 ms) | 30/76 |
| `0xED` | MFR_FAULT_LOG_STATUS | R byte | 1 | N | Reg | — | NA | Y | RO | 30/76 |
| `0xEE` | MFR_FAULT_LOG | R block | 255 | N | Reg | — | NA | Y | LEE* (destraba la RAM); puede pasar el timeout | 30/76 |
| `0xEF` | MFR_COMMON | R byte | 1 | N | Reg | — | NA | N | RO; se puede leer ocupado | 30/70 |
| `0xF6` | MFR_IOUT_CAL_GAIN_TC | R/W word | 2 | Y | CF | ppm/°C | `0x0000` | Y | PROT (`T_CORRECTION` de los umbrales OC/UC, p53) | 30/51 (det. 53–54) |
| `0xF7` | MFR_RETRY_COUNT | R/W byte | 1 | N | Reg | — | `0x07` | Y | PROT | 30/63 |
| `0xF8` | MFR_TEMP_1_GAIN | R/W word | 2 | Y | CF | — | 1 `0x4000` | Y | PROT (cambia `READ_TEMPERATURE_1`, que usan OT/UT y `T_CORRECTION`, p53, p55) | 30/55 |
| `0xF9` | MFR_TEMP_1_OFFSET | R/W word | 2 | Y | L11 | °C | 0 `0x8000` | Y | PROT (ídem, p55) | 30/55 |
| `0xFA` | MFR_IOUT_SENSE_VOLTAGE | R word | 2 | Y | CF | 3,05 µV | NA | N | RO; VIVO | 30/74 |
| `0xFB` | MFR_VOUT_MIN | R word | 2 | Y | L16 | V | NA | N | RO; se borra (sección 6.3) | 30/74 |
| `0xFC` | MFR_VIN_MIN | R word | 2 | N | L11 | V | NA | N | RO; ídem | 30/74 |
| `0xFD` | MFR_TEMPERATURE_1_MIN | R word | 2 | Y | L11 | °C | NA | N | RO; ídem | 30/75 |

Notas de la tabla:

- `EE` en `MFR_SPECIAL_ID`, `MFR_SPECIAL_LOT`, `MFR_FAULT_LOG_STATUS` y
  `MFR_FAULT_LOG` es lo que dice la columna EEPROM del datasheet, aunque son
  de solo lectura (sección 10, D10).
- `MFR_CONFIG_LTC2975` con `OCU(<50 µs)?`: la tabla 2 dice "MFR_CONFIG", sin
  sufijo. No queda claro si se refiere a `MFR_CONFIG_LTC2975` o también a
  `MFR_CONFIG_ALL`, `MFR_CONFIG2` y `MFR_CONFIG3` (D14). Como el driver espera
  "no ocupado" antes de cada escritura, no cambia nada en la práctica.
- `MFR_CONFIG2_LTC2975` y `MFR_CONFIG3_LTC2975` son **no paginados** aunque sus
  bits son por canal: un bit por canal dentro del mismo registro. Lo mismo
  `MFR_PWRGD_EN`, `MFR_FAULTBn_RESPONSE` y `MFR_PAGE_FF_MASK`.
- `MFR_FAULTB0/1_PROPAGATE` sí son paginados: un bit (b[0]) por página.
- Escrituras limitadas por el chip y que se leen tal como se escribieron:
  `TON_DELAY`, `TON_RISE`, `TON_MAX_FAULT_LIMIT`, `TOFF_DELAY` (655 ms, paso
  10 µs), `MFR_RESTART_DELAY`, `MFR_RETRY_DELAY`,
  `MFR_POWERGOOD_ASSERTION_DELAY` (13,1 s, paso 200 µs), `MFR_WATCHDOG_T_FIRST`
  (65 s, paso 1 ms), `MFR_WATCHDOG_T` (655 ms, paso 10 µs),
  `IOUT_CAL_GAIN` y `MFR_IIN_CAL_GAIN` (0,01 a 1000 mΩ), `IOUT_OC_FAULT_LIMIT`
  (≥ 0), `IOUT_UC_FAULT_LIMIT` (< 0) (p50, p53, p57–p59, p63).
- `T_CORRECTION` de `IOUT_CAL_GAIN` y `MFR_IIN_CAL_GAIN` queda limitada entre
  0,25 y 4,0 (p50, p53).

### Registros que no son comandos

| Ubicación | Nombre | Cómo se lee | Contenido | Ref |
|---|---|---|---|---|
| `0x2C` | MFR_STATUS_PLUS0 | Solo por peek: `MFR_COMMAND_PLUS` = puntero `0x2C`, página 0, id 0; leer `MFR_DATA_PLUS0` | Estado del último poke del host 0 | p34 |
| `0x2D` | MFR_STATUS_PLUS1 | Ídem con id 1 y `MFR_DATA_PLUS1` | Estado del último poke del host 1 | p34 |

"These correspond to reserved PMBus command locations. These two status
registers can only be read via Command Plus peeks." (p34). El driver no debe
intentar `0x2C`/`0x2D` como comandos PMBus.

---

## 5. Registros de bits

Los valores por defecto de cada bit salen del valor de fábrica del registro.
`—` = estado del chip, sin valor por defecto.

### PAGE (`0x00`, p31)

| Bits | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:0] | `Page` | `0x00`–`0x03`: canal 0 a 3. `0xFF`: todas las páginas habilitadas en `MFR_PAGE_FF_MASK` (solo `CLEAR_FAULTS`, `OPERATION`, `ON_OFF_CONFIG`). Resto: reservado | `0x00` |

### OPERATION (`0x01`, p36–p37)

Campos: b[7:6] `Operation_control`, b[5:4] `Operation_margin`, b[3:2]
`Operation_fault`, b[1:0] reservado (solo lectura, `00`). Por defecto `0x00`.

Con `On_off_config_use_pmbus` = 1:

| Acción | b[7:6] | b[5:4] | b[3:2] |
|---|---|---|---|
| Apagar inmediatamente | 00 | XX | XX |
| Secuenciar encendido (nominal) | 10 | 00 | XX |
| Margen bajo, ignorando fallas y avisos | 10 | 01 | 01 |
| Margen bajo | 10 | 01 | 10 |
| Margen alto, ignorando fallas y avisos | 10 | 10 | 01 |
| Margen alto | 10 | 10 | 10 |
| Secuenciar apagado con margen a nominal | 01 | 00 | XX |
| Secuenciar apagado con margen bajo (ignorando fallas) | 01 | 01 | 01 |
| Secuenciar apagado con margen bajo | 01 | 01 | 10 |
| Secuenciar apagado con margen alto (ignorando fallas) | 01 | 10 | 01 |
| Secuenciar apagado con margen alto | 01 | 10 | 10 |
| Reservado | resto | | |

Con `On_off_config_use_pmbus` = 0 (b[7:6] ignorado: `00`, `01` o `10`): b[5:4]
= `00` nominal; `01`/`01` margen bajo ignorando fallas; `01`/`10` margen
bajo; `10`/`01` margen alto ignorando fallas; `10`/`10` margen alto.

Notas: entre un apagado y un nuevo encendido por `OPERATION` hay que esperar
`t_OFF_MIN` (p36). El margen requiere el DAC conectado: "Margin requests that
occur when the DAC is disconnected will be ignored" (p89).

**Los modos "ignorando fallas y avisos" (b[3:2] = `01`) apagan la protección
OV del canal**: "overvoltage faults are checked against the
VOUT_OV_FAULT_LIMIT value at all times the device is powered up and not in a
reset state nor margining while ignoring OVs" (p88). Mientras el canal está
en ese margen no hay falla OV.

### ON_OFF_CONFIG (`0x02`, p37). Defecto `0x1E`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:5] | Reservado | Siempre 0 | 0 |
| b[4] | `On_off_config_controlled_on` | 0: enciende siempre al alimentarse (con secuencia), ignorando CONTROL y `OPERATION`. 1: no enciende sin orden del pin CONTROL y/o `OPERATION`; si b[3:2] = `00`, nunca enciende | 1 |
| b[3] | `On_off_config_use_pmbus` | 0: ignora `Operation_control`. 1: responde a `Operation_control` | 1 |
| b[2] | `On_off_config_use_control` | 0: ignora el pin CONTROL. 1: requiere el pin CONTROL activo | 1 |
| b[1] | Reservado | No soportado, siempre 1 | 1 |
| b[0] | `On_off_config_control_fast_off` | Apagado por CONTROL. 0: usa `TOFF_DELAY`. 1: apaga lo más rápido posible | 0 |

Con los valores de fábrica (`ON_OFF_CONFIG` = `0x1E`, `OPERATION` = `0x00`) el
canal no enciende hasta tener `OPERATION` en "on" **y** el pin CONTROL activo.

### WRITE_PROTECT (`0x10`, p32). Defecto `0x00`

| Valor | Nivel | Qué se puede escribir |
|---|---|---|
| `0x80` | 1 | Solo `WRITE_PROTECT`, `PAGE`, `MFR_EE_UNLOCK`, `STORE_USER_ALL` |
| `0x40` | 2 | Lo anterior más `OPERATION`, `MFR_COMMAND_PLUS`, `MFR_PAGE_FF_MASK`, `MFR_CLEAR_ENERGY`, `CLEAR_FAULTS` |
| `0x00` | — | Todo |
| otro | — | Reservado |

Pin WP alto = nivel 2. Se aplica el más restrictivo entre pin y comando (tabla
en p32). El estado del pin se lee en `MFR_COMMON` b[0]. Las lecturas nunca
están protegidas.

### MFR_PAGE_FF_MASK (`0xE4`, p32–p33). Defecto `0x0F`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:4] | Reservado | Siempre `0000` | 0 |
| b[3] | `Mfr_page_ff_mask_chan3` | 1: el canal 3 atiende `PAGE` = `0xFF`; 0: lo ignora | 1 |
| b[2] | `Mfr_page_ff_mask_chan2` | Ídem canal 2 | 1 |
| b[1] | `Mfr_page_ff_mask_chan1` | Ídem canal 1 | 1 |
| b[0] | `Mfr_page_ff_mask_chan0` | Ídem canal 0 | 1 |

### MFR_I2C_BASE_ADDRESS (`0xE6`, p33). Defecto `0x5C`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[7] | Reservado | Solo lectura, 0 | 0 |
| b[6:0] | `I2C_base_address` | Base de la dirección de 7 bits | `0x5C` |

### MFR_COMMAND_PLUS (`0xC8`, p34)

| Bits | Nombre | Significado |
|---|---|---|
| b[15] | `Mfr_command_plus_reserved` | Siempre 0 |
| b[14] | `Mfr_command_plus_id` | 0: puntero y página para `MFR_DATA_PLUS0`; 1: para `MFR_DATA_PLUS1` |
| b[13:9] | `Mfr_command_plus_page` | Página para peek/poke (0 a 3) |
| b[8:0] | `Mfr_command_plus_pointer` | Código de comando a acceder; además `0x2C`/`0x2D` y los valores especiales de poke |

Valores especiales (p35): `0x0BF6` habilita poke por `MFR_DATA_PLUS0`, `0x01F6`
lo deshabilita; `0x4BF6` y `0x41F6` lo mismo para `MFR_DATA_PLUS1`. Valor por
defecto: no especificado.

### MFR_STATUS_PLUS0/1 (`0x2C`/`0x2D`, solo por peek, p34)

| Bit | Nombre (como figura) | Significado |
|---|---|---|
| b[7:2] | Reservado | — |
| b[1] | `Mfr_status_plus_poke_failed0/1` | 1: el último poke falló porque el poke no estaba habilitado **o la página era ilegal** |
| b[0] | `Mfr_status_plus_poke_failed0/1` | 1: el último poke falló porque el poke no estaba habilitado |

Los dos bits tienen el mismo nombre en el PDF, y el texto de p35 pide mirar
`Mfr_status_plus_block_peek_failed0`, que no está en la tabla (D3).

### MFR_CONFIG_LTC2975 (`0xD0`, paginado, p38–p39). Defecto `0x0080`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[15] | Reservado | Siempre 0 | 0 |
| b[14] | `Mfr_config_cascade_on` | Pin CONTROL del canal como entrada de secuencia en cascada | 0 |
| b[13:12] | `Mfr_config_controln_sel` | Pin CONTROL del canal: `00` CONTROL0, `01` CONTROL1, `10` CONTROL2, `11` CONTROL3 | `00` |
| b[11] | `Mfr_config_fast_servo_off` | 0: servo rápido habilitado; 1: deshabilitado | 0 |
| b[10] | `Mfr_config_supervisor_resolution` | 0: 4 mV/LSB, rango 0 a 3,8 V; 1: 8 mV/LSB, rango 0 a 6,0 V | 0 |
| b[9:8] | Reservado | Siempre 0 | 0 |
| b[7] | `Mfr_config_servo_continuous` | Solo con `dac_mode` = `00`. 0: deja de servar al llegar; 1: servo continuo | 1 |
| b[6] | `Mfr_config_servo_on_warn` | Solo con `dac_mode` = `00` y `servo_continuous` = 0. 1: vuelve a servar si VOUT cruza un límite de aviso | 0 |
| b[5:4] | `Mfr_config_dac_mode` | `00`: soft-connect y servo. `01`: DAC desconectado. `10`: DAC conectado ya con `MFR_DAC` (tras reset o `RESTORE_USER_ALL`, `MFR_DAC` queda indefinido). `11`: soft-connect, después se puede escribir `MFR_DAC` | `00` |
| b[3] | `Mfr_config_vo_en_wpu_en` | 1: pull-up débil en VOUT_EN con el canal encendido; 0: tres estados | 0 |
| b[2] | `Mfr_config_vo_en_wpd_en` | 0: pull-down rápido al apagar; 1: pull-down débil en apagado suave (rápido si es por falla) | 0 |
| b[1] | `Mfr_config_dac_gain` | 0: 1,38 V a fondo de escala; 1: 2,65 V | 0 |
| b[0] | `Mfr_config_dac_pol` | 0: inversor; 1: no inversor | 0 |

### MFR_CONFIG2_LTC2975 (`0xD9`, no paginado, p40–p41). Defecto `0x00`

| Bit | Nombre | Significado (1 = baja AUXFAULTB con pull-down rápido) | Def. |
|---|---|---|---|
| b[7] | `Mfr_auxfaultb_oc_fault_response_chan3` | ante `IOUT_OC_FAULT` del canal 3 | 0 |
| b[6] | `Mfr_auxfaultb_oc_fault_response_chan2` | ídem canal 2 | 0 |
| b[5] | `Mfr_auxfaultb_oc_fault_response_chan1` | ídem canal 1 | 0 |
| b[4] | `Mfr_auxfaultb_oc_fault_response_chan0` | ídem canal 0 | 0 |
| b[3] | `Mfr_auxfaultb_ov_fault_response_chan3` | ante `VOUT_OV_FAULT` del canal 3 | 0 |
| b[2] | `Mfr_auxfaultb_ov_fault_response_chan2` | ídem canal 2 | 0 |
| b[1] | `Mfr_auxfaultb_ov_fault_response_chan1` | ídem canal 1 | 0 |
| b[0] | `Mfr_auxfaultb_ov_fault_response_chan0` | ídem canal 0 | 0 |

### MFR_CONFIG3_LTC2975 (`0xDA`, no paginado, p41). Defecto `0x00`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:4] | `Mfr_auxfaultb_uc_fault_response_chan3..0` | 1: baja AUXFAULTB ante `IOUT_UC_FAULT` del canal (b7 = canal 3, b4 = canal 0) | 0 |
| b[3:0] | `Mfr_track_en_chan3..0` | 1: el canal es esclavo de tracking; deshabilita UV y UC durante `TOFF_DELAY` (b3 = canal 3, b0 = canal 0) | 0 |

### MFR_CONFIG_ALL_LTC2975 (`0xD1`, no paginado, p45). Defecto `0x0F7B`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[15:12] | Reservado | Siempre 0 | 0 |
| b[11] | `Mfr_config_all_pwrgd_off_uses_uv` | 0: PWRGD baja con `POWER_GOOD_OFF` por ADC (100 a 200 ms). 1: baja con `VOUT_UV_FAULT_LIMIT` por el supervisor rápido (≈ 12 µs) | **1** |
| b[10] | Reservado | "Don't care" | 1 (según `0x0F7B`) |
| b[9] | `Mfr_config_all_control3_pol` | 0: CONTROL3 activo bajo; 1: activo alto | 1 |
| b[8] | `Mfr_config_all_control2_pol` | Ídem CONTROL2 | 1 |
| b[7] | `Mfr_config_all_fault_log_enable` | 1: guarda el fault log en EEPROM ante una falla | **0** |
| b[6] | `Mfr_config_all_vin_on_clr_faults_en` | 1: el flanco de subida de VIN_ON borra las fallas trabadas | 1 |
| b[5] | `Mfr_config_all_control1_pol` | Ídem CONTROL1 | 1 |
| b[4] | `Mfr_config_all_control0_pol` | Ídem CONTROL0 | 1 |
| b[3] | `Mfr_config_all_vin_share_enable` | 1: sostiene SHARE_CLK bajo sin VIN y apaga todo si SHARE_CLK está bajo | 1 |
| b[2] | `Mfr_config_all_pec_en` | 0: "PEC is accepted but not required"; 1: "PEC is enabled" | **0** |
| b[1] | `Mfr_config_all_longer_pmbus_timeout` | 1: timeout de PMBus ×8 | **1** |
| b[0] | `Mfr_config_all_auxfaultb_wpu_dis` | 1: sin pull-up débil en AUXFAULTB | 1 |

### MFR_EIN_CONFIG (`0xC1`, p50). Defecto `0x00`

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:3] | `Mfr_ein_config_reserved` | Siempre 0 | 0 |
| b[2] | `Mfr_ein_config_hd` | 1: intercala `READ_VIN`/`READ_IIN` entre las demás mediciones (`t_UPDATE_ADC` pasa de 190 a 500 ms, p6) | 0 |
| b[1:0] | `Mfr_ein_config_iin_range` | 0: alto (±100 mV); 1: medio (±50 mV); 2: bajo (±20 mV); 3: reservado | 0 |

Escribirlo reinicia los acumuladores de energía y tiempo (p49).

### MFR_DAC (`0xE0`, p52)

| Bits | Nombre | Significado |
|---|---|---|
| b[15:10] | Reservado | Solo lectura, 0 |
| b[9:0] | `Mfr_dac_direct_val` | Código del DAC |

Se escribe solo con el canal encendido, `TON_RISE` vencido y `dac_mode` = `10`
o `11`; con `00` o `01` la escritura se ignora (p52).

### Respuestas a fallas (p61–p63)

**`VOUT_OV_FAULT_RESPONSE` (`0x41`, def. `0x80`) y `VOUT_UV_FAULT_RESPONSE`
(`0x45`, def. `0x7F`)**, supervisor rápido:

| Bits | Campo | Significado |
|---|---|---|
| b[7:6] | `_action` | `00`: sigue. `01`: sigue durante b[2:0] muestras de `t_S_VS` (12,21 µs típ.); si la falla sigue, apaga (o secuencia el apagado si `Mfr_track_en`). `10`/`11`: apaga ya |
| b[5:3] | `_retry` | `000`: no reintenta (queda apagado). `001`–`111`: reintenta `MFR_RETRY_COUNT` veces |
| b[2:0] | `_delay` | Deglitch en muestras de `t_S_VS` (0 = sin deglitch) |

`0x80` = apaga ya, sin reintento. `0x7F` = deglitch 7 muestras (≈ 85 µs), reintenta.

**`IOUT_OC_FAULT_RESPONSE` (`0x47`) e `IOUT_UC_FAULT_RESPONSE` (`0x4C`)**, def.
`0x00`:

| Bits | Campo | Significado |
|---|---|---|
| b[7:6] | `_action` | `00` y `01`: sigue (sin limitar corriente). `10`: sigue durante el deglitch y, si la falla persiste, apaga. `11`: apaga ya |
| b[5:3] | `_retry` | Igual que arriba |
| b[2:0] | `_delay` | `001` 100 µs, `010` 1 ms, `011` 5 ms, `100` 10 ms, `101` 20 ms, `110` 50 ms, `111` 100 ms; `000` sin deglitch |

Ojo: la codificación de `_action` **no es la misma** que en VOUT (en IOUT, `01`
no apaga).

**`OT_FAULT_RESPONSE` (`0x50`, def. `0xB8`), `UT_FAULT_RESPONSE` (`0x54`, def.
`0xB8`), `VIN_OV_FAULT_RESPONSE` (`0x56`, def. `0x80`), `VIN_UV_FAULT_RESPONSE`
(`0x5A`, def. `0x00`)**, medidos por ADC; **`TON_MAX_FAULT_RESPONSE` (`0x63`,
def. `0xB8`)** igual:

| Bits | Campo | Significado |
|---|---|---|
| b[7:6] | `_action` | `00`: sigue. `01`–`11`: apaga ya (o secuencia si `Mfr_track_en`) |
| b[5:3] | `_retry` | Igual que arriba |
| b[2:0] | `_delay` | Fijo en `000` |

`0xB8` = apaga y reintenta. Cambiar `_retry` puede no aplicarse hasta el
siguiente apagado y encendido del canal (p61–p63).

### MFR_RETRY_COUNT (`0xF7`, p63). Defecto `0x07`

| Bits | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:3] | Reservado | 0 | 0 |
| b[2:0] | `Mfr_retry_count` | 0: sin reintentos; 1–6: cantidad; 7: infinitos | 7 |

El contador de un canal se borra si pasa 16 s sin apagarse por falla, o con un
ciclo off/on de CONTROL u `OPERATION` (p63).

### MFR_FAULTB0_PROPAGATE (`0xD2`) y MFR_FAULTB1_PROPAGATE (`0xD3`), paginados (p64). Defecto `0x00`

| Bits | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:1] | Reservado | 0 | 0 |
| b[0] | `Mfr_faultbn_propagate` | 1: si este canal se apaga por falla, baja FAULTBn | 0 |

### MFR_FAULTB0_RESPONSE (`0xD5`) y MFR_FAULTB1_RESPONSE (`0xD6`), no paginados (p65). Defecto `0x00`

| Bits | Nombre | Significado | Def. |
|---|---|---|---|
| b[7:4] | Reservado | 0 | 0 |
| b[3:0] | `Mfr_faultbn_response_chan3..0` | 1: el canal se apaga si FAULTBn sigue bajo después de 10 µs, y vuelve a encender (con `TON_DELAY`/`TON_RISE`) cuando sube | 0 |

### MFR_PWRGD_EN (`0xD4`, p58–p59). Defecto `0x0000`

| Bits | Nombre | Significado | Def. |
|---|---|---|---|
| b[15:9] | Reservado | 0 | 0 |
| b[8] | `Mfr_pwrgd_en_wdog` | 1: el watchdog vencido niega PWRGD | 0 |
| b[7:4] | Reservado | 0 | 0 |
| b[3:0] | `Mfr_pwrgd_en_chan3..0` | 1: el power good del canal entra en el AND del pin PWRGD | 0 |

### STATUS_BYTE (`0x78`) y STATUS_WORD (`0x79`), paginados (p66)

El byte bajo de `STATUS_WORD` es `STATUS_BYTE`.

| Bit | Nombre | Significado |
|---|---|---|
| b15 | `Status_word_vout` | Falla o aviso de tensión de salida (ver `STATUS_VOUT`) |
| b14 | `Status_word_iout` | Falla o aviso de corriente (ver `STATUS_IOUT`) |
| b13 | `Status_word_input` | Falla o aviso de entrada (ver `STATUS_INPUT`) |
| b12 | `Status_word_mfr` | Falla del fabricante (ver `STATUS_MFR_SPECIFIC`) |
| b11 | `Status_word_power_not_good` | PWRGD (si está habilitado) negado |
| b10 | `Status_word_fans` | No soportado, 0 |
| b9 | `Status_word_other` | No soportado, 0 |
| b8 | `Status_word_unknown` | No soportado, 0 |
| b7 | `Status_word_busy` | Llegó un comando con el chip ocupado |
| b6 | `Status_word_off` | El canal no entrega potencia, por la razón que sea (incluido no habilitado) |
| b5 | `Status_word_vout_ov` | Falla de sobretensión |
| b4 | `Status_word_iout_oc` | Falla de sobrecorriente |
| b3 | `Status_word_vin_uv` | Falla de subtensión de VIN |
| b2 | `Status_word_temp` | Falla o aviso de temperatura |
| b1 | `Status_word_cml` | Falla de comunicación, memoria o lógica (ver `STATUS_CML`) |
| b0 | `Status_word_high_byte` | Hay algo en b[15:8] que no está en b[7:1], o `power_not_good` = 1 |

### STATUS_VOUT (`0x7A`, paginado, p67)

| Bit | Nombre | Significado |
|---|---|---|
| b7 | `Status_vout_ov_fault` | Falla de sobretensión |
| b6 | `Status_vout_ov_warn` | Aviso de sobretensión |
| b5 | `Status_vout_uv_warn` | Aviso de subtensión |
| b4 | `Status_vout_uv_fault` | Falla de subtensión |
| b3 | `Status_vout_max_warn` | Se intentó comandar por encima de `VOUT_MAX` |
| b2 | `Status_vout_ton_max_fault` | Falla `TON_MAX` |
| b1 | `Status_vout_toff_max_warn` | No soportado, 0 |
| b0 | `Status_vout_tracking_error` | No soportado, 0 |

### STATUS_IOUT (`0x7B`, paginado, p67)

| Bit | Nombre | Significado |
|---|---|---|
| b7 | `Status_iout_oc_fault` | Falla de sobrecorriente |
| b6 | `Status_iout_oc_uv_fault` | No soportado, 0 |
| b5 | `Status_iout_oc_warn` | Aviso de sobrecorriente |
| b4 | `Status_iout_uc_fault` | Falla de subcorriente |
| b3–b0 | (current share, power limiting, overpower) | No soportados, 0 |

### STATUS_INPUT (`0x7C`, no paginado, p67)

| Bit | Nombre | Significado |
|---|---|---|
| b7 | `Status_input_ov_fault` | Falla de sobretensión de VIN |
| b6 | `Status_input_ov_warn` | Aviso de sobretensión de VIN |
| b5 | `Status_input_uv_warn` | Aviso de subtensión de VIN |
| b4 | `Status_input_uv_fault` | Falla de subtensión de VIN |
| b3 | `Status_input_off` | Apagado por VIN insuficiente |
| b2–b0 | IIN OC fault/warn, PIN overpower | No soportados, 0 |

### STATUS_TEMPERATURE (`0x7D`, paginado: diodo externo del canal, p68)

| Bit | Nombre | Significado |
|---|---|---|
| b7 | `Status_temperature_ot_fault` | Falla de sobretemperatura |
| b6 | `Status_temperature_ot_warn` | Aviso de sobretemperatura |
| b5 | `Status_temperature_ut_warn` | Aviso de subtemperatura |
| b4 | `Status_temperature_ut_fault` | Falla de subtemperatura |
| b3–b0 | Reservado | 0 |

### STATUS_CML (`0x7E`, no paginado, p68)

Ver la sección 2.

### STATUS_MFR_SPECIFIC (`0x80`, paginado, p68–p69)

"Bits marked STICKY = Yes stay set until a CLEAR_FAULTS is issued or the channel
is commanded on by the user." Los de canal "All" no son paginados.

| Bit | Nombre | Significado | Canal | Pegajoso | ALERTB | Apaga |
|---|---|---|---|---|---|---|
| b7 | `Status_mfr_discharge` | Falla de descarga de VOUT al intentar encender | página | Sí | Sí | Sí |
| b6 | `Status_mfr_fault1_in` | Intentó encender con FAULTB1 bajo, o se apagó por FAULTB1 | página | Sí | Sí | Sí |
| b5 | `Status_mfr_fault0_in` | Ídem FAULTB0 | página | Sí | Sí | Sí |
| b4 | `Status_mfr_servo_target_reached` | Servo llegó al objetivo | página | No | No | No |
| b3 | `Status_mfr_dac_connected` | DAC conectado | página | No | No | No |
| b2 | `Status_mfr_dac_saturated` | Un servo terminó con el DAC en el extremo | página | Sí | No | No |
| b1 | `Status_mfr_auxfaultb_faulted_off` | AUXFAULTB bajado por falla de V_OUT o I_OUT | todos | No | No | No |
| b0 | `Status_mfr_watchdog_fault` | Venció el watchdog | todos | Sí | Sí | No |

### MFR_PADS (`0xE5`, no paginado, solo lectura, p69–p70)

Estado de los pines antes del deglitch.

| Bits | Nombre | Significado |
|---|---|---|
| b15 | `Mfr_pads_pwrgd_drive` | 0: este chip baja PWRGD; 1: no |
| b14 | `Mfr_pads_alertb_drive` | 0: este chip baja ALERTB; 1: no |
| b[13:12] | `Mfr_pads_faultb_drive[1:0]` | b13 = FAULTB0, b12 = FAULTB1. 0: este chip lo baja; 1: no |
| b[11:10] | Reservado | `00` |
| b[9:8] | `Mfr_pads_asel1[1:0]` | `11` alto, `10` al aire, `01` reservado, `00` bajo |
| b[7:6] | `Mfr_pads_asel0[1:0]` | Ídem ASEL0 |
| b5 | `Mfr_pads_control1` | Nivel de CONTROL1 |
| b4 | `Mfr_pads_control0` | Nivel de CONTROL0 |
| b[3:2] | `Mfr_pads_faultb[1:0]` | b3 = FAULTB0, b2 = FAULTB1: nivel del pin |
| b1 | `Mfr_pads_control2` | Nivel de CONTROL2 |
| b0 | `Mfr_pads_control3` | Nivel de CONTROL3 |

### MFR_COMMON (`0xEF`, no paginado, p70)

| Bit | Nombre | Significado |
|---|---|---|
| b7 | `Mfr_common_alertb` | 1: ALERTB alto (no hay alerta); 0: ALERTB bajo |
| b6 | `Mfr_common_busyb` | 1: disponible; 0: ocupado, da NACK |
| b[5:2] | Reservado | Solo lectura, **siempre 1** |
| b1 | `Mfr_common_share_clk` | 1: SHARE_CLK sostenido bajo; 0: activo |
| b0 | `Mfr_common_write_protect` | 1: pin WP alto; 0: bajo |

El datasheet no tiene un bit "pending". El driver de Linux, cuando
`needs_polling()` es verdadero (no es el caso del LTC2975 ni del LTC2972, que
no activan esa función), espera `(b6 | b5)` = 1 en todos los chips menos el
LTC3883 (`LTC_NOT_PENDING BIT(5)`). En el LTC2975 b5 vale siempre 1 según el
datasheet, así que no cambiaría nada.

### MFR_FAULT_LOG_STATUS (`0xED`, p76)

| Bit | Nombre | Significado |
|---|---|---|
| b[7:2] | Reservado | 0 |
| b1 | `Mfr_fault_log_status_ram` | 1: RAM del fault log trabada hasta la próxima lectura de `MFR_FAULT_LOG` |
| b0 | `Mfr_fault_log_status_eeprom` | 1: transferencia a EEPROM inhibida (ya hay un log guardado) |

### CAPABILITY (`0x19`, p83). Valor `0xB0`

| Bits | Nombre | Valor |
|---|---|---|
| b7 | `Capability_pec` | 1 (PEC soportado) |
| b[6:5] | `Capability_scl_max` | `01` (400 kHz) |
| b4 | `Capability_smb_alert` | 1 (ALERTB y ARA) |
| b[3:0] | Reservado | 0 |

### PMBUS_REVISION (`0x98`, p84). Valor `0x11` (PMBus 1.1)

### MFR_INFO (`0xB6`, p84)

| Bits | Nombre | Significado |
|---|---|---|
| b[15:6] | Reservado | — |
| b5 | `Mfr_info_ecc_user` | 0: hubo correcciones de ECC en la EEPROM de usuario; 1: no |
| b[4:0] | Reservado | — |

Se actualiza al encender, con `RESTORE_USER_ALL` y con una lectura de EEPROM
por `MFR_EE_DATA`.

### MFR_EE_UNLOCK (`0xBD`) y MFR_EE_ERASE (`0xBE`) (p47)

| Secuencia en `MFR_EE_UNLOCK` | Acceso |
|---|---|
| `0x2B`, `0xD4` | EEPROM de usuario, erase y data, PEC permitido |
| `0x2B`, `0xD5` | Ídem, PEC obligatorio |
| `0x2B`, `0x91`, `0xE4` | Usuario y fabricante, solo lectura, PEC permitido |
| `0x2B`, `0x91`, `0xE5` | Ídem, PEC obligatorio |

Una secuencia no soportada traba el chip; leer `MFR_EE_UNLOCK` devuelve el
último byte o 0 si está trabado. `MFR_EE_ERASE`: escribir `0x2B` (después de
desbloquear) borra **toda** la EEPROM de usuario; otro valor traba el chip.

---

## 6. Comandos con efecto

### 6.1 Cambian una salida o una protección

| Comando | Efecto exacto |
|---|---|
| `OPERATION` | Enciende, apaga (inmediato o secuenciado) y pone margen alto/bajo/nominal (p36). Los márgenes "ignore faults and warnings" (b[3:2] = `01`) dejan el canal sin supervisión OV mientras dura el margen (p88). Con `PAGE` = `0xFF` afecta a todos los canales de `MFR_PAGE_FF_MASK`. Off→on con `t_OFF_MIN` de por medio. Off→on también borra fallas trabadas (p60) y los picos y mínimos (sección 6.3) |
| `ON_OFF_CONFIG` | Cambia qué hace falta para encender: puede encender o apagar el canal según el estado de CONTROL y `OPERATION` |
| `VOUT_COMMAND` | Nuevo objetivo del servo: con el canal encendido y el DAC en servo, mueve la tensión real (servo rápido 1 LSB de DAC cada 250 µs, p6, p88). También mueve el umbral de descarga (`MFR_VOUT_DISCHARGE_THRESHOLD` × `VOUT_COMMAND`, p52). Por encima de `VOUT_MAX` marca `Status_vout_max_warn` (p67) y baja ALERTB (p60) |
| `VOUT_OV_WARN_LIMIT`, `VOUT_UV_WARN_LIMIT` | Aviso con ALERTB (p60); con `servo_continuous` = 0 y `servo_on_warn` = 1, cruzar el umbral dispara un nuevo servo hacia el nominal (p38, p88) |
| `VOUT_MARGIN_HIGH`, `VOUT_MARGIN_LOW` | Mueven la tensión si el canal está en ese margen |
| `MFR_DAC` | Escribe el DAC directo (solo con `dac_mode` `10`/`11`) |
| `MFR_CONFIG_LTC2975` | Cambiar `dac_mode` conecta o desconecta el DAC (`10` = conexión dura con `MFR_DAC`); polaridad, ganancia, pin CONTROL, pull-ups de VOUT_EN |
| `VOUT_MAX`, `VOUT_*_LIMIT`, `POWER_GOOD_*`, `IOUT_*_LIMIT`, `OT_*`, `UT_*`, `VIN_*`, `TON_MAX_FAULT_LIMIT` | Umbrales: un valor malo apaga un canal por falla o lo deja sin protección |
| `*_FAULT_RESPONSE`, `MFR_RETRY_COUNT`, `MFR_RETRY_DELAY` | Qué hace el chip ante una falla |
| `VIN_ON`, `VIN_OFF` | Debajo de `VIN_OFF` se apagan todos los canales (p48) |
| `TON_DELAY`, `TON_RISE`, `TOFF_DELAY`, `MFR_RESTART_DELAY` | Secuencia de encendido y apagado |
| `MFR_FAULTBn_PROPAGATE`, `MFR_FAULTBn_RESPONSE` | Un canal en falla baja FAULTBn; FAULTBn bajo apaga canales |
| `MFR_CONFIG2/3_LTC2975` | AUXFAULTB ante OV/OC/UC; tracking (secuencia de apagado, y UV/UC ignorados durante `TOFF_DELAY`, p41) |
| `MFR_CONFIG_ALL_LTC2975` | Polaridad de CONTROL0–3 (b9, b8, b5, b4): cambiarla cambia qué nivel del pin cuenta como "encendido", así que puede encender o apagar canales en el momento (*deducción* sobre p45); `vin_share_enable` (b3) apaga todos los canales si SHARE_CLK está bajo (p45, p58); `pwrgd_off_uses_uv` (b11) cambia de qué depende el pin PWRGD; `vin_on_clr_faults_en` (b6) borra fallas trabadas; `pec_en` = 1 deja sin escrituras a cualquier herramienta que no use PEC (*deducción*, ver I2); AUXFAULTB (b0); timeout y fault log |
| `MFR_PWRGD_EN`, `MFR_POWERGOOD_ASSERTION_DELAY` | Pin PWRGD (puede ser el reset del procesador, p16) |
| `MFR_WATCHDOG_T_FIRST`, `MFR_WATCHDOG_T` | 0 deshabilita; ≠ 0 en `MFR_WATCHDOG_T` reinicia el timer. Si vence: ALERTB y, con `Mfr_pwrgd_en_wdog`, baja PWRGD (p59) |
| `MFR_VOUT_DISCHARGE_THRESHOLD` | Si VOUT no bajó de `umbral × VOUT_COMMAND`, el canal no enciende (< 1,0 lo activa; > 1,0 lo deshabilita, p52) |
| `IOUT_CAL_GAIN`, `MFR_IOUT_CAL_GAIN_*`, `MFR_TEMP_1_*`, `MFR_IIN_CAL_GAIN*`, `MFR_EIN_CONFIG` | Cambian mediciones y, por lo tanto, los umbrales efectivos de OC/UC y temperatura |
| `RESTORE_USER_ALL` | Pisa toda la RAM con la EEPROM ("restore all commands from EEPROM Memory"). "all monitoring is suspended while the EEPROM is transferred"; no recomendado con canales encendidos (p46). Los canales con tracking se secuencian abajo (p44). Como `MFR_I2C_BASE_ADDRESS` y `WRITE_PROTECT` tienen EEPROM = Y, también los recarga: puede cambiar la dirección del chip (cuándo se aplica: no especificado) o su protección (*deducción* sobre p29 y p46). Con `dac_mode` = `10`, `MFR_DAC` queda indefinido (p38) |
| `MFR_I2C_BASE_ADDRESS` | Cambia la dirección del chip. Cuándo se aplica: no especificado |
| `MFR_COMMAND_PLUS` + `MFR_DATA_PLUS0/1` | Con poke habilitado (`0x0BF6`), escribir `MFR_DATA_PLUS0` escribe **cualquier** registro, de cualquier página |
| `WRITE_PROTECT` | Bloquea escrituras |
| `PAGE` | No cambia salidas, pero decide a qué canal va lo que sigue |

### 6.2 Escriben EEPROM

| Comando | Efecto | Tiempo |
|---|---|---|
| `STORE_USER_ALL` | Copia toda la configuración de RAM a EEPROM | 440 ms típ., 4100 ms máx. |
| `MFR_FAULT_LOG_STORE` | Copia el buffer de fault log a EEPROM y lo traba (`status_eeprom` = 1) | 20 ms |
| `MFR_FAULT_LOG_CLEAR` | Borra el fault log en EEPROM y rehabilita el registro | 175 ms |
| Fault log interno | Automático al apagarse un canal por falla, si `fault_log_enable` = 1 | 20 ms |
| `MFR_EE_ERASE` | Borra toda la EEPROM de usuario | ≈ 400 ms |
| `MFR_EE_DATA` (escritura) | Escribe la EEPROM directamente | 0,17 ms por palabra |

Resistencia de la EEPROM: 10 000 ciclos mínimo (0 °C < T_J < 85 °C), retención
20 años (p9). No escribir con T_J > 85 °C (p20).

### 6.3 Borran historia o estado

**`CLEAR_FAULTS`** (p65): "clears all fault and warning bits in all unpaged
status registers, and paged status registers selected by the current PAGE
setting", y libera la contribución del chip a `ALERTB`. No reenciende un canal
apagado por falla. Si la falla sigue, el bit vuelve. Tarda hasta 500 µs en
aplicarse (p22). Acepta `PAGE` = `0xFF`. En el **LTC2972** además borra
`MFR_FIRST_FAULT` y su `FirstFaultTime` (p72-74; sección 11).

**Qué borra los picos y mínimos** (p72–p75). El texto distingue dos grupos:

| Registros | Se reinician con | Valor tras reiniciar |
|---|---|---|
| `MFR_VIN_PEAK`, `MFR_IIN_PEAK`, `MFR_PIN_PEAK` (no paginados) | Salida de power-on reset; `CLEAR_FAULTS` **a cualquier página**; **cualquier canal** pasando de apagado a encendido | `0x7C00` (−2^25) |
| `MFR_VIN_MIN`, `MFR_IIN_MIN`, `MFR_PIN_MIN` | Ídem | `0x7BFF` (≈ 2^25) |
| `MFR_IOUT_PEAK`, `MFR_TEMPERATURE_1_PEAK` (paginados) | Power-on reset; `CLEAR_FAULTS` **a esa página**; **ese canal** pasando de apagado a encendido | `0x7C00` |
| `MFR_IOUT_MIN`, `MFR_TEMPERATURE_1_MIN` | Ídem | `0x7BFF` |
| `MFR_VOUT_PEAK` | Ídem | "0xF800 (0.0)" (ver abajo) |
| `MFR_VOUT_MIN` | Ídem | `0xFFFF` (7,9999 V) |

- Un reset por el pin WDI/RESETB lleva al chip al estado de power-on reset
  (p21), así que también los reinicia. `RESTORE_USER_ALL`: no especificado.
- Consecuencia para el driver: con historia de picos en la instancia (como
  propone `ideas.md`), un `CLEAR_FAULTS` a la página 2 borra también los picos
  de VIN/IIN/PIN que el driver tuviera guardados del chip; y el encendido de
  cualquier canal borra los picos de entrada.
- **`MFR_VOUT_PEAK` y "0xF800 (0.0)"**: en L16 con exponente −13, `0xF800` =
  63488 · 2^−13 = **7,75 V**, no 0,0. En **L11**, `0xF800` sí vale 0,0
  (exponente −1, mantisa 0): todo indica que el texto se copió de un registro
  L11. El PDF dice lo mismo que la conversión (p74, se revisó). `MFR_VOUT_MIN`
  en cambio es coherente: `0xFFFF` en L16 = 7,99988 V ≈ "7.9999". **No
  especificado cuál es el valor real; medir** (M2). Hasta entonces, el driver
  no puede tratar `0xF800` como "sin muestras" ni como "7,75 V medido" sin
  saberlo.
- Durante la lectura del fault log, los picos y mínimos del preámbulo son una
  copia del momento de la falla, no los registros vivos (p77).

**Otros borrados:**

| Comando | Qué borra |
|---|---|
| `MFR_CLEAR_ENERGY` | Energía y tiempo de `MFR_EIN` (con hasta `t_UPDATE_ADC` de demora) |
| Escribir `MFR_EIN_CONFIG` | Ídem |
| `MFR_FAULT_LOG_CLEAR` | El fault log en EEPROM; habilita de nuevo la transferencia |
| Off→on de un canal por CONTROL u `OPERATION` | Fallas trabadas de ese canal, contador de reintentos, bits pegajosos de `STATUS_MFR_SPECIFIC` ("commanded on by the user") |
| Flanco de VIN_ON con `vin_on_clr_faults_en` = 1 | Todas las fallas trabadas |
| Solo LTC2972: `CLEAR_FAULTS` u off→on de un canal | `MFR_FIRST_FAULT` y `FirstFaultTime` (p72-74); bits pegajosos de `MFR_STATUS_2` |

### 6.4 Lecturas con efecto

| Comando | Efecto de leer |
|---|---|
| `MFR_FAULT_LOG` | Una lectura completa (hasta el byte 255) borra `Mfr_fault_log_status_ram`. Interrumpe una lectura de fault log por Command Plus en curso (p35) |
| `MFR_EE_DATA` | Avanza el puntero interno; leer de más "will lock the part and return zero" (p47) |
| `MFR_DATA_PLUS0/1` | Con puntero en `0xEE` o `0xC0`, cada lectura devuelve la palabra siguiente |
| `MFR_EIN` | Congela la copia de energía durante la lectura (no se pierde energía) |
| Cualquier comando con el chip ocupado | NACK, falla BUSY y `ALERTB` bajo |
| Cualquier lectura paginada con `PAGE` = `0xFF` | Dato impredecible y falla CML |
| Dirección `0x0C` (ARA) | No especificado en el datasheet (ver sección 1) |

Los `STATUS_*` **no** se borran al leerlos.

---

## 7. Fault log

**Estructura** (`MFR_FAULT_LOG`, `0xEE`, R block, no paginado, p76–p83):

- 255 bytes de datos (cuenta = `0xFF`, p34). "PMBus data byte numbers start at 1
  rather than 0" (p78): el byte 0 de la tabla es el primer dato después de la
  cuenta.
- **Preámbulo, bytes 0 a 78** (p77):
  - 0: `Position_last` (posición del puntero circular al momento de la falla).
  - 1–6: `SharedTime` de 41 bits, LSB primero, LSB = 200 µs.
  - 7–66: por canal 0 a 3 (12 bytes por canal, salvo que la entrada va en el
    medio): `Mfr_vout_peak`, `Mfr_vout_min`, `Mfr_temperature_peak`,
    `Mfr_temperature_min`, `Mfr_iout_peak`, `Mfr_iout_min` (palabras LSB
    primero). Después del canal 0 (bytes 19–30): `Mfr_vin_peak`,
    `Mfr_vin_min`, `Mfr_iin_peak`, `Mfr_iin_min`, `Mfr_pin_peak`,
    `Mfr_pin_min`. Canal 1 en 31–42, canal 2 en 43–54, canal 3 en 55–66.
  - 67–78: tres bytes de estado por canal. **Contradicción del PDF**: la tabla
    6 (p77) dice `Status_vout`, `Status_iout`, `Status_mfr_specific`; el
    ejemplo (p80) dice `Status_vout`, `Status_iout`, `Status_temperature` (D4).
- **Datos cíclicos, bytes 79 a 237**: el byte 79 es `Fault_log[Position_last]`,
  y cada byte siguiente es la posición anterior (decreciente, dando la vuelta
  de 0 a 57). 159 bytes = 2,7 vueltas de 58 bytes. El significado de cada
  posición está en la tabla 7 (p78). Errata: la tabla 6 (p78) dice
  "Fault_log [Position_last-170] 237"; del byte 79 al 237 son 159 bytes, así
  que el byte 237 es `Position_last-158` (en aritmética circular de 58
  posiciones) (D16).

  | Pos. | Dato | Pos. | Dato |
  |---|---|---|---|
  | 0–1 | `Read_temperature_2` [7:0], [15:8] | 18–19 | `Read_iin` |
  | 2–3 | `Read_vout0` | 20–21 | `Read_pin` |
  | 4 | `Status_vout0` | 22–33 | Canal 1 (como 2–13) |
  | 5 | `Status_mfr_specific0` | 34–45 | Canal 2 |
  | 6–7 | `Read_temperature_1_0` | 46–57 | Canal 3 |
  | 8 | `Status_temperature0` | | |
  | 9 | `Status_iout0` | | |
  | 10–11 | `Read_iout0` | | |
  | 12–13 | `Read_pout0` | | |
  | 14–15 | `Read_vin` | | |
  | 16 | `Status_input` | | |
  | 17 | `0x0` | | |

  Cada canal ocupa 12 posiciones: vout (2), status_vout, status_mfr_specific,
  temperature_1 (2), status_temperature, status_iout, iout (2), pout (2).
- **Bytes 238 a 254**: reservados, devuelven `0x00`. El byte 254 es "PMBUS byte
  255. It must be read to clear Mfr_fault_log_status_ram" (p83).
- Guarda "approximately 300ms seconds of telemetry" (sic, p76).

**Cómo se habilita**: `MFR_CONFIG_ALL_LTC2975` b[7]
`Mfr_config_all_fault_log_enable` = 1 (de fábrica 0) y
`Mfr_fault_log_status_eeprom` = 0 (p76).

**Cómo se congela (se guarda)**: con lo anterior, el buffer de RAM, que se
actualiza en cada conversión del ADC, se copia a EEPROM "whenever an LTC2975
fault causes a channel to latch off or a MFR_FAULT_LOG_STORE command is
received" (p76). Después `Mfr_fault_log_status_eeprom` = 1 y no se guardan más
logs hasta un `MFR_FAULT_LOG_CLEAR`, aunque se reinicie o apague el chip. Una
falla `Status_mfr_discharge` no dispara el log. La copia espera a que el ADC
actualice todo, salvo con `Mfr_config_all_fast_fault_log` (que ya no existe:
D6). No queda claro si `MFR_FAULT_LOG_STORE` funciona con
`fault_log_enable` = 0 (D7).

**Cómo se lee**:

1. Si el log está en EEPROM (después de un reinicio): `MFR_FAULT_LOG_RESTORE`
   (2 ms ocupado). Traba la RAM (`Mfr_fault_log_status_ram` = 1) hasta una
   lectura completa.
2. Leer `MFR_FAULT_LOG` como block read de 255 bytes, **completo hasta el
   byte 255**, idealmente con `Mfr_config_all_longer_pmbus_timeout` = 1
   (p76). A 100 kHz son unos 23 ms (`bus/pmbus/LEEME.md`), contra 25 ms típ. /
   35 ms máx. del timeout corto.
3. Alternativa sin block read y sin riesgo de timeout (p34–p35), **con dos
   reservas**:
   `MFR_COMMAND_PLUS` = `0x00EE` (puntero `0xEE`, página 0, id 0) y leer
   `MFR_DATA_PLUS0` con lecturas de palabra: primero `0x00FF` (la cuenta),
   después el preámbulo y los datos de a dos bytes por palabra; lecturas de
   más devuelven 0. Las lecturas de palabra o byte intercaladas no la
   interrumpen; un block read de `MFR_FAULT_LOG` sí. Para validar, peek de
   `0x2C` y mirar el bit de falla (D3). Reservas:
   - **No especificado si destraba la RAM.** `Mfr_fault_log_status_ram` "is
     cleared only by a successful execution of an MFR_FAULT_LOG command"
     (p76). Leído al pie de la letra, una lectura por `MFR_DATA_PLUS0` no lo
     borra; entonces, después de un `MFR_FAULT_LOG_RESTORE`, no se cumpliría
     la condición previa de `MFR_FAULT_LOG_CLEAR` (`status_ram` = 0) sin un
     block read de `MFR_FAULT_LOG`. Medir (M14).
   - `MFR_COMMAND_PLUS` se puede escribir con protección nivel 2, pero **no
     con nivel 1** (p32): con `WRITE_PROTECT` = `0x80` esta vía no existe.

**Cómo se borra**: con `Mfr_fault_log_status_ram` = 0 ("Make sure ... before
issuing", p76), `MFR_FAULT_LOG_CLEAR` (175 ms ocupado, escribe EEPROM).

---

## 8. Lo que usa el firmware hoy (placa de referencia)

Codificación: L16 con exponente −13 y L11 con el exponente más chico que
entra, redondeo al más cercano (empate al par), como `pmbus_l16_encode` y
`pmbus_l11_encode`. Entre paréntesis, el valor que queda. Se verificó
contra un valor por defecto del datasheet: 1,05 V → `0x219A` (p25).

### Tensiones (L16, paginado, V)

| Parámetro | Comando | × nominal | VDDC 0,55 V | VDDM 0,75 V | VDDA12 1,2 V | VDDA18 1,8 V |
|---|---|---|---|---|---|---|
| Nominal | `VOUT_COMMAND` (`0x21`) | 1 | `0x119A` (0,550049) | `0x1800` (0,750000) | `0x2666` (1,199951) | `0x399A` (1,800049) |
| OV fault | `VOUT_OV_FAULT_LIMIT` (`0x40`) | 1,40 | 0,77 → `0x18A4` (0,770020) | 1,05 → `0x219A` (1,050049) | 1,68 → `0x35C3` (1,680054) | 2,52 → `0x50A4` (2,520020) |
| OV warn | `VOUT_OV_WARN_LIMIT` (`0x42`) | 1,37 | 0,7535 → `0x181D` (0,753540) | 1,0275 → `0x20E1` (1,027466) | 1,644 → `0x349C` (1,644043) | 2,466 → `0x4EE9` (2,465942) |
| UV warn | `VOUT_UV_WARN_LIMIT` (`0x43`) | 0,63 | 0,3465 → `0x0B17` (0,346558) | 0,4725 → `0x0F1F` (0,472534) | 0,756 → `0x1831` (0,755981) | 1,134 → `0x244A` (1,134033) |
| UV fault | `VOUT_UV_FAULT_LIMIT` (`0x44`) | 0,60 | 0,33 → `0x0A8F` (0,329956) | 0,45 → `0x0E66` (0,449951) | 0,72 → `0x170A` (0,719971) | 1,08 → `0x228F` (1,079956) |
| Margen alto | `VOUT_MARGIN_HIGH` (`0x25`) | 1,35 | 0,7425 → `0x17C3` (0,742554) | 1,0125 → `0x2066` (1,012451) | 1,62 → `0x33D7` (1,619995) | 2,43 → `0x4DC3` (2,430054) |
| Margen bajo | `VOUT_MARGIN_LOW` (`0x26`) | 0,65 | 0,3575 → `0x0B71` (0,357544) | 0,4875 → `0x0F9A` (0,487549) | 0,78 → `0x18F6` (0,780029) | 1,17 → `0x2571` (1,170044) |
| PG on | `POWER_GOOD_ON` (`0x5E`) | 0,96 | 0,528 → `0x10E5` (0,527954) | 0,72 → `0x170A` (0,719971) | 1,152 → `0x24DD` (1,151978) | 1,728 → `0x374C` (1,728027) |
| PG off | `POWER_GOOD_OFF` (`0x5F`) | 0,94 | 0,517 → `0x108B` (0,516968) | 0,705 → `0x168F` (0,704956) | 1,128 → `0x2419` (1,128052) | 1,692 → `0x3625` (1,692017) |
| Máximo | `VOUT_MAX` (`0x24`) | 1,8 | 0,99 → `0x1FAE` (0,989990) | 1,35 → `0x2B33` (1,349976) | 2,16 → `0x451F` (2,160034) | 3,24 → `0x67AE` (3,239990) |

### Tiempos, temperatura y entrada (L11)

| Parámetro | Comando | Valor | Código | Queda | Límites del datasheet |
|---|---|---|---|---|---|
| `TON_RISE` | `0x61`, paginado | 20 ms | `0xDA80` | 20,0 | ≤ 655 ms, paso 10 µs (p57) |
| `TON_MAX` | `TON_MAX_FAULT_LIMIT` `0x62`, paginado | 30 ms | `0xDBC0` | 30,0 | ≤ 655 ms; 0 = sin límite (p57) |
| OT fault | `OT_FAULT_LIMIT` `0x4F`, paginado | 100 °C | `0xEB20` | 100,0 | No especificado |
| OT warn | `OT_WARN_LIMIT` `0x51`, paginado | 95 °C | `0xEAF8` | 95,0 | No especificado |
| UT | `UT_FAULT_LIMIT` (`0x53`) o `UT_WARN_LIMIT` (`0x52`)? | −40 °C | `0xE580` | −40,0 | No especificado |
| `VIN_ON` | `0x35`, no paginado | 3,1 V | `0xC31A` | 3,1015625 | Ver abajo |
| `VIN_OFF` | `0x36`, no paginado | 2,9 V | `0xC2E6` | 2,8984375 | Ver abajo |

### Dónde la configuración queda fuera de lo que el datasheet especifica

1. **Supervisor rápido (OV/UV fault) debajo de 0,8 V.** `TUE_VS` en alta
   resolución está especificado solo para 0,8 V ≤ V ≤ 3,8 V (±1,5 % de 0,8 a
   1,5 V; ±1,0 % de 1,5 a 3,8 V) (p7). Quedan **fuera de la especificación**:
   - VDDC: OV fault 0,77 V y UV fault 0,33 V.
   - VDDM: UV fault 0,45 V (OV fault 1,05 V está dentro).
   - VDDA12: UV fault 0,72 V.
   
   El chip acepta los valores; lo que no está garantizado es la exactitud.
   Además, el supervisor tiene 4 mV/LSB (`Mfr_config_supervisor_resolution` =
   0, el de fábrica, p38): el umbral real se cuantiza a pasos de 4 mV, sin
   decir si redondea o trunca. Los avisos (OV/UV warn) los mide el ADC, cuyo
   error está especificado también debajo de 1 V (±2,5 mV, p6).
2. **`VIN_ON` 3,1 V y `VIN_OFF` 2,9 V.** El error de los umbrales
   (`TUE_VIN_SNS`) está especificado solo desde 4,5 V (±2 % de 4,5 a 8 V, p7).
   `V_IN_SNS` admite 0 a 15 V (p7), así que el valor se puede escribir, pero
   su exactitud no está especificada. Si VIN_SNS está en el riel de 3,3 V
   (chip alimentado por V_DD33 entre 3,13 y 3,47 V, p5), un `VIN_OFF` de
   2,9 V y un `VIN_ON` de 3,1 V quedan a 0,2 V del nominal. Además,
   `READ_IIN`, `READ_PIN` y `MFR_EIN` solo son válidos con 4,5 V ≤ V_IN_SNS ≤
   15 V (nota 12, p10). Ver P3.
3. **`VOUT_MAX` × 1,8 por encima de la falla OV × 1,40.** El datasheet no lo
   prohíbe, pero `VOUT_MAX` es "Upper limit on the output voltage the unit can
   command" (p25): con ×1,8 se puede comandar una tensión que dispara OV
   fault. En VDDC, `VOUT_MAX` = 0,99 V para un núcleo de 0,55 V. Ver P2.
4. **Márgenes ±35 % y OV +40 %.** No hay límite en el datasheet; el margen
   real que se alcanza depende del DAC (1,38 o 2,65 V a fondo de escala) y de
   los resistores externos (p94). Que sean anchos ya lo marca `ideas.md`.
5. **`POWER_GOOD_OFF`** solo se usa si `Mfr_config_all_pwrgd_off_uses_uv` = 0.
   Con el valor de fábrica (b[11] = 1), PWRGD baja con `VOUT_UV_FAULT_LIMIT`
   (×0,60), no con ×0,94. Depende de la EEPROM de la placa.
6. **UT −40 °C**: la lista del firmware no dice si es `UT_FAULT_LIMIT` o
   `UT_WARN_LIMIT`. Si es solo el de falla, `UT_WARN_LIMIT` queda en su valor
   (0 °C de fábrica) y por debajo de 0 °C habría un aviso con `ALERTB`. Ver P4.
7. **Redondeo**: la diferencia entre el valor pedido y el codificado (tabla de
   arriba). Para un umbral de sobretensión, quedar **arriba** es el lado menos
   conservador (dispara más tarde); para uno de subtensión o de apagado,
   quedar **abajo**. Las diferencias de L16 no pasan de medio LSB (0,061 mV),
   muy por debajo del error del supervisor; las de L11 de `VIN_*` son de
   1,6 mV.

   | Umbral | VDDC | VDDM | VDDA12 | VDDA18 |
   |---|---|---|---|---|
   | OV fault (arriba = menos conservador) | +0,020 mV **menos** | +0,049 mV **menos** | +0,054 mV **menos** | +0,020 mV **menos** |
   | OV warn (arriba = menos conservador) | +0,040 mV **menos** | −0,034 mV conservador | +0,043 mV **menos** | −0,058 mV conservador |
   | UV warn (abajo = menos conservador) | +0,058 mV conservador | +0,034 mV conservador | −0,019 mV **menos** | +0,033 mV conservador |
   | UV fault (abajo = menos conservador) | −0,044 mV **menos** | −0,049 mV **menos** | −0,029 mV **menos** | −0,044 mV **menos** |

   - `VIN_ON` queda 1,56 mV arriba (3,1015625 V): conservador (pide más tensión
     para habilitar).
   - `VIN_OFF` queda 1,56 mV abajo (2,8984375 V): **menos conservador** (apaga
     más tarde).
   - PG on/off: con PG on, abajo = se afirma antes (menos conservador): VDDC
     −0,046, VDDM −0,029, VDDA12 −0,022 mV; VDDA18 +0,027 mV. Con PG off, abajo
     = se niega más tarde: VDDC −0,032, VDDM −0,044 mV; VDDA12 +0,052 y VDDA18
     +0,017 mV.

`TON_RISE` y `TON_MAX` están dentro de lo permitido, y `TON_MAX` > `TON_RISE`.

---

## 9. Propuesta de descriptor de registro

`ideas.md` define el descriptor como: nombre, unidad, código, tamaño, máscara
de páginas y flags. Propuesta para discutir:

### Campos

| Campo | LTC2975 |
|---|---|
| `name` | Nombre del datasheet (`"VOUT_COMMAND"`) |
| `unit` | `"V"`, `"A"`, `"W"`, `"°C"`, `"ms"`, `"mΩ"`, `"ppm/°C"`, `"°C/W"`, `"mJ"`, `""` |
| `code` | 0 a 255 |
| `size` | 0 (send byte), 1, 2, o el máximo de datos de un bloque (12, 255) |
| `pages` | Máscara: `0x0F` en los paginados del LTC2975 (`0x03` en el LTC2972), `0` en los no paginados (se llaman con `PMBUS_NO_PAGE`) |
| `flags` | Abajo |

### Flags

| Flag | Significado | Ejemplos |
|---|---|---|
| `REG_R` | Se puede leer | Casi todos |
| `REG_W` | Se puede escribir (byte o word) | Configuración y límites |
| `REG_SEND` | Send byte, sin dato | `CLEAR_FAULTS`, `STORE_USER_ALL` |
| `REG_BLOCK` | Block read; `size` es el máximo exacto | `MFR_EIN`, `MFR_FAULT_LOG` |
| `REG_FMT_BITS` | Campo de bits o entero crudo (`Reg` en el datasheet): `decode`/`encode` no aplican | `STATUS_*`, `MFR_CONFIG_*`, `MFR_DAC` (código de 10 bits, `Reg` en p29 y p52) |
| `REG_FMT_L11` | LINEAR11 | Límites de corriente, temperatura, tiempos |
| `REG_FMT_L16` | ULINEAR16 con el exponente de `VOUT_MODE` | Tensiones de salida |
| `REG_FMT_CUSTOM` | Formato propio: lo decodifica el chip con código propio | `MFR_READ_IOUT`, `MFR_TEMP_1_GAIN`, `*_CAL_GAIN_TC`, `MFR_IOUT_SENSE_VOLTAGE` (los `CF` del datasheet) |
| `REG_EEPROM` | Lo guarda `STORE_USER_ALL` | Configuración |
| `REG_LIVE` | Valor medido, cambia solo: no tiene sentido cachearlo ni compararlo | `READ_*`, picos, `MFR_PADS` |
| `REG_EFFECT` | Escribirlo (o mandarlo) cambia una salida o una protección | `OPERATION`, `VOUT_COMMAND`, límites |
| `REG_CLEARS` | Borra historia o estado | `CLEAR_FAULTS`, `MFR_CLEAR_ENERGY`, `MFR_EIN_CONFIG` |
| `REG_EEWRITE` | Escribe EEPROM | `STORE_USER_ALL`, `MFR_FAULT_LOG_STORE/CLEAR`, `MFR_EE_*` |
| `REG_SLOW` | Deja el chip ocupado: esperar `MFR_COMMON` b6 después | Tablas 1 y 2 |
| `REG_DELAYED` | No pone el chip ocupado, pero el efecto llega después: una relectura inmediata ve el dato viejo | `CLEAR_FAULTS` (hasta 500 µs, p22), `MFR_CLEAR_ENERGY` (hasta `t_UPDATE_ADC`, p51) |
| `REG_READ_EFFECT` | Leerlo tiene efecto | `MFR_FAULT_LOG`, `MFR_EE_DATA`, `MFR_DATA_PLUS0/1` |
| `REG_PAGE_ALL` | Acepta `PAGE` = `0xFF` | `CLEAR_FAULTS`, `OPERATION`, `ON_OFF_CONFIG` |
| `REG_WP1` / `REG_WP2` | Escribible aun con protección nivel 1 / nivel 2. Todo lo escribible con nivel 1 lo es también con nivel 2 (p32), así que `REG_WP1` implica `REG_WP2`; alternativa: un campo de dos bits (0 = bloqueado con cualquier nivel, 1 = libre con nivel 2, 2 = libre con nivel 1 y 2) | `PAGE`, `WRITE_PROTECT`, `OPERATION`... |
| `REG_SIGNED` | Para `REG_FMT_CUSTOM` y bits: entero con signo | `MFR_READ_IOUT`, `*_CAL_GAIN_TC` |
| `REG_RESERVED` | «Manufacturer reserved» (p84); *recomendación*: la herramienta no lo escribe | `USER_DATA_00..02`, `MFR_LTC_RESERVED_1/2` |
| `REG_DANGER` | Ni `write_reg` ni `update_reg` lo tocan sin una confirmación explícita | `MFR_EE_ERASE`, `MFR_EE_UNLOCK`, `MFR_EE_DATA`, `MFR_I2C_BASE_ADDRESS`, `MFR_COMMAND_PLUS`/`MFR_DATA_PLUS` (poke), `RESTORE_USER_ALL`, `STORE_USER_ALL` (desgasta la EEPROM: 10 000 ciclos mín., p9; hasta 4100 ms, p9; no escribir con T_J > 85 °C, p20), `MFR_FAULT_LOG_CLEAR` (destruye el log guardado) y `MFR_FAULT_LOG_STORE` (congela el log e inhibe el próximo hasta un clear), `WRITE_PROTECT` (puede dejar al chip sin escrituras), `MFR_CONFIG_ALL_LTC2975` (PEC obligatorio, polaridad de CONTROL) |

Los flags de formato podrían ser un campo de 2 o 3 bits dentro de `flags`
(`REG_FMT_MASK`), ya que son excluyentes. Los headers públicos no pueden tener
`enum`, así que serían `#define` sin argumentos.

### Lo que no entra bien en ese esquema

| Comando | Problema |
|---|---|
| `PAGE` (`0x00`) | Lo maneja el transporte en cada llamada paginada; escribirlo con `write_reg` no tiene efecto útil y rompe la regla "sin caché de PAGE". Propuesta: dejarlo fuera de la tabla o con `REG_R` solo |
| `MFR_EIN` (`0xC0`) | Bloque con dos campos de 48 bits y dos unidades (mJ y ms): no cabe en un `float` con una unidad. Necesita una función propia de la capa funcional |
| `MFR_FAULT_LOG` (`0xEE`) | Estructura de 255 bytes, lectura con efecto, riesgo de timeout, alternativa por Command Plus. Necesita función propia |
| `MFR_EE_UNLOCK`/`ERASE`/`DATA` | Máquina de estados con secuencias; un paso equivocado traba el chip. No deberían estar en `write_reg` |
| `MFR_COMMAND_PLUS`, `MFR_DATA_PLUS0/1` | Acceso indirecto con estado (puntero por host); `MFR_DATA_PLUS` cambia de tamaño y de formato según el puntero |
| `MFR_STATUS_PLUS0/1` (`0x2C`/`0x2D`) | No tienen código propio: solo por peek |
| Formatos propios | `MFR_READ_IOUT` (×2,5 mA, con signo: ¿se devuelve en A o en mA?), `MFR_IOUT_SENSE_VOLTAGE` (×0,025·2^−13 V en el LTC2975; en el LTC2972 ×0,025 o ×0,75 ·2^−13 V según `imon_sel` del canal, p72-78: `decode` necesita leer otro registro), `MFR_TEMP_1_GAIN` (×2^−14, sin unidad), `*_CAL_GAIN_TC` (entero con signo). El descriptor no tiene un campo de escala; o se agrega `scale` o `decode` tiene un `switch` por código |
| `MFR_DAC` | Es un código de 10 bits, no un valor físico; ¿`read_value` devuelve el código? |
| Picos y mínimos | Valores especiales `0x7C00`/`0x7BFF` ("sin muestras") y el caso `0xF800` de `MFR_VOUT_PEAK`: `decode` devolvería ±3,3·10^7 o 7,75 V. Falta una forma de decir "no hay dato" |
| `MFR_CONFIG2/3`, `MFR_PWRGD_EN`, `MFR_FAULTBn_RESPONSE`, `MFR_PAGE_FF_MASK` | No paginados pero con un bit por canal: `pages` = 0 no lo refleja; la capa funcional tiene que conocerlo |
| `VOUT_MODE` | Define el formato de otros registros; es fijo en el LTC2975, pero el esquema supone que L16 tiene exponente conocido |
| `STATUS_WORD` | Su byte bajo es `STATUS_BYTE`: dos descriptores para el mismo dato |
| `MFR_VOUT_DISCHARGE_THRESHOLD`, `MFR_IOUT_CAL_GAIN_TAU_INV` | L11 sin unidad (coeficientes) |
| Comandos con límite interno (`TON_*`, `*_CAL_GAIN`...) | El valor leído no es el que usa el chip; el descriptor no lo puede expresar |
| Diferencias LTC2975/LTC2972 | Una sola tabla con diferencias por modelo (sección 11.7). Propuesta: un campo `models` en el descriptor, máscara de bits (`LTC297X_M2975 0x1`, `LTC297X_M2972 0x2`), y una entrada por código **y** modelo cuando el comando cambia (`0xB5`, y los registros de bits cuyo significado cambia, como `0xD0`, `0xD1`, `0xD9`, `0xDA`, `0xE5`). `reg_find` y `reg_at` filtran por el modelo que `init` guardó en la instancia. La máscara de páginas (`pages`) también es por entrada (`0x0F` o `0x03`) |

---

## 10. Dudas y discrepancias

### 10.1 Discrepancias dentro del datasheet (y con la conversión)

- **D1.** `MFR_DAC` por defecto: `NA` en la tabla resumen (p29), `0x0000` en la
  tabla de la sección (p51).
- **D2.** `VOUT_OV_FAULT_LIMIT`: referencia a p60 en el resumen (p25), la
  descripción está en p52. `MFR_READ_IOUT`: p72 en el resumen, la descripción
  en p73. `MFR_IOUT_CAL_GAIN_TC`: p51 en el resumen, p53 en la sección.
  Irrelevante para el driver.
- **D3.** `MFR_STATUS_PLUS0/1` (p34): b[1] y b[0] tienen el mismo nombre
  (`Mfr_status_plus_poke_failed`), y p35 pide verificar
  `Mfr_status_plus_block_peek_failed0`, que no está definido. El historial
  (Rev. A, p107) dice "Updated: b[1] symbol and operation": probablemente b[1]
  tendría que llamarse distinto. No especificado qué bit indica un peek de
  bloque fallido.
- **D4.** Fault log, bytes 67–78: la tabla 6 (p77) dice `Status_mfr_specific`
  por canal; el ejemplo (p80) dice `Status_temperature`. Se confirmó en el PDF
  (imagen de p80). Hay que decidir cuál vale, o medir con un log real.
- **D5.** Errores tipográficos en el ejemplo de fault log (p80–p82): byte 104
  con hex `78` (es `0x68`); bytes 122 y 180 dicen `Status_temperature2` donde
  corresponde el canal 1; `Read_in` por `Read_iin`.
- **D6.** p76 nombra `Mfr_config_all_fast_fault_log`, que no existe en
  `MFR_CONFIG_ALL_LTC2975`: b[10] es "Reserved". El historial (Rev. A, p107)
  dice "Updated: b[10] to reserved status". El valor de fábrica `0x0F7B` tiene
  b[10] = 1. Es probable que b[10] haya sido ese bit; el datasheet ya no lo
  documenta.
- **D7.** p76: "With Mfr_config_fault_log_enable = 1" (el bit se llama
  `Mfr_config_all_fault_log_enable`). Tampoco queda claro si
  `MFR_FAULT_LOG_STORE` funciona con ese bit en 0.
- **D8.** `MFR_TEMP_1_GAIN`: la fórmula dice `Y · 2^14`, el ejemplo y el
  resumen dicen 2^−14 (PDF p55, confirmado en la imagen). Vale 2^−14.
- **D9.** `MFR_VOUT_PEAK` "reset to 0xF800 (0.0)" (p74): en L16 es 7,75 V.
  Confirmado en el PDF; ver sección 6.3.
- **D10.** Columna EEPROM = Y en registros de solo lectura: `MFR_SPECIAL_ID`,
  `MFR_SPECIAL_LOT`, `MFR_FAULT_LOG_STATUS`, `MFR_FAULT_LOG`. Probablemente
  quiere decir "el valor vive en EEPROM", no "lo guarda `STORE_USER_ALL`".
- **D11.** p51: el encabezado de la tabla de `MFR_IIN_CAL_GAIN_TC` dice
  "MFR_IOUT_CAL_GAIN_TC Data Contents". p46 (último párrafo de "Bulk
  Programming the User EEPROM Space"): "MFR_UNLOCK" por
  `MFR_EE_UNLOCK`. p62: "STATUS_VIN" por `STATUS_INPUT`.
- **D12.** Protección nivel 2: el texto dice que se puede cambiar "channel
  on/off state" (p32), pero la lista solo incluye `OPERATION`, no
  `ON_OFF_CONFIG`.
- **D13.** `t_TIMEOUT_BUS` y `t_MASS_WRITE`: la conversión a texto corrió las
  columnas (el `●` quedó en MIN) y parecía 25 ms mínimo. En el PDF: 25 ms
  **típico**, 35 ms máximo, sin mínimo; `t_MASS_WRITE` 440 ms típico, 4100 ms
  máximo (p9, p10, confirmados en imagen).
- **D14.** Tabla 2 (p22) dice "MFR_CONFIG" sin sufijo: no queda claro a qué
  comandos se refiere.
- **D15.** `MFR_COMMON` b[5:2] "always returns 1s"; el driver de Linux usa b5
  como "not pending" en otros chips de la familia, y solo cuando
  `needs_polling()` es verdadero (no lo es para el LTC2975 ni el LTC2972).
  Sin efecto en el LTC2975.
- **D16.** Tabla 6 (p78): "Fault_log [Position_last-170] 237". Del byte 79 al
  237 hay 159 bytes, así que el último es `Position_last-158` (sección 7).
- **D3 bis.** El datasheet del LTC2972 (p72-34) define los dos bits de
  `MFR_STATUS_PLUS` sin ambigüedad: b1 `poke_failed`, b0 `block_peek_failed`.
  Es probable que el LTC2975 sea igual (comparten el texto de Command Plus),
  pero es una deducción: el datasheet del LTC2975 no lo dice.

#### Discrepancias dentro del datasheet del LTC2972 (Rev. C)

Todas confirmadas en el PDF.

- **D72-1.** `ON_OFF_CONFIG` por defecto: `0x1E` en la tabla resumen (p72-25),
  `0x12` en la tabla de la sección (p72-36). Con `0x12` (`controlled_on` = 1,
  `use_pmbus` = 0, `use_control` = 0) el canal "never powers up" (p72-38):
  probablemente es una errata.
- **D72-2.** `IOUT_OC_WARN_LIMIT`: columna EEPROM vacía en las dos tablas
  (p72-26, p72-54); en el LTC2975 es Y. No especificado si se guarda.
- **D72-3.** `READ_IIN`, `READ_PIN`, `MFR_IIN_PEAK/MIN`, `MFR_PIN_PEAK/MIN`:
  paginado N en la tabla resumen (p72-27, p72-28), Y en la tabla de telemetría
  (p72-75). Argumentos para N: el LTC2975 tuvo la misma corrección en su
  Rev. A ("Updated READ_IIN, READ_PIN PAGED entries", p107) y quedó en N; el
  reset de `MFR_IIN_PEAK` es "when a CLEAR_FAULTS command to any page is
  executed" (p72-76); el fault log guarda un solo `Read_iin` (tabla 7, p72-82),
  y hay una sola entrada de corriente (I_IN_SNSP/M). Vía segura: ver P14.
- **D72-4.** `MFR_FIRST_FAULT`: `0xB5` en la tabla resumen (p72-27), `0xB6` en
  la tabla de la sección (p72-68), que es el código de `MFR_INFO` (las dos
  tablas lo ponen ahí, p72-27 y p72-88): `0xB6` pisaría un comando existente.
  Se toma `0xB5`.
- **D72-5.** `MFR_SPECIAL_LOT`: `0xC2` en el resumen (p72-28), `0xE8` en la
  tabla de identificación (p72-88), que es el código de `MFR_IIN_CAL_GAIN`
  (p72-29, p72-49): `0xE8` pisaría un comando existente. Se toma `0xC2`.
- **D72-6.** `MFR_DAC`: paginado Y en el resumen (p72-29), N en la tabla de la
  sección (p72-52). Tiene que ser paginado: hay un DAC por canal (el diagrama
  de bloques lo repite para PAGE 0 y PAGE 1, p72-18) y su uso depende de
  `MFR_CONFIG_LTC2972` b[5:4], que es paginado (p72-53). Se toma Y.
- **D72-7.** `MFR_RETRY_COUNT`: `0x07` en el resumen (p72-30), `0x00` (y
  "REF PAGE 52") en la tabla de la sección (p72-63). Es el conflicto más
  débil: no hay un argumento fuerte para ninguno de los dos. Se toma `0x07`
  del resumen, pero el driver no debería suponerlo: leerlo del chip.
**Contraste de D72-1 a D72-7 con el LTC2975.** El LTC2975 es de la misma
familia y su datasheet (Rev. D) no tiene ninguno de estos conflictos: sus dos
tablas coinciden en los siete puntos. En todos, lo que dice el LTC2975 es lo
mismo que la tabla resumen del LTC2972, o completa el dato que falta:

| Conflicto | Resumen del LTC2972 | Sección del LTC2972 | LTC2975 (sección 4) | A favor de |
|---|---|---|---|---|
| D72-1 `ON_OFF_CONFIG`, defecto | `0x1E` | `0x12` | `0x1E` | Resumen |
| D72-2 `IOUT_OC_WARN_LIMIT`, EEPROM | vacío | vacío | Y | Que sí se guarda |
| D72-3 `READ_IIN`, `READ_PIN` y picos, paginado | N | Y | N | Resumen |
| D72-4 `MFR_FIRST_FAULT`, código | `0xB5` | `0xB6` | No existe; `0xB6` es `MFR_INFO`, igual que en el LTC2972 | Resumen |
| D72-5 `MFR_SPECIAL_LOT`, código | `0xC2` | `0xE8` | `0xC2`; `0xE8` es `MFR_IIN_CAL_GAIN` | Resumen |
| D72-6 `MFR_DAC`, paginado | Y | N | Y | Resumen |
| D72-7 `MFR_RETRY_COUNT`, defecto | `0x07` | `0x00` | `0x07` | Resumen |

Es un indicio fuerte, no una prueba: los dos chips no son iguales en todo (el
valor de fábrica de `MFR_CONFIG_ALL`, por ejemplo, es distinto). Alcanza para
escribir el driver; los dos valores de fábrica el driver los lee del chip en
vez de suponerlos, y D72-2 se confirma midiendo en un LTC2972.

- **D72-8.** `MFR_COMMAND_PLUS`: "Allowed values are 0 through 3" para la
  página (p72-34), en un chip de 2 páginas.
- **D72-9.** `MFR_CONFIG_LTC2972` b3 "Reserved. Always set to 1" (p72-39), pero
  el defecto es `0x0080` (b3 = 0).
- **D72-10.** `STATUS_MFR_SPECIFIC` b1 habla de fallas de "V_OUT or I_OUT"
  (p72-72) y `MFR_STATUS_2` b1 se llama `vinen_drive` pero describe AUXFAULTB
  (p72-74). Errores de texto, sin efecto para el driver.
- **D72-11.** `USER_DATA_03/04`: "10 bytes (1 unpaged word plus 2 paged
  words)" (p72-89): son 3 palabras, 6 bytes.
- **D72-12.** Fault log: la tabla 6 repite "Fault_log [Position_last-170] 237"
  (p72-81); con 183 bytes (55 a 237) sería `Position_last-182`. El ejemplo
  (p72-84) tiene hex mal en los bytes 58 y 59 (`40`, `41` por `3A`, `3B`) y
  `Status_temperature2` en la posición 30, que es del canal 1.
- **D72-13.** p72-80 vuelve a nombrar `Mfr_config_all_fast_fault_log`, que no
  existe en `MFR_CONFIG_ALL_LTC2972` (b10 reservado).

### 10.2 Diferencias con `ideas.md` y `bus/pmbus/LEEME.md`

- **I1.** `MFR_SPECIAL_ID & 0xFFF0` = `0x0220`: el datasheet solo dice "Always
  returns 0x0226"; la máscara sale del driver de Linux. Para el LTC2972, el
  datasheet dice "Always returns 0x0310" (p72-88), que coincide con Linux.
- **I2.** "Si `pec_en` está en 1, el chip ignora las escrituras sin PEC": el
  datasheet no lo dice; dice "1: PEC is enabled". Puede ser cierto, pero es a
  medir. Lo que sí está confirmado es lo que `ideas.md` pedía verificar: con
  `pec_en` = 0, "PEC is accepted but not required".
- **I3.** "Un chip SMBus suelta el bus a los 25 a 35 ms": en el LTC2975 eso
  vale con `longer_pmbus_timeout` = 0. **El valor de fábrica es 1** (200 a
  280 ms). Además 25 ms es típico, no mínimo.
- **I4.** "Comandos de RAM (menos de 2 ms)" (`ideas.md`) y "menos de 0,5 ms"
  (`LEEME.md`): el datasheet da < 500 µs y < 50 µs **típicos**, sin máximo.
  `RESTORE_USER_ALL` (30 ms) y `MFR_FAULT_LOG_RESTORE` (2 ms) no son de EEPROM
  en el sentido de escritura, pero tardan más que 2 ms.
- **I5.** "`CLEAR_FAULTS`, un reset y el encendido de un canal borran
  `MFR_*_PEAK` y `MFR_*_MIN`": correcto, con un matiz: los de entrada (VIN,
  IIN, PIN) se borran con `CLEAR_FAULTS` a **cualquier** página y con el
  encendido de **cualquier** canal; los del canal, solo con los de ese canal.
- **I6.** "Mientras está ocupado da NACK a todo menos `MFR_COMMON`": correcto;
  el NACK es en el byte de comando (la dirección se reconoce), y además deja
  la falla BUSY en `STATUS_BYTE`/`STATUS_WORD` y baja `ALERTB`. Un driver que
  "prueba y reintenta" en vez de esperar el bit deja marcas en el chip.
- **I7.** "Leer `MFR_FAULT_LOG` (255 bytes) puede pasar el timeout de SMBus":
  correcto para el timeout corto; el datasheet ofrece dos salidas (timeout
  largo, o leerlo por Command Plus con lecturas de palabra), y esta última
  además evita el block read que ningún adaptador hace.
- **I8.** `PENDIENTES.md`: "`USER_DATA_04` es un registro de borrador sin efecto
  eléctrico (confirmarlo)": **confirmado**. "USER_DATA_03 and USER_DATA_04 are
  available for user scratchpad use" (p84). `USER_DATA_04` es no paginado (la
  prueba no necesita `PAGE`); `USER_DATA_03` es paginado. Se guarda en EEPROM
  solo si después alguien manda `STORE_USER_ALL`.
- **I9.** Las direcciones de la placa de referencia y la de alternativa (`0x5E`) son todas
  válidas; `MFR_PADS` las distingue (sección 1).
- **I10.** `ideas.md` §5 recomienda escanear con lecturas de un byte, como
  `i2cdetect -r`. En el LTC2975 eso es justamente el ejemplo de comando mal
  formado de `Status_cml_pmbus_fault`: "An address byte with read =1 received
  immediately after a START" (p68), y toda falla baja `ALERTB` (p60). El
  escaneo deja una falla CML y `ALERTB` bajo en cada LTC2975 hasta un
  `CLEAR_FAULTS`. No hay un método de escaneo sin efecto documentado en el
  datasheet: si se escanea, hay que saber que deja esa marca (y que el
  programa de prueba `pmbus_check` puede encontrar `STATUS_CML` ya marcado
  por un `i2c_check` anterior, cosa que `LEEME.md` ya prevé como
  `INCONCLUSIVE`).
- **I11.** `ideas.md` §5: "Esperar el bit 'not busy' antes de cada escritura".
  No alcanza por sí sola: el chip se pone ocupado por su cuenta ("Internal
  Fault Log 20ms", tabla 1, p22, cuando un canal se apaga por falla con
  `fault_log_enable` = 1, p76), así que entre la lectura de `MFR_COMMON` y la
  escritura puede llegar un NACK igual. El driver tiene que tratar un NACK
  después de un `MFR_COMMON` "libre" releyendo `MFR_COMMON` (y, si ahora dice
  ocupado, esperar y reintentar o dar `-EBUSY`), no como chip ausente. Vale
  también para `init` (sección 1). *Recomendación*, no texto del datasheet.
- **I12.** `bus/pmbus/include/pmbus.h` ("A chip that requires PEC (LTC2975
  pec_en = 1) ignores, without an error, a PAGE write without PEC") y
  `bus/pmbus/LEEME.md` (sección "Página", "Cuidado con `PAGE` sin PEC") lo
  afirman como hecho. El datasheet no lo dice: solo "1: PEC is enabled"
  (p45). Hay que medirlo (M7) o citarlo de la especificación PMBus. La
  decisión de usar PEC siempre no cambia, pero el comentario del header y el
  `LEEME.md` deberían decir de dónde sale.

### 10.3 Preguntas para el dueño

- **P1. Dirección del LTC2975 C**: ¿`0x62` (ASEL1 = H, ASEL0 = L) o `0x5E`
  (ASEL1 = L, ASEL0 = H)? Se puede resolver leyendo `MFR_PADS` b[9:6] y
  `MFR_I2C_BASE_ADDRESS` del chip que responda, sin escribir nada. ¿Lo
  agregamos al programa de prueba?
- **P2. `VOUT_MAX` = ×1,8 del nominal**, por encima de la falla OV (×1,40):
  ¿es intencional? Con eso se puede comandar una tensión que dispara OV. ¿Se
  deja como está o se baja por debajo de la OV?
  **Resuelta el 2026-11-30**: el ejemplo usa ×1,40, igual a la falla OV.
- **P3. `VIN_ON` 3,1 V / `VIN_OFF` 2,9 V**: ¿a qué está conectado VIN_SNS en la
  placa, y cómo se alimentan los LTC2975 (V_PWR de 4,5 a 15 V, o V_DD33 a
  3,3 V)? El datasheet especifica la exactitud de esos umbrales solo desde
  4,5 V, e `READ_IIN`/`READ_PIN`/`MFR_EIN` no son válidos debajo de 4,5 V.
- **P4. UT −40 °C**: ¿es `UT_FAULT_LIMIT`, `UT_WARN_LIMIT` o los dos? ¿Qué
  valor lleva el otro?
- **P5. Identificación**: ¿`init` acepta `MFR_SPECIAL_ID & 0xFFF0 == 0x0220`
  (criterio de Linux, tolera otras revisiones) o exige `0x0226` (lo único que
  dice el datasheet)? Propuesta: máscara `0xFFF0` y guardar el valor completo
  en la instancia.
- **P6. PEC con `pec_en` = 1**: el datasheet no dice qué hace el chip con una
  escritura sin PEC ni con una lectura en la que el maestro no lee el PEC. Como
  el driver usa PEC siempre, no cambia el diseño; ¿alcanza con medirlo una
  vez?
- **P7. `init` y el chip ocupado**: si `MFR_COMMON` dice ocupado, ¿`init` da
  `-EBUSY` y no sigue (para no dejar una falla BUSY ni bajar `ALERTB`), o
  espera con `poll_byte`? Aun leyendo `MFR_COMMON` primero, `init` no puede
  garantizar que no deja una falla BUSY (I11): ¿aceptamos la regla de releer
  `MFR_COMMON` ante un NACK y no dar `-ENODEV` en ese caso?
- **P8. Fault log**: ¿el firmware lo usa? ¿Está `fault_log_enable` en 1 en las
  EEPROM de la placa de referencia? Si el driver lo lee, ¿por block read (necesita
  `longer_pmbus_timeout` = 1) o por Command Plus (lecturas de palabra, no
  necesita block read)? Ojo: no está especificado que la lectura por Command
  Plus borre `Mfr_fault_log_status_ram` (p76 dice que solo lo borra un
  `MFR_FAULT_LOG` completo), y sin eso no se puede mandar
  `MFR_FAULT_LOG_CLEAR`; además, con protección nivel 1 `MFR_COMMAND_PLUS` no
  se puede escribir (p32). Ver M14.
- **P9. Comandos peligrosos en la capa de registros**: ¿`write_reg` deja
  escribir `MFR_EE_*`, `MFR_I2C_BASE_ADDRESS`, `MFR_COMMAND_PLUS`/
  `MFR_DATA_PLUS` (poke) y `RESTORE_USER_ALL`, o se excluyen de la tabla?
  Propuesta: excluirlos o marcarlos `REG_DANGER`.
- **P10. `STORE_USER_ALL`**: ¿el firmware escribe la configuración en RAM en
  cada arranque o la guarda en EEPROM? Si el driver ofrece guardar, ¿con qué
  confirmación? (10 000 ciclos de escritura, y no con T_J > 85 °C.)
- **P11. `CLEAR_FAULTS` y la historia de picos**: como un `CLEAR_FAULTS` a
  cualquier página borra los picos de VIN/IIN/PIN de todo el chip, ¿la
  historia en la instancia tiene que leer todos los picos del chip antes de
  cada `CLEAR_FAULTS`?
- **P12. LTC2972**: cerrada. El datasheet oficial (Rev. C) ya está en el
  repositorio de datasheets y la sección 11 sale de él.
- **P13. LTC2972 en la placa de referencia**: ¿hay algún LTC2972 en la placa o en otra
  placa que vaya a usar el driver? Si no lo hay, ¿el driver lo soporta igual
  (tabla por modelo) aunque no se pueda probar en hardware?
- **P14. Conflictos del datasheet del LTC2972** (D72-1 a D72-7): para los
  valores de fábrica en conflicto (`ON_OFF_CONFIG`, `MFR_RETRY_COUNT`) y el
  paginado en conflicto (`READ_IIN`/`READ_PIN` y sus picos, `MFR_DAC`), ¿se
  toma la tabla resumen (como hace este documento) y se mide en un chip?
  *Recomendación* para `READ_IIN`, `READ_PIN` y `0xC4`–`0xC7` en el LTC2972:
  que el driver los lea **escribiendo `PAGE` = 0**. Es correcto con las dos
  interpretaciones: si no son paginados, `PAGE` no importa; si lo son, la
  página 0 es válida. Leerlos como no paginados con el `PAGE` que haya quedado
  sería peor: si quedó en `0xFF` y el comando resultara paginado, daría datos
  impredecibles y una falla CML (p72-31). El costo es una escritura de `PAGE`
  más por lectura.
- **P15. `0xB5`**: es `MFR_LTC_RESERVED_1` (R/W) en el LTC2975 y
  `MFR_FIRST_FAULT` (solo lectura) en el LTC2972. ¿El descriptor de la capa de
  registros lo deja fuera en el LTC2975 (es reservado) para que una misma
  herramienta no escriba en `0xB5` creyendo que es el otro?

### 10.4 Qué conviene medir en la placa

Todo con lecturas, salvo donde se dice. Con el firmware detenido.

- **M1.** `MFR_SPECIAL_ID` completo de cada chip (¿`0x0226`?), `CAPABILITY`,
  `PMBUS_REVISION`, `MFR_INFO` (bit de ECC).
- **M2.** `MFR_VOUT_PEAK` y `MFR_VOUT_MIN` justo después de un reinicio o un
  `CLEAR_FAULTS` (este último requiere una escritura, con acuerdo): ¿`0xF800`?
  ¿`0xFFFF`? Y `MFR_IOUT_PEAK` (`0x7C00`?).
- **M3.** `MFR_CONFIG_ALL_LTC2975` de cada chip: `pec_en`,
  `longer_pmbus_timeout`, `pwrgd_off_uses_uv`, `fault_log_enable`.
- **M4.** `MFR_PADS` y `MFR_I2C_BASE_ADDRESS`: dirección real del chip C, y el
  nivel de los pines CONTROL, FAULTB y WP (`MFR_COMMON` b0).
- **M5.** `WRITE_PROTECT` y el pin WP: si la placa tiene protección, las
  escrituras del driver no van a hacer nada.
- **M6.** Block read de `MFR_EIN` con `max` exacto y con `max` de más:
  `STATUS_CML` antes y después (ya previsto en `pmbus_check -m`).
- **M7.** Con `pec_en` = 0: lectura sin PEC y con PEC (ya previsto). Si
  alguna vez se pone `pec_en` = 1 (escritura de configuración, con acuerdo):
  escritura sin PEC, ¿se ignora? ¿marca `STATUS_CML`?
- **M8.** Cuánto tarda en volver `MFR_COMMON` b6 a 1 después de
  `IOUT_CAL_GAIN` y de `VOUT_OV_FAULT_LIMIT` (cuando se escriban): cantidad de
  lecturas de `poll_byte`.
- **M9.** `MFR_FAULT_LOG_STATUS` de cada chip (¿hay logs guardados?).
- **M10.** Primera escritura sobre `USER_DATA_04` (no paginado, borrador):
  escribir, leer de vuelta, restaurar el valor original, y mirar `STATUS_CML`.
- **M11.** `STATUS_CML` después de leer un código no implementado (por ejemplo
  `0x04`): ¿marca `cmd_fault`?
- **M12.** `ON_OFF_CONFIG`, `OPERATION`, `MFR_CONFIG_LTC2975` y los límites de
  cada canal, para comparar con la configuración del firmware.
- **M13.** Duración real de la lectura de `MFR_FAULT_LOG` a la frecuencia del
  bus, si se decide leerlo.
- **M14.** Si se decide usar el fault log (con acuerdo: `MFR_FAULT_LOG_RESTORE`
  no escribe EEPROM, pero traba la RAM): después de `MFR_FAULT_LOG_RESTORE`,
  leer el log entero por Command Plus (`MFR_COMMAND_PLUS` = `0x00EE`, que es
  una escritura) y ver si `MFR_FAULT_LOG_STATUS` b1 vuelve a 0. Si no vuelve,
  la vía Command Plus no reemplaza al block read.
- **M15.** `STATUS_CML` y `MFR_COMMON` b7 (`ALERTB`) antes y después de un
  escaneo con `i2cdetect -r` o de `i2c_check` (I10): ¿marca
  `Status_cml_pmbus_fault`?
- **M16.** Solo si hay un LTC2972: `MFR_SPECIAL_ID`, `ON_OFF_CONFIG`,
  `MFR_RETRY_COUNT`, `MFR_CONFIG_LTC2972` (¿b3 en 1?), y si `READ_IIN` y
  `MFR_DAC` dan lo mismo con `PAGE` 0 y 1 (D72-1, D72-3, D72-6, D72-7, D72-9).

---

## 11. LTC2972: diferencias con el LTC2975

### Fuente

- Datasheet oficial del LTC2972 **Rev. C (04/21)**, `~/Documents/datasheets/ltc2972.pdf`
  (112 páginas), y su conversión `~/Documents/datasheets/output/ltc2972/ltc2972.llm.md`.
  Se leyó la conversión entera y se confirmó en el PDF todo lo dudoso. Las
  referencias de esta sección con `p72-NN` son páginas del PDF del LTC2972 (coinciden
  con el número impreso); las `pNN` sin prefijo siguen siendo del LTC2975.
- Lo que sale del driver de Linux (`ltc2978.c`) queda marcado **[Linux]**.
- La comparación de las tablas resumen se hizo con un script sobre las dos
  conversiones (nombre, tipo, paginado, formato, unidad, EEPROM, valor por
  defecto) y después a ojo contra los dos PDF.

### 11.1 Identificación

| Tema | LTC2975 | LTC2972 | Ref. LTC2972 |
|---|---|---|---|
| `MFR_SPECIAL_ID` | `0x0226` | **`0x0310`**: "Always returns 0x0310"; la tabla resumen dice "784; 0x0310" | p72-88, p72-29 |
| `MFR_SPECIAL_ID & 0xFFF0` | `0x0220` | `0x0310` (coincide con `LTC2972_ID 0x0310` [Linux]) | — |
| Canales / páginas | 4 | **2**: "The LTC2972 has two pages" | p72-31 |
| Valores válidos de `PAGE` | `0x00`–`0x03`, `0xFF` | **`0x00`, `0x01`**, `0xFF`; el resto reservado | p72-31 |
| `PAGE` = `0xFF` | `CLEAR_FAULTS`, `OPERATION`, `ON_OFF_CONFIG` | Igual | p72-31 |
| `MFR_PAGE_FF_MASK` | 4 bits, defecto `0x0F` | 2 bits (b1, b0; b[7:2] reservados), **defecto `0x03`** | p72-33 |
| Dirección | Base + N, N = 0 a 8, ASEL1/ASEL0 ternarios, base de fábrica `0x5C` | **Igual** (misma tabla 3: `0x5C`–`0x64`) | p72-21, p72-23 |
| Global / ARA | `0x5B` / `0x0C` | **Igual**: "always responds to its global address and the SMBus Alert Response address" | p72-21, p72-23 |
| `CAPABILITY`, `PMBUS_REVISION`, `VOUT_MODE` | `0xB0`, `0x11`, `0x13` | Igual | p72-88, p72-52 |
| Pin VDDIO | No existe | Fija el umbral de las entradas digitales (SDA, SCL, ALERTB, PWRGD, FAULTB, CONTROL, PG, WDI/RESETB, WP) en ≈ 45 % de VDDIO (1,62 a 3,6 V): bus de 1,8 a 3,3 V. Especificado: V_IH ≥ 0,7·VDDIO, V_IL ≤ 0,3·VDDIO | p72-5, p72-8, p72-20 |

Consecuencia para `init`: los dos chips se distinguen sin ambigüedad con
`MFR_SPECIAL_ID & 0xFFF0` (`0x0220` o `0x0310`), con la misma secuencia de
lecturas seguras de la sección 1 (todas existen y son no paginadas en los
dos). `MFR_PADS` también sirve en el LTC2972 para ASEL (b[9:6], p72-72).

### 11.2 Comandos: cuántos y cuáles difieren

- El LTC2972 tiene **131 comandos** en la tabla resumen (p72-25 a p72-30);
  el LTC2975, 130.
Por **código**, que es como se va a indexar la tabla:

- Códigos presentes en los dos: **126**. Códigos solo en el LTC2972: **5**
  (`0x39` `IOUT_CAL_OFFSET`, `0xB7` `MFR_STATUS_2`, `0xCB` `MFR_PG_CONFIG`,
  `0xCD` `MFR_DAC_STARTUP`, `0xCE` `MFR_PG_GPO`). 126 + 5 = 131. Códigos solo
  en el LTC2975: **4** (`0x46`, `0x47`, `0x4B`, `0x4C`: falla rápida de
  corriente y sus respuestas). 126 + 4 = 130.
- De los 126 comunes, **1 código tiene un comando distinto en cada chip**:
  `0xB5` (`MFR_LTC_RESERVED_1`, R/W, en el LTC2975; `MFR_FIRST_FAULT`, solo
  lectura, en el LTC2972).
- **115 códigos coinciden exactamente** en nombre, tipo, paginado, formato,
  unidad, EEPROM y valor por defecto de la tabla resumen. Uno de ellos,
  `0xFA` (`MFR_IOUT_SENSE_VOLTAGE`), coincide en esas columnas pero cambia la
  escala en la descripción (11.5). Los **11 códigos que difieren** en esas
  columnas son `0x4A`, `0xB5`, `0xC8`, `0xC9`, `0xCA`, `0xD0`, `0xD1`, `0xD9`,
  `0xDA`, `0xE4` y `0xE7`. Ojo: "coincide en la tabla resumen" no quiere decir
  "se comporta igual"; las diferencias de bits y de límites internos están en
  11.3 y 11.5. **El LTC2972 no tiene supervisión rápida de
  corriente**: solo el aviso `IOUT_OC_WARN_LIMIT`, medido por ADC (p72-54).

#### Comandos nuevos del LTC2972 (mismas columnas que la sección 4)

| Código | Nombre | Trans. | B | Pág. | Formato | Unidad | Defecto | EE | Efectos | Ref |
|---|---|---|---|---|---|---|---|---|---|---|
| `0x39` | IOUT_CAL_OFFSET | R/W word | 2 | Y | L11 | A | 0 `0x8000` | Y | Se suma a `READ_IOUT` (p72-54); como el aviso OC lo mide el ADC (p72-54), cambia también cuándo salta el aviso y baja ALERTB (*deducción*) | 72-25/72-54 |
| `0xB5` | MFR_FIRST_FAULT | R word | 2 | N | Reg | — | NA | N | RO; se borra con `CLEAR_FAULTS` o con un ciclo off→on de un canal (p72-74); va al fault log | 72-27/72-74 |
| `0xB7` | MFR_STATUS_2 | R word | 2 | Y | Reg | — | NA | N | RO; bits pegajosos hasta `CLEAR_FAULTS` o encendido del canal (p72-74) | 72-27/72-74 |
| `0xCB` | MFR_PG_CONFIG | R/W word | 2 | Y | Reg | — | `0xC046` | Y | SAL (pin PGn: qué fallas lo bajan, deglitch, modo GPO); **bloqueado con protección nivel 1 y nivel 2** (p72-60) | 72-28/72-60 |
| `0xCD` | MFR_DAC_STARTUP | R/W word | 2 | Y | Reg | código (*la unidad no la da el datasheet*) | `0x0000` | Y | SAL: código con que se conecta el DAC al encender con `dac_mode` = `10` (p72-53) | 72-28/72-53 (det. 72-54) |
| `0xCE` | MFR_PG_GPO | R/W byte | 1 | Y | Reg | — | `0x00` | Y | SAL: fuerza el pin PGn si `Mfr_pg_operation` = `00`; escribible con nivel 2, bloqueado con nivel 1 (p72-62) | 72-28/72-62 |

#### Comandos presentes en los dos con algo distinto

| Código | Comando | LTC2975 | LTC2972 | Ref. LTC2972 |
|---|---|---|---|---|
| `0x02` | ON_OFF_CONFIG | `0x1E` | Resumen: `0x1E`; **tabla de la sección: `0x12`** (D72-1) | p72-25, p72-36 |
| `0x4A` | IOUT_OC_WARN_LIMIT | EEPROM = Y | **EEPROM vacío** en las dos tablas del LTC2972 (D72-2) | p72-26, p72-54 |
| `0x4A` | IOUT_OC_WARN_LIMIT | Aviso junto a la falla OC rápida | Única protección de corriente; la mide el ADC (p72-54) | p72-54 |
| `0x89`, `0x97`, `0xC4`–`0xC7` | READ_IIN, READ_PIN, MFR_IIN_PEAK/MIN, MFR_PIN_PEAK/MIN | Paginado N | Resumen: N; **tabla de telemetría: Y** (D72-3) | p72-27, p72-28, p72-75 |
| `0xB5` | — | `MFR_LTC_RESERVED_1`, R/W word, paginado, EEPROM | `MFR_FIRST_FAULT`, R word, no paginado. La tabla de p72-68 lo pone en `0xB6` (D72-4) | p72-27, p72-68 |
| `0xC2` | MFR_SPECIAL_LOT | `0xC2` | Resumen `0xC2`; la tabla de p72-88 dice **`0xE8`** (D72-5) | p72-28, p72-88 |
| `0xC8`–`0xCA` | MFR_COMMAND_PLUS, MFR_DATA_PLUS0/1 | Defecto no especificado | Resumen: `0x0000`; tabla de la sección: vacío | p72-28, p72-31 |
| `0xD0` | MFR_CONFIG_LTC2972 | `MFR_CONFIG_LTC2975` | Otro nombre, mismo defecto `0x0080`, **otros bits** (11.3) | p72-38 |
| `0xD1` | MFR_CONFIG_ALL_LTC2972 | `0x0F7B` | **`0x007B`**, otros bits (11.3) | p72-28, p72-44 |
| `0xD9`, `0xDA` | MFR_CONFIG2/3_LTC2972 | AUXFAULTB ante OV/OC; ante UC + tracking | Solo OV (CONFIG2) y **UV** (CONFIG3), 2 bits (11.3) | p72-41 |
| `0xE0` | MFR_DAC | Paginado Y | Resumen: Y; **tabla de la sección: N** (D72-6); defecto NA / `0x0000` como en el LTC2975 | p72-29, p72-52 |
| `0xE4` | MFR_PAGE_FF_MASK | `0x0F` | `0x03` | p72-29 |
| `0xE7` | MFR_SPECIAL_ID | `0x0226` | `0x0310` | p72-29 |
| `0xF7` | MFR_RETRY_COUNT | `0x07` | Resumen: `0x07`; **tabla de la sección: `0x00`** (y "REF PAGE 52") (D72-7) | p72-30, p72-63 |
| `0xFA` | MFR_IOUT_SENSE_VOLTAGE | LSB 3,05 µV | LSB **3,05 µV o 91,5 µV** según `Mfr_config_imon_sel` del canal (p72-78) | p72-30, p72-78 |

Diferencias de comportamiento en comandos que la tabla resumen da como
iguales:

| Comando | LTC2975 | LTC2972 | Ref. LTC2972 |
|---|---|---|---|
| `TON_DELAY`, `TOFF_DELAY` | Límite interno 655 ms, paso 10 µs | **13,1 s**; paso 10 µs debajo de 655 ms, 200 µs arriba | p72-58 |
| `TON_RISE`, `TON_MAX_FAULT_LIMIT` | 655 ms, 10 µs | Igual | p72-58 |
| `IOUT_CAL_GAIN` / `READ_IOUT` | `READ_IOUT` = V / (gain · T_CORR) | Ídem **+ `IOUT_CAL_OFFSET`** | p72-54 |
| `WRITE_PROTECT` nivel 1 | `WRITE_PROTECT`, `PAGE`, `MFR_EE_UNLOCK`, `STORE_USER_ALL` | Lo mismo **más `MFR_COMMAND_PLUS`** | p72-32 |
| `WRITE_PROTECT` nivel 2 (y pin WP) | ... `OPERATION`, `MFR_COMMAND_PLUS`, `MFR_PAGE_FF_MASK`, `MFR_CLEAR_ENERGY`, `CLEAR_FAULTS` | Lo mismo **más `MFR_PG_GPO`** | p72-32 |
| `MFR_EE_DATA` (escritura) | 0,17 ms típ. por palabra | **0,51 ms típ.** por palabra | p72-48 |
| `MFR_DAC` tras reset/`RESTORE_USER_ALL` con `dac_mode` = `10` | `MFR_DAC` indefinido | Se usa `MFR_DAC_STARTUP` | p72-39, p72-53 |
| Tracking | `Mfr_track_en_chann` en `MFR_CONFIG3` (no paginado); ignora UV y UC en `TOFF_DELAY` | `Mfr_config_track_en` en `MFR_CONFIG_LTC2972` b15 (paginado); ignora UV en `TOFF_DELAY` | p72-39, p72-43 |
| `USER_DATA_03/04` | "1 unpaged word plus 4 paged words" | "1 unpaged word plus 2 paged words" (y dice "10 bytes", D72-11) | p72-89 |

### 11.3 Registros de bits

Solo se listan los registros que cambian. **Iguales en los dos** (bits,
nombres y significados): `OPERATION`, `ON_OFF_CONFIG` (salvo el defecto, D72-1),
`MFR_I2C_BASE_ADDRESS`, `MFR_COMMAND_PLUS` (el texto del LTC2972 también dice
"Allowed values are 0 through 3" para la página, D72-8), `MFR_EIN_CONFIG`,
`MFR_DAC`, `VOUT_OV/UV_FAULT_RESPONSE`, `OT/UT/VIN_OV/VIN_UV_FAULT_RESPONSE`,
`TON_MAX_FAULT_RESPONSE`, `MFR_RETRY_COUNT`, `MFR_FAULTBn_PROPAGATE`,
`STATUS_VOUT`, `STATUS_INPUT`, `STATUS_TEMPERATURE`, `STATUS_CML`,
`MFR_COMMON`, `MFR_FAULT_LOG_STATUS`, `CAPABILITY`,
`PMBUS_REVISION`, `MFR_INFO`, `MFR_EE_UNLOCK`, `MFR_EE_ERASE`.

**`PAGE`** (p72-31): solo `0x00`, `0x01` y `0xFF` son válidos.

**`MFR_PAGE_FF_MASK`** (p72-33): b[7:2] reservados, b1 canal 1, b0 canal 0.
Defecto `0x03`.

**`MFR_CONFIG_LTC2972`** (`0xD0`, paginado, p72-39–p72-40). Defecto `0x0080`:

| Bit | LTC2975 | LTC2972 | Def. LTC2972 |
|---|---|---|---|
| b15 | Reservado | **`Mfr_config_track_en`**: 1 = canal esclavo de tracking; deshabilita UV en `TOFF_DELAY` | 0 |
| b14 | `Mfr_config_cascade_on` | Igual | 0 |
| b[13:12] | `controln_sel`: CONTROL0–3 | `00` CONTROL0, `01` CONTROL1, **`10` y `11` reservados** | `00` |
| b11 | `fast_servo_off` | Igual | 0 |
| b10 | `supervisor_resolution` | Igual | 0 |
| b9 | Reservado | Reservado | 0 |
| b8 | Reservado | **`Mfr_config_imon_sel`**: 0 = sensado DCR (±170 mV); 1 = IMON con buffer (−0,1 a 6,0 V) | 0 |
| b7 | `servo_continuous` | Igual | 1 |
| b6 | `servo_on_warn` | Igual | 0 |
| b[5:4] | `dac_mode` (con `10` tras reset: `MFR_DAC` indefinido) | Igual, pero con `10` tras reset o `RESTORE_USER_ALL` usa `MFR_DAC_STARTUP` | `00` |
| b3 | `Mfr_config_vo_en_wpu_en` (pull-up débil de VOUT_EN) | **Reservado, "Always set to 1"** (D72-9: el defecto `0x0080` lo tiene en 0) | ? |
| b2 | `vo_en_wpd_en` | Igual (el texto ya no dice "charge-pumped") | 0 |
| b1 | `dac_gain` | Igual | 0 |
| b0 | `dac_pol` | Igual | 0 |

**`MFR_CONFIG_ALL_LTC2972`** (`0xD1`, no paginado, p72-44). Defecto `0x007B`:

| Bit | LTC2975 | LTC2972 | Def. LTC2975 → LTC2972 |
|---|---|---|---|
| b[15:13] | Reservado | Reservado | 0 → 0 |
| b12 | Reservado | **`Mfr_config_all_en_short_cycle_fault`**: 1 = un ON antes de terminar el OFF anterior es falla (`Mfr_status_2_shortcycle_fault`) | 0 → 0 |
| b11 | `pwrgd_off_uses_uv` | Igual | **1 → 0** (el LTC2972 usa `POWER_GOOD_OFF` de fábrica) |
| b10 | Reservado, "Don't care" | Igual | 1 → 0 |
| b9 | `control3_pol` | **Reservado** ("Always returns 0") | 1 → 0 |
| b8 | `control2_pol` | **Reservado** ("Always returns 0") | 1 → 0 |
| b7 | `fault_log_enable` | Igual | 0 → 0 |
| b6 | `vin_on_clr_faults_en` | Igual | 1 → 1 |
| b5 | `control1_pol` | Igual | 1 → 1 |
| b4 | `control0_pol` | Igual | 1 → 1 |
| b3 | `vin_share_enable` | Igual | 1 → 1 |
| b2 | `pec_en` ("0: PEC is accepted but not required") | Igual (p72-44) | 0 → 0 |
| b1 | `longer_pmbus_timeout` | Igual | **1 → 1** (también el timeout largo de fábrica) |
| b0 | `auxfaultb_wpu_dis` | **Reservado, "Always set to 1"** (no hay pull-up en AUXFAULTB) | 1 → 1 |

**`MFR_CONFIG2_LTC2972`** (`0xD9`, p72-41): b1/b0 =
`Mfr_auxfaultb_ov_fault_response_chan1/0` (OV de VOUT). No tiene los bits de
OC (b[7:4] del LTC2975). b[7:2]: no documentados (no especificado). Defecto `0x00`.

**`MFR_CONFIG3_LTC2972`** (`0xDA`, p72-41): b1/b0 =
`Mfr_auxfaultb_uv_fault_response_chan1/0`: **UV de VOUT**, no UC. No tiene
`Mfr_track_en` (pasó a `MFR_CONFIG_LTC2972` b15). b[7:2]: no documentados.
Defecto `0x00`.

**`MFR_PWRGD_EN`** (`0xD4`, p72-62): b8 `wdog` igual; b[7:2] reservados; b1/b0
canales 1 y 0.

**`MFR_FAULTB0/1_RESPONSE`** (p72-68): b[7:2] reservados; b1/b0 canales 1 y 0.

**`MFR_PADS`** (`0xE5`, p72-72–p72-73):

| Bits | LTC2975 | LTC2972 |
|---|---|---|
| b[15:12] | pwrgd, alertb, faultb drive | Igual |
| b[11:10] | Reservado (`00`) | **`Mfr_pads_pg_drive[1:0]`**: b11 = PG1, b10 = PG0; 0 = este chip lo baja |
| b[9:6] | asel1, asel0 | Igual |
| b5, b4 | control1, control0 | Igual |
| b[3:2] | faultb (nivel) | Igual |
| b1 | control2 | **`Mfr_pads_pg1`** (nivel de PG1) |
| b0 | control3 | **`Mfr_pads_pg0`** (nivel de PG0) |

**`STATUS_BYTE` / `STATUS_WORD`** (p72-69): b4 `iout_oc` "Not supported.
Always returns 0"; b14 `Status_word_iout` es "An output current **warning**
has occurred". El resto igual.

**`STATUS_IOUT`** (p72-70): solo b5 `Status_iout_oc_warn`. b7 (`oc_fault`) y
b4 (`uc_fault`) "Not supported. Always returns 0".

**`STATUS_MFR_SPECIFIC`** (p72-72): mismos bits; b1 sigue diciendo "V_OUT or
I_OUT fault" aunque AUXFAULTB solo responde a OV/UV (D72-10).

**`MFR_STATUS_PLUS0/1`** (solo por peek, p72-34): en el LTC2972 los dos bits
están bien definidos: b1 `Mfr_status_plus_poke_failed` (poke no habilitado;
a diferencia del LTC2975, no incluye "or an illegal Mfr_command_plus_page
value was used", p34 contra p72-34),
b0 **`Mfr_status_plus_block_peek_failed`**: "Last block peek was aborted due
to an intervening fault log EEPROM write, MFR_FAULT_LOG_STORE command, or
standard PMBus block read of MFR_FAULT_LOG". Ver D3 (LTC2975).

**Registros nuevos:**

`MFR_PG_CONFIG` (`0xCB`, paginado, p72-60–p72-61). Defecto `0xC046`:

| Bit | Nombre | Significado | Def. |
|---|---|---|---|
| b15 | `Mfr_pg_fault_sel_vout_ov` | 1: OV de VOUT al pin PG (con deglitch extra). Solo con `pg_operation` = `10`/`11` | 1 |
| b14 | `Mfr_pg_fault_sel_vout_uv` | 1: UV de VOUT al pin PG (ídem) | 1 |
| b13 | `Mfr_pg_fault_sel_iout_oc` | No soportado | 0 |
| b12 | `Mfr_pg_fault_sel_iout_uc` | No soportado | 0 |
| b11 | `Mfr_pg_fault_sel_temp_ot` | 1: OT al pin PG | 0 |
| b10 | `Mfr_pg_fault_sel_temp_ut` | 1: UT al pin PG | 0 |
| b9 | `Mfr_pg_fault_sel_vin_ov` | 1: OV de VIN al pin PG | 0 |
| b8 | `Mfr_pg_fault_sel_vin_uv` | 1: UV de VIN al pin PG | 0 |
| b7 | `Mfr_pg_fault_sel_ton_max` | 1: falla TON_MAX al pin PG | 0 |
| b6 | `Mfr_pg_fault_sel_vout_en` | 1: VOUT_EN invertido al pin PG. A diferencia de los otros bits, no dice "Only applies if Mfr_pg_operation=10b or 11b". Propagar VOUT_EN anula el deglitch de OV/UV: "Any programmed deglitching ... will be effectively disabled if the VOUT_EN signal is also propagated" (p72-60) | 1 |
| b5 | Reservado | 0 | 0 |
| b[4:2] | `Mfr_pg_ov_uv_deglitch` | `000` ninguno, `001` 200 µs, `010` 1 ms, `011` 5 ms, `100` 10 ms, `101` 20 ms, `110` 50 ms, `111` 100 ms | `001` |
| b[1:0] | `Mfr_pg_operation` | `11` fallas en Hi-Z activo; `10` fallas activo bajo; `01` reservado; `00` el pin sigue a `Mfr_pg_gpo_force` | `10` |

Durante power-on reset, reset por WDI o `RESTORE_USER_ALL`, los PG quedan bajos
hasta terminar la carga de la EEPROM (p72-60).

`MFR_PG_GPO` (`0xCE`, paginado, p72-62). Defecto `0x00`: b[7:1] reservados;
b0 `Mfr_pg_gpo_force`: 1 = PG en Hi-Z, 0 = PG bajo. Solo actúa con
`Mfr_pg_operation` = `00`.

`MFR_DAC_STARTUP` (`0xCD`, paginado, p72-53): b[15:10] reservados (0), b[9:0]
`Mfr_dac_startup_val`. Defecto `0x0000`.

`MFR_STATUS_2` (`0xB7`, paginado, p72-74):

| Bit | Nombre | Significado | Pegajoso | ALERTB | Canal |
|---|---|---|---|---|---|
| b[15:3] | Reservado | 0 | | | |
| b2 | `Mfr_status_2_shortcycle_fault` | El canal recibió ON antes de terminar de secuenciar el OFF | Sí | Sí | página |
| b1 | `Mfr_status_2_vinen_drive` | "AUXFAULTB pad is being driven low by this chip" (D72-10) | No | No | todos |
| b0 | `Mfr_status_2_vin_caused_off` | El canal se apagó porque VIN_SNS bajó de `VIN_OFF` | Sí | No | página |

`MFR_FIRST_FAULT` (`0xB5`, no paginado, p72-74). Se borra a `0x0000` con
`CLEAR_FAULTS` o con un off→on de un canal; se captura aunque el fault log esté
deshabilitado:

| Bits | Nombre | Significado |
|---|---|---|
| b[15:12] | `Mfr_first_fault_page` | `0xF` global, `0x1` canal 1, `0x0` canal 0; resto reservado |
| b[11:8] | `Mfr_first_fault_bit_num` | Bit del registro de estado indicado en b[7:0] |
| b[7:0] | `Mfr_first_fault_cmd` | `0x80` STATUS_MFR_SPECIFIC, `0x7D` STATUS_TEMPERATURE, `0x7C` STATUS_INPUT, `0x7A` STATUS_VOUT, `0x00` ninguno; resto reservado |

### 11.4 Protocolo y tiempos

| Tema | LTC2975 | LTC2972 | Ref. LTC2972 |
|---|---|---|---|
| Transacciones, PEC | Write/Read Byte/Word, Send Byte, Block Read (255), ARA; PEC y GCP | **Igual** | p72-21 |
| `pec_en` = 0 | "PEC is accepted but not required" | **Igual** | p72-44 |
| PEC siempre verificado | "PEC checking is always active in the LTC2975" | Igual ("in the LTC2972") | p72-71 |
| Ocupado | NACK al byte de comando, falla BUSY, ALERTB; `MFR_COMMON` b6 | **Igual** | p72-22, p72-73 |
| Cuándo esperar | "polling loop" antes de send/write | "add polling **after** issuing a SEND BYTE, WRITE BYTE or WRITE WORD"; los tiempos de la tabla 2 suponen 400 kHz y comandos seguidos | p72-22 |
| Tabla 1 (EEPROM) | 30, 175, 20, 20, 2 ms | **Igual** | p72-22 |
| Tabla 2 (RAM) | 11 comandos | Los mismos **menos `IOUT_OC_FAULT_LIMIT` e `IOUT_UC_FAULT_LIMIT`** (no existen): `IOUT_CAL_GAIN` y `MFR_IIN_CAL_GAIN` < 500 µs; `MFR_DATA_PLUS0/1`, `MFR_CONFIG`, `TON_RISE`, `VOUT_OV/UV_FAULT_LIMIT`, `MFR_DAC` < 50 µs. `IOUT_CAL_OFFSET` **no figura** | p72-22 |
| `CLEAR_FAULTS` | Hasta 500 µs | Igual | p72-22 |
| `t_MASS_WRITE` | 440 típ., 4100 máx. ms | **200 típ.**, 4100 máx. ms | p72-8 |
| `t_TIMEOUT_BUS` | 25/35 ms; 200/280 ms (típ./máx.) | **Igual** | p72-10 |
| `longer_pmbus_timeout` de fábrica | 1 | 1 (`0x007B`) | p72-28 |
| `t_UPDATE_ADC` | 190 ms típ. (hd = 0), 500 ms típ. (hd = 1) | **135 ms típ., 305 ms típ.** | p72-6 |
| `t_S_VDAC` (servo rápido) | 250 µs típ. | **500 µs típ.** | p72-7 |
| `t_INIT`, `t_OFF_MIN` | 30 ms típ., 100 ms típ. | Igual | p72-5, p72-10 |
| `MFR_EE_DATA` (escritura) | 0,17 ms típ. por palabra | **0,51 ms típ.** por palabra | p72-48 |
| EEPROM | 10 000 ciclos, 20 años | Igual | p72-8 |

### 11.5 Formatos y rangos

| Tema | LTC2975 | LTC2972 | Ref. LTC2972 |
|---|---|---|---|
| `VOUT_MODE` / L16 | `0x13`, exponente −13 | **Igual** | p72-52 |
| L11, CF | — | Igual, salvo `MFR_IOUT_SENSE_VOLTAGE` | p72-30 |
| `MFR_IOUT_SENSE_VOLTAGE` | `Y · 0,025 · 2^−13` V | `Y · X · 2^−13` V, **X = 0,025 o 0,75** según `Mfr_config_imon_sel` (3,05 o 91,5 µV/LSB) | p72-78 |
| Entrada de corriente de salida | ±170 mV | ±170 mV, o **−0,1 a 6 V en modo IMON** (`imon_sel` = 1), con error ±0,25 % (≥ 1 V) o ±2,5 mV | p72-5, p72-6 |
| Supervisor OV/UV (alta resolución) | ±1,0 % (1,5–3,8 V), ±1,5 % (0,8–1,5 V); **debajo de 0,8 V no especificado** | Lo mismo **más ±12 mV máx. para V ≤ 0,8 V** (sin ●: solo a 25 °C) | p72-7 |
| Supervisor (baja resolución) | ±1,25 % (2–6 V) | Lo mismo más ±25 mV máx. para V ≤ 2 V (solo a 25 °C) | p72-7 |
| ADC de tensión | 122 µV/LSB; ±0,25 % (≥ 1 V), ±2,5 mV | Igual | p72-5 |
| `V_REF` | 1,232 V típ. | 1,228 V típ. | p72-5 |
| Error de umbrales `VIN_ON/OFF` | Desde 4,5 V | Igual (debajo de 4,5 V no especificado) | p72-7 |
| `READ_IIN`/`READ_PIN`/`MFR_EIN` | Válidos con 4,5 ≤ V_IN_SNS ≤ 15 V | Igual (nota 9) | p72-10 |
| Energía | `TUE_ETB` ±1,5 %, `TUE_EIN` ±2,5 % | **±1 %, ±2 %** | p72-8 |
| VOUT_EN, AUXFAULTB, SHARE_CLK | Pull-up débil opcional a ≈ 12 V en VOUT_EN y AUXFAULTB | "The VOUT_EN[1:0], AUX_FAULTB, and SHARE_CLK pins are not affected by the voltage at the V_DDIO pin and should always be pulled up to V_DD33"; no hay datos de pull-up interno (solo corrientes de pull-down) | p72-8, p72-20 |
| Límites programables | Ver 4 | Iguales, salvo `TON_DELAY`/`TOFF_DELAY` (13,1 s) | p72-58 |

Para la placa de referencia (si alguna vez hay un LTC2972): los umbrales de VDDC (0,77 y
0,33 V) quedarían con ±12 mV a 25 °C en vez de "no especificado".

### 11.6 Fault log

Mismo comando, mismo tamaño (255 bytes, cuenta `0xFF`), mismas reglas de
habilitar, guardar, restaurar y borrar (p72-80–p72-81), incluida "This bit is
cleared only by a successful execution of an MFR_FAULT_LOG command" (p72-80).
La frase del LTC2975 sobre el último byte ("It must be read to clear
Mfr_fault_log_status_ram", p83) no está en el LTC2972, que solo dice "Bytes EE
– FE Return 0x00 But Must Be Read" y "Use One Block Read Command to Read 255
Bytes Total" (p72-87). **La estructura es
otra** (p72-81–p72-87):

- Preámbulo de **55 bytes** (0 a 54): 0 `Position_last`; 1 reservado (`0x00`);
  2–7 `SharedTime` (41 bits, 200 µs; "cleared at power-up or after the LTC2972
  is reset"); **8–9 `Mfr_first_fault`; 10 `FirstFaultTime`** (8 bits bajos del
  contador al detectar la primera falla); 11–22 picos y mínimos del canal 0
  (vout, temperature, iout); 23–34 VIN, IIN, PIN; 35–46 canal 1; 47–54 por
  canal `Status_vout`, `Status_iout`, `Status_mfr_specific`, **`Mfr_status_2`**
  (byte bajo).
- Datos cíclicos: bytes **55 a 237**, en vueltas de **36 posiciones** (tabla 7,
  p72-82): 0–1 `Read_temperature_2`; por canal (0: 2–14, 1: 23–35) vout (2),
  `Status_vout`, `Status_mfr_specific`, **`Mfr_status_2`**,
  `Read_temperature_1` (2), `Status_temperature`, `Status_iout`, iout (2),
  pout (2); 15–16 `Read_vin`; 17 `Status_input`; 18 `0x0`; 19–20 `Read_iin`;
  21–22 `Read_pin`.
- Bytes 238 a 254: `0x00`, "Return 0x00 But Must Be Read" (p72-87).
- Para el driver: el parser del fault log **depende del modelo** (posiciones,
  tamaño de la vuelta, preámbulo).

### 11.7 Qué implica para el driver

**Puede ser común a los dos chips:**

- Transporte, PEC siempre, espera de `MFR_COMMON` b6, manejo de ocupado y la
  regla de releer `MFR_COMMON` ante un NACK.
- Identificación en `init` con las mismas lecturas no paginadas; el modelo
  sale de `MFR_SPECIAL_ID & 0xFFF0`.
- Formatos L11 y L16 (exponente −13), los valores especiales `0x7C00`/`0x7BFF`
  y el caso `0xF800` de `MFR_VOUT_PEAK` (el LTC2972 dice lo mismo, p72-78).
- Los 115 códigos idénticos en la tabla resumen (salvo la escala de `0xFA`),
  más los que solo cambian de nombre (`MFR_CONFIG*_LTC297x`), con sus bits por
  modelo.
- Tiempos de EEPROM (tabla 1), timeout de SMBus, `t_OFF_MIN`.
- Command Plus (con la diferencia de protección nivel 1).

**Tiene que depender del modelo detectado en `init`:**

- Cantidad de páginas (máscara `0x0F` o `0x03`) y la validación de `page`.
- La tabla de comandos: 5 códigos que solo existen en el LTC2972, 4 que solo
  existen en el LTC2975, y **`0xB5`, que es un comando distinto en cada chip**
  (en el LTC2975 es escribible; en el LTC2972 es de solo lectura).
- Las decisiones D72 que entran en el descriptor del LTC2972: EEPROM de `0x4A`
  (no especificado), máscara de páginas de `0x89`, `0x97` y `0xC4`–`0xC7`
  (no paginados, leídos con `PAGE` = 0, P14), `MFR_DAC` paginado, y los
  valores por defecto de `0x02` (`0x1E`) y `0xF7` (`0x07`, leerlo del chip).
- El significado de los bits de `MFR_CONFIG`, `MFR_CONFIG_ALL`, `MFR_CONFIG2`,
  `MFR_CONFIG3`, `MFR_PADS`, `MFR_PWRGD_EN`, `MFR_FAULTBn_RESPONSE`,
  `MFR_PAGE_FF_MASK`, `STATUS_IOUT` y `STATUS_BYTE/WORD` b4.
- Las listas de comandos escribibles con protección de nivel 1 y 2.
- `MFR_IOUT_SENSE_VOLTAGE`: la escala depende además de `imon_sel` de cada
  canal (hay que leer `MFR_CONFIG_LTC2972` b8 para decodificarlo, p72-78).
- Atención de alertas: en el LTC2972 `Mfr_status_2_shortcycle_fault`
  (`MFR_STATUS_2` b2) baja `ALERTB` y no está en `STATUS_MFR_SPECIFIC`
  (p72-74). Una rutina que busque la causa de una alerta tiene que leer además
  `MFR_STATUS_2` y, para el origen, `MFR_FIRST_FAULT`.
- `STATUS_WORD` b14 (`Status_word_iout`): en el LTC2972 solo puede indicar un
  aviso, nunca una falla (p72-69).
- Qué borra `CLEAR_FAULTS`: en el LTC2972 también `MFR_FIRST_FAULT` y
  `FirstFaultTime` (p72-74). Entra en el flag de "borra" de ese modelo.
- `t_UPDATE_ADC` (135/305 ms típ. contra 190/500 ms típ., p72-6 y p6): lo usa la
  demora de `MFR_CLEAR_ENERGY` y cualquier espera de telemetría nueva.
- Escritura por `MFR_EE_DATA`: 0,51 ms típ. por palabra contra 0,17 ms (p72-48,
  p48).
- Bits reservados "Always set to 1": `MFR_CONFIG_LTC2972` b3 (p72-39) y
  `MFR_CONFIG_ALL_LTC2972` b0 (p72-44). El driver los escribe con
  leer-modificar-escribir. En el LTC2975, b0 de `MFR_CONFIG_ALL` es
  `auxfaultb_wpu_dis` y b3 de `MFR_CONFIG` es `vo_en_wpu_en`: una función que
  los ponga en 0 en el LTC2975 violaría el LTC2972 si no depende del modelo.
- El parser del fault log.
- Los límites internos de `TON_DELAY`/`TOFF_DELAY` si el driver valida rangos.
- Cualquier función de la capa funcional de corriente: el LTC2972 no tiene
  falla OC/UC.

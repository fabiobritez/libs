# Cambios de `ltc297x`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.1] - sin publicar

### Corregido

- `MFR_LTC_RESERVED_1` (`0xB5`) sale de la tabla del LTC2975, que pasa de
  130 a 129 registros. El datasheet lo da como reservado R/W, pero un
  LTC2975 real da NACK al leerlo (medido el 2026-11-30, con el paso `-p` de
  `ltc297x_check`, que dio un `FAIL` por página). Falta repetir el paso con
  esta versión. `MFR_FIRST_FAULT` (`0xB5` del
  LTC2972) y `MFR_LTC_RESERVED_2` (`0xBC`) quedan como estaban.
  `REGISTROS.md` D17 y M17; las pruebas de PC comprueban que el LTC2975 no
  tiene ningún descriptor en `0xB5`.

## [0.1.0] - sin publicar

### Agregado

- Contrato común de dispositivos: firmas de la capa de registros, campos de
  la instancia y del descriptor, flags comunes con valor fijo, archivo
  `CONTRACT` con los niveles. Lo controla `test/contract.c` desde `build.sh`.
- Capa de registros del LTC2975 y del LTC2972: una sola tabla con las
  entradas de los dos modelos (130 y 131 registros), `reg_count`, `reg_at`,
  `reg_find`, `read_reg`, `write_reg`, `update_reg`, `decode`, `encode`,
  `read_value`, `write_value`, `read_block`. PEC siempre; espera de
  `MFR_COMMON` antes de cada acceso y después de los comandos lentos (con
  el bus tomado en los de RAM, libre en los de EEPROM); `-EBUSY` y
  `-EINPROGRESS`; `-ENODATA` en picos sin muestras.
- `ltc297x_init`: identifica el chip y el modelo solo con lecturas no
  paginadas (`MFR_COMMON` primero); `-ENODEV`, `-EBUSY`.
- Capa funcional: `get_vout`/`set_vout`, `get_ton`/`set_ton`,
  `get_temp_limits`/`set_temp_limits`, `get_vin`/`set_vin`,
  `read_telemetry`, `read_input`. Los `set_` validan los argumentos antes
  de escribir y escriben en el orden del struct, con `PAGE` una vez.
- Pruebas de PC (`test/test_ltc297x.c`) y programa de placa `ltc297x_check`
  con cuatro niveles: solo lectura, `PAGE`, `USER_DATA_04` y `set_` con el
  mismo valor.
- `examples/reference/`: la configuración del firmware de la placa de
  referencia escrita con la capa funcional.

### Cambiado (antes de publicar, después de la primera revisión)

- Contrato: `CONTRACT` declara `bus pmbus|i2c|spi|mmio`; los flags de PMBus
  (`SEND`, `BLOCK`, `FMT_L11`, `FMT_L16`, `PAGE_ALL`) se comprueban solo con
  `bus pmbus`; la instancia exige solo `magic` (y `bus` y `addr` con `pmbus`
  o `i2c`); `model` deja de ser parte del contrato. Flag común nuevo
  `CONTEXT` (`0x80000`): la conversión necesita otro registro, solo
  `read_value`/`write_value` la hacen. Salen `RESERVED` (los reservados
  llevan `DANGER`) y los bits de modelo. `test/contract.c` además corre:
  cada función con una instancia en cero y con `NULL` da `-EINVAL`.
- Todo acceso espera "no ocupado" antes, también las lecturas no paginadas.
  `-EBUSY` quiere decir que el acceso no se hizo; `-EINPROGRESS`, que el
  comando se escribió y el chip seguía ocupado al vencer la espera. La
  conversión de un NACK a `-EBUSY` queda solo en lecturas e `init`.
- `set_vout` y los demás `set_`: escriben en el orden del struct, sin leer
  el chip; validan solo los argumentos (los límites de cada lado de la
  tensión pedida, tiempos no negativos). Sale el orden de tres pasadas.
- `MFR_IOUT_SENSE_VOLTAGE` del LTC2972 se convierte (con `imon_sel`) por
  `read_value`; `MFR_VOUT_MIN` = `0xFFFF` da `-ENODATA`; flags agregados:
  `OPERATION` `CLEARS`, `MFR_DAC` `LIVE`, `MFR_FAULT_LOG_RESTORE` `DANGER` y
  `CLEARS`, `MFR_IIN_CAL_GAIN(_TC)` y `MFR_I2C_BASE_ADDRESS` `EFFECT`.
- Pruebas de PC: las 261 filas de la tabla comparadas campo por campo con
  una tabla esperada sacada de `REGISTROS.md`; `alarm()` contra cuelgues.
- `ltc297x_check`: un control propio en el tap deja pasar solo las
  escrituras de cada paso y aborta todo ante otra (`RESULT: FAIL (aborted:
  ...)`), con una lista propia de comandos que no se leen; si fallan las
  pruebas sin bus no abre el bus; un chip ocupado en la prueba de hilos es
  `BUSY`. La guía usa los binarios de `prebuilt/armv7/`.

- Segunda revisión: `set_vout` escribe `VOUT_MAX` antes que `VOUT_COMMAND`;
  `ltc297x_check` lista, después de abortar, los registros del grupo que
  quedaron cambiados, avisa si `PAGE` pudo quedar distinto, y en `-p` prueba
  `read_value` de `MFR_IOUT_SENSE_VOLTAGE` del LTC2972; `test/gen_rows.py` regenera la
  tabla esperada de las pruebas.

### Sin probar

- Nada de esta versión corrió todavía en hardware.
- **El LTC2972 no se probó nunca en hardware**; su tabla sale solo del
  datasheet, con las decisiones de la sección 11 de `REGISTROS.md`.

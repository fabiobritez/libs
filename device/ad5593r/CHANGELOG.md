# Cambios de `ad5593r`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Capa de registros del contrato común (`bus i2c`, `registers`, sin
  `values`), sin cambiar el contrato: los 14 registros de control, de 16 bits,
  con el nombre del datasheet (`GEN_CTRL_REG`), `page` siempre 0, `raw` =
  `MSB << 8 | LSB`. `read_reg` usa el puntero de relectura (`0x70 | código`)
  y `write_reg` el de configuración (`código`), cada uno en una sola
  `i2c_xfer`. Flags: `EFFECT` y `DANGER` en los que reconfiguran el chip
  (función de los pines, `GEN_CTRL_REG`, `PD_REF_CTRL`, `SW_RESET`); solo
  `EFFECT` en `GPIO_OUTPUT` y en `LDAC_MODE`, que además es `LIVE`; ninguno
  en `NOP` y `ADC_SEQ`. `SW_RESET` es de solo escritura y da el error de NACK
  del adaptador aunque el reset funcione.
- `ad5593r_init`: solo lee la relectura de los DAC 0 y 7 y comprueba su
  marca; solo `0x10` y `0x11`.
- Capa funcional de los canales analógicos: `read_adc_code`, `read_adc`,
  `set_dac` y `get_dac`. La referencia es un parámetro; el rango se lee de
  `GEN_CTRL_REG` en la misma toma del bus. Una palabra con otra marca de
  canal da `-EBADMSG`. Pines digitales y temperatura, por la capa de
  registros.
- Pruebas de PC (`test/test_ad5593r.c`): las 14 filas contra una tabla
  generada desde `REGISTROS.md` por `test/gen_rows.py`; conversiones entre
  código y voltios en los dos rangos y con ocho referencias; las palabras
  del bus; argumentos, salidas sin cambio, instancia sin `magic`, `alarm()`.
- Programa de placa `ad5593r_check`, de un chip ya seleccionado (`-b` y `-a`
  obligatorias), con tres niveles: solo lectura; `-i`, entradas analógicas
  (escribe `ADC_SEQ`, lo restaura y relee un DAC); `-o`, cada DAC reescrito
  con su propio código. Los niveles con efecto se detienen en la primera
  falla. Ante un aborto, cada escritura posterior se rotula como del
  programa o de la librería, y cada escritura inesperada de la librería se
  informa con lo que dejó en su registro.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.

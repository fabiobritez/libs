# Cambios de `ad5710r`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.2.0] - sin publicar

### Cambiado

- `ad5710r_init(dev, bus, address)` recibe la dirección del chip (0 a 3,
  pines `A1:A0`; mayor que 3 da `-EINVAL` sin tocar el bus), que es la forma
  nueva del contrato para `bus spi`, igual que la de I²C. Desaparece
  `ad5710r_init_address`. Se tomó el criterio del driver no-OS de Analog
  Devices: la dirección es un dato fijo de la instancia y va en cada trama.
- `REGISTROS.md`: sección 12, comparación con los drivers de Analog Devices
  (no-OS y Linux), y las mediciones M9 (lectura de `SW_LDAC_TRIG_A`) y M10
  (la entrada 3 + 3·n del multiplexor da `PVDD`).

## [0.1.0] - sin publicar

### Agregado

- `REGISTROS.md`: los 47 registros del AD5710R desde el datasheet
  AD5711R/AD5710R (Rev. C, 3/2026), con la página de cada dato:
  identificación (el AD5711R no se distingue), protocolo SPI (modo 0,
  instrucción de 16 bits con la dirección del chip en `A[13:12]`, registros
  de dos bytes y orden de direcciones, streaming, CRC, tramas mal formadas),
  detalle de bits, ecuaciones de salida y del monitor, secuencias con efecto
  físico (entrada y DAC, LDAC por pin y por software, figura 56), encendido y
  reset, 14 contradicciones (D1–D14), 10 dudas del chip (P1–P10) y qué medir
  en la placa (M1–M8).
- Capa de registros del contrato común (`bus spi`, `registers`), sin
  cambiar el contrato: 47 descriptores de 1 o 2 bytes con los nombres del
  datasheet en mayúsculas, `page` siempre 0. Los de dos bytes se arman en el
  orden de direcciones que tiene el chip, leído de `INTERFACE_CONFIG_A` en la
  misma toma del handle; si esa lectura no parece válida (b6 y b[3:1] en
  0, `SDO_ENABLE` en 1, tabla 18), `-EIO` y la palabra no sale, porque en
  el orden equivocado escribiría la mitad en el registro vecino (por ejemplo
  `SW_LDAC_TRIG_B`). `SW_LDAC_TRIG_A/B` son de solo escritura
  (`-EACCES` al leerlos). Flags `LIVE`, `EFFECT`, `DANGER`, `CLEARS`. Sin
  nivel `values` y sin CRC.
- `ad5710r_init` (dirección 0, la forma del contrato) y
  `ad5710r_init_address` (0 a 3): seis lecturas de un byte; `-ENODEV` si el
  vendor, el tipo o el producto no son los del datasheet.
- Capa funcional, canales 0 a 7: `read_status`;
  `get_`/`set_output_type` (IDAC/VDAC), `get_`/`set_output_enable`,
  `get_`/`set_vdac_range`, `get_`/`set_reference`, `get_`/`set_dac_code`,
  `get_`/`set_input_code`, `load_dac` (LDAC por software),
  `get_`/`set_dac_volts` (con `vref` como argumento),
  `get_`/`set_dac_milliamps`, `get_`/`set_monitor` (escribe antes
  `MUX_OUT_GROUP_SELECT` con la dirección del chip) y `reset`. Conversiones
  sin bus: `code_to_volts`, `volts_to_code`, `code_to_milliamps`,
  `milliamps_to_code`, `monitor_to_celsius`, `monitor_to_milliamps`.
- Pruebas de PC (`test/test_ad5710r.c`): las 47 filas contra una tabla
  esperada que genera `test/gen_rows.py` desde `REGISTROS.md`; las tramas byte
  por byte; la validación de `INTERFACE_CONFIG_A` y los bytes que escriben
  `reset`, `set_output_enable` y `set_output_type`; la tabla 10 del multiplexor; las ecuaciones con valores hechos a
  mano y los 65 536 códigos ida y vuelta; todos los chequeos de argumentos.
- Programa de placa `board/ad5710r_check.c`: por defecto solo lee
  (identificación, las banderas justo después de `init`, los 45 registros
  legibles dos veces, la capa funcional contra un segundo decodificador, un
  error de `spi` inyectado, hilos, las banderas al final); con `-s` escribe
  `SCRATCH_PAD` con dos valores y le devuelve el suyo. Un control propio
  (`ioctl`) frena antes de salir toda trama fuera de su lista (una lectura
  de dos bytes, solo después de una lectura válida de `INTERFACE_CONFIG_A`
  del mismo hilo y en el orden que dice), el tap de `spi` confirma lo que
  salió y lo que volvió, y se cuentan las tramas contra las que el paso
  tiene que mandar. Rechaza un nodo que no esté en modo 0 o con `CS_HIGH`,
  `3WIRE`, `LOOP` o `NO_CS`. Ningún paso cambia una salida analógica.

### Sin probar

- Nada de esta versión corrió contra el chip.
- Sin probar en hardware aunque se corra toda la guía
  (`LEEME.md`, sección 7): todos los `set_`, `load_dac`, `reset`,
  `write_reg` y `update_reg` fuera de `SCRATCH_PAD`; las tramas de escritura
  de dos bytes; el orden de direcciones ascendente; otras direcciones de
  chip que la de `-a`; el CRC (la librería no lo habla); la exactitud de las
  salidas y del monitor.
- Sin probar en ningún lado: cómo arma cada `set_` el valor que escribe a
  partir de lo que lee, salvo `reset`, `set_output_enable` y
  `set_output_type`, cuyos bytes comparan las pruebas de PC.

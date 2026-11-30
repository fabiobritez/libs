# Cambios de `max31730`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Capa de registros del contrato común (`bus i2c`, `registers`, `values`),
  sin cambiar el contrato: 32 descriptores, uno por valor (los de 16 bits con
  `size` 2 y el código del byte alto, `raw` = `MSB << 8 | LSB`), nombres como
  identificadores (`LOCAL_TEMPERATURE`), `page` siempre 0, sin PEC. Cada
  valor de 16 bits se lee con una sola `i2c_xfer` de 2 bytes desde la
  dirección par y se escribe con una de 3 bytes.
- Formatos: temperatura (`FMT_SCALED`, `SIGNED`, `CONTEXT`: `read_value` y
  `write_value` leen `EXTRANGE` en la misma toma del bus; `decode`/`encode`
  dan `-EOPNOTSUPP`), y los dos propios del chip en los códigos de
  `FMT_MASK` que el contrato deja a cada chip: `MAX31730_REG_FMT_OFFSET`
  (`0x40`) y `MAX31730_REG_FMT_IDEALITY` (`0x50`). `READ_EFFECT` en `0x32`,
  `0x33` y `0x36`.
- `max31730_init`: solo lee `0x50` (tiene que ser `0x4D`) y `0x51` (se
  guarda en `revision`, sin compararlo); rechaza solo la dirección `0x0C`.
- Capa funcional: `read_temperature` y `read_diode_faults` (lee `0x36`, que
  se borra al leerse; un bit en 0 avala una temperatura solo si la lectura
  anterior fue al menos un ciclo de conversión antes, y nunca antes de la
  primera conversión).
- Pruebas de PC (`test/test_max31730.c`): las 32 filas contra una tabla
  esperada sacada de `REGISTROS.md`, los formatos contra los ejemplos del
  datasheet, argumentos y salidas sin cambio, `alarm()`.
- Programa de placa `max31730_check` con tres niveles (solo lectura; `-c`,
  las lecturas que borran, una vez; `-w`, un umbral reescrito con su propio
  valor). `-c` y `-w` corren solo si la parte de solo lectura no tuvo
  ninguna falla. Un control propio en el tap corta ante la primera
  transacción que el paso no tiene que emitir, y después de cortar el
  programa no hace ninguna transferencia más (en `-w`, solo relee el umbral
  para mostrar cómo quedó).

### Sin probar

- Nada de esta versión corrió todavía contra el chip.

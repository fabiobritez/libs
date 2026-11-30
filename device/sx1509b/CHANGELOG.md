# Cambios de `sx1509b`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Capa de registros del contrato común (`bus i2c`, `registers`), sin cambiar
  el contrato: 110 descriptores, uno por registro de 8 bits del SX1509B,
  `size` 1, `FMT_RAW`, nombres como identificadores (`REG_DATA_B`), `page`
  siempre 0, sin flags propios. `EFFECT` en los que pueden mover un pin
(también `RegKeyConfig1`, que `REGISTROS.md` todavía no marca),
  `READ_EFFECT` en `RegDataB/A` y `RegKeyData2`, `CLEARS` en los que se borran
  escribiéndolos y en `RegReset`, `DANGER` en `RegReset` y `RegTest1/2`.
- Solo transacciones de un byte de dato (`i2c_read_byte`, `i2c_write_byte`):
  nada depende del autoincremento de `RegMisc`.
- `sx1509b_init`: rechaza sin tocar el bus una dirección que no sea `0x3E`,
  `0x3F`, `0x70` o `0x71`, y lee solo `RegReset` (`0x7D`), que tiene que dar
  `0x00`. Identificación débil: no prueba que el chip sea un SX1509B.
- Capa funcional de 16 líneas, bit n = `IOn`, banco B y después banco A con el
  bus tomado: `read_lines`, `set_lines` (sin leer antes), `get_direction` y
  `set_direction` (bit en 1 = salida, sin leer antes).
- Pruebas de PC (`test/test_sx1509b.c`): las 110 filas contra una tabla
  esperada generada desde `REGISTROS.md` por `test/rows_from_registros.sh`,
  el mapeo entre línea, bit y banco, argumentos y salidas sin cambio,
  `alarm()`.
- Programa de placa `sx1509b_check` con tres niveles (solo lectura sin
  registros que se borran; `-l`, el nivel de las líneas; `-s`, `RegDir` y
  `RegPullUp` reescritos con su valor). Ninguno escribe las salidas. Los
  niveles con efecto corren solo si la parte de solo lectura no tuvo ninguna
  falla. Un control propio en el tap detecta la primera transacción que el
  paso no tiene que emitir, después de que llegó al chip, y corta la
  corrida.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.
- `set_lines` no tiene prueba en la placa: su camino de bus es el mismo par
  de escrituras de `set_direction`, que el nivel `-s` ejercita reescribiendo
  el mismo valor. La prueba de las salidas se agrega cuando se conozca qué
  maneja cada línea de una placa.

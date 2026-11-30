# Cambios de `si5351`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- `REGISTROS.md`: los 108 registros del Si5351A/B/C en 10-MSOP y 20-QFN
  desde el datasheet (Rev. 1.3) y la nota AN619 (Rev. 0.8), con la página de
  cada dato: identificación y dirección, protocolo, detalle de bits,
  parámetros de los divisores, ecuaciones y rangos, registros con efecto, el
  procedimiento de carga del datasheet, 22 contradicciones o vacíos (D1–D22)
  y qué medir en hardware (M1–M9).
- Capa de registros del contrato común (`bus i2c`, `registers`), sin
  cambiar el contrato: 108 descriptores de un byte, nombres como
  identificadores (`CLK0_CONTROL`, `MSNA_P3_15_8`), `page` siempre 0. Sin
  nivel `values`: ningún registro tiene un valor físico por sí solo. Flags
  `LIVE`, `EFFECT`, `DANGER` (todo lo que cambia un reloj), `CLEARS` (los
  bits retenidos).
- `si5351_init`: una lectura del registro 0; `-EAGAIN` con `SYS_INIT` = 1.
  El chip no tiene registro de identificación: `init` solo comprueba que
  algo contesta y terminó de inicializar, y nunca da `-ENODEV`.
- Capa funcional, salidas 0 a 7 y PLL A/B: `read_status`,
  `get_output_enable`/`set_output_enable`, `get_pll_freq`/`set_pll_freq`,
  `reset_pll`, `get_output_freq`/`set_output_freq`. Frecuencias en Hz
  (`float`), con la frecuencia del cristal y de `CLKIN` como argumento
  (`struct si5351_ref`). Las lecturas de frecuencia hacen una ráfaga de los
  registros 15 a 92; las escrituras, cada divisor en una ráfaga, con
  `MSx_INT`/`FBx_INT` borrado antes del divisor y puesto (÷4) después.
  `set_pll_freq` no sirve para el VCXO del Si5351B (`c` = 10⁶ fijo).
- `src/format.h`: la aritmética de divisores sin bus (P1/P2/P3, fracción más
  cercana con `c` ≤ 1 048 575, planes de PLL y de salida, frecuencias desde
  una imagen de registros).
- Pruebas de PC (`test/test_si5351.c`): las 108 filas contra una tabla
  esperada que genera `test/gen_rows.py` desde `REGISTROS.md`, las
  ecuaciones de la AN619 con valores hechos a mano, los bordes de cada
  divisor (4, 6, 8, fraccional, 2048, Multisynth 6–7, `R`, fuera de rango),
  imágenes de registros contra un segundo decodificador, ida y vuelta con
  las frecuencias de la figura 11 del datasheet, argumentos y salidas sin
  cambio, `alarm()`.
- Programa de placa `si5351_check` con dos niveles: solo lectura (los 108
  registros, la ráfaga 15–92 comparada con las lecturas de a uno, las
  frecuencias con `-x`/`-c`, estado, habilitaciones, hilos) y `-m`, el
  registro 2 reescrito con su propio valor (`write_reg`, y `update_reg` solo
  si el anterior salió bien). `-b` obligatorio; `-a` acepta solo `60` y `61`.
  `SUMMARY` dice `NOT_READ` en lo que no se leyó. Un control propio en el tap
  corta ante la primera transacción que el paso no tiene que emitir.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.
- Sin probar en hardware aunque la guía se corra entera:
  `set_output_enable`, `set_pll_freq`, `reset_pll`, `set_output_freq` y
  toda escritura que no sea el registro 2 con su mismo valor. La frecuencia
  calculada no se compara con la del pin (`REGISTROS.md` M6).

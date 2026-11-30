# Cambios de `ad5593r`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.2.1] - sin publicar

### Cambiado

- `ad5593r_set_function` y el drenador abierto: al entrar a `OPEN_DRAIN` u
  `OPEN_DRAIN_INPUT` escribe `GPIO_OPENDRAIN_CONFIG` antes que
  `GPIO_CONFIG`; al salir hacia algo que no es salida digital borra
  `GPIO_CONFIG` antes que `GPIO_OPENDRAIN_CONFIG` (como ya hacía). Ningún
  paso intermedio deja en los registros `GPIO_CONFIG` sin
  `GPIO_OPENDRAIN_CONFIG`; que el pin no maneje push-pull depende de que el
  chip aplique el bit guardado al pasar a salida, sin medir (M12). Sale de
  la medición del paso 5 (`ad5593r_check -g`) en un AD5593R real, en un pin
  que no era salida digital: `bit_kept=yes`, ese chip guardó el bit (un
  chip, un pin; `REGISTROS.md` D24, respondida en parte, y P12, resuelta).
  Con este orden el bit de drenador abierto se escribe mientras el pin
  todavía no es salida; su efecto ahí no está especificado. La API no
  cambia; sigue leyendo los siete registros una vez.
- Pruebas de PC: el orden de esas escrituras, desde cada función que no es
  salida hacia `OPEN_DRAIN` y `OPEN_DRAIN_INPUT` y de vuelta, y que ningún
  cambio entre funciones que no son push-pull pase por una salida push-pull.

### Sin probar

- Que el pin arranque en drenador abierto al pasar a salida con el bit
  escrito antes: hace falta osciloscopio (`REGISTROS.md` M12).
- `set_function` sigue sin prueba en la placa.

## [0.2.0] - sin publicar

La librería pasa a ser de un AD5593R en una dirección (`0x10` o `0x11`), con
las funciones del chip según el datasheet, sin nada de una placa.

### Agregado

- `ad5593r_get_function` y `ad5593r_set_function`, con las constantes
  `AD5593R_FUNC_*`: pull-down, ADC, DAC, DAC con lectura por ADC, entrada
  digital, salida push-pull, drenador abierto, tres estados, y las dos
  salidas con lectura del nivel (salida y entrada a la vez, p23).
  `get_function` da `AD5593R_FUNC_OTHER` cuando los bits del pin no son
  ninguna de ellas. `set_function` lee los siete registros de función,
  escribe primero los de la función nueva (entrada antes que salida, ADC
  antes que DAC, `GPIO_CONFIG` antes que `GPIO_OPENDRAIN_CONFIG`) y después
  borra el bit del pin en los demás.
- `ad5593r_read_temperature`: el sensor, con las fórmulas de p19 según el
  rango del ADC, leído en la misma toma del bus. Deja `ADC_SEQ` con `TEMP`.
- `ad5593r_read_lines` (puntero `0x60`, el LSB) y `ad5593r_set_lines`
  (`GPIO_OUTPUT` entero, sin leer antes; mayor que `0xFF` da `-ERANGE`).
- Pruebas de PC: la temperatura contra las dos fórmulas de p19, los
  registros de cada función y su orden de escritura, los 128 patrones de
  bits, lo que escribe `set_function` (función pura de `src/private.h`,
  con vectores), medio paso exacto fuera de cada extremo del DAC, y los
  argumentos de las funciones nuevas.
- `ad5593r_check`: `get_function` de los ocho pines en el nivel de solo
  lectura; nivel `-l`, el nivel de los pines de entrada digital (solo
  lectura); `-i` convierte también la temperatura.
- `ad5593r_check -g P`: una medición (`REGISTROS.md` D24, P12, M12). En un
  pin que no es salida digital pone en 1 su bit de `GPIO_OPENDRAIN_CONFIG`,
  lo relee (`SUMMARY opendrain ... bit_kept=yes|no`) y lo vuelve a su
  valor, también después de una falla, un aborto o una señal. No escribe
  nada si el pin es salida, si el bit ya está en 1 o con `IO_LOCK` en 1.
  Paso 5 de la guía (`LEEME.md` 8.9); la librería no cambia.

### Cambiado

- `SW_RESET` lleva `CLEARS` (como `REG_RESET` de `sx1509b`).
- `ad5593r_check -i`: la relectura del DAC 0 se hace antes de restaurar
  `ADC_SEQ`, con la secuencia que deja la librería, y es una medición
  (`SUMMARY dac_readback_in_sequence`), no un control.
- `ad5593r_check -o`: al restaurar, toca solo los DAC que el paso escribió.

- `ad5593r_check`: `-a` es opcional, `10` por defecto; las entradas y
  salidas analógicas que prueba salen de `get_function`; `SUMMARY channels`
  pasa a `SUMMARY functions`, con el nombre de la función de cada pin.
- Documentación (`LEEME.md`, `REGISTROS.md`, header y programa de placa):
  hablan de un chip. Que varios AD5593R pueden compartir un bus cambiando
  `A0` queda en un párrafo; la selección es de la aplicación. Se sacaron de
  `REGISTROS.md` las preguntas y mediciones que eran de una placa (P1, P2,
  P5, P7, P11, M6); se agregaron D24, D25, P12 y M12.
- La guía de prueba en la placa es genérica: quien la corre averigua en el
  firmware el bus, la dirección y la configuración de cada pin, y prueba solo
  lo que la placa usa.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.
- `set_function` y `set_lines` no tienen prueba en la placa: el programa de
  placa no cambia la función de ningún pin ni el valor de ninguna salida.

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

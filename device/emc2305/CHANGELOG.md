# Cambios de `emc2305`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.1] - sin publicar

### Corregido

- La lectura del tacómetro (`read_rpm`, `read_value` de `TACH_n_READING`)
  informa 0 RPM para todo valor con el byte alto en `0xFF` (cuentas 8160 a
  8191), la misma regla que ya usaba el objetivo. Antes solo la cuenta 8191
  (`0xFFF8`) daba 0. En un EMC2305 real (medido el 2026-11-30, con el paso
  de solo lectura de `emc2305_check`) los cinco canales leyeron `0xFFF0`
  (cuenta 8190), y la `0.1.0` informó 480,1 RPM en todos (`m` = 1); cuatro
  no tenían ventilador conectado. Es un criterio de la librería, no un dato
  del datasheet: esas cuentas valen entre 480 y 482 RPM × `m`, por debajo
  del mínimo de cada rango (p38). La codificación no cambia: 0 RPM se
  escribe `0xFFF8`, y una velocidad que caería en 8160–8190 da `-ERANGE`.
  Una cuenta 0 leída sigue dando `-ERANGE`. `emc2305_check` compara con la regla nueva. Falta repetir
  el paso con esta versión, y medir un canal con un ventilador girando.
  `REGISTROS.md` sección 3, M4, M9 y M10.

## [0.1.0] - sin publicar

### Agregado

- `REGISTROS.md`: los 90 registros del mapa del EMC2305 desde el datasheet
  DS20006532A, con la página de cada dato, las funciones del chip, lo que
  tiene efecto y 21 discrepancias del datasheet.
- Capa de registros del contrato común (`bus i2c`, `registers`, `values`),
  sin cambiar el contrato: 75 descriptores, uno por valor (los de 13 bits
  con `size` 2 y el código de la dirección par, `raw` = `alto << 8 | bajo`),
  nombres como identificadores (`TACH_1_READING`), `page` siempre 0, sin
  PEC. Cada valor de 13 bits se lee con una sola `i2c_xfer` de 2 bytes y se
  escribe con una de 3, en el orden del bus de cada par: la lectura de
  tacómetro con el byte alto primero (interlock), el objetivo y la banda con
  el bajo primero (el alto aplica el objetivo).
- Formatos: drive (`FMT_SCALED`, %, ecuación 4-1) y el propio del chip
  `EMC2305_REG_FMT_TACH` (`0x40`, RPM, `CONTEXT`): `read_value` y
  `write_value` leen `Fan n Configuration 1` en la misma toma del bus y
  convierten con la ecuación 4-3 (`EDG` puesto para los polos);
  `decode`/`encode` dan `-EOPNOTSUPP`. La cuenta 8191 es 0 RPM, y un
  objetivo con el byte alto en `0xFF` se lee apagado, 0 RPM (interpretación
  de la librería, `REGISTROS.md` D9). `READ_EFFECT` en `0x24`–`0x27`;
  `CONFIGURATION` lleva `LIVE` (el ARA pone `MASK`).
- `emc2305_init`: solo lee `0xFE` (tiene que ser `0x5D`) y `0xFD` (`0x34`);
  rechaza solo la dirección `0x0C`.
- Capa funcional, ventiladores 1 a 5: `read_rpm` (ecuación 4-2 con los
  polos del que llama), `get_drive`/`set_drive` (en %, de 0 a 100),
  `get_target_rpm`/`set_target_rpm`, y `read_status` (una lectura de 4
  bytes que borra los registros de estado).
- Pruebas de PC (`test/test_emc2305.c`): las 75 filas contra una tabla
  esperada que genera `test/gen_rows.py` desde `REGISTROS.md`, los formatos
  contra las ecuaciones y valores del datasheet (entre ellos el ejemplo de
  p14: 3000 RPM con `m` = 2, byte alto `0x51`), argumentos y salidas sin
  cambio, `alarm()`.
- Programa de placa `emc2305_check` con tres niveles (solo lectura; `-s`,
  los registros de estado, una vez; `-d N`, el drive de un ventilador
  reescrito con su propio valor, que sale de los bytes del bus; no escribe
  con `ENAG`, `WD_EN` o `ENRC` en 1 ni si el drive cambió desde el
  barrido). `-s` y `-d` corren solo si la parte de solo lectura no tuvo
  ninguna falla. Un control propio en el tap corta ante la primera
  transacción que el paso no tiene que emitir.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.
- Sin probar en hardware aunque la guía se corra entera: `set_target_rpm`,
  `write_value` de un objetivo, la escritura de 3 bytes de un valor de 13
  bits, `update_reg` y toda escritura que no sea el drive con su mismo
  valor. La conversión a RPM no se compara con la velocidad real
  (`REGISTROS.md` D6, D7, M5).

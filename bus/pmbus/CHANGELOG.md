# Cambios de `pmbus`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Transacciones PMBus sobre `i2c_xfer`: `pmbus_read_byte`,
  `pmbus_write_byte`, `pmbus_read_word`, `pmbus_write_word`,
  `pmbus_send_byte`, `pmbus_read_block`. Cada una recibe bus, dirección,
  flags (`PMBUS_PEC`) y página (`PMBUS_NO_PAGE` o el número): con página,
  escribe `PAGE` y hace la operación con el bus tomado. Sin caché de `PAGE`.
- PEC por software (CRC-8, polinomio 0x07, con los bytes de dirección). PEC
  malo en lectura: `-EBADMSG`.
- `pmbus_poll_byte`: espera un bit con `CLOCK_MONOTONIC`; `-EBUSY` si no
  llega a tiempo.
- Funciones puras: `pmbus_crc8`, `pmbus_l11_decode`, `pmbus_l11_encode`,
  `pmbus_l16_decode`, `pmbus_l16_encode` (en `float`, sin `libm`).
- `pmbus_version` y las macros `PMBUS_VERSION_*`.
- Pruebas de PC (`test/test_pmbus.c`) y programa de placa `pmbus_check`.

### Cambiado (antes de publicar, después de la primera revisión)

- `pmbus_check`: las pruebas de argumentos inválidos usan un handle que no es
  un bus abierto (y corren también sin adaptador); nunca llaman al bus real
  con argumentos inválidos.
- `pmbus_check`: las tramas de escritura (`write_byte`, `write_word`,
  `send_byte`, con y sin PEC, con y sin página, incluida `0xFF`) se verifican
  con el tap contra una dirección ausente, con vectores escritos a mano.
- `pmbus_check`: informa `pec_en` y saltea las escrituras de `PAGE` sin PEC
  si vale 1; evalúa `STATUS_CML` alrededor de cada block read (ok, FAIL o
  `INCONCLUSIVE`, en `SUMMARY`); no cuenta como falla una prueba hecha con
  el chip ocupado; imprime las tramas crudas si la identidad no coincide;
  solo toma como NACK `-EREMOTEIO`, `-EIO` y `-ENXIO`.
- `pmbus_check -m`: queda una sola medición, block read con `max` mayor que
  la cuenta.
- `pmbus_check`: en las líneas `SUMMARY` los códigos de error van sin
  espacio (`-EREMOTEIO(121)`), como en `i2c_check`.
- `LEEME.md`: `-m` sale de la secuencia normal y pasa a un apartado "solo con
  acuerdo", con lo que deja marcado y cómo se borra.
- Documentación: `poll_byte` paginado, `PAGE` sin PEC ignorada por el chip,
  `unlock` fallido después de una escritura, redondeo de límites, `nm -u`.

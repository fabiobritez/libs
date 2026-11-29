# Cambios de `i2c`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Handle opaco por adaptador: `i2c_open`, `i2c_close`. `i2c_open` toma un
  `flock` sobre el adaptador: una segunda apertura da `-EBUSY`.
- Mutex recursivo por bus: `i2c_lock`, `i2c_unlock`.
- `i2c_xfer`: un solo `ioctl(I2C_RDWR)`, escritura y lectura con START
  repetido.
- SMBus sobre `i2c_xfer`: `read_byte`, `write_byte`, `read_word`,
  `write_word`, `send_byte`, `recv_byte`, `read_block`.
- Para herramientas: `i2c_set_tap`, `i2c_set_cutoff`.
- `i2c_version` y las macros `I2C_VERSION_*`.
- Programa de placa `i2c_check`, sin funciones de escritura. Por defecto no
  deja marca en ningún chip: las lecturas de bloque de más o de menos van
  con `-o` y `-B`.

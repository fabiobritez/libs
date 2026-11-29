# Pendientes

Estado al 2026-11-29.

## Estado

| Pieza | Código | Revisión | Prueba en la placa |
|---|---|---|---|
| `test/toolchain` | listo | — | **pendiente**: correr y traer `check_dyn.txt` y `check_static.txt` |
| `bus/i2c` | en desarrollo | pendiente | pendiente |
| `bus/spi` | pendiente | pendiente | pendiente |
| `bus/mmio` | pendiente | pendiente | pendiente |
| `bus/pmbus` | pendiente (después de `i2c`) | pendiente | pendiente |
| `device/ltc297x` | pendiente | | |
| `device/max31730` | pendiente | | |
| `device/tps6287` | pendiente | | |
| SX1509B, EMC2305, Si5351, AD5593R, ADS7953 | pendiente | | |

## Próximo paso

1. Terminar y revisar los cuatro transportes.
2. Correr en la placa, en este orden: `toolchain_check`, `i2c_check`,
   `mmio_check`, `spi_check`, `pmbus_check`.
3. Con el `errno` de NACK medido, decidir si `i2c` ofrece una función
   "fue NACK".
4. Primer dispositivo: `ltc297x` con el LTC2975.

## Preguntas abiertas

- Sección 8 de `ideas.md`: faltan dos tramos del texto original (marcados
  con `TODO`).
- Dirección del LTC2975 C: `0x62` según la tabla, `0x5E` según el emulador
  del firmware.
- Confirmar con el equipo de firmware la salida de
  `arm-linux-gnueabihf-gcc -v` y sus flags de compilación.
- Faltan los datasheets de EMC2305 y Si5351.
- Lenguaje de `board_debug` (C o Go): se decide con una prueba de concepto de
  cada uno.

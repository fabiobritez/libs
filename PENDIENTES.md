# Pendientes

Estado al 2026-11-29.

## Estado

| Pieza | Código | Revisión | Prueba en la placa |
|---|---|---|---|
| `test/toolchain` | listo | — | **pendiente** |
| `bus/i2c` 0.1.0 | listo | hecha y aplicada | **pendiente** |
| `bus/spi` 0.1.0 | listo | hecha y aplicada | **pendiente** |
| `bus/mmio` 0.1.0 | listo | hecha y aplicada | **pendiente** |
| `bus/pmbus` 0.1.0 | listo | hecha y aplicada | **pendiente** |
| `device/ltc297x` | tabla de registros lista, LTC2975 y LTC2972 (`device/ltc297x/REGISTROS.md`); driver pendiente | tabla revisada contra los dos PDF | |
| `device/max31730` | pendiente | | |
| `device/tps6287` | pendiente | | |
| SX1509B, EMC2305, Si5351, AD5593R, ADS7953 | pendiente | | |

Ningún camino que toca un bus corrió todavía: en el PC solo se probaron las
funciones puras, los caminos de error y `mmio` sobre un archivo.

## Próximo paso: pruebas en la placa

La guía completa, con el orden y los comandos, está en
[`docs/PRUEBA_EN_PLACA.md`](docs/PRUEBA_EN_PLACA.md). En resumen:

1. `test/toolchain`: dice si los binarios van dinámicos o estáticos.
2. `bus/i2c`: primero `i2c_check -q`, después un bus por vez con `-b N`.
3. `bus/mmio`: sin opciones no toca la FPGA.
4. `bus/spi`: sin opciones no emite tramas.
5. `bus/pmbus`: sin opciones no escribe nada; con la opción de páginas
   escribe solo `PAGE`.

## Qué se decide con cada resultado

- **`errno` de NACK** en DesignWare y en OpenCores (`SUMMARY ... nack_errno=`
  de `i2c_check`): decide si `i2c` ofrece una función "fue NACK".
- **Block read de `1 + max`**: si leer de más enciende `STATUS_CML` en el
  LTC2975, hay que revisar esa decisión de la sección 3 de `ideas.md`. Se
  mide con `i2c_check -b 0 -o` (campo `block_overread=`), que no está en la
  corrida normal porque puede dejar marcada la falla: se corre con acuerdo.
- **Dirección del LTC2975 C**: `0x62` o `0x5E`.
- **Chip select del DesignWare en modo 0**: si sube entre bytes, `spi`
  necesita palabras de 16 bits para el ADS7953.

## Antes de la 1.0.0 de cada transporte

- `i2c`: los cuatro requisitos de la sección 3 de `ideas.md`.
- `mmio`: confirmar que `mmio_update32` se queda (escribe siempre, y es
  peligrosa en registros que se borran escribiendo 1).
- `spi`: saber en qué nodo va el ADS7953; decidir si hacen falta velocidad
  por handle y palabras de 16 bits.
- Tap y corte en `spi` y `mmio`: hoy solo los tiene `i2c`. Se agregan si
  `board_debug` los necesita.
- Paquete `.tar.gz` por target (sección 7): `build.sh` todavía no lo arma.

## Preguntas abiertas

- **LTC2975**: las preguntas sobre la configuración del firmware y las
  discrepancias con `ideas.md` están en la sección 10 de
  [`device/ltc297x/REGISTROS.md`](device/ltc297x/REGISTROS.md). Hay que
  responderlas antes de escribir la capa funcional.
- **LTC2972**: la sección 11 de esa tabla tiene sus diferencias con el
  LTC2975, sacadas del datasheet oficial. El datasheet se contradice en siete
  lugares (valores por defecto, paginado, dos códigos): se resuelven midiendo
  en un chip real, si hay uno en alguna placa.
- Sección 8 de `ideas.md`: faltan dos tramos del texto original (marcados
  con `TODO`).
- Confirmar con el equipo de firmware la salida de
  `arm-linux-gnueabihf-gcc -v` y sus flags de compilación.
- Faltan los datasheets de EMC2305 y Si5351 en el repositorio de datasheets
  (para `i2c_check` se consultaron los del fabricante).
- Lenguaje de `board_debug` (C o Go): se decide con una prueba de concepto de
  cada uno.
- El link con el GCC 10.5 de crosstool-ng y la prueba con cgo no se hicieron.

## Para el driver del LTC2975

- La primera escritura de palabra contra un chip real conviene hacerla sobre
  `USER_DATA_04`, que es un registro de borrador sin efecto eléctrico
  (confirmarlo en el datasheet).
- Codificar un límite redondea al más cercano: puede moverse hasta medio LSB,
  a veces hacia el lado menos conservador.
- Usar `PMBUS_PEC` siempre: un chip con `pec_en` en 1 ignora en silencio una
  escritura de `PAGE` sin PEC, y la lectura siguiente devuelve el dato de
  otra página.

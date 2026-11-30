# Binarios para la placa (armv7)

Los programas de prueba ya compilados, para correr en la EVB sin tener que
armar el entorno de build. Cómo usarlos: [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md) para los transportes, y la guía de cada driver (la lista está en [`docs/LAB.md`](../../docs/LAB.md)).

Compilados con el GCC 4.8.3 Linaro 2014.04 de la imagen de `docker/` (glibc
2.19, armv7-a, hard-float). El commit del que salieron está en `VERSION`
(una línea con el hash).

| Archivo | Qué es |
|---|---|
| `toolchain_check`, `toolchain_check_static` | Chequeo del entorno de C en la placa. No toca ningún bus (`test/toolchain/`) |
| `i2c_check`, `i2c_check_static` | Prueba de `bus/i2c` |
| `spi_check`, `spi_check_static` | Prueba de `bus/spi` |
| `mmio_check`, `mmio_check_static` | Prueba de `bus/mmio` |
| `pmbus_check`, `pmbus_check_static` | Prueba de `bus/pmbus` (incluye `i2c`) |
| `ltc297x_check`, `ltc297x_check_static` | Prueba de `device/ltc297x` (guía en `device/ltc297x/LEEME.md`, sección 7) |
| `max31730_check`, `max31730_check_static` | Prueba de `device/max31730` (guía en `device/max31730/LEEME.md`, sección 7) |
| `tps6287_check`, `tps6287_check_static` | Prueba de `device/tps6287` (guía en `device/tps6287/LEEME.md`, sección 8) |
| `sx1509b_check`, `sx1509b_check_static` | Prueba de `device/sx1509b` (guía en `device/sx1509b/LEEME.md`, sección 7) |
| `ad5593r_check`, `ad5593r_check_static` | Prueba de `device/ad5593r` (guía en `device/ad5593r/LEEME.md`, sección 8) |
| `ads7953_check`, `ads7953_check_static` | Prueba de `device/ads7953` (guía en `device/ads7953/LEEME.md`, sección 7) |
| `emc2305_check`, `emc2305_check_static` | Prueba de `device/emc2305` (guía en `device/emc2305/LEEME.md`, sección 7) |
| `si5351_check`, `si5351_check_static` | Prueba de `device/si5351` (guía en `device/si5351/LEEME.md`, sección 7) |
| `m24c64_check`, `m24c64_check_static` | Prueba de `device/m24c64` (guía en `device/m24c64/LEEME.md`, sección 8) |
| `ad5710r_check`, `ad5710r_check_static` | Prueba de `device/ad5710r` (guía en `device/ad5710r/LEEME.md`, sección 7) |
| `uart_check`, `uart_check_static` | Prueba de `bus/uart` (guía en `bus/uart/LEEME.md`, «Prueba en la placa») |
| `MD5SUMS`, `SHA256SUMS` | Sumas de todos los binarios. En la placa se usa `MD5SUMS` |
| `VERSION` | Commit del que se compilaron |

Sin sufijo: linkeado dinámico (usa la glibc de la placa). `_static`: linkeado
estático. El paso 1 de la guía dice cuál usar.

Cada programa de bus imprime ese commit en su primera línea
(`i2c_check 0.1.0+<hash>`). `toolchain_check` no imprime versión: se
identifica por su suma.

## Regenerarlos

Hace falta Docker, y la primera vez internet (`docker/fetch-toolchain.sh` baja
el compilador). Desde la raíz del repositorio, con el árbol sin cambios (si
no, la versión sale con `-dirty`):

```bash
for l in bus/i2c bus/spi bus/mmio bus/pmbus bus/uart device/ltc297x device/max31730 device/tps6287 \
         device/sx1509b device/ad5593r device/ads7953 device/emc2305 device/si5351 device/m24c64 device/ad5710r; do docker/run.sh ./build.sh armv7 $l; done
docker/run.sh test/toolchain/build.sh

cp out/armv7/bin/*_check out/armv7/bin/*_check_static \
   test/toolchain/out/toolchain_check test/toolchain/out/toolchain_check_static \
   prebuilt/armv7/
git log -1 --format=%h > prebuilt/armv7/VERSION
cd prebuilt/armv7
md5sum    *_check *_check_static > MD5SUMS
sha256sum *_check *_check_static > SHA256SUMS
```

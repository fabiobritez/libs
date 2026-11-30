# Cambios de `spi`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.3.0] - sin publicar

### Agregado

- `spi_set_tap`: un callback que se llama después de cada `spi_xfer` y
  `spi_xfer16` que pasó la validación de argumentos, con el handle tomado,
  con el ancho de palabra (8 o 16), las palabras pedidas, `tx`, `rx` (solo
  si el resultado es 0) y el resultado. Uno por handle; `NULL` lo saca. Sin
  corte: en SPI no hay ACK ni timeouts del chip.
- `spi_check` comprueba el tap: ninguna llamada rechazada le llega, ve los
  dos `-EFAULT` sin trama y `NULL` lo saca (sin opciones); con `-x`, una
  llamada por transferencia con sus datos y su resultado.

## [0.2.0] - sin publicar

### Agregado

- `spi_xfer16`: un solo `SPI_IOC_MESSAGE(1)` en palabras de 16 bits
  (`uint16_t`, el valor tal como sale al cable, MSB primero), con las mismas
  reglas que `spi_xfer`; hasta 2048 palabras. Es la que se usa en un bloque
  SPI de la FPGA de 16 bits, como el del ADS7953, con una palabra por
  llamada cuando el chip necesita CS por trama.
- `spi_check -x ... -b 16`: cada palabra de `-w` sale con su propio
  `spi_xfer16`; la salida muestra palabras.

### Cambiado

- El ejemplo del ADS7953 en `LEEME.md` usa palabras de 16 bits, una por
  transferencia, el nodo por opción y los canales 4 y 2
  (`1200 1100 0000 0000`).

## [0.1.0] - sin publicar

### Agregado

- Handle opaco por nodo `spidev` (un chip select): `spi_open`, `spi_close`.
  Una segunda apertura del mismo nodo con la librería da `-EBUSY` (`flock`
  advisory, también entre procesos). `spi_close` tiene el contrato de
  `close(2)`/`free`; con el handle tomado da `-EBUSY` sin cerrar, como ayuda
  de depuración.
- Mutex recursivo por handle: `spi_lock`, `spi_unlock`.
- `spi_set_mode`: CPOL y CPHA del nodo, conservando los demás flags. Es
  estado del nodo en el kernel y persiste después de cerrar.
- `spi_xfer`: un solo `SPI_IOC_MESSAGE(1)`, full duplex, a la velocidad del
  nodo, palabras de 8 bits, hasta 4096 bytes; `tx` o `rx` pueden ser `NULL`.
- `spi_version` y las macros `SPI_VERSION_*`.
- Programa de placa `spi_check`: sin opciones no emite tramas ni escribe
  modos; `-x` exige `-M` y muestra la respuesta sin validarla. Termina con
  una línea `SUMMARY` por nodo, y da `RESULT: FAIL (nothing tested)` si no
  pudo abrir ningún nodo.

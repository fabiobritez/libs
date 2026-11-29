# Cambios de `mmio`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Handle opaco por ventana: `mmio_open`, `mmio_close`. Mapea solo las
  páginas de `[base, base + size)`, con `base` sin alinear a página y offset
  de 64 bits (`_FILE_OFFSET_BITS=64`).
- Mutex recursivo por ventana: `mmio_lock`, `mmio_unlock`.
- Accesos de 32 bits, uno por llamada: `mmio_read32`, `mmio_write32` y
  `mmio_update32` (lectura-modificación-escritura con la ventana tomada).
- `mmio_version` y las macros `MMIO_VERSION_*`.
- Pruebas de PC sobre un archivo mapeado (`test/test_mmio.c`).
- Programa de placa `mmio_check`: por defecto no accede a ningún registro de
  la FPGA; lee con `-r 0xADDR` y escribe con `-w 0xADDR=0xVAL` (hexadecimal
  con `0x` obligatorio, solo dentro del bridge).

### Cambiado (revisión, antes de publicar)

- `mmio_close` sigue el contrato de `close(2)`: el que llama garantiza que
  ningún otro hilo usa la ventana. Ya no hay contador de tomas; el `-EBUSY`
  con la ventana tomada queda solo como ayuda de depuración
  (`pthread_mutex_destroy`).
- `mmio_unlock` devuelve el `EPERM` de glibc, sin contador propio.
- Pruebas: espera de `read32`, `write32` y `update32` mientras otro hilo
  tiene la ventana, con aviso de arranque; tiempo límite con `alarm()`.
- `mmio_check`: direcciones absolutas en vez de `base:offset`, `realpath()`
  para `-d` y `-t`; sin la sección de tiempos ni la opción `-n`.

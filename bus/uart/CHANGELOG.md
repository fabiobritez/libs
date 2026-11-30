# Cambios de `uart`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Handle opaco por nodo tty: `uart_open(path, baud, &dev)` pone el puerto en
  modo crudo 8N1, sin control de flujo, con `CREAD` y `CLOCAL`, a una de las
  velocidades estándar de Linux (50 a 4000000), y relee la configuración: si
  el driver no se quedó con lo pedido, restaura la anterior y da
  `-EOPNOTSUPP`. Una velocidad sin constante `Bnnn` da `-EINVAL` sin abrir
  el nodo. Una segunda apertura del mismo nodo con la librería da `-EBUSY`
  (`flock` advisory). `uart_close` tiene el contrato de `close(2)`/`free`.
- Mutex recursivo por handle: `uart_lock`, `uart_unlock`.
- `uart_write`: entrega todos los bytes al kernel o da error; no espera a
  que salgan. `uart_drain` (`tcdrain`) espera a que el kernel se los
  entregue al driver; en `altera_uart` vuelve con uno o dos bytes todavía
  saliendo.
- `uart_read`: hasta `len` bytes o hasta que venza el tiempo total; vencer
  el tiempo no es error (`*got` corto). Un error después de leer bytes no
  los tira: se devuelven con `0`. Lee directo en el buffer de quien llama.
- `uart_flush`: descarta lo recibido sin leer.
- `uart_set_tap`: callback después de cada escritura y lectura, con los
  bytes de cada sentido y el resultado, con el handle tomado. `tx != NULL`
  marca una escritura, también una fallida sin bytes tomados.
- `uart_version` y las macros `UART_VERSION_*`.
- Pruebas de PC sobre un par de pseudoterminales del kernel (se saltean si
  no hay pty).
- Programa de placa `uart_check`: sin opciones no transmite (lo comprueba
  con `TIOCGICOUNT` desde su propio `open`, y apaga el eco y `IXOFF` apenas
  abre), no toca una consola (por la ruta real; siempre `/dev/console`,
  `/dev/tty`, `/dev/tty0`) ni un nodo abierto por otro proceso, y deja
  `termios` como lo encontró. Abrir el nodo mueve RTS y puede reescribir el
  divisor: en la guía todos los pasos son «con acuerdo». `-r` escucha;
  `-t` transmite y mide la velocidad real; `-l` prueba un lazo TX→RX con
  ráfagas, latencia e hilos.

# Cambios de `m24c64`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Librería de la EEPROM M24C64 de ST (8192 bytes, páginas de 32) desde su
  datasheet, sobre `i2c`. Entra en el contrato común con `bus i2c` y **sin
  capa de registros**: una EEPROM es memoria, no un mapa de registros
  (`LEEME.md`, sección 1).
- `m24c64_init`: dirección `0x50` a `0x57`; una lectura de dirección actual
  de un byte, sin bytes de dirección. El chip no tiene identificación:
  `init` solo comprueba que algo contesta y nunca da `-ENODEV`.
- `m24c64_read`: cualquier rango dentro de los 8192 bytes, sin dar la
  vuelta; lecturas aleatorias de hasta 256 bytes cada una, con el bus
  tomado durante toda la lectura y `buf` sin cambio en error.
- `m24c64_write`: una escritura de página por página tocada, nunca un
  roll-over; después de cada una, consulta por ACK (lectura aleatoria de un
  byte) hasta 10 ms (2 × t_W), con el bus tomado durante la página y su
  espera y libre entre páginas. `-EINPROGRESS` si el chip no contesta a
  tiempo. No lee antes ni verifica después.
- `m24c64_read_id`, `m24c64_write_id`: la página de identificación del
  M24C64-D en `addr + 8`, con A10 siempre en 0. El bloqueo de la página y la
  lectura de su estado **no se ofrecen**.
- `LEEME.md`, sección 6: el protocolo con la página del datasheet de cada
  dato, 11 dudas o huecos (D1–D11) y qué medir (M1–M5). Sección 3.1: el
  riesgo de las lecturas con dos bytes de dirección contra una EEPROM de un
  byte.
- Pruebas de PC (`test/test_m24c64.c`): partición en páginas para cada
  offset con 19 largos y vectores hechos a mano, partición de lecturas para
  cada largo, bytes de dirección (A10 en 0 en la página de identificación),
  rangos y todos los chequeos de argumentos, sin modelo del chip.
- Programa de placa `m24c64_check`: solo lectura por defecto (lecturas de
  varios tamaños y lugares, la lectura larga contra la suma de cortas, fuera
  de rango sin tocar el bus, hilos; sin imprimir el contenido salvo con
  `-d`); `-i` lee la página de identificación; `-w` escribe el complemento de
  8 bytes que cruzan un límite de página, relee, restaura y verifica, mide
  el ciclo de escritura y restaura también ante una señal. Si la escritura
  falla, espera 20 ms antes de restaurar y repite la restauración una vez
  ante un NACK; si fue rechazada en la primera página y los bytes siguen
  igual, no restaura. Ignora `SIGPIPE` mientras escribe. `-b`
  obligatorio; `-a` acepta `50` a `57`. Un control propio en el tap corta
  ante la primera transacción que el paso no tiene que emitir.

### Sin probar

- Nada de esta versión corrió todavía contra el chip.
- Sin probar en hardware aunque la guía se corra entera: `m24c64_write_id`
  (ningún paso escribe la página de identificación), y `write` de más de
  dos páginas.
- Sin probar en ningún lado: que `read` de más de 256 bytes deje `buf` sin
  cambio cuando falla una transferencia a la mitad (el camino de error con
  el buffer en la pila). Ni la prueba de PC (el bus falso no se puede tomar
  dos veces) ni la de placa lo ejercitan.

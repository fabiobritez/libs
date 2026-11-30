# Cambios de `ads7953`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.2.0] - sin publicar

### Cambiado

- `ads7953_init(dev, bus, addr)`: la forma nueva del contrato para
  `bus spi`, igual que la de I²C. El chip no se direcciona: `addr` tiene que
  ser 0, y otro valor da `-EINVAL` sin tocar el bus. Solo cambia la firma.

## [0.1.0] - sin publicar

### Agregado

- Primer dispositivo SPI del proyecto, sobre `spi` (`spi_xfer16`, una
  palabra de 16 bits por trama). Contrato común con `bus spi` y sin niveles:
  `ads7953_version` e `ads7953_init(dev, bus)`. El chip no tiene registros
  que se lean, así que no hay capa de registros.
- `ads7953_init`: guarda el handle y pone el `magic`. No emite ninguna trama
  y nunca da `-ENODEV`: el chip no se puede identificar.
- Capa funcional: `read_code` (un canal en modo manual, tres tramas) y
  `code_to_volts` (función pura, con la referencia y el rango como
  parámetros). La lectura usa la trama de modo manual con `DI11` = 0, que
  solo elige el canal, y la de «continuar» (`0x0000`); comprueba que la
  respuesta traiga el canal pedido (`-EBADMSG` si no).
- Pruebas de PC (`test/test_ads7953.c`): el armado de las tramas de los 16
  canales bit por bit, el desarmado de las 65536 palabras de respuesta, la
  conversión a voltios en los dos rangos y los argumentos inválidos.
- Programa de placa `ads7953_check`, con el nodo siempre por opción y tres
  niveles: sin tramas, tramas de «continuar» (`-c`) y lectura de canales
  (`-r`, al menos dos distintos). Vigila cada `ioctl` de `spidev` antes de
  que llegue al nodo.
- `examples/reference/adc.h` y `adc.c`: lectura de una tabla de canales de
  la placa y su tensión.

### Cambiado (antes de publicar, después de la primera revisión)

- Sale `read_codes`: la librería lee un canal por llamada, como el
  firmware, y el bucle lo hace la aplicación.
- El header y la guía dicen solo lo que prueba el control del canal: que la
  respuesta trae el canal pedido; no que haya un chip ni la latencia.
  `code_to_volts` ya no promete el `float` más cercano.
- `ads7953_check`: después de cada trama suelta y vuelve a tomar el handle
  con una pausa, para que la prueba de hilos detecte una lectura sin
  `spi_lock`; el nivel `-r` con un solo canal distinto termina como no
  concluyente; las pruebas de fallas usan `read_code`.
- `examples/reference/adc.c` lee con `read_code` en un bucle.
- `REGISTROS.md`: textos viejos sobre `spi_set_mode`, `spi_xfer16`, el
  error del nibble (`-EBADMSG`) y la guía de `spi`.

### Sin probar

- Nada de esta versión corrió todavía en hardware.

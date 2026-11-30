# Cambios de `tps6287`

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
las versiones, [SemVer](https://semver.org/lang/es/). Hasta la `1.0.0` la API
puede cambiar.

## [0.1.0] - sin publicar

### Agregado

- Capa de registros con el contrato común de dispositivos (`bus i2c`,
  niveles `registers` y `values`): los cinco registros del chip (`VSET`,
  `CONTROL1`, `CONTROL2`, `CONTROL3`, `STATUS`), de un byte y sin páginas.
  `reg_count`, `reg_at`, `reg_find`, `read_reg`, `write_reg`, `update_reg`,
  `decode`, `encode`, `read_value`, `write_value`. Flags: `DANGER` y
  `EFFECT` en `VSET`, `CONTROL1` y `CONTROL2`; `EFFECT` en `CONTROL3`;
  `LIVE` y `READ_EFFECT` en `STATUS`; `FMT_SCALED` y `CONTEXT` en `VSET`.
- Conversión entre `VSET` y voltios en los cuatro rangos de `VRANGE`, con
  `CONTROL2` leído en la misma toma del bus cada vez; nada se guarda en la
  instancia. `decode` y `encode` dan `-EOPNOTSUPP`. Codificar redondea al
  código más cercano; fuera de los 256 códigos del rango actual, `-ERANGE`
  sin escribir.
- `tps6287_init`: identificación débil, solo con lecturas (`0xFE` y `0xFF`
  en `00h`, y los bits que el datasheet da en 0 de `CONTROL1` a
  `CONTROL3`); nunca lee `STATUS`. `-ENODEV` fuera de `0x44`–`0x47` sin
  tocar el bus.
- Capa funcional: `get_vout`, `set_vout` (sin cambiar el rango) y
  `read_status` (lee y borra).
- Pruebas de PC (`test/test_tps6287.c`) y programa de placa
  `tps6287_check` con cuatro niveles: solo lectura, `STATUS`, reescritura
  de `VSET` con el mismo código y un paso de un código hacia abajo con
  vuelta al original.
- `examples/reference/vcore.h` y `vcore.c`: los tres reguladores de núcleo
  de la placa de referencia en su tensión nominal.

### Cambiado (antes de publicar, después de la primera revisión)

- `tps6287_check`: después de un aborto no llama más a la librería salvo
  para volver `VSET` al original, y lista cada escritura posterior
  (`AFTER ABORT`); un `state=error` en `init` cuenta como falla; una señal
  antes de armar `-w` o `-d` no escribe nada, y el `SUMMARY` dice
  `interrupted`; `-w` ejercita también `write_value` y `update_reg` (máscara
  0). Salen la opción `-t`, la `h` de `getopt` y el manejador de `SIGPIPE`.
- Pruebas de PC: empates exactos (0,40625 V en `01` es 2, 0,5625 V en `10`
  es 32, 0,421875 V en `00` es 18), el `float` más cercano a cada medio paso
  de los cuatro rangos, y la decodificación de los 256 códigos de cada rango
  comparada con el `float` más cercano al valor exacto.
- Header y guía: `-ERANGE` de una tensión sale después de leer `CONTROL2`;
  "escrito para" la TPS6287B30LA0, sin prueba en hardware; `-ENODEV` por
  bits que el datasheet da en 0. La guía advierte que el paso 3 (`-w`) puede
  escribir otro código si la librería está mal.
- `src/tps6287.c` sin `_POSIX_C_SOURCE`. `examples/reference/vcore.h`
  incluye `tps6287.h`, sin `VC_BUS`, y dice que `vcore_configure` corta en
  el primer error.

### Sin probar

- Nada de esta versión corrió todavía en hardware.
- Se escribió para la variante **TPS6287B30LA0** (arranca en el rango `01`,
  paso de 2,5 mV). Las otras variantes con I2C (B10 a B25; LA0, HA0, JE2)
  comparten el mapa de registros según el datasheet, pero **no se probaron**;
  las HA0 y JE2 arrancan en otro rango y a 0,8 V o más.

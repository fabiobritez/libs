# Pendientes

Estado al 2026-11-30.

## Estado

| Pieza | Código | Revisión | Prueba en la placa |
|---|---|---|---|
| `test/toolchain` | listo | — | pasó (otra placa) |
| `bus/i2c` 0.1.0 | listo | hecha y aplicada | pasó (otra placa) |
| `bus/spi` 0.1.0 | listo | hecha y aplicada | pasó (otra placa) |
| `bus/mmio` 0.1.0 | listo | hecha y aplicada | pasó (otra placa) |
| `bus/pmbus` 0.1.0 | listo | hecha y aplicada | pasó (otra placa) |
| `device/ltc297x` 0.1.1 | listo (LTC2975 y LTC2972; el LTC2972 no se probó nunca). La 0.1.1 saca `0xB5` de la tabla del LTC2975: el chip no acepta leerlo | dos pasadas, aplicadas; la corrección, una | el paso `-p` dio 4 `FAIL` con la 0.1.0 y pasó con la 0.1.1 (ver abajo); del resto de la guía (`device/ltc297x/LEEME.md`, sección 7) falta el detalle |
| `device/max31730` 0.1.0 | listo | hecha y aplicada | **pendiente**: guía en `device/max31730/LEEME.md`, sección 7 |
| `device/tps6287` 0.1.0 | listo, para la variante LA0 (las demás no se probaron) | hecha y aplicada | **pendiente**: guía en `device/tps6287/LEEME.md`, sección 8 |
| `bus/spi` 0.2.0 | agrega `spi_xfer16` (palabras de 16 bits) | hecha y aplicada | **pendiente** |
| `bus/spi` 0.3.0 | agrega `spi_set_tap` (un tap como el de `i2c`) | hecha y aplicada | **pendiente**: `spi_check`, sin opciones y con `-x` |
| `bus/uart` 0.1.0 | listo; flujo de bytes sobre una tty (`altera_uart`, `/dev/ttyALn`). Las pruebas de PC usan un pseudoterminal del kernel | hecha y aplicada (contrastada con el fuente del driver de Linux 4.1) | **pendiente**: `uart_check` sin opciones (con acuerdo); después `-t` y `-l` (con acuerdo). Guía en `bus/uart/LEEME.md` |
| `device/sx1509b` 0.1.0 | listo; `set_lines` sin probar en hardware | hecha y aplicada | **pendiente**: guía en `device/sx1509b/LEEME.md`, sección 7 |
| `device/ad5593r` 0.2.1 | listo; rehecha como librería de un chip según el datasheet. `set_function` y `set_lines` sin probar en hardware. La 0.2.1 escribe el bit de drenador abierto antes de hacer salida al pin: el paso `-g` midió que el chip lo guarda (`bit_kept=yes`) | hecha y aplicada; el cambio de orden, una | **pendiente**: guía en `device/ad5593r/LEEME.md`, sección 8 |
| `device/ads7953` 0.2.0 | listo (0.2.0: solo cambia la firma de `init`, que recibe `addr` = 0) | hecha y aplicada | **pendiente**: guía en `device/ads7953/LEEME.md`, sección 7 |
| `device/emc2305` 0.1.1 | listo; `set_target_rpm` sin probar en hardware. La 0.1.1 informa 0 RPM en toda lectura con el byte alto en `0xFF` | hecha y aplicada; la corrección, una | el paso de solo lectura corrió con la 0.1.0 (ver abajo); **pendiente** repetirlo con la 0.1.1 y medir un ventilador girando |
| `device/si5351` 0.1.0 | listo, para Si5351A/B/C en 10-MSOP y 20-QFN (nota AN619). Los `set_` y `reset_pll` sin probar en hardware: ningún paso de placa cambia un reloj | dos revisores, aplicada | **pendiente**: guía en `device/si5351/LEEME.md`, sección 7 |
| `device/m24c64` 0.1.0 | listo; EEPROM, sin capa de registros (es memoria). `write_id` sin probar en hardware: ningún paso escribe la página de identificación | hecha y aplicada | **pendiente**: guía en `device/m24c64/LEEME.md`, sección 8 |
| `device/ad5710r` 0.2.0 | listo, para el AD5710R (el AD5711R no se distingue por registros). Todos los `set_`, `load_dac`, `reset` y las escrituras de dos bytes sin probar en hardware: ningún paso de placa cambia una salida | dos revisores, aplicada | **pendiente**: guía en `device/ad5710r/LEEME.md`, sección 7 |

## Resultado en la placa (2026-11-29)

Los cuatro transportes corrieron sobre hardware, en una placa distinta de la
de referencia, con los binarios de `prebuilt/armv7/`. El
resultado lo informó quien corrió las pruebas; **las salidas (`.txt`) todavía
no están en este repositorio ni las vio quien mantiene este documento**.

| Qué se quería saber | Resultado informado |
|---|---|
| ¿Arrancan los binarios del GCC 4.8.3? | Sí, con link dinámico |
| ¿El código del GCC 4.8.3 calcula igual que en el PC? | Sí: CRC-8, PEC y los 65536 códigos L11 y L16 |
| `errno` de NACK | DesignWare `-EREMOTEIO` (121), OpenCores `-EIO` (5) |
| Contrato (`0` o `-errno`, salidas sin cambio en error) | Se cumple en tres buses I2C y tres nodos SPI |
| Exclusión entre hilos y segunda apertura | Los hilos no se pisan; la segunda apertura da `-EBUSY` |
| PMBus con un LTC2975 real | PEC, `PAGE` y block read de largo exacto bien; cuatro hilos con páginas distintas sin cruces |
| Chip I2C que no es PMBus | MAX31730: lecturas de byte y de palabra, y prueba con hilos |
| `mmio` sobre `0xFF200000` | Mapea 2 MB |

Sin informar todavía:

- la medición de lectura de más (`i2c_check -b 0 -o`, campo
  `block_overread=`);
- el valor de `pec_en` de cada LTC2975 (`SUMMARY` de `pmbus_check`);
- qué chips encontró cada bus, y la dirección del tercer LTC2975;
- ninguna prueba de SPI con tramas ni de `mmio` con accesos.

## Resultado en la placa: `ltc297x_check -p` (2026-11-30)

Corrió sobre un LTC2975 real con los binarios de la 0.1.0. Lo informó quien
corrió la prueba; **las salidas (`.txt`) no están en este repositorio ni las
vio quien mantiene este documento**.

| Qué se quería saber | Resultado informado |
|---|---|
| ¿`PAGE` queda como estaba? | Sí |
| ¿Cuatro hilos con páginas distintas se cruzan? | No: la prueba de hilos pasa |
| ¿Se leen todos los registros paginados? | No: `0xB5` (`MFR_LTC_RESERVED_1`) da NACK en las cuatro páginas, y el paso da 4 `FAIL`, uno por página. El datasheet lo lista como legible |

La 0.1.1 saca ese registro reservado de la tabla del LTC2975, y con ella el
paso pasó (informado el mismo día). Sin informar todavía:

- si esas lecturas rechazadas dejaron marcado el bit 7 de `STATUS_CML` y
  bajaron `ALERTB` (puede verse en el `STATUS_WORD` de las páginas 1 a 3 de
  esa misma salida);
- si `0xBC` (`MFR_LTC_RESERVED_2`), el otro reservado paginado, se leyó sin
  error: el informe no lo nombra.

## Resultado en la placa: librerías de dispositivo (2026-11-30)

Lo informó el dueño, en resumen: **las demás pruebas pasaron, y las
mediciones y las correcciones salieron bien**. Falta el detalle (qué chips,
qué pasos, si se corrieron los pasos con acuerdo, y los valores de cada
medición): hasta
tenerlo, la tabla de estado de arriba no se cambia para las otras librerías.

Lo que sí se informó con datos, del EMC2305 y del AD5593R:

| Qué se quería saber | Resultado informado |
|---|---|
| ¿Qué cuenta da un canal sin ventilador? | `0xFFF0` (cuenta 8190) en los cinco canales, cuatro de ellos sin ventilador. No es el máximo (8191) que se había deducido |
| ¿Qué informaba la librería? | 480,1 RPM en los cinco, con la 0.1.0. Corregido en la 0.1.1: byte alto `0xFF` es 0 RPM |
| AD5593R: ¿guarda el bit de drenador abierto de un pin que no es salida? | Sí (`bit_kept=yes`, paso `-g`, un chip y un pin). Que el pin arranque en drenador abierto sigue sin medir: hace falta osciloscopio |
| ¿Las RPM son la velocidad real? | Sin medir: el canal que debería tener ventilador leyó igual que los vacíos, así que no hubo ninguna velocidad real con la que comparar |

## Cómo se corren las pruebas en la placa

La guía completa, con el orden y los comandos, está en
[`docs/PRUEBA_EN_PLACA.md`](docs/PRUEBA_EN_PLACA.md). En resumen:

1. `test/toolchain`: dice si los binarios van dinámicos o estáticos.
2. `bus/i2c`: primero `i2c_check -q`, después un bus por vez con `-b N`.
3. `bus/mmio`: sin opciones no toca la FPGA.
4. `bus/spi`: sin opciones no emite tramas.
5. `bus/pmbus`: sin opciones no escribe nada; con la opción de páginas
   escribe solo `PAGE`.

## Qué se decide con cada resultado

- **`errno` de NACK**: medido, y es distinto en cada adaptador (`-EREMOTEIO`
  en DesignWare, `-EIO` en OpenCores). Queda por decidir si `i2c` ofrece una
  función "fue NACK". Ojo: en OpenCores `-EIO` es también el código de
  cualquier otro error del adaptador, así que ahí no se puede distinguir un
  NACK de un arbitraje perdido.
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
- Tap en `mmio`: se agrega si `board_debug` lo pide. Corte, ni en `spi` ni
  en `mmio`.
- El tap de `i2c` se llama después de copiar lo recibido: si quien llama
  usa el mismo buffer para enviar y recibir, el tap ve lo enviado ya
  sobrescrito. El de `spi` no tiene ese detalle.
- Paquete `.tar.gz` por target (sección 7): `build.sh` todavía no lo arma.

## Preguntas abiertas

- **Ejemplo**: los nombres de red de `examples/reference/board.c` son
  marcadores; hay que reemplazarlos con los del esquemático. No se sabe si
  las redes de núcleo que supervisa el LTC2975 son las mismas que alimentan
  los TPS6287: si lo son, el modo `configure` del ejemplo las toca desde los
  dos chips.
- **TPS6287**: `i2c_check` hace una lectura suelta en `0x45`, que es una
  dirección posible del chip; si hubiera uno ahí podría borrarle el estado.

- **LTC2972**: la sección 11 de esa tabla tiene sus diferencias con el
  LTC2975, sacadas del datasheet oficial. El datasheet se contradice en siete
  lugares (valores por defecto, paginado, dos códigos): se resuelven midiendo
  en un chip real, si hay uno en alguna placa.
- Sección 8 de `ideas.md`: faltan dos tramos del texto original (marcados
  con `TODO`).
- Confirmar con el equipo de firmware la salida de
  `arm-linux-gnueabihf-gcc -v` y sus flags de compilación.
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

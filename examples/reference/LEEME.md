# `examples/reference`: aplicación de ejemplo

Una aplicación de referencia: muestra cómo se usan las librerías, con
valores de referencia que cada aplicación reemplaza por los de su placa. No
describe ninguna placa en particular. No es una librería: no se versiona
como API y no entra en los paquetes.

## Archivos

- `board.h`, `board.c`: la descripción de la placa de quien usa el ejemplo,
  para leer al lado del esquemático; son valores de referencia, a
  reemplazar. Qué bus usa cada chip y en qué dirección está, qué red maneja
  cada canal del LTC2975 y su nominal, los límites como fracción del
  nominal, qué mide cada canal del
  MAX31730, la tensión nominal de cada TPS6287, la red de cada línea de los
  SX1509B y de cada pin de los AD5593R, los canales, la referencia y el
  rango del ADS7953, qué canal del EMC2305 maneja cada ventilador y con
  cuántos polos, el bus, la dirección, el cristal y las salidas usadas
  del Si5351, la dirección del M24C64 y el bloque que se lee, y el nodo, la
  dirección, la referencia y las salidas usadas del AD5710R. Todo lo que
  es de la placa vive acá; los drivers solo ven chips, canales y voltios. Los nombres de
  red son marcadores a reemplazar con los del esquemático, y el mapeo de
  canales y direcciones hay que confirmarlo con él. El bus de los AD5593R y
  las referencias y el rango de los conversores también son marcadores, y
  lo mismo los canales con ventilador del EMC2305 y sus polos, el bus,
  el cristal y las salidas del Si5351, la dirección y el bloque del M24C64,
  y el nodo, la dirección, la referencia y las salidas del AD5710R.
- `power.h`, `power.c`: los tres LTC2975. Escribe en cada canal la
  configuración de referencia, con las funciones `set_` de `ltc297x` (lee
  antes los límites de temperatura para conservar `UT_WARN_LIMIT`, que esa
  configuración no fija), e imprime la entrada y la telemetría de cada riel.
- `thermal.h`, `thermal.c`: el MAX31730. Solo lee: límites, THERM y modo
  dependen de la placa. Imprime las cuatro temperaturas, o «diode fault»
  en un canal remoto con falla de diodo.
- `vcore.h`, `vcore.c`: los tres TPS6287. Deja cada regulador en su nominal
  con `tps6287_set_vout`, sin tocar rango, rampa ni enable, e imprime la
  tensión pedida a cada uno (no es una medición: el chip no mide).
- `gpio.h`, `gpio.c`: los dos SX1509B. Solo leen: imprimen la dirección y
  el nivel de cada línea. No escriben dirección, nivel ni pull, porque una
  línea puede ser un enable o un reset.
- `analog.h`, `analog.c`: un AD5593R ya seleccionado. Lo identifica,
  imprime la función de cada pin tal como está configurado y lee las
  entradas analógicas. La única escritura es `ADC_SEQ`, para convertir.
- `adc.h`, `adc.c`: el ADS7953 (SPI). Lee cada canal en modo manual y lo
  imprime en voltios, en el pin. No programa el chip.
- `fans.h`, `fans.c`: el EMC2305. Solo lee: cómo se maneja cada ventilador
  depende de la placa. Imprime el drive (%) y las RPM de cada ventilador
  de `board.c`. No lee los registros de estado, que se borran al leerse.
- `clocks.h`, `clocks.c`: el Si5351. Solo lee: sus relojes pueden alimentar
  al resto de la placa. Imprime los bits de pérdida de enganche y de señal
  tal como los lee, marcando a qué variante aplica cada uno (`LOL_B` al
  Si5351A/C, `LOS_CLKIN` al Si5351C), y de cada salida de `board.c` si está
  habilitada y a qué frecuencia la deja la configuración, calculada con la
  frecuencia del cristal de `board.h` (el chip no la sabe). Una salida sin
  divisores válidos imprime el error (`Numerical result out of range`) y el
  programa sigue.
- `eeprom.h`, `eeprom.c`: el M24C64. Solo lee: lo que guarda la EEPROM es
  de la aplicación. Comprueba que algo contesta en la dirección de
  `board.h` (el chip no tiene identificación) e imprime en hexa el bloque
  de `board.h`, 32 bytes desde el 0. No escribe nunca, tampoco en
  `configure`.
- `dac.h`, `dac.c`: el AD5710R (SPI). Solo lee: sus salidas manejan cargas
  reales, de hasta 50 mA cada una. Imprime las banderas de estado (leerlas
  no las borra), la referencia y el rango VDAC, y de cada salida de
  `board.c` el tipo (IDAC o VDAC), si está habilitada, el código y su valor:
  en mA, o en V con la tensión de `VREF` de `board.h` (el chip no la sabe).
  Ningún `set_`: no cambia ninguna salida, tampoco en `configure`.
- `main.c`: abre cada bus I2C y cada nodo SPI una sola vez (`/dev/i2c-0` para
  los LTC2975 y el MAX31730, `/dev/i2c-1` para los TPS6287, los SX1509B y el EMC2305,
  `/dev/spidev2.0` para el ADS7953, `/dev/i2c-2` para el Si5351, el mismo
  `/dev/i2c-0` para el M24C64 y `/dev/spidev2.1` para el AD5710R) y le pasa
  el handle a cada parte. Si el Si5351 comparte bus con otra parte, se le
  pasa ese mismo handle: `i2c_open` da `-EBUSY` la segunda vez.

## Modos

- `reference`, sin argumentos: identifica los chips e imprime potencia,
  temperaturas, tensiones de núcleo, las líneas de los expansores, los
  ventiladores, los canales del ADC, las salidas de reloj, un bloque de la
  EEPROM y las salidas del DAC. **No escribe
  configuración**, pero tiene dos efectos:
  leer el nivel de las líneas de un SX1509B le borra las interrupciones
  pendientes (también para cualquier otro programa que use el chip), y
  leer un canal del ADS7953 deja ese canal seleccionado en el chip.
- `reference configure`: **escribe** la configuración de referencia (límites y
  `VOUT_COMMAND` de los LTC2975, `VSET` de los TPS6287) y después lee como
  el modo anterior. Al EMC2305, al Si5351, al M24C64 y al AD5710R no les
  escribe nada.
- `reference analog`: solo los tres AD5593R. No corre por defecto porque
  los tres responden en la misma dirección y la selección de cada uno (el
  pin `A0`) es de la aplicación y todavía no está escrita: hasta entonces
  lee los chips que respondan juntos.

La primera línea de la salida dice en qué modo corre. Cada parte imprime
lo suyo o `FAILED` (un bus que no abre, un chip que no responde), y el
programa sigue con la siguiente; sale con 1 si alguna falló.

## Advertencias

- No correr `configure` en una placa sin el acuerdo de la persona
  responsable: cambia límites y tensiones de reguladores en funcionamiento.
  En un canal encendido del LTC2975, un límite o un `VOUT_COMMAND` nuevo
  pueden dispararle la protección de sobre o subtensión y apagarlo:
  configurar con los canales apagados. En el TPS6287 la salida sigue con la
  rampa, y el cambio puede bajar el pin PG un instante.
- Varios valores de referencia del LTC2975 quedan fuera de lo que
  especifica el datasheet: `device/ltc297x/REGISTROS.md`, sección 8, y los
  comentarios de `board.c`. `VOUT_MAX` es igual a la falla de sobretensión,
  para que ningún comando la supere.
- Las RPM salen de los polos de `board.c`, que son marcadores: con otros
  polos el número está mal. 0 RPM es una lectura con el byte alto en `0xFF`: un
  canal sin ventilador y, por deducción, un ventilador parado o más lento
  que el rango.
- Una temperatura remota vale solo si la lectura anterior de Diode Fault
  Status (de este programa o de cualquier otro) fue hace al menos un ciclo de
  conversión (350 ms), y nunca antes de la primera conversión. Leer ese
  registro lo borra para todos los que leen el chip.
- La librería del M24C64 es para una memoria de dos bytes de dirección: en
  `board.h` va una dirección donde se sabe que hay un M24C64, no una EEPROM
  de un byte de dirección (`device/m24c64/LEEME.md`, sección 3.1).

## Compilar

Solo para ver que compila y linkea; no se corre acá. Hacen falta antes los
builds de las diez librerías de dispositivo:

```bash
docker/run.sh ./build.sh armv7 device/ltc297x
docker/run.sh ./build.sh armv7 device/max31730
docker/run.sh ./build.sh armv7 device/tps6287
docker/run.sh ./build.sh armv7 device/sx1509b
docker/run.sh ./build.sh armv7 device/ad5593r
docker/run.sh ./build.sh armv7 device/ads7953
docker/run.sh ./build.sh armv7 device/emc2305
docker/run.sh ./build.sh armv7 device/si5351
docker/run.sh ./build.sh armv7 device/m24c64
docker/run.sh ./build.sh armv7 device/ad5710r
docker/run.sh examples/reference/build.sh armv7
```

Lo mismo con `x86_64`. La salida queda en `out/<target>/examples/reference`.

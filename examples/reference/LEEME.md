# `examples/reference`: aplicación de ejemplo

Cómo usa una aplicación las librerías en la placa de referencia. No es una
librería: no se versiona como API y no entra en los paquetes.

## Archivos

- `board.h`, `board.c`: la descripción de la placa, para leer al lado del
  esquemático. Qué bus usa cada chip y en qué dirección está, qué red maneja
  cada canal del LTC2975 y su nominal, los límites del firmware como
  fracción del nominal (`ideas.md`, sección 6), qué mide cada canal del
  MAX31730 y la tensión nominal de cada TPS6287. Todo lo que es de la placa
  vive acá; los drivers solo ven chips, canales y voltios. Los nombres de
  red son marcadores a reemplazar con los del esquemático, y el mapeo de
  canales y direcciones hay que confirmarlo con él.
- `power.h`, `power.c`: los tres LTC2975. Configura cada canal como lo hace
  hoy el firmware, con las funciones `set_` de `ltc297x` (lee antes los
  límites de temperatura para conservar `UT_WARN_LIMIT`, que el firmware no
  escribe), e imprime la entrada y la telemetría de cada riel.
- `thermal.h`, `thermal.c`: el MAX31730. Solo lee: no se sabe qué configura
  hoy el firmware en este chip (`device/max31730/REGISTROS.md`, P8 y P9).
  Imprime las cuatro temperaturas, o «diode fault» en un canal remoto con
  falla de diodo.
- `vcore.h`, `vcore.c`: los tres TPS6287. Deja cada regulador en su nominal
  con `tps6287_set_vout`, sin tocar rango, rampa ni enable, e imprime la
  tensión pedida a cada uno (no es una medición: el chip no mide).
- `main.c`: abre cada bus una sola vez (`/dev/i2c-0` para los LTC2975 y el
  MAX31730, `/dev/i2c-1` para los TPS6287) y le pasa el handle a cada parte.

## Modos

- `reference`, sin argumentos: identifica los chips e imprime potencia,
  temperaturas y tensiones de núcleo. **No escribe nada.**
- `reference configure`: **escribe** la configuración (límites y
  `VOUT_COMMAND` de los LTC2975, `VSET` de los TPS6287) y después lee como
  el modo anterior.

La primera línea de la salida dice en qué modo corre. Ante el primer error
(un bus que no abre, un chip que no responde) el programa lo informa y sale
con 1.

## Advertencias

- No correr `configure` en una placa sin el acuerdo de la persona
  responsable: cambia límites y tensiones de reguladores en funcionamiento.
  En un canal encendido del LTC2975, un límite o un `VOUT_COMMAND` nuevo
  pueden dispararle la protección de sobre o subtensión y apagarlo:
  configurar con los canales apagados. En el TPS6287 la salida sigue con la
  rampa, y el cambio puede bajar el pin PG un instante.
- La configuración del LTC2975 se reproduce tal como está, aunque varios
  valores quedan fuera de lo que especifica el datasheet:
  `device/ltc297x/REGISTROS.md`, secciones 8 y 10 (preguntas P1 a P4), y
  los comentarios de `board.c`.
- Una temperatura remota vale solo si la lectura anterior de Diode Fault
  Status (de este programa o del firmware) fue hace al menos un ciclo de
  conversión (350 ms), y nunca antes de la primera conversión. Leer ese
  registro lo borra para todos los que leen el chip.

## Compilar

Solo para ver que compila y linkea; no se corre acá. Hacen falta antes los
builds de las tres librerías de dispositivo:

```bash
docker/run.sh ./build.sh armv7 device/ltc297x
docker/run.sh ./build.sh armv7 device/max31730
docker/run.sh ./build.sh armv7 device/tps6287
docker/run.sh examples/reference/build.sh armv7
```

Lo mismo con `x86_64`. La salida queda en `out/<target>/examples/reference`.

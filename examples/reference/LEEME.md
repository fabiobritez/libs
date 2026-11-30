# `examples/reference`: aplicación de ejemplo (parte de potencia)

Cómo usa una aplicación las librerías en la placa de referencia. No es una
librería: no se versiona como API y no entra en los paquetes.

- `board.h`, `board.c`: la descripción de la placa, para leer al lado del
  esquemático. Qué LTC2975 está en qué dirección, qué red maneja cada canal,
  su nominal, y los límites del firmware como fracción del nominal
  (`ideas.md`, sección 6). Todo lo que es de la placa vive acá; los drivers
  solo ven chips, canales y voltios.
- `power.c`: lo que el firmware hace hoy con cada canal, escrito con la capa
  funcional de `ltc297x` (las funciones `set_`; lee antes los límites de
  temperatura para conservar `UT_WARN_LIMIT`, que el firmware no escribe), y
  la lectura de la telemetría. Con un canal encendido, cambiarle la tensión o los límites puede
  dispararle la protección de sobre o subtensión y apagarlo: configurar con
  los canales apagados.
- `main.c`: sin argumentos solo lee (identifica los chips e imprime la
  telemetría); con `configure` **escribe** la configuración. No correr
  `configure` en una placa sin el acuerdo de la persona responsable: cambia
  límites y `VOUT_COMMAND` de reguladores en funcionamiento.

La configuración se reproduce tal como está, aunque varios valores quedan
fuera de lo que especifica el datasheet: `device/ltc297x/REGISTROS.md`,
secciones 8 y 10 (preguntas P1 a P4), y los comentarios de `board.c`. El
mapeo de canales a redes hay que confirmarlo con el esquemático, y los
nombres de red son marcadores a reemplazar con los de ese esquemático.

Compilar, solo para ver que linkea (hace falta el build del driver antes):

```bash
docker/run.sh ./build.sh armv7 device/ltc297x
docker/run.sh examples/reference/build.sh armv7
```

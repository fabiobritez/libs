# Dudas abiertas

Lista corta de lo que está sin responder y frena o condiciona algo. El
detalle de cada chip, con la página del datasheet, está en la sección de
dudas de su `REGISTROS.md`. Estado al 2026-11-30.

Cómo leer la columna "Quién":

- **Dueño**: una decisión o un dato que solo tiene quien conoce las placas.
- **Firmware**: se responde leyendo el código del firmware; lo busca quien
  corre las pruebas en el laboratorio (ver [`docs/LAB.md`](docs/LAB.md)).
- **Medir**: se responde con una prueba en la placa.

## Para decidir

| # | Duda | Quién |
|---|---|---|
| 1 | `VOUT_MAX` del LTC2975 está en ×1,8 del nominal, por encima de la falla de sobretensión (×1,40). ¿Es a propósito? | Dueño |
| 2 | `VIN_ON` y `VIN_OFF` del LTC2975 en 3,1 y 2,9 V: el chip especifica su exactitud desde 4,5 V. ¿Cómo están conectados VIN_SNS y la alimentación del chip? | Dueño |
| 3 | Los límites de las tensiones de núcleo (0,77 y 0,33 V) quedan fuera del rango donde el supervisor rápido del LTC2975 tiene exactitud especificada (0,8 a 3,8 V). ¿Se acepta? | Dueño |
| 4 | El −40 °C del LTC2975: ¿es el límite de falla, el de aviso o los dos? El ejemplo lo toma como el de falla | Dueño / Firmware |
| 5 | ¿`i2c` ofrece una función que diga si un error fue un NACK? Quedó en esperar a que una librería la necesite. `ltc297x` reconoce el NACK por su cuenta (tres códigos) | Dueño |
| 6 | Tap y corte en `spi` y `mmio`: hoy solo los tiene `i2c`. ¿Los va a necesitar la herramienta de bring-up? | Dueño |
| 7 | Paquete `.tar.gz` por target y repositorio de paquetes: sin definir | Dueño |
| 7b | `sx1509b` tiene funciones para escribir las 16 salidas y la dirección, pero hoy ningún ejemplo las usa y la de salidas no se prueba en hardware (no se sabe qué maneja cada línea). ¿Se quedan en la librería o salen hasta que un uso las pida? Hoy se quedan | Dueño |
| 7c | `ad5593r` quedó con leer una entrada analógica y escribir y releer una salida analógica. Los pines digitales y la temperatura salieron de la capa funcional (se alcanzan por registros) hasta que un uso los pida. ¿Está bien ese recorte? | Dueño |
| 7d | `ads7953` lee un canal por llamada, como el firmware. El programa de prueba intercepta él mismo las llamadas al kernel para frenar tramas no permitidas, porque `spi` no tiene un punto de observación como el de `i2c` (ver la 6) | Dueño |

## Datos de las placas que faltan

| # | Duda | Quién |
|---|---|---|
| 8 | Dirección del tercer LTC2975: `0x62` o `0x5E`. Se resuelve leyendo `MFR_PADS`; el programa de prueba ya prueba las dos | Medir |
| 9 | ¿Hay algún LTC2972 en alguna placa? La librería lo soporta pero no se probó nunca | Firmware |
| 10 | TPS6287: ¿qué placas lo tienen, y en qué bus y direcciones? En la variante LA0, de las tres direcciones de la placa de referencia solo `0x47` arranca en 0,55 V; las otras dos arrancan en 0,525 y 0,575 V, así que el firmware tiene que estar corrigiendo la tensión | Firmware |
| 11 | ¿Las tensiones de núcleo que supervisa el LTC2975 son las mismas que alimentan los TPS6287? Si lo son, el modo `configure` del ejemplo las toca desde los dos chips | Dueño / Firmware |
| 12 | MAX31730: ¿cuáles de los tres canales remotos tienen diodo, y qué mide cada uno? ¿Qué hace hoy el firmware con el chip (umbrales, alertas)? | Firmware |
| 13 | SX1509B: qué maneja cada una de las 16 líneas de cada chip; cuáles son entradas y cuáles salidas; a qué van `NINT`, `NRESET` y `OSCIO` | Firmware |
| 14 | AD5593R: cómo está configurado cada canal de cada chip (entrada analógica, salida analógica, digital); si usan referencia interna o externa y de cuánto; qué registro de la FPGA maneja el pin `A0` que los selecciona | Firmware |
| 15 | ADS7953: qué mide cada canal, qué referencia y qué rango; si las lecturas del firmware reprograman el rango en cada trama | Firmware |
| 16 | Nombres de red del ejemplo (`examples/reference/board.c`): hoy son marcadores | Dueño |

## Para medir en la placa

| # | Duda | Quién |
|---|---|---|
| 17 | Salidas de las pruebas de transportes: lo anotado en `PENDIENTES.md` sale de un resumen, no de los `.txt` | Dueño |
| 18 | ¿Leer de más en un block read deja marcada una falla en el LTC2975? (`i2c_check -b 0 -o`, con acuerdo) | Medir |
| 19 | Valor de `pec_en` en cada LTC2975, y qué hace el chip con una escritura sin PEC cuando está en 1 | Medir |
| 20 | `MFR_VOUT_PEAK` del LTC2975 después de un borrado: el datasheet dice `0xF800`, que en su formato serían 7,75 V | Medir |
| 21 | TPS6287: qué hace el chip al recibir el mismo código que ya tiene (¿inicia una rampa, mueve PG?) | Medir |
| 22 | SX1509B: si el latch de salida guarda lo que se escribe mientras la línea es entrada (decide si hay un pulso al pasarla a salida) | Medir |
| 23 | AD5593R: qué hace un pin cuando ninguna función lo reclama, y si cambiar el modo de carga del DAC copia valores pendientes | Medir |

## Riesgos conocidos, sin acción pendiente

- **Dos chips en una misma dirección.** Con tres AD5593R separados por un
  solo pin de dirección, los dos no seleccionados responden juntos en la otra
  dirección. Ninguna lectura lo detecta: depende de que la aplicación
  seleccione bien. El escaneo de `i2c_check` no debería tocar esa dirección
  en la placa que los tenga.
- **`i2c_check` hace una lectura suelta en `0x45`**, que es una dirección
  posible de un TPS6287: si hubiera uno ahí podría borrarle el estado.
- **Un `set_` no consulta el estado del chip.** Cambiar la tensión o los
  límites de un canal encendido del LTC2975 puede dispararle la protección y
  apagarlo. Está comentado junto a la función.
- **ADS7953 en un nodo de 16 bits.** En el bloque SPI de la FPGA cada palabra
  es una trama de 16 bits. Con transferencias de 8 bits cada byte saldría
  como una trama propia: en ese nodo solo se usa la transferencia de 16 bits
  de `spi`.

## Esperando datasheet

- EMC2305 y Si5351: sus librerías arrancan cuando los datasheets estén en la
  carpeta de datasheets.

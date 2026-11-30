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
| 5 | ¿`i2c` ofrece una función que diga si un error fue un NACK? Quedó en esperar a que una librería la necesite. `ltc297x` reconoce el NACK por su cuenta (tres códigos) | Dueño |
| 6 | Tap y corte en `spi` y `mmio`: hoy solo los tiene `i2c`. ¿Los va a necesitar la herramienta de bring-up? | Dueño |
| 7 | Paquete `.tar.gz` por target y repositorio de paquetes: sin definir | Dueño |
| 7c | Resuelta el 2026-11-30: `ad5593r` se rehízo como librería de un chip según el datasheet (0.2.0), con función de cada pin, ADC, temperatura, DAC y pines digitales. Queda una decisión: al pasar un pin a drenador abierto, la librería escribe primero la salida y después el drenador abierto, así que el pin maneja en push-pull un instante. ¿Se acepta, o se mide si el chip guarda el bit al revés? | Dueño / Medir |
| 7d | `ads7953` lee un canal por llamada. El programa de prueba intercepta él mismo las llamadas al kernel para frenar tramas no permitidas, porque `spi` no tiene un punto de observación como el de `i2c` (ver la 6) | Dueño |
| 7e | `emc2305`: dos criterios de la librería donde el datasheet no define, los dos sobre el chip. Una cuenta de tacómetro en el máximo (8191) se informa como 0 RPM. Un objetivo con el byte alto en `0xFF` se toma como ventilador apagado. Son deducciones: se confirman con la 24 | Medir |
| 7f | Si5351: el datasheet no trae el mapa de registros; remite a las notas AN619 (10-MSOP y 20-QFN) y AN1234 (16-QFN). Hace falta la nota en la carpeta de datasheets y saber el encapsulado del chip | Dueño / Firmware |

## Datos de las placas que faltan

No condicionan a ninguna librería: sirven para elegir qué se prueba en cada
placa y con qué opciones.

| # | Duda | Quién |
|---|---|---|
| 8 | Dirección del tercer LTC2975: `0x62` o `0x5E`. Se resuelve leyendo `MFR_PADS`; el programa de prueba ya prueba las dos | Medir |
| 9 | ¿Hay algún LTC2972 en alguna placa? La librería lo soporta pero no se probó nunca | Firmware |
| 9b | LTC2975: si el firmware escribe la configuración en cada arranque o la guarda en la EEPROM del chip; si usa el fault log | Firmware |
| 10 | TPS6287: ¿qué placas lo tienen, y en qué bus y direcciones? En la variante LA0, de las tres direcciones de referencia (`0x44`, `0x47`, `0x46`) solo `0x47` arranca en 0,55 V; las otras dos arrancan en 0,525 y 0,575 V, así que el firmware tiene que estar corrigiendo la tensión. Qué escribe el firmware en cada chip y en qué orden; qué V_IN tienen | Firmware |
| 12 | MAX31730: ¿cuáles de los tres canales remotos tienen diodo, y qué mide cada uno? ¿Qué hace hoy el firmware con el chip (umbrales, alertas, modo interrupción, canales enmascarados)? ¿A qué va `THERM`? | Firmware |
| 13 | SX1509B: qué maneja cada una de las 16 líneas de cada chip; cuáles son entradas y cuáles salidas; a qué van `NINT`, `NRESET` y `OSCIO`; qué alimentación tiene cada banco; qué escribe el firmware al arrancar; si hay resistencias que dejen cada salida en un estado seguro después de un reset | Firmware |
| 14 | AD5593R: en qué bus y dirección está cada uno; la función de cada pin y qué tiene conectado; si usan referencia interna o externa y de cuánto; cómo lee el firmware las entradas analógicas. Si varios comparten dirección, cómo deja el firmware uno solo respondiendo | Firmware |
| 15 | ADS7953: qué mide cada canal, qué referencia y qué rango; si las lecturas del firmware reprograman el rango en cada trama; si usa GPIO, alarmas o modos automáticos | Firmware |
| 16b | EMC2305: en qué canales hay ventilador y de cuántos polos; si el firmware maneja el drive directo o usa el algoritmo de velocidad; rango, flancos, polaridad y tipo de salida que configura; si deja habilitado el watchdog; si lee los registros de estado (leerlos los borra para todos); a qué va `ALERT` | Firmware |

## Para medir en la placa

| # | Duda | Quién |
|---|---|---|
| 17 | Salidas de las pruebas de transportes: lo anotado en `PENDIENTES.md` sale de un resumen, no de los `.txt` | Dueño |
| 18 | ¿Leer de más en un block read deja marcada una falla en el LTC2975? (`i2c_check -b 0 -o`, con acuerdo) | Medir |
| 19 | Valor de `pec_en` en cada LTC2975, y qué hace el chip con una escritura sin PEC cuando está en 1 | Medir |
| 20 | `MFR_VOUT_PEAK` del LTC2975 después de un borrado: el datasheet dice `0xF800`, que en su formato serían 7,75 V | Medir |
| 21 | TPS6287: qué hace el chip al recibir el mismo código que ya tiene (¿inicia una rampa, mueve PG?) | Medir |
| 22 | SX1509B: si el latch de salida guarda lo que se escribe mientras la línea es entrada (decide si hay un pulso al pasarla a salida) | Medir |
| 23 | AD5593R: qué hace un pin cuando ninguna función lo reclama; si cambiar el modo de carga del DAC copia valores pendientes; si releer un DAC funciona después de una lectura del ADC (el paso de ADC del programa de prueba ya lo informa); si configurar un pin cambia la función de otro que tiene dos | Medir |
| 24 | EMC2305: las RPM que da la librería contra la velocidad real del ventilador (el datasheet se contradice sobre si la cuenta es de una vuelta o de media); qué cuenta da un canal sin ventilador | Medir |

## Riesgos conocidos, sin acción pendiente

- **Dos chips en una misma dirección.** Si varios AD5593R comparten
  dirección y se separan por el pin `A0`, los no seleccionados responden
  juntos en la otra. Ninguna lectura lo detecta: depende de que la aplicación
  seleccione bien. El escaneo de `i2c_check` no debería tocar `0x10` ni
  `0x11` en la placa que los tenga.
- **EMC2305 y el watchdog.** Si el firmware deja habilitado el watchdog del
  chip, a los 4 s de detener el firmware todos los ventiladores pasan al
  100 %. No daña nada, pero se nota; la guía lo avisa.
- **`i2c_check` hace una lectura suelta en `0x45`**, que es una dirección
  posible de un TPS6287: si hubiera uno ahí podría borrarle el estado.
- **Un `set_` no consulta el estado del chip.** Cambiar la tensión o los
  límites de un canal encendido del LTC2975 puede dispararle la protección y
  apagarlo. Está comentado junto a la función.
- **ADS7953 y las palabras de 16 bits.** En un controlador SPI que trata
  cada palabra como una trama, con transferencias de 8 bits cada byte
  saldría como una trama propia: con este chip solo se usa la transferencia
  de 16 bits de `spi`.

## Respondidas

Criterio del dueño (2026-11-30): una librería solo fija lo que sale del
datasheet de su chip. Lo que depende de la aplicación (tensiones, límites,
direcciones, nombres) va en la aplicación; en este repositorio, en el
ejemplo, como valores de referencia que cada aplicación cambia.

| # | Duda | Respuesta |
|---|---|---|
| 1 | `VOUT_MAX` del LTC2975 en ×1,8 del nominal, por encima de la falla de sobretensión | Va en ×1,40, igual a la falla. Cambiado en el ejemplo |
| 2 | `VIN_ON` y `VIN_OFF` del LTC2975 en 3,1 y 2,9 V, debajo de los 4,5 V desde donde el chip especifica su exactitud | Valor de referencia del ejemplo: lo fija cada aplicación. El aviso queda comentado junto al valor |
| 3 | Límites de las tensiones de núcleo fuera del rango con exactitud especificada del supervisor rápido | Ídem |
| 4 | El −40 °C del LTC2975: ¿falla, aviso o los dos? | Ídem. El ejemplo lo toma como el de falla |
| 7b | Funciones de `sx1509b` que hoy ningún ejemplo usa (escribir salidas y dirección) | Se quedan: la librería cubre el chip según el datasheet |
| 11 | ¿Las tensiones de núcleo del LTC2975 son las mismas que las de los TPS6287? | Es de cada aplicación. El modo `configure` del ejemplo es de referencia |
| 16 | Nombres de red del ejemplo | Son marcadores de referencia: los pone cada aplicación |
| — | Direcciones y buses por defecto de los programas de prueba | Se quedan. Son de referencia, de ninguna placa en particular: en el lab se cambian con las opciones (o recompilando) según la placa |
| — | Análisis del firmware y de una placa en la documentación de las librerías | Se sacó: cada librería se documenta desde el datasheet |

## Esperando documentación

- Si5351: su librería arranca cuando esté la nota de aplicación con el mapa
  de registros (ver la 7f).

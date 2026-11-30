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
| 7 | Paquete `.tar.gz` por target y repositorio de paquetes: sin definir | Dueño |
| 7e | `emc2305`: un objetivo con el byte alto en `0xFF` se toma como ventilador apagado. Es una deducción y no hay paso de prueba: hace falta una placa que use el algoritmo de velocidad | Medir |
| 7g | `si5351`: criterios de la librería donde el datasheet y la nota AN619 no definen o se contradicen. `init` no puede identificar el chip (no tiene registro de identificación): solo comprueba que algo contesta y terminó de inicializar. El reset de un PLL conserva los bits reservados del registro 177 en vez de escribir `0xAC` como el datasheet. La salida mínima se toma en 2,5 kHz (datasheet) y no en 8 kHz (nota). ¿Están bien? | Dueño / Medir |
| 7h | `m24c64`: criterios de la librería. `init` no puede identificar el chip (no tiene identificación): hace una lectura de un byte sin mandar dirección y solo comprueba que algo contesta. Las lecturas van de a 256 bytes, por el timeout de ~1 s del adaptador. La espera del ciclo de escritura son consultas seguidas, con tope de 10 ms, con el bus tomado por página y libre entre páginas. No se ofrece bloquear la página de identificación (es irreversible) ni leer su estado de bloqueo. ¿Están bien? | Dueño |
| 7i | `uart`: criterios de la primera versión. Un flujo de bytes sin protocolo: abre en crudo, 8N1, sin control de flujo. Vencer el tiempo de una lectura no es error (devuelve los bytes que llegaron). `uart_write` entrega todo al kernel y no espera el último bit; `uart_drain` es aparte. Una lectura retiene el handle mientras espera. Las pruebas de PC usan un pseudoterminal del kernel (no es un modelo de un chip). En la guía, todos los pasos son con acuerdo. ¿Están bien? | Dueño |
| 7j | `ad5710r`: el contrato fija `init(dev, bus)` para un chip SPI, sin dirección, y el AD5710R comparte chip select con hasta tres más (la dirección va en cada trama). La librería agrega `ad5710r_init_address` fuera del contrato. ¿Se cambia la forma SPI de `init` a `init(dev, bus, addr)`, como la de I2C? Además, criterios donde el datasheet no define o se contradice: solo AD5710R (el AD5711R no se distingue leyendo el chip); sin CRC; fondo de escala del IDAC en 50 mA y no 52; se lee `INTERFACE_CONFIG_A` antes de cada acceso de dos bytes, con `-EIO` si la lectura no parece válida; funciones `load_dac` y `reset`. ¿Están bien? | Dueño |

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
| 16c | Si5351: bus y dirección; variante y encapsulado; frecuencia del cristal y de CLKIN; qué alimenta cada salida; si el firmware lo configura o lo deja como viene de fábrica | Firmware |
| 16d | M24C64: qué placas lo tienen, bus y dirección; si es de dos bytes de dirección (si no, la librería no sirve y no se corre nada: la EEPROM de un módulo óptico suele ser de un byte); si es variante -D y si hay otro chip en `dirección + 8`; `WC`; qué guarda el firmware y qué zona queda libre | Firmware |
| 16e | UART: qué nodo `ttyAL` usa cada placa, qué hay del otro lado, a qué velocidad y formato; si es consola o tiene `getty`; si RTS va conectado a algo. El IP de la FPGA: ¿velocidad fija o divisor programable?, ¿con qué formato se sintetizó? El driver no lo informa | Firmware / Dueño |
| 16f | AD5710R: qué placas lo tienen; nodo `spidev`, dirección (`A1:A0`), modo y flags SPI, velocidad; de cada canal, tipo, rango y carga; referencia; uso de `/LDAC`, `MUX_OUT`, `/RESET`, CRC, `SDO` y `SCRATCH_PAD`; qué hace con las salidas al detenerse; si el nodo es un bloque de la FPGA y de qué ancho de palabra | Firmware |

## Para medir en la placa

| # | Duda | Quién |
|---|---|---|
| 17 | Salidas de las pruebas de transportes: lo anotado en `PENDIENTES.md` sale de un resumen, no de los `.txt` | Dueño |
| 18 | ¿Leer de más en un block read deja marcada una falla en el LTC2975? (`i2c_check -b 0 -o`, con acuerdo) | Medir |
| 19 | Valor de `pec_en` en cada LTC2975, y qué hace el chip con una escritura sin PEC cuando está en 1 | Medir |
| 20 | `MFR_VOUT_PEAK` del LTC2975 después de un borrado: el datasheet dice `0xF800`, que en su formato serían 7,75 V | Medir |
| 20b | LTC2975: las cuatro lecturas de `0xB5` que el chip rechazó con la 0.1.0, ¿dejaron marcado el bit 7 de `STATUS_CML` y bajaron `ALERTB`? ¿`0xBC`, el otro reservado, se leyó bien? Las dos cosas pueden estar ya en la salida de esa corrida (`STATUS_WORD` de las páginas 1 a 3 y la línea de `0xBC`); si no, paso de solo lectura. Detalle en `device/ltc297x/REGISTROS.md`, M17 | Medir |
| 21 | TPS6287: qué hace el chip al recibir el mismo código que ya tiene (¿inicia una rampa, mueve PG?) | Medir |
| 22 | SX1509B: si el latch de salida guarda lo que se escribe mientras la línea es entrada (decide si hay un pulso al pasarla a salida) | Medir |
| 23 | AD5593R: si un pin con el bit de drenador abierto ya escrito arranca en drenador abierto al pasar a salida (hace falta osciloscopio; que el chip guarda el bit ya está medido); qué hace un pin cuando ninguna función lo reclama; si cambiar el modo de carga del DAC copia valores pendientes; si releer un DAC funciona después de una lectura del ADC (el paso de ADC del programa de prueba ya lo informa); si configurar un pin cambia la función de otro que tiene dos | Medir |
| 24 | EMC2305: las RPM que da la librería contra la velocidad real de un ventilador girando (el datasheet se contradice sobre si la cuenta es de una vuelta o de media). Sin medir todavía: en la corrida del 2026-11-30 ningún canal mostró un ventilador girando. Por qué el canal que debería tener ventilador leyó igual que los vacíos | Medir |
| 25 | Si5351: qué se lee en el registro 0; si las frecuencias calculadas coinciden con las reales; los `set_` y el reset de PLL, que no se prueban en ninguna placa donde el chip alimente algo | Medir |
| 26 | UART: si la velocidad se puede cambiar; desde qué velocidad y ráfaga se pierden bytes (el puerto no tiene FIFO); si `uart_drain` deja bytes saliendo, como indica el fuente del driver | Medir |
| 27 | AD5710R: `PRODUCT_ID` real (si no es `0x0008`, `init` da `-ENODEV`); si las lecturas dejan banderas de interfaz; si el controlador SPI sostiene `/CS` durante 3 y 4 bytes en modo 0 | Medir |

## Riesgos conocidos, sin acción pendiente

- **Dos chips en una misma dirección.** Si varios AD5593R comparten
  dirección y se separan por el pin `A0`, los no seleccionados responden
  juntos en la otra. Ninguna lectura lo detecta: depende de que la aplicación
  seleccione bien. El escaneo de `i2c_check` no debería tocar `0x10` ni
  `0x11` en la placa que los tenga.
- **EMC2305 y el watchdog.** Si el firmware deja habilitado el watchdog del
  chip, a los 4 s de detener el firmware todos los ventiladores pasan al
  100 %. No daña nada, pero se nota; la guía lo avisa.
- **Si5351 y los relojes de la placa.** Cambiar una frecuencia, resetear un
  PLL o deshabilitar una salida puede dejar sin reloj a lo que ese chip
  alimenta. El programa de prueba no hace ninguna de las tres cosas.
- **AD5710R: hasta 50 mA por canal.** Encender un canal o cambiarle el
  código actúa sobre una carga real. El programa de prueba no lo hace en
  ningún paso; por eso los `set_` quedan sin probar en placa.
- **UART: abrir el nodo ya cambia algo.** El driver sube RTS al abrir y lo
  baja al cerrar, y la primera apertura reescribe el divisor de velocidad.
  Por eso toda prueba de `uart` es con acuerdo.
- **Una EEPROM de un byte de dirección no es un M24C64.** Contra ella, una
  lectura de `m24c64` manda un byte que el chip puede tomar como dato. La
  guía pide confirmar el tipo de EEPROM antes de correr nada.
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
| 5 | ¿`i2c` ofrece una función que diga si un error fue un NACK? | Por ahora no. Cada librería reconoce el NACK por su cuenta |
| 7c | `ad5593r`: al pasar un pin a drenador abierto se escribía primero la salida, y el pin manejaba en push-pull un instante | Medido el 2026-11-30 en un chip y un pin: guardó el bit de drenador abierto escrito antes de ser salida (`bit_kept=yes`). Desde `ad5593r` 0.2.1 `set_function` escribe ese bit primero. Que el pin arranque en drenador abierto sigue sin medir (duda 23) |
| 6 | Tap y corte en `spi` y `mmio` | `spi` gana un tap como el de `i2c`. Corte, en ninguno. `mmio` no gana nada hasta que la herramienta de bring-up lo pida |
| 7d | ¿`ads7953_check` pasa a usar el tap de `spi` en lugar de definir su propio `ioctl()`? | No había nada que decidir: se queda como está. Su guarda frena una trama no permitida antes de que salga y además inyecta errores; el tap solo ve la trama después de enviada |
| — | LTC2975: `0xB5` (`MFR_LTC_RESERVED_1`) figura como legible en el datasheet y el chip real da NACK | Medido el 2026-11-30. Sale de la tabla del LTC2975 en `ltc297x` 0.1.1; en el LTC2972 `0xB5` es otro comando y se queda |
| — | EMC2305: qué cuenta da un canal sin ventilador, y el criterio de 0 RPM de la lectura | Medido el 2026-11-30: `0xFFF0` (cuenta 8190) en los cinco canales, no el máximo 8191 que se había deducido. Con la 0.1.0 eso se informaba como 480,1 RPM. Desde `emc2305` 0.1.1 toda lectura con el byte alto en `0xFF` es 0 RPM, la misma regla que el objetivo |
| — | LTC2975: repetir el paso `-p` con `ltc297x` 0.1.1 | Pasó (informado el 2026-11-30) |
| 7f | Si5351: faltaba el mapa de registros | Resuelta: es un Si5351A preprogramado en 20-QFN, se bajó la nota AN619 y `device/si5351` 0.1.0 está escrita |
| 7b | Funciones de `sx1509b` que hoy ningún ejemplo usa (escribir salidas y dirección) | Se quedan: la librería cubre el chip según el datasheet |
| 11 | ¿Las tensiones de núcleo del LTC2975 son las mismas que las de los TPS6287? | Es de cada aplicación. El modo `configure` del ejemplo es de referencia |
| 16 | Nombres de red del ejemplo | Son marcadores de referencia: los pone cada aplicación |
| — | Direcciones y buses por defecto de los programas de prueba | Se quedan. Son de referencia, de ninguna placa en particular: en el lab se cambian con las opciones (o recompilando) según la placa |
| — | Análisis del firmware y de una placa en la documentación de las librerías | Se sacó: cada librería se documenta desde el datasheet |

## Esperando documentación

Nada.

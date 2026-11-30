# Instrucciones para el lab

Este documento es para quien corre las pruebas en el laboratorio, sea una
persona o un agente que opera la PC conectada a la placa. Dice qué se puede
hacer sin preguntar, qué necesita un acuerdo explícito, y cómo devolver los
resultados.

## Reglas

1. **Solo se corren los programas y comandos que figuran en las guías de
   este repositorio**, con las opciones que figuran ahí. Nada de
   `i2cset`, `i2ctransfer`, `devmem` ni escrituras a mano, salvo que una guía
   lo pida de forma expresa.
2. **Sin preguntar se corre únicamente lo que la guía marca como "solo
   lectura".** Todo lo que la guía marca como "con acuerdo" necesita el sí de
   la persona responsable de la placa, cada vez y para ese comando. Un sí
   anterior no vale para otro comando.
3. **Detener o arrancar el firmware lo decide la persona responsable.** Si no
   está claro si el firmware está corriendo, se pregunta.
4. **Ante el primer `FAIL`, un cuelgue o una salida que la guía no describe:
   parar.** No se reintenta con otras opciones, no se "arregla" nada, no se
   modifica el código ni la guía para que la prueba pase. Se guarda la salida
   y se informa.
5. **No se inventan direcciones.** Bus, dirección I2C, nodo SPI, nodo tty y
   dirección de la FPGA salen de la guía o de la persona responsable, nunca de una
   suposición. Leer una dirección de la FPGA sin componente puede colgar la
   placa.
6. **Este repositorio es público.** No se sube nada desde el lab: ni salidas
   de programas, ni nombres de máquinas o de personas, ni direcciones IP, ni
   credenciales, ni esquemáticos. Los resultados se entregan a la persona que
   pidió la prueba, que decide qué se publica.
7. Todo lo que se copia a la placa va a `/tmp`, nunca a la SD.

## Qué se prueba y en qué placa

Las librerías no saben nada de las placas: qué chip hay en cada una, en qué
bus y dirección, y cómo está configurado, lo sabe el firmware. Unas placas
tienen un chip y otras otro, así que qué se prueba depende de la placa. Los
programas y las guías traen valores por defecto de referencia, que no son los
de ninguna placa en particular: se cambian con las opciones de cada programa.
Por eso, **antes de probar una librería de dispositivo, quien corre las
pruebas busca en el código del firmware** (y en sus headers de hardware):

1. Qué placas de las disponibles en el laboratorio tienen ese chip.
2. En qué bus y dirección está en cada una (o en qué nodo `spidev`), y si
   hay que seleccionarlo antes con algún pin.
3. Cómo lo configura y lo usa el firmware en esa placa: qué canales o líneas
   usa, cuáles son entradas y cuáles salidas, qué rango, qué referencia, qué
   valores escribe.

Con eso se eligen la placa y las opciones del programa (`-b`, `-a`, el nodo),
y se decide qué pasos corresponden:

- **Solo se prueba lo que esa placa usa.** No hace falta ejercitar todo el
  chip. Una función que el firmware no usa en ninguna placa disponible queda
  sin probar, y se anota así en el informe.
- **Si la configuración de un chip en una placa no se puede determinar desde
  el firmware, no se corre en esa placa ningún paso que escriba.** Se corren
  los de solo lectura y se informa qué faltó saber. Configurar a ciegas un
  pin como salida, o cambiar un rango, puede dañar el chip o lo que tenga
  conectado.
- Lo que cada guía marca como "no se sabe" o "depende de la placa" es
  justamente lo que hay que buscar en el firmware antes de seguir.

Qué buscar para cada chip:

| Chip | Qué averiguar en el firmware antes de probar |
|---|---|
| LTC2975, LTC2972 | Bus y dirección de cada uno; cuántos canales usa cada placa |
| MAX31730 | Bus y dirección; cuáles de los tres canales remotos tienen diodo conectado |
| TPS6287 | Si la placa lo tiene; bus y direcciones; tensión nominal de cada uno |
| SX1509B | Bus y direcciones; de cada una de las 16 líneas, si es entrada o salida y qué maneja |
| AD5593R | Bus y dirección (`0x10` o `0x11`, según el pin `A0`); la función de cada uno de los ocho pines y qué tiene conectado; qué referencia usa y de cuánto; cómo lee el firmware las entradas analógicas. Si hay varios en un bus que comparten dirección, cómo deja el firmware uno solo respondiendo |
| ADS7953 | En qué nodo `spidev` está; qué canales usa la placa; qué referencia y qué rango; si el firmware reprograma algo en cada lectura |
| Si5351 | Bus y dirección (`0x60` o `0x61`); variante (A, B o C) y encapsulado: **si es 16-QFN no se corre nada**, tiene otro mapa de registros; frecuencia del cristal y, si la hay, de CLKIN; qué salidas usa la placa y qué alimenta cada una; si el firmware configura el chip o lo deja como viene de fábrica; a qué va `INTR` |
| EMC2305 | Bus y dirección; en qué canales hay ventilador y de cuántos polos; si el firmware maneja el drive directo o usa el algoritmo de velocidad; qué configura (rango, flancos, polaridad, tipo de salida); si deja habilitado el watchdog |
| M24C64 | Bus y dirección (`0x50` a `0x57`); **cómo se sabe que es un M24C64 o una EEPROM de dos bytes de dirección** (lista de materiales o código de pedido, o el firmware la accede con dos bytes): si no se sabe, no se corre nada; si es la variante -D y si hay otro chip en `dirección + 8`; cómo está `WC`; qué guarda el firmware y dónde, si la escribe mientras corre, y una zona libre para el paso 3 (la elige la persona responsable) |
| AD5710R | En qué nodo `spidev` y en qué dirección (pines `A1:A0`, 0 a 3); qué modo, flags y velocidad pone el firmware en el nodo (el chip pide modo 0, MSB primero, sin `CS_HIGH`, `3WIRE`, `LOOP` ni `NO_CS`; lecturas hasta 25 MHz); si el nodo es un bloque de la FPGA, de cuántos bits es su palabra (hacen falta 8); de cada canal, si es IDAC o VDAC, rango y qué carga tiene; referencia interna o externa y de cuánto; si usa `/LDAC` o `MUX_OUT`; **si prende el CRC o deshabilita `SDO` (entonces no se corre nada)**; si usa `SCRATCH_PAD` (entonces no se corre el paso 2); cómo deja `STREAM_MODE` y `TRANSFER_CONFIG`; qué hace con las salidas al detenerse; a qué van `/RESET` y `/LDAC` |
| UART (`/dev/ttyALn`) | Qué nodo `ttyAL` usa cada placa y para qué; qué hay conectado del otro lado, a qué velocidad y formato; si RTS va conectado a algo; si el nodo es consola o tiene un `getty`; si se puede poner un puente TX–RX para `-l` |

En el informe va lo que se encontró (placa, bus, dirección, configuración),
sin copiar código del firmware.

## Procedimiento

1. Actualizar el clon: `git pull`. Anotar el commit: `git log -1 --format=%h`.
2. Usar los binarios de `prebuilt/armv7/`. El commit del que salieron está en
   `prebuilt/armv7/VERSION`; cada programa lo imprime al arrancar
   (`<versión>+<commit>`). Si no coinciden, parar.
3. Copiar a `/tmp` de la placa los binarios de la prueba y `MD5SUMS`, y
   verificar con `md5sum` (los pasos están en
   [`PRUEBA_EN_PLACA.md`](PRUEBA_EN_PLACA.md), sección 3).
4. Seguir la guía de la prueba, paso por paso, guardando cada salida en un
   archivo, con el código de salida al final:

   ```sh
   ./programa opciones > nombre.txt 2>&1; echo "exit=$?" >> nombre.txt
   ```

5. Traer los `.txt` a la PC y armar el informe.

## Qué pruebas hay

| Pieza | Guía | Estado |
|---|---|---|
| Transportes (`i2c`, `spi`, `mmio`, `pmbus`) | [`PRUEBA_EN_PLACA.md`](PRUEBA_EN_PLACA.md) | Corrida una vez; ver [`PENDIENTES.md`](../PENDIENTES.md) |
| `bus/uart` (UART de la FPGA, driver `altera_uart`, `/dev/ttyALn`) | [`bus/uart/LEEME.md`](../bus/uart/LEEME.md), «Prueba en la placa». **Todos los pasos son con acuerdo**, también el que no lleva opciones (no transmite, pero mueve RTS y cambia la configuración del puerto) | Sin correr |
| `device/ltc297x` (LTC2975, LTC2972) | [`device/ltc297x/LEEME.md`](../device/ltc297x/LEEME.md), sección 7 | El paso `-p` dio 4 `FAIL` con la 0.1.0 (el chip no acepta leer `0xB5`) y pasó con la 0.1.1 |
| `device/max31730` (MAX31730) | [`device/max31730/LEEME.md`](../device/max31730/LEEME.md), sección 7 | Sin correr |
| `device/tps6287` (TPS6287B, variante LA0) | [`device/tps6287/LEEME.md`](../device/tps6287/LEEME.md), sección 8 | Sin correr |
| `device/sx1509b` (SX1509B) | [`device/sx1509b/LEEME.md`](../device/sx1509b/LEEME.md), sección 7 | Sin correr |
| `device/ad5593r` (AD5593R) | [`device/ad5593r/LEEME.md`](../device/ad5593r/LEEME.md), sección 8 | Corrió el paso 5 (`-g`): `bit_kept=yes`. Del resto falta el detalle |
| `device/ads7953` (ADS7953) | [`device/ads7953/LEEME.md`](../device/ads7953/LEEME.md), sección 7 | Sin correr |
| `device/emc2305` (EMC2305) | [`device/emc2305/LEEME.md`](../device/emc2305/LEEME.md), sección 7 | Corrió el paso de solo lectura con la 0.1.0: un canal sin ventilador se informaba como 480,1 RPM. Corregido en la 0.1.1; repetir con los binarios nuevos |
| `device/si5351` (Si5351A/B/C, 10-MSOP y 20-QFN) | [`device/si5351/LEEME.md`](../device/si5351/LEEME.md), sección 7 | Sin correr |
| `device/m24c64` (EEPROM M24C64) | [`device/m24c64/LEEME.md`](../device/m24c64/LEEME.md), sección 8 | Sin correr |
| `device/ad5710r` (AD5710R) | [`device/ad5710r/LEEME.md`](../device/ad5710r/LEEME.md), sección 7 | Sin correr |

Cada driver de dispositivo que se agregue suma una fila acá, con su guía en
`device/<chip>/LEEME.md`, sección "Prueba en la placa".

## Mediciones pedidas

Además de pasar las pruebas, hay datos del hardware que el datasheet no
define y que se pidió medir. Van en el informe, bajo `MEDICIONES`.

| Chip | Qué se quiere saber | Cómo |
|---|---|---|
| AD5593R | Si el chip guarda el bit de drenador abierto de un pin que todavía no es salida | **Medido en un chip y un pin: sí** (`bit_kept=yes`). Que el pin arranque en drenador abierto al pasar a salida sigue sin medir (osciloscopio). No hace falta repetirlo, salvo en un chip nuevo: [`device/ad5593r/LEEME.md`](../device/ad5593r/LEEME.md), sección 8.9 (opción `-g`), con acuerdo y en un pin sin nada conectado |
| EMC2305 | Si las RPM que da la librería son la velocidad real del ventilador. **Sigue sin medir**: hace falta un canal con un ventilador girando | Paso 1 (solo lectura). Anotar el `rpm=` de cada canal junto a la velocidad conocida de ese ventilador (la que informa el firmware, o la nominal de su hoja de datos) y sus polos |
| EMC2305 | Qué cuenta da un canal sin ventilador, o con el ventilador detenido | Medido sin ventilador: `0xFFF0` en los cinco canales de un chip (con un ventilador detenido, sin medir). Con la 0.1.0 el programa lo informaba como 480,1 RPM; desde la 0.1.1 informa 0. Falta saber por qué el canal que debería tener ventilador leyó lo mismo: anotar su `setting=`, su `mode=` y si el ventilador giraba a la vista |
| LTC2975 | Si las lecturas de `0xB5` que el chip rechazó con la 0.1.0 dejaron una falla marcada | Primero, de la salida de `-p` que ya existe: el valor de `STATUS_WORD` de cada página y la línea de `MFR_LTC_RESERVED_2` (`0xBC`). Después, paso de solo lectura en cada LTC2975 donde se corrió `-p` con los binarios anteriores: anotar `STATUS_CML` y `MFR_PADS`, y decir si desde entonces hubo corte de alimentación o corrió el firmware (si lo hubo, el dato no sirve) |
| Si5351 | Qué se lee en el registro 0 (bits reservados y revisión) y si las frecuencias calculadas son las reales | Paso 1 (solo lectura), pasando la frecuencia del cristal. Anotar el registro 0 y, por cada salida, la frecuencia que informa el programa junto a la que la placa espera en ese reloj |
| M24C64 | Tiempo real del ciclo de escritura de una página (el datasheet solo da 5 ms máximo) y qué código da el NACK de las consultas durante el ciclo | Paso 3 (`-w`), con acuerdo y en la zona que elija la persona responsable: `page1_tw_us`, `page2_tw_us`, `page*_polls` y el volcado del tap. Si `WC` está alto, `write=refused` y el código en `result=` |
| M24C64 | Cuánto tarda leer la memoria entera en cada adaptador | Paso 1: `full_read_us` |
| M24C64 | Qué contesta en `dirección + 8` una pieza sin página de identificación | Paso 2 (`-i`), con acuerdo y solo si se sabe que no hay otro chip en esa dirección: `SUMMARY id` |
| AD5710R | Qué identidad lee el chip real (el datasheet da `PRODUCT_ID` = `0x0008`, igual a `CHIP_TYPE`) y si las tramas de la librería le llegan enteras | Paso 1 (solo lectura). Anotar `SUMMARY identity` (también si `init` dio `-ENODEV`), `SUMMARY interface`, las dos `SUMMARY flags_*` (`already_set=`, `new_interface_flags=`) y `bad_frames=` |
| UART (`altera_uart`) | Si la velocidad se puede cambiar o está fija en el IP; desde qué velocidad y tamaño de ráfaga se pierden bytes; latencia de un byte ida y vuelta | Pasos 4 y 5 de `bus/uart/LEEME.md` (con acuerdo): líneas `SUMMARY tx`, `SUMMARY loop` (`bad`, `overrun`, `frame`) y `SUMMARY latency`. Los errores de recepción no aparecen en `dmesg` |

## Informe

Un archivo de texto por tanda de pruebas, guardado fuera del repositorio o en
`out/` (que git ignora). Con este formato, para que se pueda pegar entero:

```
PRUEBA: <pieza, por ejemplo device/ltc297x>
FECHA: <AAAA-MM-DD>
PLACA: <modelo de placa, sin número de serie>
CHIP EN ESTA PLACA: <bus y dirección o nodo; cómo lo usa el firmware; lo que no se pudo determinar>
COMMIT: <contenido de prebuilt/armv7/VERSION>
FIRMWARE: <detenido | corriendo>
BINARIOS: <dinámicos | estáticos>

PASO <n>: <comando exacto>
RESULTADO: <la línea RESULT del programa> exit=<código>
SUMMARY:
<todas las líneas SUMMARY de ese paso, sin tocar>
OBSERVACIONES: <líneas FAIL completas, o "ninguna">

(se repite por cada paso)

MEDICIONES: <las de la sección "Mediciones pedidas" que se hicieron, con sus valores>
SIN CORRER: <pasos que no se corrieron y por qué>
DUDAS: <cualquier cosa que la guía no explicaba>
```

Además del informe se entregan los `.txt` completos. El informe no reemplaza
a las salidas: las resume.

No hace falta interpretar los resultados ni proponer arreglos: alcanza con
informar qué se corrió y qué salió.

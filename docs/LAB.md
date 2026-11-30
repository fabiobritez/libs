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
5. **No se inventan direcciones.** Bus, dirección I2C, nodo SPI y dirección
   de la FPGA salen de la guía o de la persona responsable, nunca de una
   suposición. Leer una dirección de la FPGA sin componente puede colgar la
   placa.
6. **Este repositorio es público.** No se sube nada desde el lab: ni salidas
   de programas, ni nombres de máquinas o de personas, ni direcciones IP, ni
   credenciales, ni esquemáticos. Los resultados se entregan a la persona que
   pidió la prueba, que decide qué se publica.
7. Todo lo que se copia a la placa va a `/tmp`, nunca a la SD.

## Procedimiento

1. Actualizar el clon: `git pull`. Anotar el commit: `git log -1 --format=%h`.
2. Usar los binarios de `prebuilt/armv7/`. El commit del que salieron está en
   `prebuilt/armv7/VERSION`; cada programa lo imprime al arrancar
   (`0.1.0+<commit>`). Si no coinciden, parar.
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
| `device/ltc297x` (LTC2975, LTC2972) | [`device/ltc297x/LEEME.md`](../device/ltc297x/LEEME.md), sección 7 | Sin correr |
| `device/max31730` (MAX31730) | [`device/max31730/LEEME.md`](../device/max31730/LEEME.md), sección 7 | Sin correr |
| `device/tps6287` (TPS6287B, variante LA0) | [`device/tps6287/LEEME.md`](../device/tps6287/LEEME.md), sección 8 | Sin correr |

Cada driver de dispositivo que se agregue suma una fila acá, con su guía en
`device/<chip>/LEEME.md`, sección "Prueba en la placa".

## Informe

Un archivo de texto por tanda de pruebas, guardado fuera del repositorio o en
`out/` (que git ignora). Con este formato, para que se pueda pegar entero:

```
PRUEBA: <pieza, por ejemplo device/ltc297x>
FECHA: <AAAA-MM-DD>
PLACA: <modelo de placa, sin número de serie>
COMMIT: <contenido de prebuilt/armv7/VERSION>
FIRMWARE: <detenido | corriendo>
BINARIOS: <dinámicos | estáticos>

PASO <n>: <comando exacto>
RESULTADO: <la línea RESULT del programa> exit=<código>
SUMMARY:
<todas las líneas SUMMARY de ese paso, sin tocar>
OBSERVACIONES: <líneas FAIL completas, o "ninguna">

(se repite por cada paso)

SIN CORRER: <pasos que no se corrieron y por qué>
DUDAS: <cualquier cosa que la guía no explicaba>
```

Además del informe se entregan los `.txt` completos. El informe no reemplaza
a las salidas: las resume.

No hace falta interpretar los resultados ni proponer arreglos: alcanza con
informar qué se corrió y qué salió.

# Prueba en la placa

Guía única para correr las pruebas de los transportes en la EVB. El detalle de
cada programa, con todas sus opciones y la tabla para leer cada resultado, está
en el `LEEME.md` de su librería.

## Antes de empezar

- Compilar todo desde un árbol con commit, para que la versión que imprime
  cada programa identifique el código:

  ```bash
  for l in bus/i2c bus/spi bus/mmio bus/pmbus; do docker/run.sh ./build.sh armv7 $l; done
  ```

- Copiar `out/armv7/bin/` y `test/toolchain/out/` a `/tmp` de la placa. No a
  la SD.
- Cada programa viene en dos versiones: dinámica (`i2c_check`) y estática
  (`i2c_check_static`). El paso 1 dice cuál usar.
- Detener el firmware antes de los pasos 2 a 5, y solo con permiso: el
  firmware y estas pruebas no pueden usar los buses a la vez.
- En la placa, comprobar la copia con `md5sum` contra los archivos
  `*.MD5SUMS`.

## Orden

Un paso por vez. Si uno falla, no seguir: traer la salida.

| Paso | Qué corre | Qué toca | Qué decide |
|---|---|---|---|
| 1 | `toolchain_check` | Nada | Si los binarios arrancan, y si van dinámicos o estáticos |
| 2 | `i2c_check -q` | Abre los buses, ningún byte en el cable | Que `i2c-dev` responde |
| 3 | `i2c_check -b N`, un bus por vez | Solo lecturas | El `errno` de NACK de cada adaptador, qué chips hay, si el block read molesta al LTC2975 |
| 4 | `mmio_check` | Mapea `/dev/mem`, no accede a la FPGA | Que el mapeo del bridge funciona |
| 5 | `spi_check` | Ninguna trama | La configuración de cada nodo `spidev` |
| 6 | `pmbus_check` | Solo lecturas sin página | PEC, formatos, tramas de escritura contra una dirección vacía |
| 7 | `pmbus_check -p` | **Escribe `PAGE`** en los LTC2975 y lo restaura | Lecturas paginadas y varios hilos sin cruces de página |

## Comandos

```sh
cd /tmp
chmod +x *_check *_check_static

./toolchain_check        > check_dyn.txt    2>&1; echo "exit=$?" >> check_dyn.txt
./toolchain_check_static > check_static.txt 2>&1; echo "exit=$?" >> check_static.txt

./i2c_check -q   > i2c_q.txt 2>&1; echo "exit=$?" >> i2c_q.txt
./i2c_check -b 0 > i2c_0.txt 2>&1; echo "exit=$?" >> i2c_0.txt
./i2c_check -b 1 > i2c_1.txt 2>&1; echo "exit=$?" >> i2c_1.txt
./i2c_check -b 2 > i2c_2.txt 2>&1; echo "exit=$?" >> i2c_2.txt
./i2c_check -b 3 > i2c_3.txt 2>&1; echo "exit=$?" >> i2c_3.txt

./mmio_check > mmio.txt 2>&1; echo "exit=$?" >> mmio.txt

./spi_check > spi_0.txt 2>&1; echo "exit=$?" >> spi_0.txt

./pmbus_check    > pmbus_def.txt 2>&1; echo "exit=$?" >> pmbus_def.txt
./pmbus_check -p > pmbus_p.txt   2>&1; echo "exit=$?" >> pmbus_p.txt
```

Traer de vuelta todos los `.txt`.

## Lo que queda afuera de esta guía

Son pruebas que escriben algo o que pueden colgar la placa. Cada una se corre
con acuerdo, sabiendo qué hay conectado, y está explicada en el `LEEME.md` de
su librería:

- `i2c_check -l` y `-B`: sondeo del resto del rango de direcciones del
  LTC2975 y un block read de 255 bytes.
- `mmio_check -r` y `-w`: leer o escribir un registro de la FPGA. Una
  dirección sin componente puede colgar el bus del SoC.
- `spi_check -m` y `-x`: cambiar el modo de un nodo y emitir tramas.
- `pmbus_check -m`: un block read más largo que la cuenta del chip, que puede
  dejar marcada una falla de comunicación en el LTC2975.

## Si algo sale mal

- Un programa que no arranca: comparar `md5sum` y mirar el paso 1.
- Un programa que se cuelga más de un minuto: anotar la última línea impresa.
  Un bus I2C trabado no se recupera solo si el que lo traba es un chip I2C
  puro (Si5351, SX1509B, EEPROM).
- `RESULT: FAIL (nothing tested)`: el programa no encontró el dispositivo. No
  es un defecto de la librería: falta el nodo en `/dev`.

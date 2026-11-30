# Prueba en la placa

Guía para correr en la EVB las pruebas de los transportes y traer los
resultados. Alcanza sola: no hace falta haber visto nada más del proyecto.
El detalle de cada programa está en el `LEEME.md` de su librería, pero no
hace falta leerlo para seguir esta guía.

## 1. Qué se prueba y qué no

Se prueban cuatro librerías de transporte en C: `i2c`, `spi`, `mmio`
(registros de la FPGA) y `pmbus` (sobre `i2c`). Cada una trae un programa de
prueba para la placa. Ninguna corrió nunca sobre hardware: esta es la primera
vez. Lo que dice esta guía es **lo que se espera**, no lo que va a pasar.
Cualquier resultado distinto es un dato útil: se anota y se trae.

No se prueba ningún chip en particular (no hay drivers de chips todavía), y
no se cambia ninguna configuración de la placa.

Qué toca cada paso:

| Paso | Programa | Qué toca | Riesgo |
|---|---|---|---|
| 1 | `toolchain_check` | Nada: no abre ningún bus | Ninguno |
| 2 | `i2c_check -q` | Abre los cuatro buses I2C; ningún byte en el cable | Ninguno |
| 3 | `i2c_check -b N` | Lecturas I2C, un bus por vez | Ninguno esperado: no deja ninguna marca en un chip (la única lectura de bloque usa el largo exacto) |
| 4 | `mmio_check` | Mapea la ventana de la FPGA en `/dev/mem`, sin leer ni escribir | Ninguno |
| 5 | `spi_check` | Abre los tres nodos SPI; ninguna trama | Ninguno |
| 6 | `pmbus_check` | Lecturas a los LTC2975; tramas de escritura solo a una dirección vacía | Ninguno esperado: las lecturas de bloque usan el largo exacto |
| 7 | `pmbus_check -p` | **Escribe el registro `PAGE`** de cada LTC2975 y lo restaura | `PAGE` solo elige el canal de los comandos siguientes: no cambia tensiones ni se guarda en EEPROM |

El paso 7 es el único que escribe un registro de un chip. Los demás solo
leen. Las pruebas que escriben otra cosa o que pueden colgar la placa no
están en la corrida normal (sección 6).

## 2. Qué hace falta

**En la PC del lab:**

- `git`, para clonar el repositorio:

  ```bash
  git clone https://github.com/fabiobritez/libs.git
  cd libs
  ```

- Una forma de pasar archivos a la placa y traerlos (sección 3).

**En la placa:**

- Una consola con usuario `root` (`id` tiene que decir `uid=0(root)`).
- Unos 3 MB libres en `/tmp`.
- Permiso del responsable de la placa para detener el firmware (sección 4).

**Los binarios.** Hay dos caminos. Los dos terminan en una carpeta con diez
binarios y un `MD5SUMS`.

**Camino A, usar los ya compilados** (no hace falta nada más que `git`).
Están en `prebuilt/armv7/`. El commit del que salieron está en
`prebuilt/armv7/VERSION` (una línea con el hash):

```bash
D=prebuilt/armv7
cat $D/VERSION
```

Anotar ese hash: cada programa de bus lo imprime al arrancar, en su primera
línea (`i2c_check 0.1.0+<hash>`), y tiene que ser el mismo.
`toolchain_check` no imprime versión: se identifica por su suma MD5.

**Camino B, compilarlos.** Hace falta Docker, y la primera vez internet:
`docker/fetch-toolchain.sh` baja el compilador (lo llama solo
`docker/run.sh`). Desde la raíz del repositorio:

```bash
for l in bus/i2c bus/spi bus/mmio bus/pmbus; do docker/run.sh ./build.sh armv7 $l; done
docker/run.sh test/toolchain/build.sh

mkdir -p placa
cp out/armv7/bin/*_check out/armv7/bin/*_check_static \
   test/toolchain/out/toolchain_check test/toolchain/out/toolchain_check_static placa/
(cd placa && md5sum *_check *_check_static > MD5SUMS)
D=placa
```

Con el camino B los programas de bus imprimen el commit del clon
(`git log -1 --format=%h`). Si termina en `-dirty`, el clon tenía cambios sin
commitear: anotarlo.

En los dos casos, la carpeta `$D` tiene:

| Archivo | Qué es |
|---|---|
| `toolchain_check`, `toolchain_check_static` | Paso 1 |
| `i2c_check`, `i2c_check_static` | Pasos 2 y 3 |
| `mmio_check`, `mmio_check_static` | Paso 4 |
| `spi_check`, `spi_check_static` | Paso 5 |
| `pmbus_check`, `pmbus_check_static` | Pasos 6 y 7 |
| `MD5SUMS` | Sumas de los diez |

Sin sufijo: linkeado dinámico (usa la glibc de la placa). `_static`: lleva
todo adentro. El paso 1 dice cuál de los dos se usa.

## 3. Pasar los archivos a la placa

El destino es siempre `/tmp` de la placa: es memoria (`tmpfs`) y se borra al
reiniciar. **Nunca trabajar sobre la SD.**

**Con red y SSH en la placa** (reemplazar `IP_DE_LA_PLACA`):

```bash
scp $D/*_check $D/*_check_static $D/MD5SUMS root@IP_DE_LA_PLACA:/tmp/
```

**Sin SSH.** No sabemos cómo llega esta PC a la placa. Sirve cualquier medio
que deje los once archivos en `/tmp` sin cambios: la verificación de abajo
lo confirma. Si el único medio es la tarjeta SD, se copian los archivos a la
SD desde la PC y, en la placa, de la SD a `/tmp`; todo lo demás se hace en
`/tmp`. Si solo hay consola serie, hace falta una herramienta de
transferencia por serie: preguntarle al responsable de la placa cuál hay.

**Verificar la copia.** En la placa:

```sh
cd /tmp
chmod +x *_check *_check_static
md5sum -c MD5SUMS > md5.txt 2>&1; echo "exit=$?" >> md5.txt
cat md5.txt
```

Tiene que decir `: OK` en las diez líneas y `exit=0`:

```
i2c_check: OK
mmio_check: OK
...
toolchain_check_static: OK
exit=0
```

Si el `md5sum` de la placa no acepta `-c`, comparar a ojo: las dos salidas
salen en el mismo orden, y cada suma tiene que ser igual a la de su línea.

```sh
md5sum *_check *_check_static > md5.txt 2>&1
cat md5.txt
cat MD5SUMS
```

Un archivo con otra suma se vuelve a copiar. No correr un binario cuya suma
no coincide.

Guardar también los datos del sistema:

```sh
{ uname -a; id; } > sistema.txt 2>&1
```

## 4. Antes de correr: detener el firmware

**El firmware y estas pruebas no pueden usar los buses a la vez.** Si los
dos hablan con el mismo chip, las transacciones se mezclan y los resultados
no valen; además, el firmware puede tener los buses abiertos.

- Detenerlo **solo con permiso** del responsable de la placa.
- Esta guía no sabe cómo se detiene en esta placa: hay que preguntarlo, y
  preguntar también cómo se vuelve a arrancar.
- Preguntar si, con el firmware detenido, los chips siguen alimentados y la
  FPGA sigue cargada. Los buses I2C 2 y 3 son de la FPGA: el paso 3 los
  necesita así.
- Confirmar con `ps` que el proceso ya no está (el nombre lo sabe el
  responsable).

El paso 1 no toca ningún bus: se corre **antes** de detener el firmware. Los
pasos 2 a 7 se corren todos con el firmware detenido, en una sola sesión.
(El paso 4 tampoco toca la FPGA, pero se corre en la misma tanda.)

## 5. Los pasos

Un paso por vez, en orden. Cada comando deja la salida en un archivo `.txt`
y agrega al final una línea `exit=N` con el código de salida. Después de
cada paso, mirar el archivo (`cat archivo.txt` o `tail -n 30 archivo.txt`).
Si un paso dice "parar", no seguir: traer lo que haya.

**Conviene traer los `.txt` a la PC después de cada paso**, si se puede: si
la placa hay que reiniciarla, `/tmp` se pierde.

En todos los programas:

- una línea que termina en `ok` o `FAIL` es una comprobación; las demás
  solo informan;
- la última línea antes de `exit=` es `RESULT: ...`;
- las líneas `SUMMARY` resumen cada bus o chip: `grep '^SUMMARY' archivo.txt`.

### Paso 1. Toolchain: ¿arrancan los binarios?

Con el firmware corriendo o detenido, da igual. No abre ningún bus ni
dispositivo: solo prueba el entorno de C (cargador dinámico, glibc,
hard-float, hilos, relojes) y lista los nodos de `/dev`.

```sh
cd /tmp
./toolchain_check        > check_dyn.txt    2>&1; echo "exit=$?" >> check_dyn.txt
./toolchain_check_static > check_static.txt 2>&1; echo "exit=$?" >> check_static.txt
```

**Si todo está bien**, en cada archivo:

```
Built with
  compiler: GCC 4.8.3 20140401 (prerelease)
  glibc headers: 2.19
  target: ARMv7, Thumb, hard-float

Checks
  CRC-8 of "123456789" is 0xF4             ok
  ...
  CLOCK_MONOTONIC measures a 20 ms sleep   ok

RESULT: PASS (0 failed)
exit=0
```

- `Running on` dice la glibc y el kernel de la placa (se espera una glibc
  2.19 y Linux 4.1).
- La sección `System (not checked, only reported)` no aprueba ni
  desaprueba. Se espera `present, read/write` en `/dev/i2c-0` a `/dev/i2c-3`,
  `/dev/spidev0.0`, `1.0`, `2.0` y `/dev/mem`. Un `wall clock` cercano a 0
  es normal: el reloj de la placa arranca en 1970.

**Elegir dinámicos o estáticos.** Se define una variable que usan todos los
comandos siguientes:

| Resultado | Qué usar |
|---|---|
| Los dos `RESULT: PASS` | Dinámicos: `S=` |
| El dinámico no arranca (`not found`, típicamente `exit=127`) y el estático pasa | Estáticos: `S=_static`. En la placa falta el cargador `/lib/ld-linux-armhf.so.3` o la glibc no coincide |

```sh
S=            # dinámicos
# S=_static   # estáticos: usar esta línea en su lugar
echo "S=[$S]"
```

`./i2c_check$S` es `./i2c_check` con `S=` y `./i2c_check_static` con
`S=_static`. La variable vale mientras dure la sesión: si se cierra la
consola, volver a definirla.

**Parar** si:

- ninguno de los dos arranca: revisar la copia con `md5sum`;
- `exit=132` (en pantalla, `Illegal instruction`): los flags de CPU no
  coinciden con el procesador;
- algún `FAIL` en `Checks`: el binario corre pero calcula mal.

**El dato que importa:** si los dos pasan, y la sección `Running on`.

### Paso 2. I2C sin transferencias

Detener el firmware antes de este paso (sección 4).

Abre cada bus (`/dev/i2c-0` a `3`), lee las capacidades del adaptador
(`I2C_FUNCS`), prueba la segunda apertura y el lock, y cierra. **No llama a
ninguna función de transferencia: no sale ningún byte por el cable.**

```sh
./i2c_check$S -q > i2c_q.txt 2>&1; echo "exit=$?" >> i2c_q.txt
```

**Si todo está bien:** la primera línea es `i2c_check 0.1.0+<hash>`, con el
hash anotado en la sección 2. En cada bus:

```
Bus 0: /dev/i2c-0
  I2C_FUNCS 0x0C7E0003 (measured before: 0x0C7E0003, same)
  ...
  open                                                         ok
  second open of the same adapter gives -EBUSY (flock)         ok
  lock twice, unlock twice (recursive)                         ok
  unlock without lock gives -EPERM                             ok
  unlock from another thread gives -EPERM                      ok
  close                                                        ok
```

Los buses 0 y 1 (DesignWare) con `0x0C7E0003`; el 2 y el 3 (OpenCores) con
`0x0EFF0009`. Al final:

```
SUMMARY bus=0 state=quiet funcs=0x0C7E0003 nack_errno=NOT_MEASURED timeouts=NOT_MEASURED cut=0 present=NOT_MEASURED expected_missing=NOT_MEASURED unknown=NOT_MEASURED block_overread=NOT_MEASURED failed=0
...
SUMMARY bus=3 state=quiet funcs=0x0EFF0009 nack_errno=NOT_MEASURED timeouts=NOT_MEASURED cut=0 present=NOT_MEASURED expected_missing=NOT_MEASURED unknown=NOT_MEASURED block_overread=NOT_MEASURED failed=0

RESULT: PASS (0 failed)
exit=0
```

Las cuatro líneas `SUMMARY` tienen que decir `state=quiet`. Si no se pudo
abrir ningún bus, el resultado es `RESULT: FAIL (nothing tested)`.

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `RESULT: FAIL (nothing tested)` | No se pudo abrir ningún bus | Ver la sección 8. No seguir con el paso 3 |
| `state=absent`, `absent (-ENOENT (2))` | No existe ese `/dev/i2c-N` | Anotar y seguir; en el paso 3 no correr ese bus |
| `open ... FAIL` y `-EACCES` | Falta permiso | Correr como `root` |
| `open ... FAIL` y `-EBUSY` | Otro programa tiene el bus tomado con `flock` | ¿El firmware sigue corriendo? Confirmarlo antes de seguir |
| `(measured before: ..., DIFFERENT)` | El adaptador no es el esperado | Anotar y seguir |
| Otro `FAIL` | La librería no cumple | Parar y traer la salida |

**El dato que importa:** `funcs=` de cada bus.

### Paso 3. I2C: un bus por vez

Solo lecturas. Recorre las direcciones `0x08` a `0x77` y en cada una hace
una lectura que no cambia nada:

- en las direcciones de los chips conocidos, la lectura de un registro de
  solo lectura (manda el número de registro y lee);
- en la EEPROM (`0x50`) y en direcciones desconocidas, una lectura de un
  byte, como `i2cdetect -r` (en la EEPROM eso mueve su contador interno de
  dirección, nada más);
- no toca `0x03`–`0x07`, `0x78`–`0x7F`, `0x0C` (alerta de SMBus), `0x5B`
  (dirección global de los LTC2975) ni `0x5D`, `0x61`, `0x63`, `0x64`
  (aparecen como `SK`).

Después lee la identidad de los chips que encontró, repite lecturas para
probar la librería y mide tiempos. Si un bus está trabado, lo corta después
de 3 timeouts seguidos, así que no se queda minutos.

En el primer LTC2975 que identifica en el bus, lee una vez el bloque
`MFR_EIN` con su largo exacto (12 bytes) y comprueba que `STATUS_CML` no
cambie. **Esta corrida no deja ninguna marca en un chip.** Las lecturas de
bloque de más o de menos, que sí pueden dejarla, están en la opción `-o`,
fuera de la corrida normal (sección 6).

Empezando por los DesignWare:

```sh
./i2c_check$S -b 0 > i2c_0.txt 2>&1; echo "exit=$?" >> i2c_0.txt
./i2c_check$S -b 1 > i2c_1.txt 2>&1; echo "exit=$?" >> i2c_1.txt
./i2c_check$S -b 2 > i2c_2.txt 2>&1; echo "exit=$?" >> i2c_2.txt
./i2c_check$S -b 3 > i2c_3.txt 2>&1; echo "exit=$?" >> i2c_3.txt
```

Se espera que cada bus tarde segundos. Si uno tarda más de un minuto sin
terminar, cortarlo con Ctrl-C, anotar cuál fue y seguir con el siguiente con
`-i` (sin pruebas con chips) o con un rango chico (`-r 50-5f`). La salida se
escribe línea por línea: el archivo queda con lo que alcanzó a hacer.

**Si todo está bien**, al final de cada archivo hay una línea así (los
números de `present` y `unknown` dependen de lo que tenga la placa):

```
SUMMARY bus=0 state=ok funcs=0x0C7E0003 nack_errno=-EREMOTEIO(121) timeouts=0 cut=0 present=4 expected_missing=0 unknown=0 block_overread=NOT_MEASURED failed=0

RESULT: PASS (0 failed)
exit=0
```

Qué se espera en cada bus, según la tabla de referencia del programa (no
medida; cada placa tiene la suya):

| Bus | Adaptador | `nack_errno` esperado | Chips esperados |
|---|---|---|---|
| 0 | DesignWare | `-EREMOTEIO(121)` | MAX31730 `0x1C`; LTC2975 `0x5C`, `0x5F` y `0x62` (o `0x5E`) |
| 1 | DesignWare | `-EREMOTEIO(121)` | SX1509B `0x3E`, `0x3F`; TPS6287 `0x44`, `0x46`, `0x47`; EMC2305 `0x4D` |
| 2 | OpenCores | probablemente `-EIO(5)` | EEPROM `0x50`; Si5351 `0x60` |
| 3 | OpenCores | probablemente `-EIO(5)` | Ninguno en la tabla |

Además mirar:

- La grilla del escaneo, como `i2cdetect`: dirección en hex = responde;
  `--` = no responde (NACK); `SK` = no se leyó; `TO` = timeout; `SH` =
  cortado; `EE` = otro error.
- `NACK errno histogram:` con una sola línea por bus, por ejemplo
  `-EREMOTEIO (121)`.
- `compared with ideas.md, section 6:` con cada chip de la tabla, por
  ejemplo:

  ```
      0x5C LTC2975 A                                    expected, present
      0x5E LTC2975 C, firmware emulator address         alternative, absent (-EREMOTEIO (121))
  ```

- `identity:` con la identidad de cada chip; los LTC2975 con
  `MFR_SPECIAL_ID 0x022. -> LTC2975` y `(not busy)`.
- En `i2c_0.txt` se espera que el chip de referencia sea el MAX31730
  (`reference chip: 0x1C (MAX31730)`). La lectura de bloque se hace igual,
  en el primer LTC2975:

  ```
    block read of MFR_EIN (0xC0, 12 bytes) at 0x5C:
      max = count      STATUS_CML 0x00 -> 0x00: unchanged
    block read with max = count                                  ok
      reads past or short of the count: not done (-o)
  ```

  En los buses sin LTC2975 sale
  `block read: no LTC2975 identified on this bus, not tested`: es normal.
  `block_overread=NOT_MEASURED` en el `SUMMARY` también es lo normal sin
  `-o`.

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `RESULT: FAIL (nothing tested)` | No se pudo abrir ese bus | Ver la línea `Bus N` y el paso 2 |
| `bus requested with -b is present ... FAIL` | Ese `/dev/i2c-N` no existe | Anotar y seguir con el siguiente |
| Dos códigos en `nack_errno`, o uno distinto del esperado | Es un dato, no una falla | Anotar y seguir |
| `bus cut after 3 timeouts in a row`, `cut=1` | El bus está trabado (SDA en 0) | No correr nada más en ese bus. Si es el 0, saltear los pasos 6 y 7. Ver la sección 8 |
| `expected, absent` | Un chip de la tabla no respondió (sin alimentación, enable bajo, otra dirección). No es falla | Anotar |
| `present, unknown` o `present, expected on bus N` | Responde algo que no está en la tabla, o un chip apareció en otro bus | Anotar |
| `MISMATCH` | En esa dirección hay otra cosa | Anotar |
| `max = count      STATUS_CML 0x00 -> 0x..: CHANGED` | La lectura de bloque exacta encendió un bit de `STATUS_CML` (no da `FAIL`: es una medición) | Grave para el diseño: traer la salida. Avisar al responsable del firmware (sección 8) |
| `max = count ... INCONCLUSIVE (not 0 before)` | `STATUS_CML` ya tenía un bit de antes | No es falla. Anotar |
| `MFR_COMMON ... BUSY`, `threads: skipped, LTC2975 ... busy`, `block read: skipped, LTC2975 ... busy` | El LTC2975 está ocupado | ¿El firmware sigue corriendo? Confirmarlo y repetir el bus |
| Otro `FAIL` | La librería no cumple | Traer la salida completa; seguir con el bus siguiente |

**El dato que importa:** `nack_errno=` de cada bus (el más importante de
toda la prueba). Después: qué chips respondieron y en qué dirección está el
LTC2975 C (`0x62` o `0x5E`), y que `max = count` diga `unchanged`.

**Antes de los pasos 6 y 7:** en `i2c_0.txt`, la dirección `0x30` tiene que
estar vacía. La primera columna de la fila `30:` de la grilla tiene que ser
`--`:

```sh
grep '^  30:' i2c_0.txt
```

Si no es `--`, anotarlo: en el paso 6 hay que agregar `-n` con otra
dirección que figure `--` en esa grilla (por ejemplo `-n 31`), y fuera del
rango `5c`–`64`.

### Paso 4. MMIO: mapear la ventana de la FPGA

**No lee ni escribe ningún registro de la FPGA.** Primero corre pruebas
sobre archivos en `/tmp` (entre ellas un archivo disperso de 4 GB, que en
`tmpfs` ocupa unos pocos KB y se borra al terminar). Después abre y cierra
dos ventanas sobre `/dev/mem` en el bridge `0xFF200000`, sin tocarlas.

```sh
./mmio_check$S > mmio.txt 2>&1; echo "exit=$?" >> mmio.txt
```

**Si todo está bien:** la cuarta línea dice `euid 0` (root), todas las
comprobaciones dicen `ok`, y al final:

```
/dev/mem at the bridge: map and unmap, no access
  open 0xFF200000, 0x200000 bytes: 0
  open the whole bridge (2 MB)                             ok
  /proc/self/maps: 2097152 bytes of /dev/mem mapped
  ... maps 2 MB, not more                                  ok
  close                                                    ok
  nothing left mapped after close                          ok
  open 0xFF200010, 16 bytes: 0
  open 16 bytes at 0xFF200010 (not page-aligned)           ok
  ... maps one page                                        ok
  close                                                    ok

RESULT: PASS (0 failed)
exit=0
```

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `create a sparse file of 4 GB ... FAIL` | `/tmp` no admite ese archivo. No es falla de la librería | Anotar y seguir. No repetir con `-t` apuntando a la SD |
| `open the whole bridge (2 MB) ... FAIL` con `-EACCES` | Falta permiso | Correr como `root` |
| Ese `FAIL` con `-EPERM` o `-EINVAL` | El kernel no deja mapear ese rango | Es el dato: anotar y seguir |
| `RESULT: FAIL (timeout: a test hung)` | Una prueba sobre archivo se colgó | Traer la salida y seguir |
| Otro `FAIL` en las secciones `Open errors` a `Locking and threads` | El código del GCC 4.8.3 no hace lo mismo que en el PC | Traer la salida y seguir |

**El dato que importa:** que las dos ventanas se abran, y el número de
`/proc/self/maps` (tiene que ser `2097152`).

### Paso 5. SPI: configuración de los nodos

**No emite ninguna trama y no cambia ningún modo.** Abre `/dev/spidev0.0`,
`1.0` y `2.0`, muestra la configuración que tiene el kernel y prueba lo que
no necesita una trama. Una de las pruebas fuerza un error (`-EFAULT`) que,
según el fuente de Linux 4.1, el kernel da antes de empezar la
transferencia: no sale nada por el cable.

Antes, que no haya procesos colgados en estado `D`:

```sh
grep -l 'State:.*(disk sleep)' /proc/[0-9]*/status
```

No tiene que mostrar nada. Cada línea es un proceso en estado `D` (para ver
cuál es, `cat` de esa ruta cambiando `status` por `cmdline`). Se lee `/proc`
porque el `ps` de BusyBox puede no mostrar la columna de estado. Si aparece
alguno, no correr este paso: un nodo SPI con un proceso colgado deja colgado
también al que lo abra. Hay que reiniciar la placa (sección 8).

Opcional, para que informe el reloj de los DesignWare (si ya está montado o
no se quiere, no hace falta; solo falta ese dato):

```sh
mount -t debugfs none /sys/kernel/debug
```

```sh
./spi_check$S > spi_0.txt 2>&1; echo "exit=$?" >> spi_0.txt
```

**Si todo está bien:** en cada nodo, el driver y la configuración. Por
ejemplo:

```
Node /dev/spidev0.0
  controller driver: dw_spi_mmio
  mode 0x01 (RD_MODE32): SPI mode 1 (CPOL 0, CPHA 1), flags: none
  bit order: MSB first
  ...
  compared with ideas.md, section 1 (DesignWare (HPS)): mode 1 same
  ...
  spi_xfer with an unreadable tx: -EFAULT (14)
  kernel error passed unchanged (-EFAULT)                  ok
  ...
  spi_set_mode to the current mode gives 0                 ok
  ... and the node is unchanged                            ok
  second spi_open of the same node gives -EBUSY            ok
```

En `spidev2.0` se espera `controller driver: spi_altera`, `SPI mode 0` y
`compared with ideas.md, section 1 (Altera SPI (FPGA)): mode 0 same, 20000000 Hz same`.
Al final:

```
SUMMARY node=/dev/spidev0.0 state=present mode=1 flags=0x0 bits=8 lsb_first=0 max_hz=1000000 failed=0
...
RESULT: PASS (0 failed)
exit=0
```

`bits` y `max_hz` son los del device tree: se anotan, no se juzgan.

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `RESULT: FAIL (nothing tested)` | No se pudo abrir ningún nodo | Ver las líneas `Node` |
| `absent (-ENOENT (2))` en un nodo | Ese nodo no existe. No es falla por sí solo | Anotar |
| `open ... FAIL` con `-EBUSY` | Otro programa tiene el nodo abierto | ¿El firmware sigue corriendo? |
| `... DIFFERENT` | El nodo no tiene el modo o la velocidad esperados. No es falla | Anotar |
| `spi_xfer with an unreadable tx:` con otro código | Es el dato | Anotar |
| Se cuelga y no responde a Ctrl-C | Proceso en estado `D` | Si hay otra consola, `tail -n 5 /tmp/spi_0.txt` dice en qué nodo (última línea `Node ...`). Anotarlo y reiniciar la placa |
| Otro `FAIL` | La librería no cumple | Traer la salida y seguir |

**El dato que importa:** las tres líneas `SUMMARY`, `controller driver`,
`spidev bufsiz` y `spi_m_clk`.

### Paso 6. PMBus sin escrituras

Corre contra los LTC2975 del bus 0 (`0x5C`, `0x5F`, `0x62` y `0x5E` como
alternativa del tercero). Qué emite:

- primero, sin tocar el bus, los vectores de prueba (CRC-8, PEC, formatos
  L11 y L16) y las pruebas de argumentos inválidos;
- en la dirección vacía `0x30`, una lectura de un byte para confirmar que no
  responde. Si no responde, lecturas y **tramas de escritura a esa dirección
  vacía**: sale la dirección `0x30` y, como nadie contesta, el adaptador
  corta ahí y no sale ningún byte de datos. Si `0x30` responde, todo eso se
  saltea;
- en cada LTC2975, **solo lecturas** de comandos sin página (identidad,
  `MFR_CONFIG_ALL`, `STATUS_CML`, telemetría de entrada, `MFR_EIN` con el
  largo exacto). Ninguna escritura de registro, ni siquiera `PAGE`.

Si en el paso 3 `0x30` no estaba vacía, agregar `-n XX` con la dirección
elegida.

```sh
./pmbus_check$S > pmbus_def.txt 2>&1; echo "exit=$?" >> pmbus_def.txt
```

**Si todo está bien:** la primera línea es
`pmbus_check 0.1.0+<hash> (i2c 0.1.0+<hash>)`, con el hash de la sección 2,
y la segunda termina en
`no register writes`. Después:

```
SUMMARY vectors_and_arguments failed=0

Bus /dev/i2c-0

NACK address 0x30
  i2c_recv_byte gives -EREMOTEIO (121): that is the NACK errno of this adapter
```

En cada LTC2975 presente, `identity` con `MFR_SPECIAL_ID` y
`MFR_CONFIG_ALL 0x....: pec_en 0` (o `pec_en 1`; los dos valen). Al final
(`special_id` termina en un dígito que depende del chip; `0x5E` o `0x62` va
a estar ausente):

```
SUMMARY addr=0x5C state=ok special_id=0x022. pec_en=0 cml_exact=ok busy_skips=0 busy_checks=0 paged=skipped page_restored=n/a failed=0
...
SUMMARY addr=0x5E state=absent special_id=NOT_READ errno=-EREMOTEIO(121) pec_en=NOT_READ cml_exact=NOT_MEASURED busy_skips=0 busy_checks=0 paged=skipped page_restored=n/a failed=0
SUMMARY bus=0 nack_errno=-EREMOTEIO(121) write_frames=tested

RESULT: PASS (0 failed, 3 LTC2975 tested, without paged reads)
exit=0
```

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0 | El código del GCC 4.8.3 no da lo mismo que en el PC | Traer la salida. **No** correr el paso 7 |
| `RESULT: FAIL (vectors and argument checks passed; bus NOT TESTED: ...)` | No se pudo abrir `/dev/i2c-0` | Ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware?). No correr el paso 7 |
| `0x30 answers` o `UNEXPECTED`, y `write frames NOT tested` en `RESULT` | Hay algo en `0x30`, o el bus dio un código raro | Repetir con `-n` y otra dirección vacía (paso 3) |
| `cml_exact=INCONCLUSIVE` | `STATUS_CML` ya tenía un bit de antes de esta corrida (los bits son pegajosos) | No es falla. Anotar |
| `cml_exact=SET` y `STATUS_CML stays 0 ... FAIL` | La lectura de bloque exacta marca una falla | Grave: traer la salida |
| `state=busy`, `busy_skips` > 0, líneas que terminan en `BUSY` | El chip estaba ocupado | ¿El firmware sigue corriendo? |
| `state=not_ltc2975` | En esa dirección hay otro chip | Anotar; se imprimen los bytes crudos |
| `RESULT: FAIL (no LTC2975 tested, ...)` | Ningún chip respondió | Mirar los `SUMMARY`. No correr el paso 7 |
| `RESULT: FAIL (timeout in the argument checks ...)` | Falta un chequeo en la librería. No tocó ningún chip | Traer la salida. No correr el paso 7 |
| Otro `FAIL` | La librería no cumple | Traer la salida. No correr el paso 7 |

**El dato que importa:** `SUMMARY vectors_and_arguments`, `pec_en=` y
`cml_exact=` de cada chip, `write_frames=tested` y `nack_errno=` del bus.

### Paso 7. PMBus con `PAGE` (el único que escribe)

Correrlo **solo si el paso 6 dio `RESULT: PASS`**.

En cada LTC2975 lee `PAGE`, **lo escribe** (0 a 3), hace lecturas paginadas
(tensión, corriente, temperatura, potencia, `VOUT_COMMAND`,
`VOUT_OV_FAULT_LIMIT`, `STATUS_WORD`), corre 4 hilos con una página cada uno,
y al final **restaura `PAGE`** al valor del principio. Lo restaura también si
una prueba falla o si se corta con Ctrl-C. `PAGE` solo elige a qué canal van
los comandos siguientes: no cambia ninguna tensión ni se guarda en EEPROM.
Ninguna otra escritura.

```sh
./pmbus_check$S -p > pmbus_p.txt 2>&1; echo "exit=$?" >> pmbus_p.txt
```

**Si todo está bien:** la segunda línea termina en `-p (writes PAGE)`. En
cada LTC2975, la sección `paged reads (-p): writes PAGE, restores it at the end`,
con `page 0` a `page 3` y sus valores. `VOUT_COMMAND` de cada página debería
ser el nominal de ese canal (0,55, 0,75, 1,2 o 1,8 V en la placa de
referencia). Al final de cada chip:

```
  PAGE restored to 0x00: write 0, read back 0x00
  PAGE restored                                                ok
```

Y:

```
SUMMARY addr=0x5C state=ok special_id=0x022. pec_en=0 cml_exact=ok busy_skips=0 busy_checks=0 paged=tested page_restored=yes failed=0
...
RESULT: PASS (0 failed, 3 LTC2975 tested, with paged reads)
exit=0
```

| Qué se ve | Qué significa | Qué hacer |
|---|---|---|
| `pec_en is 1: every PAGE write without PEC is SKIPPED` | El chip exige PEC: las escrituras sin PEC se saltean | Normal. Anotar |
| `VOUT_COMMAND is not different on every page` | Dos canales tienen el mismo nominal | No es falla. Anotar |
| `threads: every value is the one of its own page` o `threads: each read right after its own PAGE write` con `FAIL` | Un hilo leyó el dato de otra página | Grave: traer la salida |
| `WARNING: PAGE of 0x.. NOT restored (was 0x..)` o `page_restored=NO` | `PAGE` quedó cambiado en ese chip | **Avisar al responsable antes de arrancar el firmware.** Ver la sección 8 |
| `RESULT: FAIL (interrupted, ...)` | Se cortó con una señal | Mirar que diga `PAGE restored ... ok` |
| Otro `FAIL` | La librería no cumple | Traer la salida |

**El dato que importa:** `page_restored=yes` y `paged=tested` en cada chip,
las comprobaciones de `threads`, y los valores de cada página.

## 6. Las pruebas que quedan afuera

**`uart`** no está en esta guía: su prueba tiene guía propia en
[`bus/uart/LEEME.md`](../bus/uart/LEEME.md), «Prueba en la placa», y todos
sus pasos son con acuerdo.

No se corren en la corrida normal. Cada una escribe algo o puede colgar la
placa: se corre solo con acuerdo del responsable, sabiendo qué hay conectado.
Lo que hay que saber de cada una:

**`i2c_check -l`.** Sondea las direcciones del rango del LTC2975 que no
están en la tabla (`0x5D`, `0x61`, `0x63`, `0x64`) con una lectura de
`MFR_COMMON`. Eso **manda el byte de comando `0xEF`** a lo que haya en esa
dirección. Riesgo: si hay otro chip, recibe ese byte como el número de un
registro. Antes: saber qué puede haber en esas direcciones.

**`i2c_check -o`: la medición que el proyecto necesita para decidir si el
block read de `1 + max` sirve.** La librería lee un bloque como la cuenta más
`max` bytes en una sola transferencia, porque ningún adaptador de la placa
hace SMBus block read. Falta saber si el LTC2975 lo acepta cuando `max` es
mayor que la cuenta. Con `-o`, en el primer LTC2975 del bus, además de la
lectura exacta: `max 32 (more)`, `raw 33 bytes` (muestra qué manda el chip
después del último dato, en `after the data:`) y `max 4 (less)`.
`STATUS_CML` se lee antes y después de cada una.

- Riesgo: una lectura de más o de menos puede dejar un bit **pegajoso** en
  `STATUS_CML` y `ALERTB` en bajo en ese LTC2975. No se borran solos: solo con
  `CLEAR_FAULTS` (que es una escritura, y además borra los `MFR_*_PEAK` y
  `MFR_*_MIN` del chip) o con un ciclo de alimentación del chip. Ningún
  programa de esta guía hace ninguna de las dos cosas.
- Se corre con acuerdo del responsable, **una vez, sobre un solo bus**,
  sabiendo quién y cómo va a borrar la marca. Con los valores de referencia,
  el bus 0:

  ```sh
  ./i2c_check$S -b 0 -o > i2c_0_o.txt 2>&1; echo "exit=$?" >> i2c_0_o.txt
  ```

- Qué mirar: las líneas `max 32 (more)` y `raw 33 bytes` (`unchanged` o
  `CHANGED`), `after the data:` y el campo `block_overread=` del `SUMMARY`
  (`UNCHANGED`, `CHANGED`, `INCONCLUSIVE` o `ERROR`). Una vez que una lectura
  enciende un bit, las siguientes salen `INCONCLUSIVE`: es lo esperado.

**`i2c_check -B`.** Una lectura de bloque de `MFR_EIN` con largo 255 (el
bloque tiene 12 bytes), con su tiempo, en el primer LTC2975 del bus. Riesgo:
lee de más, así que puede dejar la misma marca que `-o`, y se acerca al
timeout de SMBus del chip. Mismas condiciones que `-o`.

**`mmio_check -r 0xADDR` y `-w 0xADDR=0xVAL`.** Leen o **escriben** un
registro de la FPGA. Riesgo: leer una dirección sin componente, con la FPGA
sin configurar o con el bridge en reset **puede colgar la placa entera**; hay
registros que se borran al leerlos; escribir cambia el hardware (un PIO de
salida mueve un pin real). Antes: las direcciones salen del diseño de la
FPGA, no por tanteo (un componente System ID en el offset `0x0` es el mejor
primer registro). Los números van en hex con `0x`, múltiplos de 4, entre
`0xFF200000` y `0xFF3FFFFF`. Se corre mirando la consola, porque si la placa
se cuelga `/tmp` se pierde:

```sh
./mmio_check$S -r 0xFF2XXXXX 2>&1 | tee mmio_r1.txt
```

Con `tee` el código de salida es el de `tee`: vale la línea `RESULT`.

**`spi_check -m`.** Cambia el bit CPHA del modo de cada nodo, lo lee de
vuelta y lo restaura. Ninguna trama. Riesgo: si la restauración falla
(`mode restored ... FAIL`) o el programa muere en el medio (por ejemplo con
`kill -9`), el nodo queda en otro modo hasta reiniciar.
Antes: nada especial; en el nodo Altera (`spidev2.0`) se espera
`-EINVAL (22)`.

**`spi_check -x NODO -M MODO -w ...`.** **Emite tramas**: lo que sale por
MOSI lo interpreta el chip conectado, y puede escribir un registro, una
EEPROM o una salida. El programa no valida la respuesta. Riesgo extra en
`spidev2.0`: si la FPGA no responde, el proceso se cuelga sin vuelta atrás y
hay que reiniciar. Antes: saber qué chip hay en ese nodo y qué hace cada
byte, y que la FPGA esté cargada. El ejemplo del `LEEME.md` de `bus/spi` es
para un ADS7953.

**`pmbus_check -m`.** Una lectura de bloque de `MFR_EIN` con PEC y largo 32,
mayor que el del bloque (12). No escribe, pero puede dejar la misma marca
que `i2c_check -o` (bit pegajoso en `STATUS_CML`, `ALERTB` bajo), que se
borra igual: `CLEAR_FAULTS` o ciclo de alimentación. Da `cml_overread=` en
`SUMMARY`. Antes: acuerdo del responsable, un solo chip:

```sh
./pmbus_check$S -m -a 5c > pmbus_m.txt 2>&1; echo "exit=$?" >> pmbus_m.txt
```
## 7. Qué traer de vuelta

| Archivo | Paso |
|---|---|
| `md5.txt`, `sistema.txt` | Verificación |
| `check_dyn.txt`, `check_static.txt` | 1 |
| `i2c_q.txt` | 2 |
| `i2c_0.txt`, `i2c_1.txt`, `i2c_2.txt`, `i2c_3.txt` | 3 |
| `mmio.txt` | 4 |
| `spi_0.txt` | 5 |
| `pmbus_def.txt` | 6 |
| `pmbus_p.txt` | 7 |
| `dmesg.txt` | Mensajes del kernel durante la prueba |
| Notas a mano | Lo que se vio en pantalla, cortes, cuelgues, qué se saltó |

Antes de volver a arrancar el firmware (por si eso reinicia la placa):

```sh
cd /tmp
dmesg > dmesg.txt 2>&1
tar -cf resultados.tar md5.txt sistema.txt check_dyn.txt check_static.txt \
    i2c_q.txt i2c_0.txt i2c_1.txt i2c_2.txt i2c_3.txt \
    mmio.txt spi_0.txt pmbus_def.txt pmbus_p.txt dmesg.txt
tar -tf resultados.tar
```

Si falta algún archivo (un paso que no se corrió), `tar` lo avisa: sacarlo
de la lista. Agregar los que se hayan generado de más (por ejemplo, una
repetición con otro nombre).

Desde la PC, con red:

```bash
scp root@IP_DE_LA_PLACA:/tmp/resultados.tar .
```

Sin red, por el mismo medio por el que llegaron los binarios. Si es la SD,
copiar solo el `.tar` al final.

## 8. Si algo sale mal

**Un programa no arranca.**

- `Permission denied` (`exit=126`): falta `chmod +x`.
- `not found` (`exit=127`): con el dinámico, falta el cargador; usar
  `S=_static` (paso 1). Con el estático, revisar `md5sum`.
- `exit=132` (`Illegal instruction`): parar, el binario no es para este
  procesador.
- `RESULT: FAIL (bad options)`: el comando está mal escrito; la salida
  muestra el uso correcto.

**Un programa se cuelga** (más de un minuto sin terminar).

1. Ctrl-C. La salida se escribe línea por línea, así que el archivo queda
   con lo que alcanzó a hacer: `tail -n 20 archivo.txt`.
2. Anotar el paso, el comando y la última línea.
3. Si no responde a Ctrl-C (proceso en estado `D`, posible en SPI), no se
   puede matar: copiar a mano o fotografiar las últimas líneas de los `.txt`
   que importen y reiniciar la placa. Al reiniciar, `/tmp` se pierde.

**Un bus I2C trabado** (`bus cut after 3 timeouts`, `cut=1`, o `TO` en la
grilla). Un chip SMBus suelta el bus solo en milisegundos. Un chip I2C puro
(Si5351, SX1509B, una EEPROM) que queda tirando SDA a 0 **no se recupera
solo**. No correr nada más en ese bus; si es el bus 0, saltear los pasos 6
y 7. Un reinicio de la placa puede no alcanzar si el chip no pierde la
alimentación: consultar al responsable.

**`RESULT: FAIL (nothing tested)`** (`i2c_check`, `spi_check`). El programa
no pudo abrir ningún bus o nodo: no se probó nada contra el hardware. No es
un defecto de la librería. Revisar:

```sh
ls -l /dev/i2c-* /dev/spidev* /dev/mem
id
```

Faltan los nodos en `/dev`, falta ser `root`, o el firmware los tiene
abiertos (`-EBUSY`). En `pmbus_check` el equivalente es `bus NOT TESTED`.

**`PAGE` no restaurado** (`WARNING: PAGE of 0x.. NOT restored (was 0x..)`).
Avisar al responsable antes de arrancar el firmware. Si el BusyBox trae
`i2cset`, se restaura con el valor del aviso (para `0x5C` y `0x00`:
`i2cset -y 0 0x5c 0x00 0x00`) y se verifica con `i2cget -y 0 0x5c 0x00`.
`i2cset` no manda PEC: con `pec_en=1` el chip lo ignora sin aviso, y
entonces hay que reiniciar el chip.

**Dejar la placa como estaba.**

1. Traer los resultados (sección 7).
2. Volver a arrancar el firmware como indique el responsable.
3. Avisarle si en algún paso, o en una prueba de la sección 6 (`-o`, `-B`,
   `-m`), apareció `CHANGED`, `SET` o `INCONCLUSIVE` en `STATUS_CML`: el
   firmware puede encontrar un bit de falla de comunicación encendido en un
   LTC2975.
4. `/tmp` se borra solo al reiniciar. Si no se va a reiniciar:

   ```sh
   cd /tmp
   rm -f toolchain_check toolchain_check_static i2c_check i2c_check_static \
         mmio_check mmio_check_static spi_check spi_check_static \
         pmbus_check pmbus_check_static MD5SUMS \
         md5.txt sistema.txt check_dyn.txt check_static.txt \
         i2c_q.txt i2c_0.txt i2c_1.txt i2c_2.txt i2c_3.txt \
         mmio.txt spi_0.txt pmbus_def.txt pmbus_p.txt dmesg.txt \
         resultados.tar
   ```

## 9. Planilla

| ✓ | Paso | Comando | Resultado esperado | Resultado obtenido |
|---|---|---|---|---|
| ☐ | Copia | `md5sum -c MD5SUMS` | 10 × `OK`, `exit=0` | |
| ☐ | 1 | `./toolchain_check` | `RESULT: PASS (0 failed)` | |
| ☐ | 1 | `./toolchain_check_static` | `RESULT: PASS (0 failed)` | |
| ☐ | 1 | Elegir `S=` o `S=_static` | — | `S=` ______ |
| ☐ | — | Firmware detenido (con permiso) | — | |
| ☐ | 2 | `./i2c_check$S -q` | 4 × `state=quiet`, `RESULT: PASS` | |
| ☐ | 3 | `./i2c_check$S -b 0` | `state=ok`, `nack_errno=-EREMOTEIO(121)` | `nack_errno=` |
| ☐ | 3 | `./i2c_check$S -b 1` | `state=ok`, `nack_errno=-EREMOTEIO(121)` | `nack_errno=` |
| ☐ | 3 | `./i2c_check$S -b 2` | `state=ok`, `nack_errno=` ¿`-EIO(5)`? | `nack_errno=` |
| ☐ | 3 | `./i2c_check$S -b 3` | `state=ok`, `nack_errno=` ¿`-EIO(5)`? | `nack_errno=` |
| ☐ | 3 | `grep '^  30:' i2c_0.txt` | Primera columna `--` | |
| ☐ | 4 | `./mmio_check$S` | `2097152 bytes`, `RESULT: PASS (0 failed)` | |
| ☐ | 5 | `grep -l 'State:.*(disk sleep)' /proc/[0-9]*/status` | Nada | |
| ☐ | 5 | `./spi_check$S` | 3 × `state=present`, `RESULT: PASS (0 failed)` | |
| ☐ | 6 | `./pmbus_check$S` | `vectors_and_arguments failed=0`, `write_frames=tested`, `RESULT: PASS (... without paged reads)` | `pec_en=` / `cml_exact=` |
| ☐ | 7 | `./pmbus_check$S -p` | `page_restored=yes`, `RESULT: PASS (... with paged reads)` | |
| ☐ | — | `tar -cf resultados.tar ...` y copiado a la PC | — | |
| ☐ | — | Firmware arrancado de nuevo | — | |

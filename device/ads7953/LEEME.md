# `ads7953`: ADC ADS7953

Driver del ADC ADS7953 (16 canales, 12 bits, SPI), sobre `spi`. Es el primer
chip SPI del proyecto.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/spi`. Orden de link:
  `libads7953.a libspi.a -lpthread`, los `.a` por ruta.
- Fuente de cada trama, bit, latencia y efecto:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Nada de esta versión corrió todavía en hardware.

## 1. Cómo encaja en el contrato

El contrato común está descripto en
[`device/ltc297x/LEEME.md`](../ltc297x/LEEME.md), sección 1. Este chip
declara en `CONTRACT`:

```
bus spi
```

sin ningún nivel (`REGISTROS.md`, sección 9):

- **No hay capa de registros**: el chip no tiene registros que se lean. Toda
  trama manda una palabra de comando y devuelve una conversión.
- **`init(dev, bus)`**, con `struct spi *bus` y **sin dirección**: en SPI el
  chip lo elige el nodo (`/dev/spidevB.C` es un chip select). La instancia
  tiene solo `magic` y `bus`.
- `test/contract.c` comprueba, con `bus spi`, la firma de `version` y de
  `init(dev, bus)`, los campos `magic` y `struct spi *bus`, y que `init` con
  `NULL` o con una instancia en cero y bus `NULL` dé `-EINVAL`.

## 2. API

`include/ads7953.h` tiene los comentarios de cada función. Resumen:

```c
struct ads7953 {
	unsigned magic;
	struct spi *bus;
};

#define ADS7953_CHANNELS 16
#define ADS7953_CODE_MAX 0x0fffu

const char *ads7953_version(void);
int ads7953_init(struct ads7953 *dev, struct spi *bus);    /* ninguna trama */

int ads7953_read_code(struct ads7953 *dev, unsigned channel, uint16_t *code);
int ads7953_code_to_volts(uint16_t code, float vref, unsigned range,
                          float *volts);                   /* sin bus */
```

Ejemplo: leer el canal 4 y pasarlo a voltios. El nodo, la referencia y el
rango son datos de la placa: los pasa la aplicación. Varios canales se leen
con un bucle, uno por llamada, como hace el firmware.

```c
struct ads7953 adc;
uint16_t code;
float v;
int r;

r = ads7953_init(&adc, bus);              /* bus: spi_open(node, &bus) */
if (!r)
	r = ads7953_read_code(&adc, 4, &code);         /* 3 tramas */
if (!r)
	r = ads7953_code_to_volts(code, 2.5f, 1, &v);
```

El uso completo está en
[`examples/reference/adc.c`](../../examples/reference/adc.c).

Toda función devuelve `0` o `-errno`; en error las salidas no cambian, y un
error de `spi` llega sin cambios. No reserva memoria, no abre archivos, no
tiene mutex propio y no duerme: toma el handle (`spi_lock`) durante cada
secuencia, y funciona con el handle ya tomado por el que llama.

## 3. Las tramas

**Una trama es una llamada a `spi_xfer16` con una sola palabra.** El chip
empieza una trama en cada bajada del chip select, y el bloque SPI de la FPGA
lo mantiene bajo durante todas las palabras de una llamada: varias palabras
en una llamada serían una sola trama de 32, 48... ciclos, que el chip no
admite (`REGISTROS.md`, secciones 2 y 10). Una secuencia son varias
llamadas, con el handle tomado.

La librería manda solo dos tramas (`REGISTROS.md`, 4.1 y 4.4):

| Trama | Valor | Qué hace |
|---|---|---|
| Modo manual, canal c, `DI11` = 0 | `0x1000 \| c << 7` (`0x1000`, `0x1080`, ..., `0x1780`) | Elige el canal que se convierte dos tramas después. Con `DI11` = 0 el chip **conserva** rango, apagado, GPIO en la respuesta y salidas GPO |
| Continuar | `0x0000` | Sigue en el modo actual; en modo manual, con el último canal elegido (en modo automático avanza la secuencia). No escribe nada |

| Función | Tramas, todas con el handle tomado | Respuestas que usa |
|---|---|---|
| `read_code(c)` | manual c, `0x0000`, `0x0000` | La tercera |

- **Latencia**: el dato de un canal sale dos tramas después de pedirlo
  (`REGISTROS.md`, «Latencia»). Las respuestas de las dos primeras tramas
  son de lo que estaba elegido antes y se descartan (se piden con `rx`
  `NULL`). El firmware repite la trama del canal tres veces; acá las dos
  últimas son «continuar», que en modo manual hace lo mismo.
- **Un canal por llamada**, como el firmware. Encadenar pedidos de varios
  canales (`REGISTROS.md`, sección 7) ahorraría tramas, pero nadie lo pide:
  el bucle lo hace la aplicación.
- **Modo SPI**: el chip necesita modo 0. La librería no lo fija ni lo
  consulta: lo hace la aplicación con `spi_set_mode`, si el nodo lo necesita
  (en el bloque de la FPGA el modo es fijo). Velocidad y ancho de palabra
  del nodo los fija la FPGA.
- **No hay función para mandar una trama arbitraria** (rango, GPIO,
  alarmas, modos automáticos, reset). Para eso está `spi_xfer16` de `spi`,
  una palabra por llamada y bajo `spi_lock`; `REGISTROS.md`, sección 5, dice
  qué hace cada trama y cuáles no mandar sin saberlo.

## 4. `init`

Valida los argumentos, guarda el handle y pone el `magic`. **No emite
ninguna trama y nunca da `-ENODEV`**: el chip no tiene identidad, y ninguna
trama que no cambie nada distingue un chip de una línea de datos pegada (un
MISO pegado a 0 da canal 0, código 0, que es una respuesta válida;
`REGISTROS.md`, secciones 1 y 8). Tampoco toca el nodo (ni el modo). Qué
chip hay en cada nodo lo declara la aplicación. La comprobación de que el
chip responde como se espera la hace el programa de placa (sección 7).

## 5. Capa funcional

| Función | Qué hace |
|---|---|
| `read_code(dev, channel, &code)` | Código de 12 bits de un canal (0 a 15), en modo manual |
| `code_to_volts(code, vref, range, &volts)` | Función pura: `code × k × vref / 4096`, k = 1 en rango 1 y 2 en rango 2 |

**El control del canal.** La respuesta trae en `DO15`–`DO12` el canal que
convirtió. Si no es el pedido, la función da **`-EBADMSG`** y no devuelve
ningún código. El control:

- **comprueba** solo que la respuesta trae el canal pedido;
- **no prueba** que haya un chip: con la línea de datos pegada a 0, pedir
  el canal 0 da canal 0 y código 0, y pasa (pegada a 1, lo mismo con el
  canal 15);
- **no prueba** la latencia: las tramas de «continuar» repiten el canal, así
  que con otra latencia la respuesta también traería el canal pedido;
- **falla** si alguien dejó `DI04` = 1 (el chip pone los GPIO en lugar del
  canal): la lectura da error, que es lo correcto, porque la librería no
  puede saber qué hay en ese nibble.

Se eligió `-EBADMSG`, el mismo código que da `pmbus` con un PEC malo, para
no confundirlo con un `-EIO` del kernel.

**Lo que cambia una lectura en el chip.** Lo deja en modo manual (si estaba
en Auto-1 o Auto-2, sale) y con el último canal leído elegido. No reprograma
rango, apagado, GPIO, alarmas ni registros de secuencia: usa `DI11` = 0. El
firmware también cambia el canal elegido en cada lectura.

**Si el chip quedó a mitad de una secuencia de programación** (de alarmas o
de la máscara de Auto-1, porque otro programa se cortó en el medio), la
primera trama de cualquier lectura se interpreta como dato de esa secuencia
(`REGISTROS.md`, sección 1). La librería no lo puede saber: el estado del
chip no se lee.

**Voltios.** El chip no informa ni la referencia (pin REFP, externa, 2 a
3 V) ni el rango con que convirtió: los conoce la aplicación, que los pasa a
`code_to_volts`. No se guardan en la instancia. Es la tensión en el pin; lo
que haya delante (divisores, sensores) es de la aplicación. `-EINVAL` si el código pasa de
`0xFFF`, el rango no es 1 ni 2, o `vref` no es positiva y finita. El rango 2
solo vale con 2 × `vref` ≤ +VA (`REGISTROS.md`, sección 6): la función no lo
comprueba, porque no conoce +VA.

**Lo que queda afuera** hasta que un uso real lo pida: fijar el rango, GPIO,
alarmas, modos Auto-1 y Auto-2, apagado y reset.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, sin bus o `NULL`; canal mayor que 15; punteros `NULL`; en `code_to_volts`, código, rango o referencia inválidos |

## 6. Pruebas de PC

`test/test_ads7953.c`, sin framework y sin bus. `build.sh` la corre en x86_64
con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. El armado de
las tramas y el desarmado de las respuestas salen del header privado
(`src/private.h`), igual que la instancia "inicializada" sin chip: no se
expone nada nuevo en el header público. Un `alarm()` de 60 s corta la prueba
si una llamada se cuelga en el bus falso.

- Las tramas de modo manual de los 16 canales contra una tabla escrita a
  mano desde `REGISTROS.md` (`0x1000` a `0x1780`), y bit por bit: `DI15`–`DI12`
  = `0001`, `DI11` = 0, `DI10`–`DI07` el canal con `DI10` primero,
  `DI06`–`DI00` en 0. Los ejemplos de la sección 7 (canales 4, 7 y 9). La
  trama de continuar, `0x0000`.
- La respuesta: `0x54D2` es canal 5, código 1234, y las 65536 palabras.
- Los voltios: la tabla de ejemplos de la sección 6 de `REGISTROS.md` (2,5 V
  en los dos rangos, 2,048 V y 3,0 V), la tabla 8 del datasheet, los 4096
  códigos con valor exacto (referencias de 2,0 y 2,5 V, los dos rangos), los
  4096 códigos con cinco referencias comparados con el `float` más cercano,
  y los argumentos inválidos con la salida sin cambio.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Canales fuera de rango y punteros nulos, con la salida
  sin cambio; `init` con `NULL`, sin tocar la instancia.

Lo que pasa en el bus (qué tramas salen, el control del canal, un error de
`spi`, varios hilos) lo prueba el programa de placa.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 7.1 Qué toca cada paso

En este chip **toda trama escribe algo en la línea de entrada del chip**: no
hay una forma de probarlo sin mandarle tramas. Por eso el paso 1 no manda
ninguna, y los pasos 2 y 3 son con acuerdo.

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `ads7953_check -n NODO` | **Nada: ninguna trama.** Abre el nodo y lee su configuración del kernel | **Solo lectura** |
| 2 | `ads7953_check -n NODO -c` | Ocho tramas de «continuar» (`0x0000`): no cambian nada, salvo a mitad de una secuencia de programación o en modo automático, donde avanzan la secuencia (7.5) | **Con acuerdo** |
| 3 | `ads7953_check -n NODO -r C1 -r C2 ...` | Lee esos canales (al menos dos distintos) en modo manual: **cambia el canal elegido** del chip y lo deja en modo manual, como hace el firmware en cada lectura | **Con acuerdo** |

Ningún paso manda una trama de programación (rango, GPIO, alarmas, Auto-1,
Auto-2) ni de reset, y ninguno cambia el modo ni la velocidad del nodo.
"Con acuerdo" quiere decir el sí de la persona responsable de la placa, para
ese comando y esa vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** `spi` no tiene un tap, así que
el programa reemplaza la función `ioctl` de la biblioteca de C por una
propia: todo lo que va al nodo, del programa o de las librerías, pasa por
ella **antes** de llegar al kernel. Deja pasar las lecturas de la
configuración del nodo y, como transferencias, solo una palabra de 16 bits
por llamada con una de las tramas que el paso permite: ninguna en el paso 1;
`0x0000` en el 2; `0x0000` y la trama de modo manual de los canales de `-r`
en el 3. Cualquier otra cosa (otra trama, dos palabras en una llamada,
palabras de 8 bits, un cambio de modo) **no se manda**: el programa deja de
mandar todo y termina con `ABORTED: ...` y
`RESULT: FAIL (aborted: refused before it reached the node; ...)`. A
diferencia del tap de `i2c`, acá la transferencia que dispara el aborto no
llega al chip. Mientras corren las pruebas sin bus, no deja pasar nada. Y si
fallan esas pruebas, el programa **no abre el nodo**.

### 7.2 Antes de empezar

1. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) y `spi_check` sin
   opciones: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   pasos 1 y 5. Si no pasaron, no seguir.
2. **Buscar en el código del firmware**, antes de tocar nada
   (`docs/LAB.md`, «Qué se prueba y en qué placa»):
   - qué placas del laboratorio tienen el ADS7953;
   - en qué nodo `spidev` está en cada una (hoy `/dev/spidev2.0` en todas,
     un bloque SPI de la FPGA dedicado al ADC, pero lo fija el device tree de
     cada placa y puede cambiar). **El programa no tiene nodo por defecto**:
     sin `-n` no corre. No inventar nodos (`docs/LAB.md`, regla 5);
   - qué canales usa el firmware en esa placa y qué mide cada uno;
   - qué referencia (tensión en REFP) y qué rango usa (rango 1: 0 a vref;
     rango 2: 0 a 2 × vref);
   - **cómo arma sus tramas**: si lee en modo manual con `DI11` = 0 (solo
     elige el canal, `0x1000 | c << 7`) o con `DI11` = 1 (además escribe
     rango, apagado, GPIO y salidas GPO en cada lectura, `0x18..`); si deja
     `DI04` = 1 (GPIO en la respuesta); si usa Auto-1 o Auto-2; si programa
     alguna vez GPIO (`0x4...`), alarmas (`0xC...` a `0xF...`), la máscara
     de Auto-1 (`0x8000`) o un reset (`0x4200`).
3. Con eso, qué pasos corresponden en esa placa:
   - si el firmware usa Auto-1 o Auto-2, o deja `DI04` = 1: correr **solo el
     paso 1** e informar. El paso 2 avanzaría la secuencia, y el 3 sacaría al
     chip de su modo o daría error;
   - si el firmware programa alarmas o la máscara de Auto-1, el chip puede
     haber quedado **a mitad de esa secuencia** si el firmware se cortó en el
     medio; ahí `0x0000` y la primera trama de una lectura se tomarían como
     dato de la secuencia (un umbral, una máscara). Correr los pasos 2 y 3
     solo si la persona responsable confirma que el firmware se detuvo
     normalmente, o después de un arranque en el que el firmware no llegó a
     programar nada;
   - si la configuración del chip en esa placa no se puede determinar desde
     el firmware, correr solo el paso 1 e informar qué faltó saber.
4. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4), y la FPGA cargada (el nodo es un bloque
   de la FPGA). Si el firmware sigue corriendo, el paso 1 da `-EBUSY` o, peor,
   las tramas de los dos se mezclan.

En los comandos de abajo, `NODO` es el nodo que salió del firmware (por
ejemplo `/dev/spidev2.0`), `C1`, `C2`... son canales que el firmware usa en
esa placa (de 0 a 15, en decimal), y `VREF` y `RANGO`, la referencia en
voltios (por ejemplo `2.5`) y el rango (`1` o `2`) que usa el firmware.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `ads7953_check` (dinámico) y
`ads7953_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el commit
en su primera línea (`ads7953_check 0.1.0+<commit> (spi 0.2.0+<commit>)`), y
tiene que ser el mismo. Si los binarios no están, o el commit no coincide,
parar y avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x ads7953_check ads7953_check_static
md5sum ads7953_check ads7953_check_static > adc_md5.txt 2>&1
cat adc_md5.txt
grep ads7953_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: sin tramas (solo lectura)

**Qué hace.** Primero, sin tocar ningún nodo, las pruebas de PC (tramas,
respuestas, voltios, argumentos contra una instancia cuyo bus no es un nodo
real). Después abre el nodo con `spi_open`, lee del kernel su configuración
(modo, orden de bits, bits por palabra, velocidad máxima) por un descriptor
aparte, y llama a `ads7953_init`. **Ninguna trama**: el programa lo vigila
(arriba) y lo dice en `init_frames=0 ... frames_sent=0`.

```sh
./ads7953_check$S -n NODO > adc_1.txt 2>&1; echo "exit=$?" >> adc_1.txt
tail -n 8 adc_1.txt
```

**Si está bien.** La primera línea es
`ads7953_check 0.1.0+<hash> (spi 0.2.0+<hash>)` y la segunda
`options: node NODO, level none (no frame at all)`. Después:

```
SUMMARY vectors_and_arguments failed=0

Node /dev/spidev2.0
  settings of the node, read from the kernel
    SPI mode 0 (CPOL 0, CPHA 0), mode flags 0x00
    bit order: MSB first
    bits per word of the node: 8 (each frame asks for 16)
    max speed: 20000000 Hz (the FPGA block keeps its own)
  settings of the node read                                      ok
  ads7953_init, with the guard
    init gives 0
  init: 0                                                        ok
  init: not one frame                                            ok
  init: keeps the bus and sets the magic                         ok
  frames only where the level allows them                        ok
  spi_close                                                      ok

SUMMARY node=/dev/spidev2.0 open=ok mode=0 lsb_first=0 bits_per_word=8 max_speed_hz=20000000 init=0 init_frames=0 level=none frames_sent=0 frames_refused=0 failed=0

RESULT: PASS (0 failed, level none, 0 frames sent)
exit=0
```

`bits_per_word` y `max_speed_hz` son los que informa el kernel: se anotan,
no se juzgan (el bloque de la FPGA tiene su ancho y su velocidad fijos, y
cada trama pide 16 bits).

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `RESULT: FAIL (bad options: no -n node)` | Falta `-n NODO`. Volver al punto 2 de 7.2: el nodo sale del firmware |
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: node NOT opened ...)` | Parar. No se tocó ningún nodo. Traer `adc_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún nodo). Traer `adc_1.txt` |
| `RESULT: FAIL (nothing tested: cannot open ...)` | Ver la línea `spi_open:`: `-ENOENT`, no existe ese nodo (¿es el del firmware? ¿la FPGA está cargada?); `-EBUSY`, ¿el firmware sigue corriendo?; `-EACCES`, falta ser root; `-ENOTTY`, no es un nodo `spidev`. Parar e informar; no probar otros nodos por cuenta propia |
| `note: the chip needs mode 0, MSB first ...` | El nodo no está en modo 0 o tiene el orden de bits invertido. No es una falla del paso 1, pero **no correr los pasos 2 y 3**: el programa no mandaría nada. Anotar `mode=` y `lsb_first=` e informar |
| `ABORTED: ...` o `init: not one frame` FAIL | **Grave**: la librería intentó mandar algo (no salió: el programa lo frenó). Parar, no correr otro paso y traer la salida |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** la línea `SUMMARY node=`, con `mode`, `lsb_first`,
`bits_per_word` y `max_speed_hz`.

### 7.5 Paso 2: tramas de «continuar» (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS` sin la nota de modo, si el
punto 3 de 7.2 lo permite, y con el sí de la persona responsable. Al pedir el
acuerdo, decir lo que dice el datasheet de esta trama: **no cambia nada del
chip, salvo a mitad de una secuencia de programación o en modo
automático**. En modo manual el chip convierte otra vez el último canal
elegido; en Auto-1 o Auto-2, cada trama avanza la secuencia. Y si el chip
quedó a mitad de una secuencia de programación, `0x0000` es un dato de esa
secuencia (un umbral de alarma en 0, o la máscara de Auto-1 en 0)
(`REGISTROS.md`, sección 1).

**Qué emite**: todo lo del paso 1 y, después, ocho tramas `0x0000`, una por
llamada, con el handle tomado. Muestra cada respuesta.

```sh
./ads7953_check$S -n NODO -c > adc_c.txt 2>&1; echo "exit=$?" >> adc_c.txt
tail -n 8 adc_c.txt
```

**Si está bien.** La segunda línea dice
`level continue (SENDS continue frames 0x0000)`, y después de lo del paso 1
(los valores son de ejemplo):

```
  8 continue frames (0x0000), one word per call, handle held
    frame 1: tx 0x0000 rx 0x2A3C (channel 2, code 0xA3C), 0
    frame 2: tx 0x0000 rx 0x2A3B (channel 2, code 0xA3B), 0
    ...
    frame 8: tx 0x0000 rx 0x2A3C (channel 2, code 0xA3C), 0
  continue: every frame sent, no error                           ok
  continue: one transfer of one word per frame                   ok
  continue: the same channel in every answer                     ok
...
SUMMARY continue frames=8 errors=0 channel=2 channel_constant=yes words=0x2A3C,0x2A3B,...
SUMMARY node=... level=continue frames_sent=8 frames_refused=0 failed=0

RESULT: PASS (0 failed, level continue, 8 frames sent)
exit=0
```

El canal es el último que eligió el firmware; el código es lo que hay en
esa entrada, y puede variar en los últimos bits entre una trama y otra. Las
dos cosas son datos, no fallas.

| Qué se ve | Qué hacer |
|---|---|
| `continue: the same channel in every answer` FAIL | El canal cambió entre tramas: el chip no está en modo manual (Auto-1 o Auto-2), alguien dejó `DI04` = 1, o la línea de datos no trae lo que se espera. Parar e informar; no correr el paso 3 |
| `note: every answer is 0x0000, which a data line stuck at 0 also gives` (o `0xFFFF`, pegada a 1) | **No es una falla**, pero tampoco prueba que haya un chip: es lo mismo que daría una línea pegada (`REGISTROS.md`, sección 1). Anotarlo; el paso 3 lo distingue |
| `frame N: -E...` o `continue: every frame sent, no error` FAIL | El kernel dio un error. Parar e informar con esa línea |
| `ABORTED: ...` | **Grave**: algo intentó mandar otra trama (no salió). Parar y traer la salida |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** `channel=` y `words=` de `SUMMARY continue`.

### 7.6 Paso 3: leer canales (con acuerdo)

Correrlo solo si los pasos 1 y 2 dieron `PASS` (el 2 sin
`channel_constant=NO`), si el punto 3 de 7.2 lo permite, y con el sí de la
persona responsable. Al pedir el acuerdo, decir: **cambia el canal elegido
del chip y lo deja en modo manual**, que es lo mismo que hace el firmware en
cada lectura; no reprograma rango, GPIO, alarmas ni secuencias (usa
`DI11` = 0). Si el firmware usa `DI11` = 1, el chip queda con la última
configuración que escribió el firmware, y estas lecturas la conservan.

**Qué canales**: los elige quien corre la prueba **entre los que el firmware
usa en esa placa**, **al menos dos distintos** y, si se puede, alguno con una
tensión conocida (una alimentación con divisor, una referencia). Con un solo
canal distinto, una línea de datos pegada a 0 (canal 0) o a 1 (canal 15)
pasaría igual: el programa corre, pero termina con
`RESULT: FAIL (inconclusive: one distinct channel ...)` y
`conclusive=NO`. Si la placa usa un solo canal, correrlo con ese canal e
**informar el resultado como no concluyente**: no es una falla para parar,
pero tampoco un PASS. `-V` y `-R` son opcionales y van juntos: con ellos el
programa muestra también la tensión en el pin.

**Qué emite**, después de lo del paso 1, solo tramas `0x0000` y de modo
manual de los canales de `-r`:

- `read_code` de cada canal: tres tramas (manual c, `0x0000`, `0x0000`); se
  comprueba que sean esas, que la respuesta de la tercera nombre el canal y
  que el código sea el de esa respuesta;
- dos lecturas del primer canal con una falla puesta por el propio programa:
  una en la que cambia el canal de la respuesta antes de dársela a la
  librería (tiene que dar `-EBADMSG` sin código) y otra en la que no manda la
  segunda trama y le da a la librería un `-EIO` (tiene que devolverlo y no
  mandar la tercera). Las tramas que salen son las de una lectura normal, o
  menos;
- tres hilos sobre la misma instancia, 20 lecturas cada uno (180 tramas): cada
  lectura tiene que ser sus tres tramas seguidas, de un mismo hilo. Para que
  esto pruebe que la librería toma el handle durante toda la lectura, el
  programa lo suelta y lo vuelve a tomar después de cada trama, con una
  pausa de 50 µs: si la librería lo tiene tomado, sigue tomado; si no, los
  hilos se intercalan y la prueba falla.

```sh
./ads7953_check$S -n NODO -r C1 -r C2 -V VREF -R RANGO > adc_r.txt 2>&1; echo "exit=$?" >> adc_r.txt
tail -n 10 adc_r.txt
```

(sin `-V VREF -R RANGO` si no se conocen).

**Si está bien.** La segunda línea dice
`level read (SENDS manual frames: changes the selected channel), channels C1,C2`.
Por cada canal (los valores son de ejemplo, con los canales 4 y 2):

```
  read_code channel 4
    frame 1: tx 0x1200 rx discarded, 0
    frame 2: tx 0x0000 rx discarded, 0
    frame 3: tx 0x0000 rx 0x4427 (channel 4, code 0x427), 0
    read_code gives 0, code 0x427 = 1063, 0.648804 V (vref 2.5000 V, range 1)
  read_code: manual frame, two continue, answer from the third   ok
  ... the answer names the channel asked for                     ok
  ... gives 0 and the code of that answer                        ok
```

y después:

```
  read_code channel 4, with the guard flipping the channel bit 0 of the answer
    frame 1: tx 0x1200 rx discarded, 0
    frame 2: tx 0x0000 rx discarded, 0
    frame 3: tx 0x0000 rx 0x4427 (channel 4, code 0x427), given to spi as 0x5427 [fault injected], 0
    read_code gives -EBADMSG (74)
  another channel in the answer: -EBADMSG, code unchanged        ok
  read_code channel 4, with the guard refusing the second frame (EIO, not sent)
    frame 1: tx 0x1200 rx discarded, 0
    frame 2: tx 0x0000 NOT SENT [fault injected], -EIO (5)
    read_code gives -EIO (5)
  an error of spi: unchanged, the sequence stops, code unchanged ok
  3 threads on the same instance, 20 read_code each
    3 threads started, 180 frames, 60 reads, 2 thread switches
  ...
  threads: every read is its three frames in a row, one thread   ok
...
SUMMARY channel=4 read_code=0 frames=ok answer=0x4427 nibble=4 code=0x427 volts=0.648804
SUMMARY channel=2 read_code=0 frames=ok answer=0x2225 nibble=2 code=0x225 volts=0.335083
SUMMARY distinct_channels=2 conclusive=yes bad_nibble=-EBADMSG(74) spi_error=-EIO(5) outputs_unchanged=yes threads=done thread_errors=0 thread_bad=0
SUMMARY node=... level=read frames_sent=190 frames_refused=0 failed=0

RESULT: PASS (0 failed, level read, 190 frames sent)
exit=0
```

Lo que tiene que cumplirse: en cada `SUMMARY channel=`, `nibble` igual al
canal pedido y `read_code=0`; `conclusive=yes`; y, en un canal de tensión
conocida, `volts` cerca de lo esperado. Las líneas con `[fault injected]`
son las fallas que pone el programa: no son del chip.

| Qué se ve | Qué hacer |
|---|---|
| `RESULT: FAIL (inconclusive: one distinct channel ...)`, `conclusive=NO` | Se pasó un solo canal distinto. Si la placa tiene más canales en uso, correrlo de nuevo con dos (con el mismo acuerdo). Si usa uno solo, informar el paso como **no concluyente**, con sus `SUMMARY` |
| `... the answer names the channel asked for` FAIL o `read_code=-EBADMSG(74)` | La respuesta trae otro canal: modo SPI, latencia u orden de bits distintos de los esperados, `DI04` = 1, o una línea pegada (con todas las respuestas en `0x0000` o `0xFFFF`). Parar e informar con las líneas `frame` |
| `note: every code is 0x000 or 0xFFF ...` | Entradas en cero o saturadas, o algo raro en la línea. No es una falla del programa: anotarlo y avisar antes de confiar en esos valores |
| `volts` lejos de lo esperado en un canal conocido | No es una falla del programa: anotar canal, código, `VREF`, `RANGO` y lo esperado. Puede ser la referencia, el rango o lo que hay delante del pin |
| `another channel in the answer ...` o `an error of spi ...` FAIL, u `outputs_unchanged=NO` | La librería no maneja bien un error. Parar e informar |
| `threads: ...` FAIL | La librería no tiene el handle tomado durante toda la lectura, o algo se intercaló. Parar e informar |
| `ABORTED: ...` | **Grave**: la librería intentó mandar una trama que este paso no permite (no salió). Parar, no correr nada más y traer la salida |
| Se cuelga y no responde a Ctrl-C | Anotarlo y avisar: puede hacer falta reiniciar la placa (`PRUEBA_EN_PLACA.md`, sección 8) |
| Cualquier otro `FAIL` | Parar e informar |

Al terminar, el chip queda en modo manual con el último canal leído
elegido. El firmware, al arrancar, vuelve a elegir sus canales.

### 7.7 Qué traer

| Archivo | Paso |
|---|---|
| `adc_md5.txt` | Verificación |
| `adc_1.txt` | 1 |
| `adc_c.txt` | 2, si se corrió |
| `adc_r.txt` | 3, si se corrió |

```sh
cd /tmp
dmesg > adc_dmesg.txt 2>&1
tar -cf adc_resultados.tar adc_md5.txt adc_1.txt adc_c.txt adc_r.txt adc_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué. En `CHIP EN ESTA PLACA`, lo que se averiguó en el
firmware (punto 2 de 7.2), sin copiar código: el nodo, los canales y qué
mide cada uno, la referencia y el rango, y **cómo arma el firmware sus
tramas de lectura** (`DI11` = 0 o 1, y con qué rango): esa es la pregunta P2
de `REGISTROS.md`, que decide si la librería sigue con `DI11` = 0.

Lo que el proyecto necesita (`REGISTROS.md`, sección 11.4): la configuración
del nodo (M1); el canal y las palabras del paso 2 (M2); los nibbles y códigos
del paso 3, que confirman modo, palabra de 16 bits, orden de bits y latencia
(M3); y, en un canal de tensión conocida, el valor esperado al lado del
medido (M4).

### 7.8 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Antes | Nodo, canales, referencia, rango y tramas del firmware | — | Anotados |
| ☐ | Copia | `md5sum ads7953_check ads7953_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./ads7953_check$S -n NODO` | Solo lectura | `mode=0 lsb_first=0`, `frames_sent=0`, `RESULT: PASS (... level none ...)` |
| ☐ | 2 | `./ads7953_check$S -n NODO -c` | Con acuerdo | `channel_constant=yes`, `RESULT: PASS (... level continue ...)` |
| ☐ | 3 | `./ads7953_check$S -n NODO -r C1 -r C2 [-V VREF -R RANGO]` | Con acuerdo | `nibble` = canal en cada `SUMMARY channel=`, `conclusive=yes`, `RESULT: PASS (... level read ...)` |

### 7.9 Opciones del programa

| Opción | Efecto |
|---|---|
| `-n NODO` | El nodo `spidev` del chip. **Obligatoria**, sin valor por defecto |
| `-c` | Manda ocho tramas `0x0000` |
| `-r C` | Lee el canal C (0 a 15, decimal) en modo manual; se repite, hasta 16 veces. Con menos de dos canales distintos el resultado es no concluyente |
| `-V VREF` | Con `-r`: la referencia en voltios, para mostrar tensiones |
| `-R RANGO` | Con `-r` y `-V`: `1` (0 a VREF) o `2` (0 a 2 × VREF) |

`-c` y `-r` no se combinan: un nivel por corrida. Opciones mal escritas dan
`RESULT: FAIL (bad options)` y el uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/ads7953    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/ads7953     # .a y programa de placa
```

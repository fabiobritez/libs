# `tps6287`: TPS6287Bxx

Driver de los reguladores buck TPS6287Bxx con I2C (familia TPS6287B10 a
B30), sobre `i2c`. Fijan la tensión de núcleo de procesadores: **una
escritura equivocada cambia una tensión real**.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libtps6287.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada registro, bit, fórmula, efecto y secuencia:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- **Se escribió y se prueba para la variante `TPS6287B30LA0`** (30 A, sufijo
  LA0: arranca en el rango `01`, paso de 2,5 mV, donde `VSET` = 60 es
  0,55 V). Las otras variantes con I2C (B10 a B25; LA0, HA0 y JE2) comparten
  el mapa de registros según el datasheet, pero **no se probaron**; las HA0
  y JE2 arrancan en otro rango y a 0,8 V o más.
- Nada de esta versión corrió todavía en hardware.

## 1. Cómo encaja en el contrato

El contrato común está descripto en
[`device/ltc297x/LEEME.md`](../ltc297x/LEEME.md), sección 1. Este chip
declara en `CONTRACT`:

```
bus i2c
registers
values
```

- Las mismas funciones, parámetros y campos que `ltc297x`, con prefijo
  `tps6287_`. La instancia tiene solo `magic`, `bus` y `addr`.
- **Cinco registros de un byte, sin páginas**: `page` vale siempre 0 y
  `pages` es 0 en todos los descriptores.
- Flags con los valores comunes (`test/contract.c` los comprueba):

| Registro | Código | Flags |
|---|---|---|
| `VSET` | `0x00` | `R W FMT_SCALED CONTEXT EFFECT DANGER`, unidad `V` |
| `CONTROL1` | `0x01` | `R W EFFECT DANGER` (bits) |
| `CONTROL2` | `0x02` | `R W EFFECT DANGER` (bits) |
| `CONTROL3` | `0x03` | `R W EFFECT` (bits) |
| `STATUS` | `0x04` | `R LIVE READ_EFFECT` (bits; se borra al leer) |

- **`VSET` lleva `CONTEXT`**: su paso depende de `VRANGE`, que está en
  `CONTROL2`. `decode` y `encode` no tocan el bus y dan `-EOPNOTSUPP` (los
  demás registros son campos de bits y también dan `-EOPNOTSUPP`).
  `read_value` y `write_value` de `VSET` leen `CONTROL2` en la misma toma del
  bus y convierten: son exactamente `get_vout` y `set_vout`.
- `FMT_SCALED` en `VSET` es aproximado: además de la escala tiene un
  desplazamiento de 0,4 V. Como `CONTEXT` impide que una herramienta
  convierta por su cuenta, no hace falta un formato nuevo.
- No hay máscara de bits escribibles, ni registro virtual, ni flags nuevos.
  Los campos con unidad que viven dentro de registros de bits (`VRAMP`,
  `SSTIME`) quedan como bits.

## 2. API

`include/tps6287.h` tiene los comentarios de cada función. Resumen:

```c
struct tps6287 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
};

int tps6287_init(struct tps6287 *dev, struct i2c *bus, unsigned addr);

/* capa de registros y valores: el contrato común */

int tps6287_get_vout(struct tps6287 *dev, float *v);     /* V pedidos */
int tps6287_set_vout(struct tps6287 *dev, float v);      /* sin cambiar el rango */
int tps6287_read_status(struct tps6287 *dev, unsigned *status);  /* lee y BORRA */

#define TPS6287_STATUS_HICCUP 0x20u     /* bits de read_status */
#define TPS6287_STATUS_ILIM   0x10u
#define TPS6287_STATUS_TWARN  0x08u
#define TPS6287_STATUS_TSHUT  0x04u
#define TPS6287_STATUS_PBUV   0x02u
#define TPS6287_STATUS_PBOV   0x01u
```

Ejemplo: identificar un regulador y dejarlo en 0,55 V.

```c
struct tps6287 dev;
float v;
int r;

r = tps6287_init(&dev, bus, 0x47);        /* solo lee; identificación débil */
if (!r)
	r = tps6287_set_vout(&dev, 0.55f);  /* -ERANGE si no entra en el rango actual */
if (!r)
	r = tps6287_get_vout(&dev, &v);     /* la tensión pedida, no una medición */
```

El uso completo está en
[`examples/reference/vcore.c`](../../examples/reference/vcore.c); las tres
direcciones y la tensión nominal de cada regulador de la placa de
referencia, en [`examples/reference/board.c`](../../examples/reference/board.c).

## 3. Capa de registros

- Cada acceso es una sola transacción de un byte con puntero:
  `i2c_read_byte` o `i2c_write_byte` (sección 3 de `REGISTROS.md`). Nunca
  una lectura suelta (podría leer `STATUS`), nunca varios bytes seguidos.
- `update_reg` lee y escribe con el bus tomado, y siempre escribe.
- **No vigila lo que se escribe ni lo que se lee**: un `write_reg` de `VSET`
  con un código crudo pone la tensión de ese código en el rango que tenga el
  chip, y un `read_reg` de `STATUS` lo borra. Los flags le dicen a la
  herramienta qué es cada registro (`DANGER`, `READ_EFFECT`), y la
  herramienta decide.
- Un error del bus llega sin cambios: un NACK es `-EREMOTEIO` en los
  adaptadores DesignWare y `-EIO` en los OpenCores.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, sin bus, `NULL`; descriptor que no es de la tabla; `page` distinto de 0; `update_reg` con `val` fuera de `mask`; NaN |
| `-EOPNOTSUPP` | `decode`/`encode` de cualquier registro; `read_value`/`write_value` de un registro de bits |
| `-EACCES` | Escribir `STATUS` |
| `-ERANGE` | `raw` o `mask` mayor que `0xFF` |

Una tensión que no se puede codificar en el rango del chip también da
`-ERANGE`, pero **después** de leer `CONTROL2` (sin escribir nada; sección 4).

## 4. La tensión de salida

`V = 0,4 V + VSET × paso`, con el paso que fija `VRANGE` = `CONTROL2`
b[3:2]:

| `VRANGE` | Paso | Máximo (`VSET` = 255) | 0,55 V es | `VSET` = 60 es |
|---|---|---|---|---|
| `00` | 1,25 mV | 0,71875 V | 120 | 0,475 V |
| `01` (arranque de la LA0) | 2,5 mV | 1,0375 V | 60 | 0,55 V |
| `10`, `11` | 5 mV | 1,675 V | 30 | 0,70 V |

- **Toda conversión lee `CONTROL2` en la misma toma del bus** que `VSET`
  (`get_vout`: lee `CONTROL2` y después `VSET`; `set_vout`: lee `CONTROL2` y
  después escribe `VSET`). Nada se guarda en la instancia: un rango guardado
  quedaría viejo después de un reset, un corte de alimentación o una
  escritura de otro.
- **Fijar la tensión no cambia el rango.** Si la tensión pedida no entra en
  los 256 códigos del rango que el chip tiene, `set_vout` da `-ERANGE` y no
  escribe (solo hizo la lectura de `CONTROL2`).
- **Codificar redondea al código más cercano** (empates al par), como el
  resto del proyecto: la tensión puesta puede diferir de la pedida en medio
  paso (0,625, 1,25 o 2,5 mV). Por lo mismo se acepta hasta medio paso fuera
  de los extremos: 0,3990 V en el rango `01` queda en el código 0 (0,4 V).
- Decodificar es exacto: el código 60 en el rango `01` da el `float` 0,55f,
  y todo código decodificado vuelve a codificarse en sí mismo.
- `get_vout` es la tensión **pedida**: el chip no mide nada.
- Si alguien escribió `VRANGE` y todavía no escribió `VSET`, el chip sigue
  con el rango viejo (`REGISTROS.md` D5) pero `CONTROL2` ya muestra el
  nuevo: `get_vout` da la tensión del rango nuevo, que la salida todavía no
  tiene. Un `set_vout` en ese estado codifica en el rango nuevo y es la
  escritura que lo pone en uso, que es la secuencia del datasheet.

## 5. `init`

Solo lee, bajo un solo `i2c_lock`, y **nunca lee `STATUS`** (se borra al
leerlo). Sigue la propuesta de la sección 1 de `REGISTROS.md`:

1. La dirección tiene que estar entre `0x44` y `0x47`, las únicas del chip;
   si no, `-ENODEV` sin tocar el bus (`-EINVAL` si pasa de `0x7F`).
2. `0xFE` y `0xFF` tienen que leer `0x00` (el datasheet lo garantiza para
   las direcciones no listadas). `0xFE` va primero: es donde otros chips de
   `0x4X` tienen su identificador de fabricante.
3. `CONTROL1` b7 (`RESET`, siempre se lee 0), `CONTROL2` b[7:5] y `CONTROL3`
   b[7:3] (reservados) tienen que valer 0.

Si un valor no coincide, `-ENODEV`; un error del bus llega sin cambios; la
instancia cambia solo si todo salió bien. No lee `VSET`: no aporta nada a la
identificación y nada se guarda.

**Un `init` exitoso no prueba que el chip sea un TPS6287.** El chip no tiene
ningún registro de identidad: solo se comprueba que ciertos bits valgan 0, y
otro chip en `0x44`–`0x47` con esos bytes en 0 (un monitor de corriente con
una medición baja, por ejemplo) también pasa. Qué chip hay en cada dirección
lo dice el esquemático, no el driver. Y al revés, una variante futura que use
los bits reservados daría `-ENODEV`.

## 6. Capa funcional

Las funciones que necesita
[`examples/reference/vcore.c`](../../examples/reference/vcore.c) para
reproducir lo que el firmware hace hoy (dejar cada regulador en su tensión
nominal), y la lectura del estado:

| Función | Transacciones |
|---|---|
| `get_vout` | Lee `CONTROL2` y `VSET`, en una toma del bus |
| `set_vout` | Lee `CONTROL2` y escribe `VSET`, en una toma del bus |
| `read_status` | Lee `STATUS` (y lo borra) |

- `set_vout` **escribe sin consultar el estado del chip**: no mira si la
  salida está encendida, si está en una rampa ni nada más. Solo valida el
  argumento (NaN, y que entre en el rango leído). Riesgos, también en el
  header:
  - el mismo código es otra tensión en otro rango: el código sale del
    `CONTROL2` leído en esa misma toma del bus;
  - la salida llega con la rampa de `VRAMP` (`CONTROL1` b[1:0], 0,5 a
    10 mV/µs) y la función no espera a que termine;
  - el cambio puede bajar el pin PG un instante (con `PGBLNKDVS` = 0, el
    valor de fábrica). Qué se hace con eso es asunto de la aplicación.
- `read_status` lleva `read_` porque devuelve eventos: **borra** los bits
  cuya condición ya pasó, también para cualquier otro lector (el firmware).
- No hay cambio de rango, rampa, soft-start, encendido por software ni
  reset: se alcanzan con la capa de registros y se suman a la capa funcional
  cuando un uso real los pida.

## 7. Pruebas de PC

`test/test_tps6287.c`, sin framework y sin bus. `build.sh` la corre en x86_64
con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. La instancia
"inicializada" sin chip y la conversión salen del header privado
(`src/private.h`): no se expone nada nuevo en el header público. Un
`alarm()` de 60 s corta la prueba si una llamada se cuelga en el bus falso.

- La tabla: los cinco registros comparados campo por campo con una tabla
  esperada escrita desde `REGISTROS.md`.
- La conversión en los cuatro rangos: los extremos (0,4 V y 0,71875, 1,0375
  y 1,675 V), 0,55 V = 120, 60 y 30, `VSET` = 60 = 0,475, 0,55 y 0,70 V, los
  256 códigos ida y vuelta, el redondeo (0,4 y 0,6 de paso a cada lado), medio
  paso fuera de cada extremo, infinitos y NaN, que solo `CONTROL2` b[3:2]
  cambie la conversión, los casos de la sección 7.6 y los ejemplos de la JE2.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Los errores de argumentos de la sección 3, con las
  salidas sin cambio, y `init` fuera de `0x44`–`0x47` sin tocar el bus.

## 8. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 8.1 Qué toca cada paso

| Paso | Comando | Qué hace en un chip | Tipo |
|---|---|---|---|
| 1 | `tps6287_check` | **Solo lee**, y nunca `STATUS` | **Solo lectura** |
| 2 | `tps6287_check -r` | Lee `STATUS` una vez por chip, lo que **borra** sus bits retenidos | **Con acuerdo** |
| 3 | `tps6287_check -w -a XX` | Escribe en `VSET` de un chip **el mismo código que tiene**. **Si la librería está mal, puede escribir otro código, es decir otra tensión** (8.6) | **Con acuerdo**, con advertencia (8.6) |
| 4 | `tps6287_check -d -a XX` | Baja `VSET` de un chip **un código** y lo vuelve al original: **cambia la tensión** un instante | **Con acuerdo**, con advertencia (8.7) |

Ningún paso cambia el rango ni escribe `CONTROL1`, `CONTROL2` o `CONTROL3`.
"Con acuerdo" quiere decir el sí de la persona responsable de la placa, para
ese comando y esa vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba. Lecturas: solo de un byte con puntero, de `VSET`,
`CONTROL1` a `CONTROL3`, `0xFE` y `0xFF`, en las direcciones de la corrida;
`STATUS` solo en el paso 2 y una vez por chip. Escrituras: ninguna en los
pasos 1 y 2; en el 3, solo `VSET` con el código que se leyó; en el 4, solo
`VSET` con ese código o el de abajo. Ante la primera transacción fuera de
eso, **no llama más a la librería** salvo para volver `VSET` a su código
original si lo había tocado, no toca ningún otro chip, lista cada escritura
que salió después del aborto (líneas `AFTER ABORT: ...`, normalmente solo la
restauración de `VSET`) y termina con `ABORTED: ...` y
`RESULT: FAIL (aborted: unexpected write or read; ...)`. La transacción que
lo dispara ya llegó al chip: el control la detecta, no la puede impedir. Y
si fallan las pruebas sin bus (tabla, conversión, argumentos), el programa
**no abre el bus**.

### 8.2 Antes de empezar

1. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` sobre el
   bus de los reguladores: ver
   [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md), pasos 1 a 3.
   Si no pasaron, no seguir.
2. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4). Esta prueba usa el bus I2C como el
   firmware, y el firmware podría estar escribiendo estos chips.
3. Preguntar a la persona responsable **si esta placa tiene TPS6287, en qué
   bus y en qué direcciones**. No se sabe si la placa de prueba los tiene.
   Por defecto el programa usa el bus 1 y las direcciones `0x44`, `0x47` y
   `0x46` (las de la placa de referencia). Si la placa es otra, se pasan con
   `-b N` y un `-a XX` por chip (hex, sin `0x`; el programa acepta solo
   `44` a `47`, las únicas direcciones del chip). No inventar direcciones
   (`docs/LAB.md`, regla 5). En los comandos de abajo, `OPC` son esas
   opciones: vacío con los valores por defecto, o por ejemplo `-b 2 -a 45`.
4. Para los pasos 3 y 4, además: que la persona responsable confirme **con
   el esquemático** que en esa dirección hay un TPS6287. El programa no lo
   puede saber (8.4, "El dato que importa").

### 8.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `tps6287_check` (dinámico) y
`tps6287_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el commit
en su primera línea (`tps6287_check 0.1.0+<commit> ...`), y tiene que ser el
mismo. Si los binarios no están, o el commit no coincide, parar y avisar: no
compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x tps6287_check tps6287_check_static
md5sum tps6287_check tps6287_check_static > tps_md5.txt 2>&1
cat tps_md5.txt
grep tps6287_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 8.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla,
conversión, chequeos de argumentos contra una instancia cuyo bus no es un
adaptador real). Después, en cada dirección:

- `tps6287_init`, con el tap mirando: lecturas de `0xFE`, `0xFF`,
  `CONTROL1`, `CONTROL2` y `CONTROL3`, en ese orden, nada más;
- `VSET` y `CONTROL1` a `CONTROL3` con `read_reg`, dos veces cada uno, y
  cada bit decodificado;
- la tensión con `get_vout` y con `read_value` de `VSET` (cada una: lectura
  de `CONTROL2` y de `VSET`), comparada con la cuenta propia del programa;
- una prueba de hilos: tres hilos sobre la misma instancia, 100 rondas cada
  uno de `get_vout` y una lectura de `CONTROL1`.

**Ninguna escritura y ninguna lectura de `STATUS`**: el programa lo comprueba
con el tap y lo dice en `init_writes=0 init_status_reads=0
read_only_writes=0`.

```sh
./tps6287_check$S OPC > tps_1.txt 2>&1; echo "exit=$?" >> tps_1.txt
tail -n 12 tps_1.txt
```

**Si está bien.** La primera línea es
`tps6287_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes at all, STATUS not read)`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

En cada chip presente (los valores son los de cada chip):

```
Chip at 0x47
  tps6287_init, with the tap
    0x47 read FE -> 00, 0
    0x47 read FF -> 00, 0
    0x47 read 01 -> 28, 0
    0x47 read 02 -> 06, 0
    0x47 read 03 -> 00, 0
    init gives 0
  init: no write on the bus                                      ok
  init: no read of STATUS                                        ok
  ...
    CONTROL1 0x28: RESET 0, SSCEN 0, SWEN 1, FPWMEN 0, DISCHEN 1,
                   HICCUPEN 0, VRAMP 00 (10 mV/us)
    CONTROL2 0x06: reserved b7-5 000, SYNC_OUT_PHASE 0 (120 deg),
                   VRANGE 01 (0.4-1.0375 V, 2.5 mV steps), SSTIME 10 (1 ms)
    CONTROL3 0x00: reserved b7-3 0x00, DROOPEN 0, SINGLE 0, PGBLNKDVS 0
    VSET     0x3C = 60: 0.4 V + 60 x 2.5 mV = 0.550000 V
  ...
  get_vout: reads CONTROL2, then VSET, nothing else              ok
  get_vout is 0.4 V + VSET x the step of VRANGE                  ok
  ...
  threads: each VSET read right after its own CONTROL2 read      ok
  read-only part: no write on the bus                            ok
```

Y al final, una línea `SUMMARY addr=` por dirección:

```
SUMMARY addr=0x47 state=ok init_reads=5 init_writes=0 init_status_reads=0 vset=0x3C vrange=01 step_mv=2.5 vout_v=0.550000 control1=0x28 control2=0x06 control3=0x00 read_only_writes=0 status=NOT_READ level=read_only same=skipped step=skipped vset_restored=n/a failed=0
...
SUMMARY bus=1 open=ok chips_tested=3

RESULT: PASS (0 failed, 3 chips tested, level read_only)
exit=0
```

`vset`, `vrange`, `vout_v` y los tres `control` pueden valer otra cosa: son
datos del chip, no fallas. Las líneas `note:` (`SWEN = 0`, `VRANGE is not
01`, `DROOPEN = 1`) tampoco son fallas: anotarlas.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `tps_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `tps_1.txt` |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué y a qué chip; las `AFTER ABORT`, qué se escribió después). Parar, no correr ningún otro paso, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` o `init: no read of STATUS` FAIL, `init_writes=` o `init_status_reads=` mayor que 0, o `read-only part: no write on the bus` FAIL | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-ENOENT`: no existe ese bus; `-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `state=absent` en todas las direcciones y `RESULT: FAIL (nothing tested: no TPS6287 found ...)` | Nada contestó en esas direcciones (`errno=-EREMOTEIO(121)` en DesignWare, `-EIO(5)` en OpenCores). **Puede ser el resultado correcto**: no se sabe si esta placa tiene el chip. Parar e informar; no probar otros buses ni direcciones por cuenta propia |
| `state=absent` en algunas direcciones | Anotar cuáles; seguir solo si la persona responsable confirma que ahí no hay chip |
| `state=not_tps6287` | Algo contestó en esa dirección con algún bit en 1 de los que el datasheet da en 0 (se ven los bytes en las líneas `read`). Anotar; no es una falla del programa, pero en esa dirección no se corren los pasos 3 y 4 |
| `state=error` (un error de bus que no es un NACK, por ejemplo `-ETIMEDOUT`; cuenta como `FAIL`) | Parar e informar con la línea `init gives` |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** de cada `SUMMARY addr=`, el rango (`vrange`), el
código (`vset`), la tensión (`vout_v`) y los tres bytes de control. En una
LA0 recién encendida se espera `vrange=01`; `control1` `0x28` o `0x2A`,
`control2` `0x05` o `0x06` y `control3` `0x00` (`REGISTROS.md`, secciones 5 y
11, D2 y D3). **Un `state=ok` no prueba que el chip sea un TPS6287** (no
tiene registro de identidad): si los bytes de control no se parecen a esos,
anotarlo y no correr los pasos 3 y 4 en ese chip sin hablarlo con la persona
responsable.

### 8.5 Paso 2: `STATUS` (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, y con el sí de la persona
responsable.

**Qué hace**: todo lo del paso 1 y, en cada chip, **una** lectura de
`STATUS` (`0x04`) con `read_status`. Leer `STATUS` **borra** los bits de
eventos retenidos cuya condición ya pasó (hiccup, límite de corriente,
advertencia y apagado térmico, power-bad por baja o sobretensión): el
firmware, o quien lea después, ya no los ve. No escribe nada y no cambia
ninguna tensión.

```sh
./tps6287_check$S -r OPC > tps_r.txt 2>&1; echo "exit=$?" >> tps_r.txt
tail -n 12 tps_r.txt
```

**Si está bien.** La segunda línea termina en
`level status (no writes, STATUS read once)`. En cada chip:

```
  STATUS (-r): one read, which clears the latched bits
    0x47 read 04 -> 00, 0
  read_status: one read of STATUS, nothing else                  ok
    STATUS 0x00: HICCUP 0, ILIM 0, TWARN 0, TSHUT 0, PBUV 0, PBOV 0 (reserved b7-6 00)
```

y `SUMMARY addr=0x.. state=ok ... status=0x.. level=status ... failed=0`,
`RESULT: PASS (... level status)`, `exit=0`. Un bit en 1 no es una falla del
programa: es lo que el chip tenía retenido (por ejemplo `PBUV` de un
arranque). Anotarlo.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...` | **Grave**: parar, avisar y traer la salida |
| `read_status: one read of STATUS, nothing else` FAIL | Parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** `status=` de cada chip.

### 8.6 Paso 3: `VSET` con el mismo código (con acuerdo)

**Advertencia.** Es la primera escritura, y la primera vez que corre sobre
el chip el código de bus de `set_vout` y `write_value`, que las pruebas de
PC no cubren. Con la librería bien, no cambia ninguna tensión. **Con la
librería mal, puede escribir otro código**: una conversión que lea el rango
del registro equivocado pasa el paso 1 y acá escribiría, por ejemplo, el
código de 0,475 V o de 0,70 V en lugar del de 0,55 V. El control del
programa lo detecta y vuelve `VSET` al original, pero esa escritura ya
salió y la salida se mueve hasta que vuelve. Pedir el acuerdo diciendo esto.

Correrlo solo si los pasos 1 y 2 dieron `PASS` (el 2
puede saltearse si la persona responsable no quiere borrar `STATUS`), con el
sí de la persona responsable, **sobre un solo chip** confirmado con el
esquemático (el programa exige un solo `-a`). Por ejemplo, el de `0x47`:

**Qué escribe**: cuatro veces `VSET` (`0x00`) con **el código que ya
tiene**, leído justo antes, una con cada función pública que escribe:
`write_reg`; `update_reg` con máscara 0 (lee `VSET` y escribe lo leído);
`set_vout` con la tensión que acaba de leer (lee `CONTROL2` y escribe
`VSET`); y `write_value` de `VSET` con esa misma tensión (igual que
`set_vout`). Después de cada una relee `VSET` y `CONTROL2` y compara. Nada
más: ni el rango ni `CONTROL1` a `CONTROL3`.

**Qué hace el chip con el mismo código, según el datasheet**: no lo dice. La
escritura se aplica en el ACK del dato (p37) y, con la salida encendida, un
cambio de `VSET` arranca una rampa hasta el valor nuevo (p24, p38); con el
mismo valor no hay distancia que recorrer, así que no debería moverse la
salida ni el pin PG, pero el datasheet no lo especifica. Lo que sí dice el
datasheet tiene una consecuencia: **una escritura de `VSET` es lo que pone
en uso un cambio de `VRANGE` pendiente** («every change to the VRANGE[1:0]
bits must be followed by a write to the VSET register – even if the value
of the VSET[7:0] bits does not change», p22). Si alguien escribió `VRANGE`
sin escribir `VSET` después, este paso pondría en uso ese rango y la tensión
cambiaría. No se puede ver leyendo (`CONTROL2` ya muestra el rango nuevo).
Con el firmware detenido y el `vrange` del paso 1 igual al esperado, no
debería pasar; si la persona responsable sabe que el firmware escribe
`CONTROL2`, este paso no se corre.

```sh
./tps6287_check$S -w -a 47 OPC > tps_w.txt 2>&1; echo "exit=$?" >> tps_w.txt
tail -n 12 tps_w.txt
```

(`OPC` acá es solo `-b N` si el bus no es el 1: la dirección ya va en `-a`.)

**Si está bien:**

```
  VSET (-w): written with the code it already has
    VSET 0x3C, CONTROL2 0x06: 0.550000 V
  get_vout before the writes                                     ok
    write_reg VSET 0x3C
      0x47 WRITE 00 3C, 0
  write_reg: one write, VSET = the code read, nothing else       ok
  ... VSET and CONTROL2 read back unchanged                      ok
    update_reg VSET, mask 0x00
      0x47 read 00 -> 3C, 0
      0x47 WRITE 00 3C, 0
  update_reg: reads VSET, writes the same code, nothing else     ok
  ... VSET and CONTROL2 read back unchanged                      ok
    set_vout 0.550000 V
      0x47 read 02 -> 06, 0
      0x47 WRITE 00 3C, 0
  set_vout: reads CONTROL2, writes VSET = the code read, nothing else ok
  ... VSET and CONTROL2 read back unchanged                      ok
    write_value VSET 0.550000 V
      0x47 read 02 -> 06, 0
      0x47 WRITE 00 3C, 0
  write_value: reads CONTROL2, writes VSET = the code read, nothing else ok
  ... VSET and CONTROL2 read back unchanged                      ok
  VSET has its original code                                     ok
```

y `SUMMARY ... level=same_code same=tested ... vset_restored=yes failed=0`,
`RESULT: PASS (0 failed, 1 chips tested, level same_code)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, o `write_reg: one write ...`, `update_reg: reads VSET ...`, `set_vout: reads CONTROL2 ...` o `write_value: reads CONTROL2 ...` FAIL | **Grave**: salió una escritura con otro código o a otro registro. El programa vuelve `VSET` al original. Parar, avisar a la persona responsable de inmediato con la salida, y no arrancar el firmware hasta que decida |
| `... VSET and CONTROL2 read back unchanged` FAIL | Igual que el anterior |
| `WARNING: VSET of 0x.. NOT restored (was 0x..)` o `vset_restored=NO` | Avisar a la persona responsable **antes de arrancar el firmware**, con la dirección y el valor del aviso. No restaurarlo a mano |
| Cualquier otro `FAIL` | Parar e informar |

### 8.7 Paso 4: un paso real (con acuerdo, con advertencia)

**Advertencia.** Es el único paso que **cambia una tensión**: la de núcleo de
un procesador en funcionamiento. Correrlo solo con el sí explícito de la
persona responsable, sabiendo lo que sigue, después de que los pasos 1 y 3
dieron `PASS` en ese mismo chip, y **sobre un solo chip** confirmado con el
esquemático.

**Qué escribe y cuánto cambia**: lee `VSET` y `CONTROL2`; con `set_vout`
pide la tensión del código de abajo (lee `CONTROL2` y escribe `VSET` =
código − 1); relee `VSET` y `get_vout`; y escribe el código original con
`write_reg` (independiente de la conversión). El cambio es **un paso del
rango, hacia abajo**: 2,5 mV en el rango `01` de la LA0 (de 0,55 a
0,5475 V, un 0,45 %); sería 1,25 mV en `00` y 5 mV en `10`/`11`. El rango
no cambia.

**Por cuánto tiempo**: lo que tardan cuatro lecturas I2C de un byte
(`VSET`, `CONTROL2`, y las dos de `get_vout`) y unas líneas de salida entre
las dos escrituras, típicamente unos pocos milisegundos; el programa lo mide
y
lo imprime (`... us between the write of code - 1 and the original one` y
`step_us=` en el `SUMMARY`). La salida sigue cada cambio con la rampa de
`VRAMP` (de 0,5 a 10 mV/µs: entre 0,25 y 5 µs para 2,5 mV).

**El pin PG**: el datasheet dice que durante un cambio de tensión la salida
puede salir un momento de la ventana del comparador y **bajar el pin PG**
(con `PGBLNKDVS` = 0, el valor de fábrica; el paso 1 muestra el bit). Un paso
de 0,45 % queda lejos de la ventana (baja a 92–96 % del nominal), pero el
datasheet no lo garantiza. Si el PG de ese regulador va a un pin que lo
monitorea (FPGA, secuenciador, supervisor), la persona responsable tiene que
saber que puede reaccionar. `STATUS` (`PBUV`) también podría marcarse; este
paso no lo lee.

Si una prueba falla a mitad, llega Ctrl-C, `SIGTERM`, `SIGHUP` o
`SIGQUIT`, o el control del programa aborta, **vuelve igual `VSET` al código
original** y lo relee (hasta tres intentos). Solo un `kill -9` o un corte en
medio lo dejarían un código abajo, y el programa no podría avisarlo; un
corte de alimentación del chip lo vuelve a la tensión de sus pines.

Si el código es 0 no hay código de abajo: no escribe nada y dice
`step=skipped_code_0`.

```sh
./tps6287_check$S -d -a 47 OPC > tps_d.txt 2>&1; echo "exit=$?" >> tps_d.txt
tail -n 12 tps_d.txt
```

**Si está bien:**

```
  VSET (-d): one code down, then back
    VSET 0x3C, CONTROL2 0x06: 0.550000 V
    set_vout 0.547500 V (VSET 0x3B, 2.5 mV less), for a few ms
      0x47 read 02 -> 06, 0
      0x47 WRITE 00 3B, 0
  set_vout: reads CONTROL2, writes VSET = code - 1, nothing else ok
  ... VSET reads code - 1, CONTROL2 unchanged                    ok
    get_vout: 0, 0.547500 V
  ... get_vout follows the code                                  ok
    write_reg VSET 0x3C (the original)
      0x47 WRITE 00 3C, 0
  write_reg: one write, VSET = the original code                 ok
  ... VSET reads the original code, CONTROL2 unchanged           ok
  ... get_vout is the original voltage                           ok
    2100 us between the write of code - 1 and the original one
```

y `SUMMARY ... level=step ... step=tested step_code=0x3B step_us=... vset_restored=yes failed=0`,
`RESULT: PASS (0 failed, 1 chips tested, level step)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, o `set_vout: ... writes VSET = code - 1 ...` FAIL | **Grave**: salió una escritura con otro código. El programa vuelve `VSET` al original. Parar, avisar a la persona responsable de inmediato con la salida, y no arrancar el firmware hasta que decida |
| `... get_vout follows the code` FAIL | La conversión no siguió al código: parar e informar |
| `WARNING: VSET of 0x.. NOT restored (was 0x..)` o `vset_restored=NO` | **Avisar de inmediato** a la persona responsable, con la dirección y el valor: la tensión quedó un paso abajo. No restaurarlo a mano |
| `step=skipped_code_0` | No se escribió nada. Anotar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.8 Qué traer

| Archivo | Paso |
|---|---|
| `tps_md5.txt` | Verificación |
| `tps_1.txt` | 1 |
| `tps_r.txt` | 2, si se corrió |
| `tps_w.txt` | 3, si se corrió |
| `tps_d.txt` | 4, si se corrió |

```sh
cd /tmp
dmesg > tps_dmesg.txt 2>&1
tar -cf tps_resultados.tar tps_md5.txt tps_1.txt tps_r.txt tps_w.txt tps_d.txt tps_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué.

Lo que el proyecto necesita (`REGISTROS.md`, sección 11.4): de cada
regulador, el rango, el código y la tensión (`vrange`, `vset`, `vout_v`) y
los bytes de control (`control1`, `control2`, `control3`: M1 a M3); que
`0xFE` y `0xFF` lean `00` (las líneas `read FE`/`read FF` de `init`, M4); con
`-r`, `status` (M7); con `-d`, `step_us`. Si alguien pudo medir la salida con
un multímetro, ese valor (M6), indicando que es una medición aparte.

### 8.9 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Copia | `md5sum tps6287_check tps6287_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./tps6287_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./tps6287_check$S -r OPC` | Con acuerdo | `status=0x..`, `RESULT: PASS (... level status)` |
| ☐ | 3 | `./tps6287_check$S -w -a XX` | Con acuerdo, advertencia | `same=tested vset_restored=yes`, `RESULT: PASS (... level same_code)` |
| ☐ | 4 | `./tps6287_check$S -d -a XX` | Con acuerdo, advertencia | `step=tested vset_restored=yes`, `RESULT: PASS (... level step)` |

### 8.10 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 1 |
| `-a XX` | Dirección de un chip, en hex, de `44` a `47`; se repite. Reemplaza la lista por defecto (`44 47 46`) |
| `-r` | Lee `STATUS` una vez por chip (lo borra) |
| `-w` | Escribe `VSET` con el código que tiene, con cada función que escribe; exige un solo `-a` |
| `-d` | Baja `VSET` un código y lo vuelve al original; exige un solo `-a` |

`-r`, `-w` y `-d` no se combinan: un nivel por corrida. Opciones mal
escritas dan `RESULT: FAIL (bad options)` y el uso.

## 9. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/tps6287    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/tps6287     # .a y programa de placa
```

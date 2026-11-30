# `max31730`: sensor de temperatura MAX31730

Driver del MAX31730: temperatura local y de tres diodos remotos, por I2C.
Es el segundo dispositivo del repositorio y el primero que no es PMBus:
entra en el contrato común de dispositivos (`device/ltc297x/LEEME.md`,
sección 1) **sin cambiarlo**.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libmax31730.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada dirección, tamaño, formato y efecto:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Nada de esta versión corrió todavía contra el chip con esta librería.

## 1. Cómo entra en el contrato

`CONTRACT` dice `bus i2c`, `registers` y `values` (sin `block`, que es solo
de PMBus). `test/contract.c` lo comprueba en cada build de x86_64.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`, `addr` y, propio, `revision` (el Revision Code leído en `init`) |
| `page` | Siempre 0; otro valor da `-EINVAL`. `pages` vale 0 en todos los descriptores |
| Descriptor | Nombres como identificadores (`LOCAL_TEMPERATURE`, tabla de la sección 2). **Una entrada por valor, no por byte**: 32 entradas (14 de 2 bytes y 18 de 1). Un valor de 16 bits es un solo registro de `size` 2 cuyo `code` es la dirección del byte alto; `raw` es el valor como lo escribe el datasheet, `MSB << 8 \| LSB` |
| Lecturas de 16 bits | Una sola `i2c_xfer`: el byte de registro (la dirección par) y 2 bytes. Nunca `i2c_read_word`, que arma la palabra LSB primero. Es la única lectura coherente (el chip congela el LSB al leer el MSB) y no arrastra nunca al registro siguiente |
| Escrituras de 16 bits | Una sola `i2c_xfer` de 3 bytes: registro, MSB, LSB. Un umbral nunca queda escrito a medias |
| PEC | **Nunca**, ni en lecturas ni en escrituras: el chip no tiene, y el byte de más sería el registro siguiente (una lectura de `0x31` con PEC borraría `0x32`) |
| Flags comunes | `R`, `W`, `FMT_RAW`, `FMT_SCALED`, `SIGNED`, `LIVE`, `EFFECT`, `DANGER`, `READ_EFFECT`, `CONTEXT`, con los valores comunes. `NVM`, `NVM_WRITE`, `SLOW` y `CLEARS` están definidos (el contrato los pide) y ningún registro los lleva |
| Formatos propios | `MAX31730_REG_FMT_OFFSET` (`0x40`) y `MAX31730_REG_FMT_IDEALITY` (`0x50`), dentro de `FMT_MASK`, en los códigos que el contrato deja a cada chip (ver abajo) |
| `CONTEXT` | Temperaturas, temperatura más alta, umbrales y referencias: su formato depende de `EXTRANGE` (bit 1 de `Configuration`, `0x13`) |
| `READ_EFFECT` | Los registros que se borran al leer: `0x32`, `0x33`, `0x36` |
| `init` | Solo lee (`0x50` y `0x51`), rechaza `0x0C` |

**Formatos que no entran en los comunes.** El offset (`0x16`:
−14,875 + código/8 °C, un corrimiento que una escala sola no expresa) y el
factor de idealidad (`0x14`: tabla 9, no lineal) tienen cada uno su código
en el campo de formato, `0x40` y `0x50`, de los que el contrato deja libres
para los formatos propios de cada chip: una herramienta hace un solo
`switch (flags & FMT_MASK)`, y con un código que no conoce muestra el valor
crudo o llama a `decode`. El valor de β (`0x1A`–`0x1C`) queda `FMT_RAW`: es
un código con valores sin definir y un código de falla (`0xF`), no una
medición.

**`EXTRANGE`.** `decode` y `encode` no tocan el bus y dan `-EOPNOTSUPP` en
los registros `CONTEXT`. `read_value` y `write_value` leen `Configuration`
en la misma toma del bus (un read byte más) y convierten con ese valor. Nada
se guarda en la instancia.

**Sin dato.** `0x0000` es 0 °C (64 °C en el formato extendido), y es también
lo que tiene un canal con falla de diodo o antes de la primera conversión.
`decode` y `read_value` no lo marcan: la validez es de la capa funcional
(sección 5).

## 2. API

`include/max31730.h` tiene los comentarios de cada función. Resumen:

```c
struct max31730 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
	unsigned revision;     /* 0x51 tal como se leyó */
};

/* capa funcional */
int max31730_read_temperature(struct max31730 *dev, unsigned channel, float *celsius);
int max31730_read_diode_faults(struct max31730 *dev, unsigned *channels);
```

Ejemplo: las cuatro temperaturas y cuáles valen.

```c
struct max31730 dev;
float t[4];
unsigned faults, ch;
int r;

r = max31730_init(&dev, bus, 0x1c);                   /* solo lee */
for (ch = 0; !r && ch < MAX31730_CHANNELS; ch++)
	r = max31730_read_temperature(&dev, ch, &t[ch]);
if (!r)
	r = max31730_read_diode_faults(&dev, &faults);    /* lo borra en el chip */
/* el canal ch vale si !(faults >> ch & 1) */
```

Por la capa de registros, lo que no tiene función propia:

```c
const struct max31730_reg *reg = max31730_reg_find(&dev, "THERMAL_LOW_LIMIT_ALL_CHANNELS");
float v;

r = max31730_read_value(&dev, reg, 0, &v);    /* lee Configuration y el umbral */
```

Los nombres son identificadores: el nombre del datasheet sin `MSB`/`LSB`,
en mayúsculas, con cada tramo de otros caracteres cambiado por un `_`.

| Identificador | Dirección | Nombre en el datasheet |
|---|---|---|
| `LOCAL_TEMPERATURE` | `0x00` | Local Temperature |
| `REMOTE_1_TEMPERATURE` | `0x02` | Remote 1 Temperature |
| `REMOTE_2_TEMPERATURE` | `0x04` | Remote 2 Temperature |
| `REMOTE_3_TEMPERATURE` | `0x06` | Remote 3 Temperature |
| `HIGHEST_TEMPERATURE` | `0x10` | Highest Temperature |
| `HIGHEST_TEMPERATURE_ENABLE` | `0x12` | Highest Temperature Enable |
| `CONFIGURATION` | `0x13` | Configuration |
| `CUSTOM_IDEALITY_FACTOR` | `0x14` | Custom Ideality Factor |
| `CUSTOM_IDEALITY_ENABLE` | `0x15` | Custom Ideality Enable |
| `CUSTOM_OFFSET` | `0x16` | Custom Offset |
| `CUSTOM_OFFSET_ENABLE` | `0x17` | Custom Offset Enable |
| `FILTER_ENABLE` | `0x18` | Filter Enable |
| `BETA_COMPENSATION_ENABLE` | `0x19` | Beta Compensation Enable |
| `BETA_VALUE_CHANNEL_1` | `0x1A` | Beta Value Channel 1 |
| `BETA_VALUE_CHANNEL_2` | `0x1B` | Beta Value Channel 2 |
| `BETA_VALUE_CHANNEL_3` | `0x1C` | Beta Value Channel 3 |
| `LOCAL_THERMAL_HIGH_LIMIT` | `0x20` | Local Thermal High Limit |
| `REMOTE_1_THERMAL_HIGH_LIMIT` | `0x22` | Remote 1 Thermal High Limit |
| `REMOTE_2_THERMAL_HIGH_LIMIT` | `0x24` | Remote 2 Thermal High Limit |
| `REMOTE_3_THERMAL_HIGH_LIMIT` | `0x26` | Remote 3 Thermal High Limit |
| `THERMAL_LOW_LIMIT_ALL_CHANNELS` | `0x30` | Thermal Low Limit (All Channels) |
| `THERMAL_STATUS_HIGH_TEMPERATURE` | `0x32` | Thermal Status, High Temperature |
| `THERMAL_STATUS_LOW_TEMPERATURE` | `0x33` | Thermal Status, Low Temperature |
| `THERM_MASK` | `0x34` | THERM Mask |
| `TEMPERATURE_CHANNEL_ENABLE` | `0x35` | Temperature Channel Enable |
| `DIODE_FAULT_STATUS` | `0x36` | Diode Fault Status |
| `LOCAL_REFERENCE_TEMPERATURE` | `0x40` | Local Reference Temperature |
| `REMOTE_1_REFERENCE_TEMPERATURE` | `0x42` | Remote 1 Reference Temperature |
| `REMOTE_2_REFERENCE_TEMPERATURE` | `0x44` | Remote 2 Reference Temperature |
| `REMOTE_3_REFERENCE_TEMPERATURE` | `0x46` | Remote 3 Reference Temperature |
| `MANUFACTURER_ID` | `0x50` | Manufacturer ID |
| `REVISION_CODE` | `0x51` | Revision Code |

## 3. Capa de registros de este chip

- La tabla está en `src/max31730.c`, con los 46 registros del mapa
  agrupados en 32 valores. Las direcciones fuera del mapa no son
  descriptores, así que no hay forma de leerlas por la capa de registros.
- `write_reg` toma el tamaño del descriptor: una escritura más larga pisaría
  el registro siguiente.
- `update_reg` lee y escribe el valor entero con el bus tomado, y escribe
  siempre. Los bits reservados quedan como se leyeron.
- **Un registro `READ_EFFECT` se lee si se pide**: la capa de registros no
  lo protege; la herramienta decide por el flag. Leer `0x32` o `0x33` borra
  los bits de estado térmico y, en modo interrupción, suelta `THERM`; leer
  `0x36` borra los de falla de diodo. Vale para todos los que leen el chip.
- Sin espera ni estado "ocupado": el chip atiende el bus mientras convierte.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic` o sin bus, puntero `NULL`, descriptor que no es de esta librería, `page` distinto de 0, `update_reg` con `val` fuera de `mask`, NaN, canal 4 o mayor |
| `-EOPNOTSUPP` | `decode`/`encode` de un registro sin formato físico o con `CONTEXT`; `read_value`/`write_value` de uno sin formato |
| `-EACCES` | Escribir uno de solo lectura |
| `-ERANGE` | `raw` o `mask` que no entran en `size`; un valor fuera del rango del formato; `decode` de un código de idealidad no válido (`0x40` en adelante) |

En el bus, el error de `i2c` sin cambios: un NACK es `-EREMOTEIO` en los
adaptadores DesignWare y `-EIO` en los OpenCores (donde `-EIO` es también
cualquier otro error). Un `write_value` de un registro `CONTEXT` lee
`Configuration` antes de codificar: un valor fuera de rango para el formato
vigente da `-ERANGE` después de esa lectura, sin escribir nada.

### Valores

| Formato | Registros | Conversión |
|---|---|---|
| Temperatura (`FMT_SCALED`, `SIGNED`, `CONTEXT`) | `0x00`–`0x06`, `0x10`, `0x20`–`0x26`, `0x30`, `0x40`–`0x46` | Normal: `(int16_t)raw / 256` °C; extendido: lo mismo + 64. Decodificar es exacto; codificar redondea a 0,0625 °C (al par en el empate). Fuera de −128..+127,9375 (normal) o −64..+191,9375 (extendido), `-ERANGE` |
| Offset (`FMT_OFFSET`, `0x40`) | `0x16` | −14,875 + código/8 °C, de −14,875 a +17 |
| Idealidad (`FMT_IDEALITY`, `0x50`) | `0x14` | Tabla 9 del datasheet (0,9844 a 1,0489); codificar elige el código más cercano |
| Crudo (`FMT_RAW`) | Bits, identidad, β | Sin conversión |

El formato normal **satura** en `0x7FF0` (+127,9375 °C): un diodo remoto a
+150 °C se lee así. Cambiar `EXTRANGE` no traduce los umbrales: con el umbral
bajo de fábrica (`0xC900`, −55 °C), en extendido pasa a +9 °C y todo canal
por debajo marca falla.

## 4. `init`

Solo lee, dos read byte, y nada más:

1. `0x50` Manufacturer ID: tiene que ser `0x4D`; si no, `-ENODEV`.
2. `0x51` Revision Code: se guarda en `dev.revision`, **sin compararlo** (el
   datasheet dice `0x01` en un lugar y `0x00` en otro, `REGISTROS.md` D1).

Un error de bus llega sin cambios (un NACK si no hay nada). Rechaza con
`-EINVAL` la dirección de alerta `0x0C` (leerla, en modo interrupción, borra
la alerta); una dirección de más de 7 bits la rechaza `i2c`. No escribe nada: ni
configuración, ni máscara, ni umbrales. La instancia cambia solo si todo
salió bien.

**La identificación es débil**: el chip no tiene un registro de modelo, y
`0x4D` es un código de fabricante. Otro chip del mismo fabricante que conteste
`0x4D` en `0x50` pasa por un MAX31730.

## 5. Capa funcional

Sale de lo que necesita [`examples/reference/thermal.c`](../../examples/reference/thermal.c):
leer las cuatro temperaturas y saber cuáles valen. `ideas.md` no dice qué
configura hoy el firmware en este chip (`REGISTROS.md`, P8), así que no hay
umbrales, alertas ni configuración: lo demás se alcanza con `read_value` y
`write_value`.

| Función | Qué lee | Efecto en el chip |
|---|---|---|
| `read_temperature(dev, channel, &celsius)` | `Configuration` (`0x13`) y la temperatura del canal (`0x00 + 2·channel`, 2 bytes), en una toma del bus. Canal 0 local, 1 a 3 remotos | Ninguno |
| `read_diode_faults(dev, &channels)` | `Diode Fault Status` (`0x36`), un byte. Bit n en 1: el diodo del remoto n está abierto o en corto, y su temperatura es `0x0000`. El bit 0 siempre es 0 | **Lo borra**, para todos los que leen el chip |

Cómo se informa la validez, y por qué así:

- Es la forma más simple que no esconde un efecto: `read_temperature` no lee
  `0x36` (si lo hiciera, borraría las fallas de los otros canales en cada
  lectura), y la lectura que borra tiene su propia función, con el efecto en
  el header.
- Leer el registro lo borra, y una falla que sigue vuelve a marcarse recién
  en la conversión siguiente (hasta 350 ms). **Un bit en 0 avala una
  temperatura solo si la lectura anterior de `0x36` fue al menos un ciclo de
  conversión antes, y nunca antes de la primera conversión**, cuando las
  temperaturas valen `0x0000` sin ningún bit marcado. Leer la temperatura
  primero y las fallas después.
- Un remoto sin diodo marca falla siempre. El canal local no tiene falla de
  diodo.

## 6. Pruebas de PC

`test/test_max31730.c`, sin framework y sin bus. `build.sh` la corre en
x86_64 con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. Una
instancia "inicializada" sin chip se arma con el `magic` privado
(`src/private.h`); su bus es un buffer en cero que no es un adaptador. Un
`alarm()` de 60 s corta la prueba si una llamada se cuelga en ese bus falso.

- La tabla: **las 32 filas** comparadas campo por campo (código, nombre,
  unidad, tamaño, páginas, flags) con una tabla esperada generada desde la
  sección 4 de `REGISTROS.md` por un script con reglas propias (están en el
  comentario del archivo); además nombres y códigos únicos, cada uno de los 46
  bytes del mapa en exactamente un descriptor, los de 16 bits en dirección
  par, los que se borran al leer de un byte.
- El formato de temperatura, por `src/format.h` (privado: el mismo código
  que usan `read_value` y `write_value`, con `EXTRANGE` dado): la tabla 2 del
  datasheet en los dos formatos, la saturación, los extremos, `0x0000` en los
  dos formatos, los 4096 códigos de cada formato ida y vuelta, el redondeo,
  `-ERANGE` y NaN.
- Offset (tabla 14, los 256 códigos) e idealidad (los 64 códigos de la tabla
  9, los no válidos) por `decode`/`encode` públicos; `CONTEXT` y `FMT_RAW`
  dan `-EOPNOTSUPP`.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Todos los errores de argumentos de la sección 3, con las
  salidas sin cambio; `init` con direcciones inválidas no toca la instancia.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 7.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `max31730_check` | **Solo lee**, y no lee ningún registro que se borre al leerse | **Solo lectura** |
| 2 | `max31730_check -c` | Además lee, **una vez cada uno**, los tres registros que se borran al leerse (estado térmico alto y bajo, falla de diodo) | **Con acuerdo** |
| 3 | `max31730_check -w` | Además escribe `LOCAL_THERMAL_HIGH_LIMIT` (`0x20`) tres veces, **cada vez con el valor que ya tiene** | **Con acuerdo** |

Ningún paso escribe un valor distinto del que el chip ya tiene, y ninguno
toca `CONFIGURATION` ni la dirección de alerta `0x0C`. Los pasos 2 y 3
hacen primero todo lo del paso 1, y **solo siguen si eso no tuvo ningún
`FAIL`**; si no, lo dicen (`the read-only part failed: -c NOT run`, y
`clears=not_run` o `write=not_run`) y no tocan nada más. "Con acuerdo" quiere
decir el sí de la persona responsable de la placa, para ese comando y esa
vez (`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba. Con una lista propia del mapa de registros, deja
pasar solo: lecturas con un byte de registro y exactamente el tamaño de ese
registro (1 byte, o 2 desde la dirección par de un valor de 16 bits), nunca
de `0x32`, `0x33` ni `0x36` salvo en el paso 2 (y ahí una sola vez cada uno),
y escrituras solo en el paso 3, a `0x20` con exactamente el valor que se
leyó. Una transacción a otra dirección, una lectura sin byte de registro,
una que lea de más (que arrastraría al registro siguiente) o cualquier otra
escritura **corta todo**: el programa no hace ninguna transferencia más
(en el paso 3, una sola: relee el umbral para mostrar cómo quedó) y termina
con `ABORTED: ...`, `state=aborted` y
`RESULT: FAIL (aborted: unexpected transaction; ...)`. La transacción que lo
dispara ya llegó al chip: el control la detecta, no la puede impedir, y la
llamada de la librería en curso termina (en la prueba de hilos, también la
que cada otro hilo ya empezó, que son solo lecturas). Y si fallan las pruebas sin bus (vectores y argumentos), el
programa **no abre el bus**.

### 7.2 Antes de empezar

1. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` del bus del
   MAX31730: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   pasos 1 y 3. Si no pasaron, no seguir.
2. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4). El paso 2 borra alarmas que el
   firmware podría estar esperando leer.
3. Preguntar a la persona responsable **en qué bus y en qué dirección está
   el MAX31730 de esta placa**. Por defecto el programa usa el bus 0 y la
   dirección `0x1C` (los de la placa de referencia). Si es otra, se pasan
   con `-b N` y `-a XX` (hex, sin `0x`). El chip solo puede estar en
   `1c`–`1f` o `4c`–`4f`; no probar direcciones por cuenta propia
   (`docs/LAB.md`, regla 5). En los comandos de abajo, `OPC` son esas
   opciones: vacío con los valores por defecto, o por ejemplo `-b 1 -a 4c`.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube el orquestador del proyecto junto con la
fila de esta prueba en `docs/LAB.md`: `max31730_check` (dinámico) y
`max31730_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el
commit del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el
commit en su primera línea (`max31730_check 0.1.0+<commit> ...`), y tiene que
ser el mismo. Si los binarios no están, o el commit no coincide, parar y
avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x max31730_check max31730_check_static
md5sum max31730_check max31730_check_static > max_md5.txt 2>&1
cat max_md5.txt
grep max31730_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla de
registros, formatos, chequeos de argumentos contra una instancia cuyo bus no
es un adaptador real). Después, en la dirección del chip, **solo lecturas**:

- `max31730_init`, con el tap mirando: un read byte de `0x50` y uno de
  `0x51`, nada más;
- una lectura de cada registro del mapa **salvo** `0x32`, `0x33` y `0x36`
  (29 registros: temperaturas, configuración, umbrales, referencias,
  identidad), cada uno en una sola transacción de su tamaño; los que no
  cambian solos, dos veces, y `CONFIGURATION` tres (una antes del resto);
- `read_value` de cada registro con formato (los de temperatura leen antes
  `CONFIGURATION`), comparado con una conversión que hace el programa;
- las cuatro temperaturas con `read_temperature` y con `read_reg`;
- una prueba de hilos: cuatro hilos sobre la misma instancia, cada uno
  leyendo su canal 100 veces.

**Ninguna escritura y ninguna lectura que borre**: el programa lo comprueba
con su control y lo dice en `read_only_writes=0`.

```sh
./max31730_check$S OPC > max_1.txt 2>&1; echo "exit=$?" >> max_1.txt
tail -n 12 max_1.txt
```

**Si está bien.** La primera línea es
`max31730_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes, no read that clears)`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego (los valores son los del chip):

```
Chip at 0x1C
  max31730_init, with the tap
    read 0x50, 1 bytes, 0
    read 0x51, 1 bytes, 0
    init gives 0
  init: no write on the bus                                      ok
  init: reads 0x50 and then 0x51, one byte each, nothing else    ok
    Manufacturer ID 0x4D, Revision Code 0x01
  ...
    29 registers read; Thermal Status High, Low and Diode Fault Status NOT read
  every descriptor is in the program's map with its size         ok
  register layer: every register without a read effect, no error ok
  ... each one transfer: its register, then exactly its size     ok
  ... what does not change by itself reads the same twice        ok
  ...
  read_value of every register with a format, no error           ok
  ... the frames expected, and the value as converted here       ok
  ...
  local temperature within the chip's range (-40 to +125 C)      ok
  ...
  threads: each value read right after its Configuration, own channel ok
    0 writes in the read-only part
  read-only part: no write, no read that clears (guard)          ok
  i2c_close                                                      ok
```

Y al final, cinco líneas `SUMMARY` (con los valores de este chip):

```
SUMMARY addr=0x1C state=ok manufacturer_id=0x4D revision=0x01 init_reads=2 init_writes=0 read_only_writes=0 level=read_only clears=skipped write=skipped failed=0
SUMMARY config configuration=0x10 extrange=0 mode=comparator stop=0 timeout_disabled=0 fault_queue_bits=0 channel_enable=0x0F therm_mask=0x00 highest_enable=0x0F filter=0x00 beta_enable=0x00 offset=0x77 offset_enable=0x00 ideality=0x18 ideality_enable=0x00
SUMMARY temperatures local=31.2500 remote1=42.5000 remote2=0.0000 remote3=35.0625 highest=42.5000 raw_local=0x1F40 raw_remote1=0x2A80 raw_remote2=0x0000 raw_remote3=0x2310
SUMMARY limits local_high=127.0000 remote1_high=127.0000 remote2_high=127.0000 remote3_high=127.0000 low=-55.0000 raw_local_high=0x7F00 raw_low=0xC900 ref_local=0x0000 ref_remote1=0x0000 ref_remote2=0x0000 ref_remote3=0x0000
SUMMARY bus=0 open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

`revision` (`0x01` o `0x00`), la configuración, los umbrales y las
temperaturas son datos del chip, no fallas. Un remoto en `0.0000` con
`raw_remoteN=0x0000` es casi seguro un canal sin diodo o con falla (se
confirma en el paso 2), y tampoco es una falla del programa. Con
`extrange=0` (el valor de fábrica) esta prueba **no ejercita el formato
extendido**: las conversiones de ese formato solo se probaron en el PC.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `max_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `max_1.txt` |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Si dice `read of a register that clears`, se borró un estado del chip. Parar, no correr ningún otro paso, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` mayor que 0, o `read_only_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no MAX31730 at 0x..)` con `state=absent` | No contestó nada en esa dirección (`errno=` dice el código del NACK). ¿Bus o dirección equivocados? Parar y preguntar; no probar otras direcciones por cuenta propia |
| `RESULT: FAIL (nothing tested: ...)` con `state=not_max31730` | Contestó un chip cuyo `0x50` no es `0x4D` (se imprimen los bytes crudos). Parar e informar |
| `local temperature within the chip's range` FAIL | Anotar la línea `channel 0 (local)`; parar e informar |
| `channel N: read_reg agrees within 2 C` FAIL | Las dos lecturas del mismo canal, una enseguida de la otra, difieren en más de 2 °C. Anotar las dos; parar e informar |
| `... what does not change by itself reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `read_value of every register with a format, no error` FAIL, con `CUSTOM_IDEALITY_FACTOR -ERANGE (34)` | El registro de idealidad tiene un código que el datasheet da por no válido (`0x40` o más; ver `ideality=` en `SUMMARY config`): `read_value` lo rechaza, como debe. No es un defecto de la librería, pero el paso da `FAIL`: anotar el valor, parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** las cinco líneas `SUMMARY` (identidad,
configuración, temperaturas, umbrales) y el bloque de registros del chip.

### 7.5 Paso 2: los registros que se borran al leerse (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el firmware detenido y
con el sí de la persona responsable.

**Qué hace, además del paso 1** (solo si la parte del paso 1 no tuvo ningún
`FAIL`): lee una vez `Thermal Status, High
Temperature` (`0x32`) y `Thermal Status, Low Temperature` (`0x33`) con
`read_reg`, después las cuatro temperaturas, y después `Diode Fault Status`
(`0x36`) con `read_diode_faults`. **No escribe nada.** Leer esos registros
**borra lo que tenían**: los bits de umbral cruzado y de falla de diodo
vuelven a marcarse en la conversión siguiente (menos de medio segundo) si la
condición sigue, y una alarma que ya pasó se pierde. Si el chip está en modo
interrupción (`mode=interrupt` en el paso 1), leer `0x32`/`0x33` además
**suelta el pin `THERM`**: preguntar a la persona responsable a qué está
conectado antes de correrlo.

```sh
./max31730_check$S -c OPC > max_c.txt 2>&1; echo "exit=$?" >> max_c.txt
tail -n 14 max_c.txt
```

**Si está bien.** La segunda línea termina en
`level clears (READS the registers that clear, once)`. Después de lo del
paso 1:

```
  registers that clear when read (-c): once each
    Thermal Status, High: 0, 0x00: none
    Thermal Status, Low: 0, 0x00: none
  read_reg of 0x32 and 0x33: one byte read each, nothing else    ok
    read_diode_faults: 0, Diode Fault Status 0x00: none
  read_diode_faults: one byte read of 0x36, nothing else         ok
  read_diode_faults: the bits of remote 1 to 3 of what was read  ok
```

(Los valores pueden ser otros: son lo que el chip tenía. Si un remoto tiene
falla, sale además `channel N has a diode fault; its temperature read
0x....`.) Y una línea más de `SUMMARY`:

```
SUMMARY status status_high=0x00 status_low=0x00 diode_fault=0x00
```

con `level=clears clears=tested ... failed=0` en la línea `SUMMARY addr=`,
`RESULT: PASS (0 failed, level clears)` y `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: ...`, `clears=aborted` | **Grave**: parar, avisar a la persona responsable y traer la salida |
| `the read-only part failed: -c NOT run`, `clears=not_run` | No se leyó ningún registro que borre. Parar e informar, como un `FAIL` del paso 1 |
| `status_high` o `status_low` distinto de `0x00` | No es falla: un canal cruzó un umbral desde el último borrado. Anotar |
| `diode_fault` distinto de `0x00` | No es falla: ese remoto no tiene diodo o tiene uno abierto o en corto. Anotar qué temperatura leyó (la línea `channel N has a diode fault`) |
| Cualquier `FAIL` | Parar e informar |

### 7.6 Paso 3: la primera escritura (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el firmware detenido y
con el sí de la persona responsable.

**Qué escribe** (solo si la parte del paso 1 no tuvo ningún `FAIL`):
`LOCAL_THERMAL_HIGH_LIMIT` (`0x20`/`0x21`, el umbral alto del canal local),
**con el mismo valor que ya tiene**, tres veces, cada una
con una sola transacción de 3 bytes (registro, byte alto, byte bajo):
primero con `write_reg`, después con `write_value` (que lee `CONFIGURATION`
antes) y después con `update_reg` (que lee el umbral antes). Después de cada
una relee el umbral y lo compara. El control del programa corta todo si sale
otra escritura u otro valor. Todo es RAM del chip: un corte de alimentación
lo vuelve al valor de fábrica, no a otro. El datasheet no dice qué hace el
chip al reescribir un umbral con su mismo valor; como el umbral no cambia,
la comparación de la conversión siguiente es la misma.

```sh
./max31730_check$S -w OPC > max_w.txt 2>&1; echo "exit=$?" >> max_w.txt
tail -n 14 max_w.txt
```

**Si está bien.** La segunda línea termina en
`level write_same (WRITES one limit with its own value)`. Después de lo del
paso 1:

```
  LOCAL_THERMAL_HIGH_LIMIT (-w): written three times with the value it holds
    read 0x7F00: 0
  LOCAL_THERMAL_HIGH_LIMIT read before writing it                ok
      0x1C tx 20 7F 00, rx 0:, 0
  write_reg: one write of 20 hi lo, nothing else                 ok
  ... reads back the same                                        ok
      0x1C tx 13, rx 1: 10, 0
      0x1C tx 20 7F 00, rx 0:, 0
    write_value 127.0000 C: 0
  write_value: Configuration read, then one write, same code     ok
  ... reads back the same                                        ok
      0x1C tx 20, rx 2: 7F 00, 0
      0x1C tx 20 7F 00, rx 0:, 0
  update_reg: one 2-byte read, then one write of the merged value ok
  ... reads back the same                                        ok
```

(`7F 00` es el valor de fábrica, +127 °C; puede ser otro.) Y
`level=write_same ... write=tested failed=0` en la línea `SUMMARY addr=`,
una línea más,

```
SUMMARY write register=0x20 before=0x7F00 after=0x7F00
```

con `before` igual a `after`,
`RESULT: PASS (0 failed, level write_same)`, `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: write not allowed in this step ...`, `write=aborted` | **Grave**: salió una escritura con otro valor o a otro registro (la línea dice cuál). La línea `after the abort` y `SUMMARY write` dicen cómo quedó el umbral (`before` y `after`). Parar, avisar a la persona responsable de inmediato con esos dos valores y no arrancar el firmware hasta que decida |
| `... reads back the same` FAIL, o `before` distinto de `after` | Igual que el anterior: el umbral quedó distinto. Avisar con la salida |
| `the read-only part failed: -w NOT run`, `write=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `D3-D0 are not 0 ... NOT written` y `write=skipped` | El umbral tiene bits que el chip no usa: no se escribió nada. Anotar; no es falla |
| Cualquier otro `FAIL` | Parar e informar |

### 7.7 Qué traer

| Archivo | Paso |
|---|---|
| `max_md5.txt` | Verificación |
| `max_1.txt` | 1 |
| `max_c.txt` | 2, si se corrió |
| `max_w.txt` | 3, si se corrió |

```sh
cd /tmp
dmesg > max_dmesg.txt 2>&1
tar -cf max_resultados.tar max_md5.txt max_1.txt max_c.txt max_w.txt max_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué.

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 9.4):
la identidad (`manufacturer_id`, `revision`: M1), las cuatro temperaturas
leídas (`SUMMARY temperatures`: M4), la configuración que encontró
(`SUMMARY config` y `SUMMARY limits`: M5, sobre todo `extrange`, `mode` y
`therm_mask`), y con `-c` el estado y las fallas de diodo (M6, M7).

### 7.8 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Copia | `md5sum max31730_check max31730_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./max31730_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./max31730_check$S -c OPC` | Con acuerdo | `clears=tested`, `RESULT: PASS (... level clears)` |
| ☐ | 3 | `./max31730_check$S -w OPC` | Con acuerdo | `write=tested`, `RESULT: PASS (... level write_same)` |

### 7.9 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. Por defecto 0 |
| `-a XX` | Dirección del chip, en hex, una sola. Por defecto `1c`. Rechaza `0c` y lo que esté fuera de `08`–`77` |
| `-c` | Lee una vez los registros que se borran al leerse |
| `-w` | Reescribe `LOCAL_THERMAL_HIGH_LIMIT` con su propio valor |

`-c` y `-w` no se combinan: un nivel por corrida. Opciones mal escritas dan
`RESULT: FAIL (bad options)` y el uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/max31730    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/max31730     # .a y programa de placa
```

El uso en una aplicación está en `examples/reference/thermal.c`; qué sensor
hay y qué mide cada canal, en `examples/reference/board.c`. Se compila con
`docker/run.sh examples/reference/build.sh <target>`.

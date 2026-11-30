# `m24c64`: EEPROM I²C M24C64

Driver de la EEPROM M24C64 de ST (64 Kbit: 8192 bytes en páginas de 32), y
de la página de identificación de la variante M24C64-D, sobre `i2c`. Entra
en el contrato común de dispositivos (`device/ltc297x/LEEME.md`, sección 1)
**sin cambiarlo y sin capa de registros**.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libm24c64.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente: el datasheet de ST (M24C64-W, -R, -F, -DF). Cada dato lleva su
  página (`p13` es la página 13 del PDF). El protocolo, las dudas del
  datasheet (D1…) y lo que conviene medir (M1…) están en la sección 6, en
  lugar de un `REGISTROS.md`: el chip no tiene registros.
- **El chip no se puede identificar** (sección 3).
- **Direccionamiento de dos bytes**: usar la librería solo donde se sabe que
  hay un M24C64 (sección 3.1).
- Nada de esta versión corrió todavía contra el chip.

## 1. Cómo entra en el contrato

`CONTRACT` dice solo `bus i2c`, sin niveles. `test/contract.c` comprueba en
cada build de x86_64 la firma de `version` y de `init(dev, bus, addr)`, los
campos `magic`, `struct i2c *bus` y `unsigned addr`, y que `init` con `NULL`
dé `-EINVAL`.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`, `addr` (`0x50` a `0x57`); nada más |
| Capa de registros | **No hay** |
| `init` | Solo lee: una lectura de un byte, sin bytes de dirección |

**Sin capa de registros.** Una EEPROM es memoria, no un mapa de registros:
8192 posiciones iguales, sin efectos, sin flags que distinguir. Un
descriptor por byte no le sirve a ninguna herramienta, y uno por página
tampoco: lo que una herramienta necesita es leer y escribir un rango, que es
justamente la capa funcional (`read`, `write`). Como `ads7953`, el chip
declara el bus y ningún nivel.

## 2. API

`include/m24c64.h` tiene los comentarios de cada función. Resumen:

```c
struct m24c64 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;          /* 0x50 a 0x57 */
};

#define M24C64_SIZE 8192u
#define M24C64_PAGE_SIZE 32u
#define M24C64_ID_SIZE 32u

const char *m24c64_version(void);
int m24c64_init(struct m24c64 *dev, struct i2c *bus, unsigned addr);

int m24c64_read(struct m24c64 *dev, unsigned offset, uint8_t *buf, size_t len);
int m24c64_write(struct m24c64 *dev, unsigned offset, const uint8_t *buf, size_t len);

/* Página de identificación (solo M24C64-D), en addr + 8 */
int m24c64_read_id(struct m24c64 *dev, unsigned offset, uint8_t *buf, size_t len);
int m24c64_write_id(struct m24c64 *dev, unsigned offset, const uint8_t *buf, size_t len);
```

Ejemplo: leer 16 bytes desde `0x0100` y escribir 40 bytes desde `0x0FF0`
(dos páginas). El bus y la dirección son datos de la placa: los pasa la
aplicación.

```c
struct m24c64 ee;
uint8_t buf[40];
int r;

r = m24c64_init(&ee, bus, 0x50);
if (r)
	return r;                /* NACK: no contesta nada en 0x50 */
r = m24c64_read(&ee, 0x0100, buf, 16);
...
r = m24c64_write(&ee, 0x0ff0, buf, 40);  /* 16 + 24 bytes, dos páginas */
```

Qué no hace, a propósito: caché, nivelación de desgaste, sistema de
archivos, CRC, formato de datos, verificación después de escribir. Todo eso
es de la aplicación.

### Garantías

- `0` o `-errno`. El error de `i2c` llega sin cambios: un NACK es
  `-EREMOTEIO`, `-EIO` o `-ENXIO` según el adaptador.
- **En error, `buf` de una lectura no cambia** (sección 4).
- Sin el `magic` que pone `init`, toda función da `-EINVAL`.
- Bus tomado durante cada secuencia (sección 4); toda función anda con el
  bus ya tomado por el que llama (el mutex es recursivo).
- Seguro con varios hilos sobre la misma instancia. `init` es como `open()`:
  nada más usa la instancia mientras corre.
- No reserva memoria, no abre archivos, no tiene mutex propio y no duerme.
  Una lectura de más de 256 bytes usa hasta 8 KB de pila.
- Compatible con cgo: tipos simples, sin `enum` ni macros con argumentos.

## 3. `init`

`addr` es `0x50` a `0x57`: `1010` y los pines `E2 E1 E0` (p10). Otra da
`-EINVAL`. Pines al aire leen 0 (p5): `0x50`. El WLCSP de 4 bolitas está
fijo en `0x50` y el de 5 en `0x51` (p5).

**El M24C64 no tiene identificación**: ningún registro ni byte dice qué chip
es. `init` no puede distinguir un M24C64 de otro dispositivo y **nunca da
`-ENODEV`**. Hace una sola cosa: una **lectura de dirección actual** de un
byte (p17: START, select con R/W = 1, un byte, NoAck, STOP), y descarta el
byte. Con eso comprueba que algo contesta en `addr`.

- Por qué esa lectura: **no manda ningún byte de dirección**, así que nada
  puede llegarle a ningún chip como dato de una escritura (sección 3.1). Es
  la lectura de `i2cdetect -r`.
- Efecto: el contador de dirección interno avanza uno (p17). Nada más.
- Un error de bus llega sin cambios: un NACK si no hay nada, o si el chip
  está en un ciclo de escritura (durante el ciclo no contesta nada, p11;
  t_W dura hasta 5 ms, p25 y p26).
- La instancia cambia solo si todo salió bien.

### 3.1 Direccionamiento de dos bytes: el riesgo con otros chips

El M24C64 toma **dos bytes de dirección** (A15–A8 y A7–A0, p11). Las EEPROM
chicas de otras familias toman uno solo. `init` no puede distinguirlas (no
manda dirección), así que la primera `read` es la primera que manda dos.

Una lectura de esta librería (lectura aleatoria, p17) es: START, select con
R/W = 0, **A15–A8, A7–A0**, START repetido, select con R/W = 1, datos,
NoAck, STOP. Contra un chip de un byte de dirección, el primer byte es su
dirección y **el segundo le llega como el dato de una escritura**.

¿Puede grabarse? Lo que dice **este** datasheet, del M24C64:

- El ciclo de escritura arranca con un STOP «inmediatamente después del ACK
  de un byte de datos»; un STOP en cualquier otro momento no lo arranca
  (p11).
- En la lectura del estado de bloqueo (p17, 5.2.5), un START corta la
  escritura truncada sin ejecutarla, porque «resets the device internal
  logic». El datasheet lo dice para ese caso; que valga para todo comando
  es una **deducción**.

En la lectura aleatoria, después del supuesto dato viene un **START
repetido**, no un STOP; el único STOP llega después del NoAck de una
lectura. **Si** el otro chip se comportara como el M24C64, no grabaría.
Pero eso es una deducción a partir del M24C64: de otros chips este
datasheet no dice nada, y no tenemos el suyo. Puede haber chips que tomen
el START repetido o el STOP final como fin de la escritura. **No se afirma
que sea seguro.**

Con `write` el riesgo es mayor: contra un chip de un byte de dirección,
*se deduce* que grabaría `A7–A0` y los datos en la posición `A15–A8`. La
trama termina con un STOP después de un byte con ACK, que en el M24C64
arranca el ciclo de escritura (p11). De ese chip no tenemos datasheet.

Por eso: **usar esta librería solo en una dirección donde se sabe que hay un
M24C64** (o otra EEPROM de dos bytes de dirección y páginas de 32 bytes,
bajo responsabilidad de la aplicación). En `0x50`–`0x57` suelen estar las
EEPROM de cualquier familia, incluidas las de un byte.

## 4. Lectura y escritura

### Rangos

- `offset` va de 0 a 8191 y `len` hasta `8192 - offset`. **Nunca da la
  vuelta**: el chip sí la daría (después de la última posición sigue en 0,
  p17), la librería da `-EINVAL` sin tocar el bus.
- `len` 0 dentro del rango da 0 sin tocar el bus. `buf` `NULL` da `-EINVAL`
  siempre.
- La página de identificación: `offset` de 0 a 31 y `offset + len` hasta 32.

### `m24c64_read`

- Lectura aleatoria y secuencial (p17): la dirección, START repetido, y
  `len` bytes seguidos, en **transferencias de hasta 256 bytes**, cada una
  con su dirección.
- Por qué 256 y no 8192 (el límite de `i2c`): los adaptadores cortan una
  transferencia entera a ~1 s (`bus/i2c/LEEME.md`), y 8194 bytes a 100 kHz
  son 0,74 s. 256 bytes son 23 ms a 100 kHz, con 4 bytes de más por
  transferencia (el select dos veces y dos de dirección).
- **El bus queda tomado durante toda la lectura**, así que una escritura de
  otro hilo con esta librería no se mete en el medio. El peor caso, 8192
  bytes, retiene el bus unos 0,75 s a 100 kHz: si eso molesta, leer de a
  pedazos.
- Salidas sin cambio en error: hasta 256 bytes es una sola transferencia, y
  `i2c` no toca `buf` si falla; con más, se lee en un buffer de la pila
  (hasta 8 KB) y se copia solo si todo salió bien.

### `m24c64_write`

- Una **escritura de página** (p13) por cada página de 32 bytes que toca el
  rango: la primera hasta el fin de su página, las del medio enteras, la
  última hasta `len`. **Nunca** manda más bytes de los que caben hasta el
  fin de la página: el chip los escribiría al principio de la misma página
  («roll-over», p13).
- Después de cada página, **espera el fin del ciclo de escritura
  consultando por ACK** (p15): el chip no contesta nada durante el ciclo
  (p11). Cada consulta es el camino «seguir con una lectura aleatoria» del
  diagrama de la p15: select con R/W = 0, la dirección recién escrita, START
  repetido, select con R/W = 1, **un byte leído**. Nunca manda un byte de
  datos. Las consultas van una detrás de otra, sin dormir: cada una es una
  transacción del bus. Un NACK (`-EREMOTEIO`, `-EIO`, `-ENXIO`) es «sigue
  ocupado»; cualquier otro error termina la espera con ese error.
- **Tope: 10 ms**, el doble de t_W (5 ms máximo, p25 y p26; el datasheet no
  da típico). La última consulta empieza después del tope, así que un hilo
  que no corrió un rato tiene una oportunidad más. Si el chip sigue sin
  contestar: `-EINPROGRESS` (la página **se mandó**), y las páginas que
  faltan no se mandan.
- **El bus queda tomado durante cada página y su espera, y libre entre
  páginas.** Así:
  - una lectura de otro hilo con esta librería nunca encuentra el chip
    ocupado (esperaría el bus, no recibiría un NACK);
  - los otros chips del bus esperan como mucho una página, no la
    escritura entera: según el datasheet, t_W (hasta 5 ms) más la
    transacción; si el chip no contesta, hasta el tope de 10 ms. Una
    escritura de los 8192 bytes son 256 páginas: hasta 1,3 s si cada ciclo
    dura los 5 ms del datasheet, y hasta 2,6 s si cada página llegara al
    tope;
  - una escritura de varias páginas **no es atómica** para otros hilos:
    pueden leer entre dos páginas. El que la quiera atómica toma
    `i2c_lock` alrededor (el mutex es recursivo).

  Es lo que hace `ltc297x` después de sus comandos de RAM (espera con el
  bus tomado); con sus comandos de EEPROM, que duran hasta segundos, espera
  con el bus libre (`device/ltc297x/LEEME.md`, sección 3; `ideas.md`,
  sección 5). Acá la espera es de una sola página y corta, y soltar el bus
  en medio dejaría a otro hilo de esta misma librería recibir un NACK.
- **Un `write` escribe y nada más**: no lee antes, no verifica después, no
  compara. Escribir el mismo valor también gasta un ciclo: el ciclo se
  ejecuta cuando se decodifica una escritura de byte o de página (p21,
  tabla 14, nota 2).
- Errores:

| Código | Qué quiere decir |
|---|---|
| `-EINVAL` | Instancia sin `magic`, `buf` `NULL`, rango fuera de la memoria. Nada en el bus |
| `-EINPROGRESS` | Una página se mandó y el chip no contestó en 10 ms. Las siguientes no se mandaron |
| NACK del adaptador | Nada contesta, o **`WC` está alto** (abajo) |
| otro error del bus | El de `i2c`, sin cambios |

- **Con `WC` alto** el chip acusa el select y la dirección pero no los bytes
  de datos (p5, p13), y la posición no cambia. El adaptador corta en el
  primer NoAck: el que llama ve **el mismo código de NACK que con un chip
  ausente**, y nada se escribe. La librería no puede distinguirlos; si una
  lectura anda y la escritura da NACK, lo más probable es `WC` alto
  (deducción). Las lecturas no dependen de `WC` (p16).
- **Después de un error**: las páginas anteriores se escribieron (con su
  ciclo terminado); la que falló puede no haberse escrito o, si la
  transferencia se cortó a la mitad por algo que no es un NACK, no se sabe
  (D8); las siguientes no se mandaron. El chip puede seguir hasta 5 ms en
  su ciclo y contestar NACK a lo que venga.
- **Ciclos**: cada página escrita es un ciclo de esa página. La vida es de
  4 000 000 de ciclos a 25 °C y 1 200 000 a 85 °C (p21). En los chips con
  ECC (letra de proceso K) el ciclo se cuenta por grupo de 4 bytes, y
  escribir un byte cicla los 4 (p14).

## 5. Página de identificación (M24C64-D)

La variante M24C64-D tiene una página más de 32 bytes, que se puede bloquear
para siempre en solo lectura (p2, p14). Se alcanza con el select `1011 E2
E1 E0` (p10): **`addr + 8`**, de `0x58` a `0x5F`.

- `m24c64_read_id`: una lectura aleatoria con ese select (p17, 5.2.4). Se
  rechaza pasar del byte 31: el datasheet pide no hacerlo y no dice qué pasa.
- `m24c64_write_id`: una escritura de página con ese select (p14, 5.1.3) y la
  misma espera que `write`, consultando en `addr + 8`.
- Los dos bytes de dirección: el primero **siempre 0**; el segundo, el
  offset. Los bits A15–A5 no importan, **salvo A10, que tiene que ser 0**:
  A10 = 1 es la instrucción de bloqueo (p14, 5.1.4). Las pruebas de PC
  comprueban que A10 sale en 0 para cada offset válido.
- **No se ofrece bloquear la página**: es irreversible y nadie lo pidió.
  La librería nunca manda A10 = 1.
- **Tampoco se ofrece leer si está bloqueada** (p17, 5.2.5): el datasheet lo
  arma con una escritura truncada (select, dirección y un byte de datos, cuyo
  ACK dice «desbloqueada») seguida de un START y un STOP para que no se
  ejecute. `i2c` no puede emitir un START y un STOP sueltos, y si al byte de
  datos lo siguiera el STOP del adaptador, **se grabaría** (p11).
- Con la página bloqueada, el chip no acusa los bytes de datos (p14): el
  error de NACK del bus, como con `WC` alto.
- `addr + 8` puede ser **otro chip** del bus; solo la aplicación lo sabe.
  Qué contesta ahí un M24C64 sin página de identificación (sin -D) no lo
  dice el datasheet (D5). Si es o no -D lo dice el código de pedido (p43,
  tabla 28), no la marca del encapsulado: se sabe por la lista de
  materiales.

## 6. El chip según el datasheet

### Protocolo

| Qué | Dato | Página |
|---|---|---|
| Organización | 8192 × 8 bits; páginas de 32 bytes | p1, p2 |
| Dirección I²C | `1010 E2 E1 E0`; página de identificación `1011 E2 E1 E0` | p10 |
| `E2 E1 E0` | Al aire leen 0; WLCSP4 fijos en 000, WLCSP5 en 001 | p5 |
| Bytes de dirección | Dos: A15–A8, después A7–A0 | p11 |
| Escritura | Dirección y de 1 a 32 bytes de la misma página; los que pasan el fin de la página vuelven al principio de esa página | p13 |
| Inicio del ciclo | Un STOP justo después del ACK de un byte de datos; en otro momento no lo inicia | p11 |
| Durante el ciclo | SDA desactivado, el chip no contesta nada | p11 |
| t_W | 5 ms máximo, en 400 kHz y en 1 MHz; sin típico | p25, p26 |
| Consulta por ACK | START y select con R/W = 0 hasta que haya ACK; después sigue la operación | p15 |
| `WC` | Alto: select y dirección con ACK, datos con NoAck, nada se escribe. Bajo o al aire: escritura habilitada. Las lecturas no dependen de `WC` | p5, p13, p16 |
| Lectura aleatoria | Escritura «falsa» de la dirección, START repetido, select con R/W = 1 | p17 |
| Lectura secuencial | El maestro da ACK y sigue leyendo; después de la última posición sigue en 0 | p17 |
| Lectura de dirección actual | Solo select con R/W = 1; usa el contador interno, que también carga un acceso a la página de identificación | p17 |
| Página de identificación | Escritura: A10 = 0, A4–A0 el byte. Lectura: no pasar del byte 31 | p14, p17 |
| Bloqueo | A10 = 1, dato `xxxx xx1x`; irreversible | p14 |
| Alimentación | W: 2,5 a 5,5 V; R: 1,8 a 5,5 V; F y DF: 1,7 a 5,5 V (F de proceso T: desde 1,6 V, con escritura solo de 0 a 85 °C y reloj hasta 400 kHz); todas de −40 a 85 °C | p20 |
| VCC durante la escritura | Estable y dentro del rango hasta que termine el ciclo interno (t_W) | p6 |
| `WC` alrededor de una escritura | Bajo desde el START (t_SU:WC, 0 µs) hasta 1 µs después del STOP (t_HD:WC) | p25, p26 |
| Arranque | No responde hasta pasar el umbral de POR, y no se accede hasta que VCC esté estable en rango. **No da un tiempo de arranque** | p6 |
| Estado de fábrica | Todo `0xFF`; en oblea sin cortar, `0x1FFF` vale `0x22` | p18 |
| Vida | 4 000 000 ciclos a ≤ 25 °C, 1 200 000 a 85 °C; con ECC, por grupo de 4 bytes | p14, p21 |
| Retención | 200 años a 55 °C | p21 |
| Reloj | Hasta 1 MHz (W, R; F a ≥ 1,7 V); F a 1,6 V hasta 400 kHz | p20 |

### Dudas y huecos del datasheet

| # | Qué | Qué hace la librería |
|---|---|---|
| D1 | La tabla 6 (p11) lista A15–A8 sin decir qué hace el chip con A15–A13, que no hacen falta para 8 KB | Manda siempre 0 (offset < 8192) |
| D2 | La consulta por ACK (p15) usa select con R/W = 0. No dice si un select con R/W = 1 también recibe NoAck durante el ciclo, aunque la p11 dice que el chip no contesta «ningún pedido» | Sigue el diagrama: R/W = 0, dirección, START repetido, lectura de un byte |
| D3 | El diagrama de la p15 no tiene tope: el único dato es t_W máximo | Tope de 10 ms (2 × t_W) |
| D4 | Lectura de la página de identificación: «no debe pasar el límite» (p17), sin decir qué pasa si se pasa | `-EINVAL` |
| D5 | No dice qué contesta un chip sin página de identificación (sin -D) al select `1011` | Nada; el que llama ve lo que conteste el bus. *Se deduce* que NoAck |
| D6 | Escritura de la página de identificación: «mismo protocolo que la escritura de página» (p14), sin decir si da la vuelta dentro de la página | Nunca pasa del byte 31 |
| D7 | Con `WC` alto la figura 11 (p13) muestra al maestro mandando más datos después de cada NoAck; un adaptador corta en el primero. Qué código da cada adaptador para un NoAck de un byte de datos no está medido | El código llega sin cambios (M3) |
| D8 | Una transferencia cortada por un NoAck termina con un STOP después de un NoAck, que *se deduce* que no inicia el ciclo (p11). Si la corta un timeout o un arbitraje perdido, no se sabe qué vio el chip | Devuelve el error; documenta la página como incierta |
| D9 | Las notas de las p15 y p16 piden que el select de la lectura tenga los mismos 7 bits que el de la escritura falsa | Se cumple por construcción: `i2c_xfer` usa la misma dirección en los dos mensajes |
| D10 | El contador de dirección es compartido con la página de identificación (p17, 5.2.2) | `init` lee en la dirección actual y descarta el byte; `read` siempre manda la dirección |
| D11 | La letra de proceso (ECC o no, p14) no se lee por I²C: está en la marca del chip y en la caja de envío (p43, tabla 28, nota 2) | La librería no la necesita; la cuenta de ciclos de la sección 4 vale para los dos casos |

### Qué conviene medir

| # | Qué | Cómo |
|---|---|---|
| M1 | t_W real de una página (el datasheet solo da el máximo) | Paso 3 (`-w`): `page1_tw_us`, `page2_tw_us` (cota superior: incluye la última consulta) |
| M2 | Qué código da el NACK de una consulta durante el ciclo en cada adaptador, y cuántas consultas entran | Paso 3: el volcado del tap y `page*_polls` |
| M3 | Qué código ve `write` con `WC` alto | Solo en una placa con `WC` alto: el paso 3 lo informa como `write=refused` |
| M4 | Qué contesta en `addr + 8` un chip sin página de identificación | Paso 2 (`-i`), con acuerdo, en una pieza que no es -D y solo si se sabe que no hay otro chip en esa dirección |
| M5 | Cuánto tarda la lectura entera en cada adaptador (contra el timeout de ~1 s de una transferencia) | Paso 1: `full_read_us` |

## 7. Pruebas de PC

`test/test_m24c64.c`, sin framework y sin bus, sin modelo del chip.
`build.sh` la corre en x86_64 con ASan y UBSan y contra el `.a`, y en armv7
bajo `qemu-arm`. Una instancia «inicializada» sin chip se arma con el `magic`
privado (`src/private.h`); su bus es un buffer en cero que no es un
adaptador, y el descriptor 0 apunta a `/dev/null`. Un `alarm()` de 60 s corta
la prueba si una llamada se cuelga en ese bus falso.

- Partición en páginas (`src/private.h`, el código que corre la librería):
  vectores hechos a mano (`0x1E` + 4 son 2 + 2; `0x10` + 64 son 16 + 32 + 16;
  `0x1FDC` + 8 son 4 + 4; la última página; el último byte); **cada offset de
  0 a 8191** con 19 largos (1 a 4096, recortados al fin): cada escritura
  dentro de una página, contiguas, completas, y tantas como páginas toca el
  rango contado de otra forma; la memoria entera son 256; en la página de
  identificación, cada rango válido es una sola escritura.
- Partición de lecturas: cada largo de 1 a 8192 en trozos de 256 y el
  resto.
- Bytes de dirección: cada offset, el más significativo primero y A15–A13
  en 0; en la página de identificación, el primer byte 0 y **A10 en 0** para
  los 32 offsets; el select de la página es `addr + 8`.
- Rangos: los bordes, uno más allá, y la vuelta de `size_t`.
- Sin instancia (`NULL`, en cero, otro `magic`, sin bus, dirección fuera de
  `0x50`–`0x57`): `-EINVAL` en las cuatro funciones.
- Argumentos: `buf` `NULL`, fuera de rango en la memoria y en la página,
  `len` 0 (da 0), todo sin tocar el bus y con el buffer sin cambio; una
  lectura válida que falla en el bus falso devuelve ese error (`-ENOTTY`) y
  no toca `buf`; `init` con `NULL` o una dirección fuera de rango da
  `-EINVAL`, y si falla en el bus no toca la instancia.

Las funciones que escriben no se llaman nunca con argumentos válidos en el
bus falso: toman el bus antes de transferir, y un mutex en cero no es
recursivo.

## 8. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

> **Correr solo contra un chip que se sabe que es de direccionamiento de
> dos bytes** (un M24C64, u otra EEPROM de dos bytes de dirección: para
> los pasos 1 y 3 alcanza con eso; para usar la librería en general hacen
> falta además páginas de 32 bytes). Desde el paso 1, cada
> lectura manda dos bytes de dirección. Contra una EEPROM de un byte de
> dirección, el segundo le llega como dato de una escritura, y este
> datasheet no permite asegurar que ese chip no lo grabe (sección 3.1). Si
> no se sabe qué chip hay, **no correr ningún paso**.

### 8.1 Qué toca cada paso

| Paso | Opción | Tipo | Qué manda al bus |
|---|---|---|---|
| 1 | ninguna | Solo lectura | En la dirección del chip: una lectura de dirección actual de un byte (`init`), y lecturas aleatorias (dos bytes de dirección y hasta 256 bytes leídos). Ninguna escritura |
| 1 + `-d` | `-d` | Solo lectura | Lo mismo; además **imprime el contenido** de la memoria. Solo si la persona responsable lo pide: el contenido puede ser de alguien |
| 2 | `-i` | **Con acuerdo** | Lo del paso 1, y dos lecturas aleatorias en **`dirección + 8`** (`0x58` si el chip está en `0x50`): mandan dos bytes (`00` y el offset) a lo que conteste ahí |
| 3 | `-w XXXX` | **Con acuerdo** | Lo del paso 1, y **escribe 8 bytes** de dos páginas y los restaura (sección 8.6) |

El programa tiene su propio control: el tap mira cada transacción y corta
la corrida ante la primera que el paso no puede emitir (cualquier escritura
en el paso 1, una lectura que pase de `0x1FFF`, otra dirección). El tap
corre después de la transacción: lo que corta ya llegó al bus.

### 8.2 Antes de empezar: qué averiguar en el firmware

Lo que sigue **no se sabe** para ninguna placa y hay que buscarlo en el
firmware (y en sus headers de hardware), como pide `docs/LAB.md`:

1. **Qué placas** tienen un M24C64, y cómo se sabe que es ese chip (la
   lista de materiales o el código de pedido, o el firmware lo accede con
   **dos bytes de dirección**). Si es una EEPROM de otra familia, o no se sabe, no se corre
   nada.
2. **Bus y dirección** (`0x50` a `0x57`). El bus no tiene valor por defecto:
   `-b` es obligatorio. Si hay que habilitar algo antes (un traductor de
   nivel), anotarlo: el programa no lo hace.
3. **Si es la variante -D** (página de identificación), por el código de
   pedido o la lista de materiales (la `D` está en el código de pedido, p43,
   tabla 28), y si en `dirección + 8` hay otro chip en ese bus.
4. **Cómo está `WC`**: a masa, al aire, a VCC, o manejado por un pin. Con
   `WC` alto el paso 3 no escribe nada (`write=refused`).
5. **Qué guarda el firmware en la memoria** y en qué zona, y si la escribe
   mientras corre. Para el paso 3 hace falta una zona **que nadie use**: la
   elige la persona responsable.

Con eso se decide:

- La placa y las opciones (`-b`, `-a`). En los comandos de abajo, `OPC` es
  `-a XX` si el chip no está en `0x50`. No inventar direcciones
  (`docs/LAB.md`, regla 5).
- **Qué pasos corresponden.** El paso 1, siempre que se sepa que el chip es
  de dos bytes de dirección. El 2, con cualquier variante, solo si se sabe
  que no hay otro chip en `dirección + 8` y con el sí de la persona
  responsable. El 3, solo con el
  sí de la persona responsable y con la dirección que ella elija.

Además:

6. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` del bus del
   chip: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   pasos 1 y 3. Si no pasaron, no seguir.
7. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4).

### 8.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `m24c64_check` (dinámico) y
`m24c64_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el commit
en su primera línea (`m24c64_check 0.1.0+<commit> ...`), y tiene que ser el
mismo. Si los binarios no están, o el commit no coincide, parar y avisar: no
compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x m24c64_check m24c64_check_static
md5sum m24c64_check m24c64_check_static > ee_md5.txt 2>&1
cat ee_md5.txt
grep m24c64_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 8.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (partición,
direcciones, chequeos de argumentos contra una instancia cuyo bus no es un
adaptador real). Después, en la dirección del chip, **solo lecturas**:

- `m24c64_init`, con el tap mirando: una lectura de un byte sin dirección,
  nada más;
- la memoria entera en una llamada (32 lecturas de 256 bytes), dos veces;
- once lecturas de distintos tamaños y lugares: el primer y el último byte,
  cruzando un límite de página, cruzando los trozos de 256, las dos últimas
  páginas, de 3 al final; cada una comparada con la lectura entera, y sus
  tramas con lo esperado;
- la memoria entera otra vez, en 84 lecturas cortas (1 a 300 bytes),
  comparada con la larga;
- lecturas fuera de rango y de largo 0: el tap no tiene que ver nada;
- cuatro hilos sobre la misma instancia, 100 lecturas de 64 bytes cada uno.

**Ninguna escritura**: el programa lo comprueba y lo dice en
`read_only_writes=0`. El contenido **no** se imprime: solo cuántos bytes
valen `0xFF` y un hash.

```sh
./m24c64_check$S -b N OPC > ee_1.txt 2>&1; echo "exit=$?" >> ee_1.txt
tail -n 20 ee_1.txt
```

**Si está bien.** La primera línea es
`m24c64_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes)`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego:

```
Chip at 0x50
  m24c64_init, with the tap
    read, 0 address bytes, 1 bytes, 0
    init gives 0
  init: no write on the bus                                      ok
  init: one read of one byte, no address byte, nothing else      ok
  init fills the instance (address, bus)                         ok
  the whole array, one m24c64_read of 8192 bytes
    0, ... us
  8192 bytes: no error                                           ok
  ... 32 random reads of 256 bytes, in order, bytes as on the bus ok
    ... bytes are 0xFF, hash 0x........
  ... a second read gives the same bytes                         ok
  reads of several sizes and places
    0x0000 +    1 (first byte): 0
  ...
  each one gives the bytes of the whole read                     ok
  ... with one random read per 256 bytes, at its address         ok
  ...
  threads: every read gives the bytes of the whole read          ok
  ... one random read of 64 bytes each, nothing else             ok
    0 writes in the read-only part
  read-only part: no write (guard)                               ok
  i2c_close                                                      ok

SUMMARY addr=0x50 state=ok init_reads=1 init_writes=0 read_only_writes=0 full_read_us=... ff_bytes=... hash=0x........ write=skipped failed=0
SUMMARY bus=N open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

`full_read_us`, `ff_bytes` y `hash` son datos del chip, no fallas
(`ff_bytes=8192` es una memoria en blanco, p18).

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `ee_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `ee_1.txt` |
| `RESULT: FAIL (bad options)` | Faltó `-b` o una opción está mal escrita. Corregir el comando según 8.2 |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Parar, no correr otro paso, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` o `read_only_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: nothing answers at 0x..)` con `state=absent` | No contestó nada (`errno=` dice el código del NACK). ¿Bus o dirección equivocados? Parar y preguntar; no probar otras direcciones por cuenta propia |
| `... a second read gives the same bytes` FAIL | Algo escribió la memoria durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `8192 bytes: no error` FAIL con `-ETIMEDOUT` | La transferencia de 256 bytes no entró en el timeout del adaptador. Parar e informar con la salida (dato para la librería) |
| Cualquier otro `FAIL` | Parar e informar |

**`-d`**: agrega el volcado de la memoria en hexadecimal (512 líneas). Solo
si la persona responsable lo pide; la salida con `-d` no se publica.

### 8.5 Paso 2: la página de identificación (con acuerdo)

Con cualquier variante, con el paso 1 en `PASS`, **solo si se sabe que no
hay ningún otro chip en `dirección + 8`**, y con el sí de la persona
responsable. La lectura ahí manda dos bytes a lo que conteste en esa
dirección. Si la pieza es -D (código de pedido o lista de materiales), se
lee su página; si no lo es, lo que conteste (o el NACK) es la medición M4.

**Qué emite**: lo del paso 1 y, en `dirección + 8`, una lectura aleatoria de
32 bytes desde 0 y otra de 22 desde 10. Ninguna escritura, nunca un bloqueo.

```sh
./m24c64_check$S -b N -i OPC > ee_i.txt 2>&1; echo "exit=$?" >> ee_i.txt
tail -n 20 ee_i.txt
```

**Si está bien**: además de lo del paso 1,

```
  identification page at 0x58 (-i)
    32 bytes from 0: 0
  read_id: one random read of 32 bytes at the address + 8        ok
    .. bytes are 0xFF
  read_id from 10, 22 bytes: the same bytes                      ok
...
SUMMARY id addr=0x58 read=read ff_bytes=..
```

Si nada contesta ahí: `nothing answers at 0x58: not an M24C64-D, or no page`
y `read=nack errno=...`. **No es una falla**: en una pieza que no es -D es
la medición M4; en una -D, anotarlo como dato. En una pieza que no es -D,
también es M4 si algo contesta: anotar `read=` y `ff_bytes=`. Con `-d` se imprime también el contenido de la página.

### 8.6 Paso 3: escribir y restaurar (con acuerdo)

Solo con el paso 1 en `PASS`, el firmware detenido y el sí de la persona
responsable, **que elige la dirección**: un límite de página (múltiplo de
`0x20`, de `0x0020` a `0x1FE0`) en una zona que nadie usa. El programa
escribe los 8 bytes de `XXXX - 4` a `XXXX + 3`: los 4 últimos de una página y
los 4 primeros de la siguiente.

**Qué hace, en orden** (solo si la parte de solo lectura no tuvo ningún
`FAIL`):

1. Relee los 8 bytes; si no son los de la lectura entera, **no escribe**
   (`write=skipped_moving`).
2. Imprime `SUMMARY saved at=0x.... bytes=...` **antes de escribir nada**:
   es lo que había. Si la corrida muere, con eso se restaura.
3. Escribe el complemento de cada byte (todos los bits cambian): **dos
   escrituras de página** de 4 bytes, cada una seguida de consultas hasta
   el ACK. Informa el tiempo de cada ciclo.
4. Relee los 8 bytes: tienen que ser el complemento.
5. **Restaura** lo que había (otras dos escrituras de página) y relee: tienen
   que ser los de antes. Después lee la memoria entera: tiene que ser igual
   a la del principio.

`Ctrl-C`, `SIGTERM`, `SIGHUP` y `SIGQUIT` **no cortan** el paso antes de
restaurar: se anotan, el paso sigue hasta el final y el resultado es
`RESULT: FAIL (interrupted ...)`. Un `kill -9` o un corte de alimentación sí
lo cortan: ahí vale la línea `SUMMARY saved`. **No cortar la alimentación
durante este paso**: VCC tiene que seguir estable hasta que termine cada
ciclo de escritura (p6), y una página cortada a la mitad queda sin saberse
qué tiene.

Si la escritura del complemento falla, el programa espera 20 ms (el chip
puede seguir en su ciclo, hasta 5 ms, p25) antes de restaurar, y si la
restauración recibe un NACK espera otros 20 ms y la intenta una vez más
(`restoring again`). Si la escritura fue rechazada en la primera página y
los 8 bytes siguen como estaban, no restaura (`write=refused`).

**Cuenta de ciclos**: cuatro escrituras de página (hasta seis si la
restauración se repite: `cycles=` dice cuántas llegaron al chip), **dos ciclos de escritura
en cada una de las dos páginas** (en un chip con ECC, dos en cada grupo de 4
bytes tocado). La vida es de 4 000 000 de ciclos a 25 °C (p21): una corrida
no se nota, pero **no correr este paso en un bucle**. Si la escritura se
rechaza (`WC` alto) no hay ningún ciclo.

```sh
./m24c64_check$S -b N -w XXXX OPC > ee_w.txt 2>&1; echo "exit=$?" >> ee_w.txt
tail -n 30 ee_w.txt
```

**Si está bien.** La segunda línea termina en
`level write (WRITES 0x.... to 0x.... and restores them)`. Después de lo del
paso 1 (acá con `-w 1000`):

```
  write step (-w 0x1000): bytes 0x0FFC to 0x1003, two pages
SUMMARY saved at=0x0FFC bytes=FF FF FF FF FF FF FF FF
    writing the complement: 00 00 00 00 00 00 00 00
      0x50 tx 0F FC 00 00 00 00, rx 0:, 0
      0x50 tx 0F FC, rx 1:, -EREMOTEIO (121)
      ...
      0x50 tx 0F FC, rx 1: 00, 0
      0x50 tx 10 00 00 00 00 00, rx 0:, 0
      ...
    write: 0
  write: two page writes of 4 bytes, each one polled until ACK   ok
    page 1: write cycle at most .... us, .. polls with NACK before the ACK
    page 2: ...
    read back: 0 00 00 00 00 00 00 00 00
  ... reads back the complement                                  ok
    restoring: FF FF FF FF FF FF FF FF
    restore: 0
  restore: two page writes of 4 bytes, each one polled           ok
  ... reads back what it held                                    ok
  ... and the whole array is as before the step                  ok
```

y las líneas `SUMMARY`:

```
SUMMARY addr=0x50 state=ok ... write=tested failed=0
SUMMARY write at=0x0FFC len=8 result=0 page1_tw_us=.... page1_polls=.. page2_tw_us=.... page2_polls=.. readback=same restore=ok array=same cycles=4
```

`RESULT: PASS (0 failed, level write)`, `exit=0`. Los `page*_tw_us` son la
medición M1 (cota superior: van del fin de la escritura al fin de la
consulta que contestó); el código de las consultas con NACK, la M2.

| Qué se ve | Qué hacer |
|---|---|
| `write=refused`, `readback=refused restore=not_needed`, `the chip answers reads and refused the write: WC high? (deduction)` | No se escribió nada. Es la medición M3 (`result=` dice el código). Anotar cómo está `WC` según el firmware. No reintentar |
| `write=skipped_moving` | No se escribió nada: los 8 bytes cambiaron entre la lectura entera y el paso. No es falla; anotar. No reintentar por cuenta propia |
| `the read-only part failed: -w NOT run`, `write=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `ABORTED: ...`, `write=aborted` | **Grave**: salió una escritura que el paso no tenía que emitir. La línea `after the abort` dice cómo quedaron los 8 bytes y cuáles eran. Parar y avisar a la persona responsable de inmediato |
| `WARNING: bytes ... NOT restored`, `restore=NOT_RESTORED`, o `array=DIFFERS_OR_NOT_READ` | **Grave**: la memoria quedó distinta. La línea `SUMMARY saved` dice qué había y `SUMMARY write_after` qué quedó. Avisar a la persona responsable con la salida. **No restaurar a mano** ni repetir el paso; el firmware no se arranca hasta que esa persona decida |
| `result=-EINPROGRESS(...)` u otro error | La escritura del complemento falló (con `-EINPROGRESS`, el chip no contestó en 10 ms después de una página). El programa esperó e intentó restaurar igual, hasta dos veces: mirar `restore=`. Parar e informar |
| `RESULT: FAIL (interrupted ...)` | Llegó una señal; el paso restauró igual (mirar `restore=`). Informar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.7 Qué traer

| Archivo | Paso |
|---|---|
| `ee_md5.txt` | Verificación |
| `ee_1.txt` | 1 |
| `ee_i.txt` | 2, si se corrió |
| `ee_w.txt` | 3, si se corrió |

```sh
cd /tmp
dmesg > ee_dmesg.txt 2>&1
tar -cf ee_resultados.tar ee_md5.txt ee_1.txt ee_i.txt ee_w.txt ee_dmesg.txt
```

(sacar de la lista los que no se generaron). Una salida corrida con `-d` se
entrega solo a la persona responsable. Y el informe con el formato de
`docs/LAB.md`: lo encontrado en el firmware (placa, cómo se sabe que es un
M24C64, variante, bus, dirección, `WC`, qué guarda y dónde, qué zona se eligió
para el paso 3; sin copiar código ni contenido), comando exacto, línea
`RESULT`, `exit=` y todas las líneas `SUMMARY` de cada paso; las líneas
`FAIL` completas; qué pasos no se corrieron y por qué.

### 8.8 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Firmware | Lo de 8.2 | — | Placa, chip de dos bytes de dirección, bus, dirección, variante, `WC`, zona libre |
| ☐ | Copia | `md5sum m24c64_check m24c64_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./m24c64_check$S -b N OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./m24c64_check$S -b N -i OPC` | Con acuerdo | `read=read` o `read=nack`, `RESULT: PASS` |
| ☐ | 3 | `./m24c64_check$S -b N -w XXXX OPC` | Con acuerdo | `write=tested`, `restore=ok`, `array=same`, `cycles=4`, `RESULT: PASS (... level write)` |

### 8.9 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. **Obligatoria** |
| `-a XX` | Dirección del chip, en hex, una sola: `50` a `57`. Por defecto `50` |
| `-d` | Imprime el contenido leído (la memoria, y la página de identificación con `-i`) |
| `-i` | Lee también la página de identificación en `dirección + 8` |
| `-w XXXX` | Escribe y restaura los 8 bytes de `XXXX - 4` a `XXXX + 3`. `XXXX` en hex, múltiplo de `20`, de `20` a `1FE0` |

Opciones mal escritas, o sin `-b`, dan `RESULT: FAIL (bad options)` y el
uso.

## 9. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/m24c64    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/m24c64     # .a y programa de placa
```

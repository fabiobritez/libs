# `ad5593r`: AD5593R

Driver del AD5593R: ocho pines (`I/O0` a `I/O7`) configurables cada uno como
entrada analógica (ADC), salida analógica (DAC) o pin digital, por I2C. **Un pin configurado como salida maneja una línea
real de la placa: una escritura equivocada puede dañar lo que tenga
conectado.**

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libad5593r.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada registro, bit, formato, efecto y secuencia:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Nada de esta versión corrió todavía contra el chip.

## 1. Cómo encaja en el contrato

El contrato común está en
[`device/ltc297x/LEEME.md`](../ltc297x/LEEME.md), sección 1. Este chip
declara en `CONTRACT`:

```
bus i2c
registers
```

- Las funciones de `registers` con prefijo `ad5593r_`. **Sin `values`**:
  ningún registro de control es una magnitud física. Las entradas y salidas
  analógicas no son registros direccionables (`REGISTROS.md`, sección 9) y
  viven solo en la capa funcional. Los pines digitales y el sensor de
  temperatura no tienen función: se alcanzan con la capa de registros
  (`GPIO_OUTPUT`, `ADC_SEQ`).
- La instancia tiene solo `magic`, `bus` y `addr`.
- **Los 14 registros de control, de 16 bits, sin páginas**: `page` vale
  siempre 0 y `pages` es 0 en todos. `size` es 2, `unit` es `""` y `raw` es
  el valor como lo escribe el datasheet, `MSB << 8 | LSB`.
- `code` es el nibble del registro: `write_reg` usa el puntero de
  configuración (`code`) y `read_reg` el de relectura (`0x70 | code`). El
  descriptor no necesita saberlo.
- Flags comunes, con sus valores (`test/contract.c` los comprueba). Este
  chip usa `R`, `W`, `FMT_RAW`, `LIVE`, `EFFECT` y `DANGER`; los demás están
  definidos porque el contrato los pide. Sin flags propios.

| Registro | Código | Flags | Por qué |
|---|---|---|---|
| `NOP` | `0x0` | `R W` | Sin efecto |
| `ADC_SEQ` | `0x2` | `R W` | Elige qué convierte el ADC; no cambia ningún pin |
| `GEN_CTRL_REG` | `0x3` | `R W EFFECT DANGER` | Rangos (`DAC_RANGE` cambia todas las salidas DAC), `ALL_DAC` (una escritura a todos los DAC), `IO_LOCK`, buffer del ADC |
| `ADC_CONFIG` | `0x4` | `R W EFFECT DANGER` | Pines como entrada analógica |
| `DAC_CONFIG` | `0x5` | `R W EFFECT DANGER` | **El pin empieza a manejar la tensión del DAC** |
| `PULLDWN_CONFIG` | `0x6` | `R W EFFECT DANGER` | Pines a pull-down |
| `LDAC_MODE` | `0x7` | `R W LIVE EFFECT` | Cuándo pasa lo escrito a las salidas DAC; vuelve solo de `10` a `01` |
| `GPIO_CONFIG` | `0x8` | `R W EFFECT DANGER` | **El pin empieza a manejar el nivel de `GPIO_OUTPUT`** |
| `GPIO_OUTPUT` | `0x9` | `R W EFFECT` | Nivel de las salidas digitales: el dato, operación normal |
| `GPIO_INPUT` | `0xA` | `R W EFFECT DANGER` | Pines como entrada digital (no es el dato de entrada) |
| `PD_REF_CTRL` | `0xB` | `R W EFFECT DANGER` | Apagado de los DAC y de todo; **la referencia interna maneja el pin `VREF`** |
| `GPIO_OPENDRAIN_CONFIG` | `0xC` | `R W EFFECT DANGER` | Drenador abierto o push-pull: un 1 pasa a manejarse |
| `IO_TS_CONFIG` | `0xD` | `R W EFFECT DANGER` | Pines en tres estados |
| `SW_RESET` | `0xF` | `W EFFECT DANGER` | Reset: todos los pines a pull-down. Solo escritura |

`EFFECT` va en los registros que cambian una salida o la función de un pin.
`DANGER` (una herramienta lo escribe solo con confirmación explícita) va en
los que reconfiguran el chip: la función de los pines, `GEN_CTRL_REG`,
`PD_REF_CTRL` y el reset. Los datos de las salidas (`GPIO_OUTPUT`,
`LDAC_MODE`) llevan solo `EFFECT`. La regla, escrita sobre las secciones 4 y
7.1 de `REGISTROS.md`, está en `test/gen_rows.py`.

**`SW_RESET` termina sin ACK.** Con `0x0DAC` resetea el chip, y el chip no da
ACK al último byte (p26): `write_reg` devuelve el error de NACK del
adaptador (`-EREMOTEIO` en DesignWare, `-EIO` en OpenCores) **aunque el reset
haya funcionado**, y ese error no distingue «se reseteó» de «no hay chip».
Después no puede haber actividad en SCL durante 250 µs: el que lo escribe
espera, con el bus tomado. No hay caso especial en la librería.

## 2. API

`include/ad5593r.h` tiene los comentarios de cada función. Resumen:

```c
struct ad5593r {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;          /* 0x10 o 0x11 */
};

#define AD5593R_CHANNELS 8

int ad5593r_init(struct ad5593r *dev, struct i2c *bus, unsigned addr);

/* capa de registros: el contrato común */

int ad5593r_read_adc_code(struct ad5593r *dev, unsigned channel, unsigned *code);
int ad5593r_read_adc(struct ad5593r *dev, unsigned channel, float vref, float *volts);
int ad5593r_set_dac(struct ad5593r *dev, unsigned channel, float vref, float volts);
int ad5593r_get_dac(struct ad5593r *dev, unsigned channel, float vref, float *volts);
```

Ejemplo: leer una entrada analógica del chip seleccionado.

```c
struct ad5593r dev;
float v;
int r, u;

r = i2c_lock(bus);
if (r)
	return r;
/* acá la aplicación selecciona el chip (pin A0) */
r = ad5593r_init(&dev, bus, 0x10);            /* solo lee; identificación débil */
if (!r)
	r = ad5593r_read_adc(&dev, 3, 2.5f, &v);  /* escribe ADC_SEQ = canal 3 */
u = i2c_unlock(bus);
```

La configuración de los pines no tiene función: la escribe la aplicación con
`write_reg`, sabiendo qué hay conectado a cada pin. Las salidas digitales
se escriben también por la capa de registros (`GPIO_OUTPUT`). El nivel de
las entradas digitales (puntero `0x60`) no es un registro y hoy no tiene
función: se agrega cuando un uso real la pida. El uso en la placa de
referencia está en
[`examples/reference/analog.c`](../../examples/reference/analog.c).

## 3. Capa de registros

- Cada acceso es una sola `i2c_xfer`: una lectura es el puntero
  (`0x70 | code`), START repetido y dos bytes (figura 38); una escritura es
  el puntero (`code`), MSB y LSB (figura 36). **MSB primero**: nunca
  `i2c_read_word`/`i2c_write_word`, que mandan el LSB primero.
- Nunca una lectura suelta (sin puntero) ni de un byte: el chip interpreta
  una lectura según el último puntero, y con `0x40` arrancaría una
  conversión.
- `update_reg` lee y escribe con el bus tomado, y siempre escribe.
- **No vigila lo que se escribe**: ni bits reservados, ni `IO_LOCK` (con el
  bloqueo puesto el chip ignora las escrituras de configuración sin dar
  error), ni la regla de «la última escritura gana» (`REGISTROS.md`, D16:
  reescribir un registro de función con el mismo valor puede re-tomar pines
  configurados después). Los flags le dicen a la herramienta qué es cada
  registro, y la herramienta decide.
- Un error del bus llega sin cambios.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, sin bus, `NULL`; descriptor que no es de la tabla; `page` distinto de 0; `update_reg` con `val` fuera de `mask` |
| `-EACCES` | `read_reg` o `update_reg` de `SW_RESET` (no se puede leer) |
| `-ERANGE` | `raw` o `mask` mayor que `0xFFFF` |

## 4. `init`

Solo lee, bajo un solo `i2c_lock`:

1. La dirección tiene que ser `0x10` o `0x11`, las únicas del chip; si no,
   `-ENODEV` sin tocar el bus (`-EINVAL` si pasa de `0x7F`).
2. La relectura de los registros de entrada de los DAC 0 y 7 (punteros
   `0x50` y `0x57`) tiene que traer la marca del datasheet: b15 = 1 y
   b[14:12] = el canal. Son dos canales con marcas distintas.

Son dos lecturas de puntero + dos bytes. Nunca lee el ADC (`0x40`: arranca
una conversión) ni punteros de escritura. Si una marca no coincide,
`-ENODEV`; un error del bus llega sin cambios; la instancia cambia solo si
todo salió bien. No guarda nada más.

**La identificación es débil.** El chip no tiene registro de identidad:
otro chip que conteste esos patrones pasa. Y puede dar `-ENODEV` con un
AD5593R de verdad: si la relectura de un pin que no es DAC no trajera la
marca (está sin medir, M3), o si se lee el DAC mientras corre una secuencia
del ADC (el datasheet lo prohíbe, p24, sin decir qué devuelve).

**Un `init` exitoso no prueba que haya un solo AD5593R en esa dirección.**
Con varios chips separados por `A0`, los no seleccionados quedan todos en la
otra dirección y contestan juntos: la marca del DAC sobrevive al AND
cableado. Ninguna lectura lo detecta
(sección 6).

## 5. Capa funcional

| Función | Transacciones (en una toma del bus) | Efecto en el chip |
|---|---|---|
| `read_adc_code(dev, ch, &code)` | `W(0x02, 1 << ch)`, `R(0x40)` | **Escribe `ADC_SEQ`**: queda con el canal leído |
| `read_adc(dev, ch, vref, &volts)` | `R(0x73)`, `W(0x02, 1 << ch)`, `R(0x40)` | Ídem |
| `get_dac(dev, ch, vref, &volts)` | `R(0x73)`, `R(0x5ch)` | Ninguno |
| `set_dac(dev, ch, vref, volts)` | `R(0x73)`, `W(0x1ch, código)` | **Cambia una salida DAC** (según `LDAC_MODE` y `ALL_DAC`) |

(`R(p)` = puntero `p` y dos bytes; `W(p, v)` = puntero y los dos bytes de
`v`.)

- **La referencia es un parámetro** (`vref`, de 1 a 5,5 V): 2,5 V con la
  interna, el valor de la placa con una externa. No se guarda en la
  instancia ni se deduce de `EN_REF`: el chip no informa la tensión de una
  externa.
- **El rango se lee del chip** (`GEN_CTRL_REG`: b5 el del ADC, b4 el de los
  DAC) en la misma toma del bus que la operación, cada vez. Es lo necesario
  para convertir, no una consulta del estado.
- Conversiones: `V = código × rango × vref / 4096` para el DAC (ecuación 3,
  p17) y para el ADC (deducida, `REGISTROS.md` sección 3). Decodificar es
  exacto hasta el `float`. Codificar redondea al código más cercano (empate
  al par) y acepta hasta medio paso fuera de los extremos; más allá, o el
  fondo de escala (`rango × vref`, que sería el código 4096), da `-ERANGE`
  después de leer el rango, sin escribir nada.
- **Marca de canal**: cada palabra leída trae su origen en b[15:12] (ADC
  canal n: `0n`; DAC n: `1n`). Si
  no es la pedida, la función da `-EBADMSG` y no cambia sus salidas: es un
  error de la lectura, no un dato.
- **Tiempos.** El chip arranca la conversión en el ACK de la dirección de
  lectura (p18, p25). A 400 kHz o menos, entre el final de la escritura de
  `ADC_SEQ` y ese ACK pasan al menos 26 ciclos de SCL (65 µs), más que los
  500 ns de seguimiento de un canal; y el primer bit de dato (b11) sale en el
  quinto ciclo después del ACK (al menos 10 µs), más que los 2 µs de
  conversión de un canal. La librería no espera nada; se confirma en la
  placa (M5). (El caso dudoso del datasheet, la temperatura sin buffer, D6
  y D21, no lo usa ninguna función.)

**Una función hace lo que dice su nombre y nada más.** Ninguna configura un
pin ni mira cómo está configurado. Riesgos, también en el header:

- `read_adc` y `read_adc_code` **pisan `ADC_SEQ`**: una secuencia que
  hubiera dejado el firmware se pierde (y restaurarla no devuelve la
  posición dentro de la secuencia). No miran si el pin es entrada
  analógica.
- `set_dac` no mira si el pin es DAC; con `ALL_DAC` = 1 la escritura va a
  **todos** los DAC; con `LDAC_MODE` = `01` la salida no cambia hasta que se
  escriba `10`. Con `volts` NaN da `-EINVAL` sin tocar el bus.
- `get_dac` devuelve el registro de entrada: lo último escrito, que no es la
  salida mientras un valor espera el `LDAC`.

No hay funciones para pines digitales, temperatura, secuencias de varios
canales, repetición (`REP`), `LDAC`, bloqueo, apagado por canal, referencia,
reset ni configuración de pines: se alcanzan con la capa de registros.

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, `NULL`; canal 8 o mayor; `vref` fuera de 1 a 5,5 V, infinito o NaN; `volts` NaN en `set_dac` |

## 6. Varios chips en la misma dirección

El chip tiene una sola patita de dirección: `A0` = 0 es `0x10` y `A0` = 1 es
`0x11`. Con varios AD5593R en un bus (en la placa de referencia, tres), la
aplicación elige uno dejando su `A0` distinto del de los demás. **Los que no
se eligieron quedan juntos en la otra dirección**: una escritura ahí
configura a todos a la vez, y una lectura devuelve el AND de todos. Esa
dirección no se toca.

La selección no es de la librería. La secuencia es siempre:

```c
i2c_lock(bus);
/* seleccionar el chip (lo que maneje los A0: un registro de la FPGA, por ejemplo) */
/* ad5593r_init, ad5593r_read_adc, ... */
i2c_unlock(bus);
```

Todas las funciones trabajan con el bus ya tomado por el que llama (el mutex
de `i2c` es recursivo). Si la herramienta de bring-up es Go, la selección y
la llamada van en una sola función C.

## 7. Pruebas de PC

`test/test_ad5593r.c`, sin framework y sin bus. `build.sh` la corre en
x86_64 con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. La
instancia «inicializada» sin chip, las conversiones y el armado de las
palabras salen del header privado (`src/private.h`): no se expone nada nuevo
en el header público. Un `alarm()` de 60 s corta la prueba si una llamada se
cuelga en el bus falso.

- La tabla: las 14 filas comparadas campo por campo con una tabla esperada
  que genera `test/gen_rows.py` desde las secciones 4 y 7.1 de
  `REGISTROS.md`, con sus reglas escritas en el script (el build no lo
  corre: se pega su salida cuando cambia la tabla).
- Las palabras del bus: puntero, MSB y LSB en ese orden (y los ejemplos de
  las figuras 40 y del reset), la lectura con el MSB primero, la marca de
  canal del ADC y del DAC, los 65536 valores contra las 16 marcas.
- Código y voltios: los ejemplos de la sección 3 de `REGISTROS.md` (2048 y
  4095 con 2,5 V en los dos rangos, los 8 LSB de la zona muerta), los 4096
  códigos de los dos rangos con ocho referencias de 1 a 5,5 V (cada código
  es el `float` más cercano y vuelve a codificarse en sí mismo), el redondeo
  a 0,4 y 0,6 de paso, el empate al par, medio paso fuera de cada extremo, el
  fondo de escala, infinitos y NaN (`-ERANGE` en la conversión; `set_dac`
  rechaza NaN antes, con `-EINVAL`), qué bits de `GEN_CTRL_REG` eligen cada
  rango, y los límites de `vref`.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Los errores de argumentos de las secciones 3 y 5, con
  las salidas sin cambio, e `init` con direcciones inválidas sin tocar el bus
  ni la instancia.

## 8. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 8.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 0 | Seleccionar el chip (8.2) | Lo que use el firmware para fijar los `A0` | **Con acuerdo** (si escribe un registro de la FPGA) |
| 1 | `ad5593r_check -b N -a XX -v V` | **Solo lee**: los registros de control (también los de los pines digitales) y los registros de entrada de los DAC. Lo único que escribe son bytes de puntero | **Solo lectura** |
| 2 | `ad5593r_check -b N -a XX -v V -i` | Además convierte los canales configurados como entrada analógica: **escribe `ADC_SEQ`**, y lo vuelve a su valor | **Con acuerdo** |
| 3 | `ad5593r_check -b N -a XX -v V -o` | Además escribe cada salida analógica **con el código que ya tiene** | **Con acuerdo**, con advertencia (8.6) |

Ningún paso cambia la función de un pin, un rango, la referencia, el modo
de carga (`LDAC_MODE`) ni el bloqueo, ni resetea el chip, ni escribe un pin
digital, ni lee la temperatura. Los pasos 2 y 3 hacen primero todo lo del
paso 1 y **solo siguen si eso no tuvo ningún `FAIL`**; y se detienen en su
primer `FAIL`, sin pasar al canal siguiente. "Con acuerdo" quiere decir el
sí de la persona responsable de la placa, para ese comando y esa vez
(`docs/LAB.md`, regla 2). Los pasos 1 a 3 se corren **un chip por vez**,
con ese chip seleccionado.

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción de la librería pasa por un control propio del programa, que no
depende de la librería que se prueba. Lecturas: solo de puntero y dos bytes,
en la dirección de `-a`, de un registro de control (`0x70`, `0x72` a
`0x7D`) o de un registro de entrada de DAC (`0x50` a `0x57`); el ADC
(`0x40`) solo en el paso 2. Escrituras: ninguna en el paso 1; en el 2, solo
`ADC_SEQ` con el canal de la conversión en curso o con el valor que tenía;
en el 3, solo el DAC del canal en curso con el código que tenía. Ante la
primera transacción fuera de eso:

- **no llama más a la librería**, y vuelve `ADC_SEQ` (paso 2) o los
  registros de los DAC (paso 3) a su valor, con transferencias propias, si
  cambiaron;
- lista cada escritura que salió después del aborto, diciendo de quién es:
  `AFTER ABORT: ... (the program: restore)` o
  `(the LIBRARY: not expected)`;
- por **cada escritura de la librería que no correspondía** (la que causó el
  aborto y las que siguieron) imprime
  `WARNING: LIBRARY WRITE not expected: ...` con el registro, el valor
  escrito y lo que ese registro lee al final, y una línea
  `SUMMARY library_write register=... value=... now=...`; el total va en
  `library_unexpected_writes=` de `SUMMARY addr=`. **Lo que esas escrituras
  dejaron no lo restaura nadie** (salvo un DAC en el paso 3);
- termina con `ABORTED: ...` y `RESULT: FAIL (aborted: ...)`.

La transacción que lo dispara ya llegó al chip: el control la detecta, no la
puede impedir. Y si fallan las pruebas sin bus (tabla, palabras,
conversiones, argumentos), **no abre el bus**.

### 8.2 Antes de empezar: qué averiguar en el firmware

Con el código del firmware (y sus headers de hardware), sin copiar código al
informe, averiguar **para cada placa disponible**:

1. **Si tiene AD5593R, cuántos y en qué bus** (`/dev/i2c-N`, `-b`).
2. **Cómo se selecciona cada uno**: qué maneja el pin `A0` de cada chip
   (un registro de la FPGA, un GPIO, un nivel fijo), y **en qué estado tiene
   que quedar para que un solo chip conteste**: qué valor deja al chip
   elegido en qué dirección (`0x10` o `0x11`) y a los demás en la otra.
   Si es un registro de la FPGA: su dirección, qué bits, qué valor por chip,
   y qué otra cosa maneja ese registro.
3. **Qué dirección contesta el chip elegido** (`-a`, obligatoria). Nunca se
   corre el programa en la otra dirección, donde contestan juntos los no
   elegidos.
4. **Cómo configura el firmware cada canal de cada chip**: qué escribe en
   `ADC_CONFIG`, `DAC_CONFIG`, `GPIO_CONFIG`, `GPIO_INPUT`,
   `GPIO_OPENDRAIN_CONFIG`, `IO_TS_CONFIG`, `PULLDWN_CONFIG`; qué rangos
   (`GEN_CTRL_REG` b4 y b5); qué hay conectado a cada pin.
5. **Qué referencia usa y de cuánto**: la interna (`PD_REF_CTRL` b9 en 1,
   2,5 V) o una externa en el pin `VREF`, con su tensión (`-v`).
6. **Cómo lee el firmware las entradas analógicas.** La librería escribe
   `ADC_SEQ` con un solo canal y lee una conversión con el puntero `0x40`.
   Si el firmware lo hace de otra forma (por ejemplo deja una secuencia de
   varios canales, con o sin repetición, y lee sin reescribir `ADC_SEQ`, o
   con lecturas sueltas sin puntero), **se informa y se le pregunta a la
   persona responsable antes de correr el paso 2**: el paso 2 cambia
   `ADC_SEQ` y el puntero del chip, y aunque vuelve `ADC_SEQ` a su valor, la
   secuencia empieza de nuevo por su primer canal (`REGISTROS.md`, P11).
7. Para el paso 3: **si usa la carga diferida de los DAC** (`LDAC_MODE` en
   `01` o `10`) o `ALL_DAC`.

Con eso se decide:

- **Si no se puede determinar con certeza cómo dejar seleccionado un solo
  chip, no se corre ningún paso, ni el de solo lectura.** Dos chips
  contestando juntos dan lecturas que no significan nada (el AND de los dos)
  y, en los pasos 2 y 3, escribirían en los dos. Se informa qué faltó.
- Si la placa tiene **un solo** AD5593R con `A0` fijo, no hay selección: la
  dirección sale del nivel de `A0`.
- Si no se sabe qué referencia usa, se puede correr el paso 1 (las tensiones
  de los DAC que muestra no valen) pero no los pasos 2 y 3.
- Si no se sabe cómo configura el firmware los canales, solo el paso 1: el
  propio paso 1 muestra la configuración que encontró, que es un dato para
  traer.

Además:

1. Tiene que haber pasado antes, en esta placa, `toolchain_check` (dice si se
   usan los binarios dinámicos o los estáticos): ver
   [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md), paso 1. **No
   hace falta correr `i2c_check` en el bus de los AD5593R**, y no conviene: su
   escaneo hace una lectura suelta en `0x10` y `0x11`.
2. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4), durante toda la prueba: el firmware
   podría cambiar la selección o escribir el chip en el medio.
3. **La selección se hace antes de correr el programa**, con lo que el
   firmware use para eso, y queda fija durante la corrida: el programa no
   selecciona nada y no puede saber qué chip contesta. Si es un registro de
   la FPGA, se escribe con `mmio_check -w`, que es una prueba "con acuerdo"
   de otra guía ([`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   sección de pruebas con acuerdo, y `bus/mmio/LEEME.md`): leer el registro
   antes, escribir solo el valor que dice el firmware para ese chip, y
   releerlo. Ese acuerdo se pide aparte, y con él se dice qué otra cosa
   maneja el registro.

En los comandos de abajo, `OPC` son las opciones de la placa:
`-b N -a XX -v V`, por ejemplo `-b 1 -a 10 -v 2.5` (`-a` en hex sin `0x`,
solo `10` u `11`; `-v` en voltios, de 1 a 5,5). `-b` y `-a` son
obligatorios; `-v` es obligatorio en los pasos 2 y 3. `K` es el nombre del
chip en el firmware (o 0, 1, 2), para los nombres de archivo.

### 8.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `ad5593r_check` (dinámico) y
`ad5593r_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el
commit del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el
commit en su primera línea (`ad5593r_check 0.1.0+<commit> ...`), y tiene
que ser el mismo. Si los binarios no están, o el commit no coincide, parar y
avisar: no compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x ad5593r_check ad5593r_check_static
md5sum ad5593r_check ad5593r_check_static > ad_md5.txt 2>&1
cat ad_md5.txt
grep ad5593r_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 8.4 Paso 1: solo lectura (cada chip)

Con el chip `K` seleccionado (8.2).

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla,
palabras, conversiones, chequeos de argumentos contra una instancia cuyo bus
no es un adaptador real). Después, en la dirección de `-a`, **solo
lecturas** de puntero y dos bytes:

- `ad5593r_init`, con el tap mirando: `0x50` y `0x57` (la relectura de los
  DAC 0 y 7), nada más;
- los 13 registros de control legibles con `read_reg`, dos veces cada uno
  (también los de los pines digitales: `GPIO_CONFIG`, `GPIO_OUTPUT`,
  `GPIO_INPUT`, `GPIO_OPENDRAIN_CONFIG`), y la configuración decodificada: la
  función de cada pin, los rangos, la referencia interna, el apagado de los
  DAC, el bloqueo, `ALL_DAC`, `LDAC_MODE` y la secuencia del ADC;
- `get_dac` de los ocho canales (`0x73` y `0x5n`): el registro de entrada de
  cada DAC, en voltios con `-v` en los canales configurados como DAC;
- una prueba de hilos: cuatro hilos sobre la misma instancia, 100 `get_dac`
  cada uno.

Según `REGISTROS.md` (sección 7.4), estas lecturas no tienen efecto en el
chip salvo **dejar el puntero** en el último valor leído. Ninguna arranca una
conversión.

```sh
./ad5593r_check$S OPC > ad_1_K.txt 2>&1; echo "exit=$?" >> ad_1_K.txt
tail -n 14 ad_1_K.txt
```

**Si está bien.** La primera línea es
`ad5593r_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda
`options: bus N, address 0x10, vref 2.5000 V, level read_only (reads only, writes only pointer bytes)`
(con el bus, la dirección y la referencia de `OPC`; si dice `(default)`
después de la referencia, faltó `-v`). Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego (los valores son los del chip):

```
Chip at 0x10 (vref 2.5000 V)
  ad5593r_init, with the tap
    0x10 read 50 -> 80 00, 0
    0x10 read 57 -> F0 00, 0
    init gives 0
  init: no write on the bus (only pointer bytes)                 ok
  init: DAC readback of channels 0 and 7, two bytes each         ok
  init fills the instance (address, bus)                         ok
  ...
  read_reg of the 13 readable registers, no error                ok
  ... each one transfer: pointer 0x70 | code, then two bytes     ok
  ... raw is the first byte << 8 | the second                    ok
  ... each reads the same twice                                  ok
  read_reg of SW_RESET: -EACCES, nothing on the bus              ok
  configuration, as read
    ...
    I/O0: adc
    I/O1: dac
    ...
  get_dac of the eight channels (the input registers)
    I/O0: DAC input 0x000
    I/O1: DAC input 0x800 = 1.250000 V
    ...
  get_dac, channels 0-7: GEN_CTRL_REG, then 0x5n; mark 1 n; x range x vref / 4096 ok
  ...
  threads: each DAC read right after its GEN_CTRL_REG, own channels ok
    0 writes in the read-only part
  read-only part: no write, only pointer bytes (guard)           ok
  i2c_close                                                      ok
```

Y al final, estas líneas `SUMMARY` (con los valores de este chip):

```
SUMMARY addr=0x10 state=ok init_reads=2 init_writes=0 read_only_writes=0 vref_v=2.5000 level=read_only inputs=skipped outputs=skipped seq_restored=n/a dac_restored=n/a library_unexpected_writes=0 failed=0
SUMMARY regs nop=0x0000 adc_seq=0x0000 gen_ctrl=0x0000 adc_config=0x0001 dac_config=0x0002 pulldwn_config=0x00FC ldac_mode=0x0000 gpio_config=0x0000 gpio_output=0x0000 gpio_input=0x0000 pd_ref_ctrl=0x0200 opendrain_config=0x0000 io_ts_config=0x0000
SUMMARY config adc_range=x1 dac_range=x1 internal_ref=on pd_all=0 dac_powered_down=0x00 io_lock=0 all_dac=0 ldac_mode=00 adc_buffer=0 adc_precharge=0 seq_rep=0 seq_temp=0 seq_channels=0x00
SUMMARY channels io0=adc io1=dac io2=pulldown io3=pulldown io4=pulldown io5=pulldown io6=pulldown io7=pulldown
SUMMARY dac_input io0_code=0x000 io1_code=0x800 io1_v=1.250000 io2_code=0x000 io3_code=0x000 io4_code=0x000 io5_code=0x000 io6_code=0x000 io7_code=0x000
SUMMARY bus=1 open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

Cómo leer la configuración:

- `ioN=` lista las funciones cuyo bit está en 1 para ese pin, unidas por
  `+`: `adc`, `dac`, `gpio_out`, `open_drain`, `gpio_in`, `tristate`,
  `pulldown`; `none` si ninguno. **Varias funciones juntas no son una
  falla**: el datasheet dice que el pin toma la última que se escribió
  (p23), salvo `dac+adc` (un DAC que el ADC mide) y `gpio_out+gpio_in`, y no
  dice si escribir una función borra el bit de las otras (D16). La función
  real del pin sale del firmware (8.2, punto 4); el dato se trae tal cual.
- `dac_input` es el registro de entrada de cada DAC, no necesariamente la
  salida (con `ldac_mode=01` puede haber un valor esperando). `ioN_v` sale
  solo en los canales con `dac`, y vale si `-v` es la referencia real.
- Las salidas digitales están en `gpio_output` de `SUMMARY regs`; el nivel de
  las entradas digitales no se lee en esta prueba.
- Las líneas `note:` no son fallas.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer la salida |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer la salida |
| `RESULT: FAIL (bad options)` | Revisar `OPC` contra esta guía (faltan `-b` o `-a`, `-a` distinto de `10`/`11`, `-v` fuera de 1 a 5,5). No probar otras opciones por cuenta propia |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Si hay líneas `WARNING: LIBRARY WRITE`, la librería escribió el chip: cada una dice qué registro, con qué valor y qué lee ahora, y **nadie lo restauró**. Parar, no correr ningún otro paso, avisar a la persona responsable de inmediato con esas líneas, no arrancar el firmware hasta que decida, y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=`, `read_only_writes=` o `library_unexpected_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-ENOENT`: no existe ese bus; `-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no AD5593R at 0x..)` con `state=absent` | No contestó nada (`errno=-EREMOTEIO(121)` en DesignWare, `-EIO(5)` en OpenCores). ¿Bus, dirección o selección equivocados? Parar e informar; no probar otras direcciones por cuenta propia |
| `state=not_ad5593r` | Contestó algo sin las marcas del AD5593R (las líneas `read` muestran los bytes). Puede ser otro chip; un AD5593R cuyo pin 0 o 7 no es DAC y no devuelve la marca (sin medir, M3); o un AD5593R con una secuencia del ADC corriendo (`REGISTROS.md`, p24). Parar e informar |
| `state=error` | Un error de bus que no es un NACK (por ejemplo `-ETIMEDOUT`). Parar e informar con la línea `init gives` |
| `... each reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? ¿Cambió la selección? Parar e informar |
| `get_dac ...` o `threads: ...` FAIL | Parar e informar con las líneas de tramas que se imprimen arriba |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** todas las líneas `SUMMARY` de cada chip: son la
configuración de cada canal tal como la dejó el firmware.

### 8.5 Paso 2: entradas analógicas (con acuerdo)

Correrlo solo si el paso 1 de ese chip dio `RESULT: PASS`, con la referencia
conocida (`-v`), con el chip seleccionado como en el paso 1, después de
haber averiguado cómo lee el firmware las entradas (8.2, punto 6) y con el
sí de la persona responsable.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`):

1. Si ningún canal tiene `adc`, nada: lo dice (`no channel is configured as
   ADC: nothing written`, `inputs=no_adc_channels`) y no es falla.
2. Lee `ADC_SEQ` y guarda su valor.
3. En cada canal que el chip tiene con `adc` (`ADC_CONFIG`, también
   `dac+adc`), `read_adc_code` (escribe `ADC_SEQ` = ese canal y lee una
   conversión) y `read_adc` (lee antes `GEN_CTRL_REG`). **No toca ningún
   canal que no esté configurado como entrada analógica.** Ante el primer
   `FAIL` no sigue con el canal siguiente.
4. Vuelve `ADC_SEQ` al valor guardado con `write_reg`, lo reescribe con
   `update_reg` (que lee y escribe lo mismo) y lo relee.
5. Una relectura del DAC 0 (`get_dac`, solo lectura), que tiene que dar lo
   mismo que en el paso 1: muestra que después de las conversiones el chip
   sigue contestando bien a las lecturas (el datasheet prohíbe leer un DAC
   durante una secuencia, p24, y no define cuándo termina una).

**Efecto en el chip**: solo `ADC_SEQ`, que elige qué convierte el ADC; no
cambia la función ni la salida de ningún pin. Si el firmware había dejado
una secuencia, vuelve a estar elegida, pero **empieza de nuevo por su primer
canal**. El puntero queda en la última lectura. Si el programa falla, el
control aborta o llega Ctrl-C, `SIGTERM`, `SIGHUP` o `SIGQUIT`, **igual
vuelve `ADC_SEQ` a su valor** (con transferencias propias, hasta tres
intentos); solo un `kill -9` o un corte en el medio lo dejarían con otra
secuencia.

```sh
./ad5593r_check$S OPC -i > ad_i_K.txt 2>&1; echo "exit=$?" >> ad_i_K.txt
tail -n 16 ad_i_K.txt
```

**Si está bien.** La segunda línea termina en
`level inputs (WRITES ADC_SEQ to convert, then its value back)`. Después de
lo del paso 1, por cada canal de entrada:

```
  ADC inputs (-i): the channels configured as ADC
    ADC_SEQ before: 0x0000; ADC channels 0x01
      0x10 WRITE 02 00 01, 0
      0x10 read 40 -> 05 55, 0
  read_adc_code: ADC_SEQ = the channel, pointer 0x40, mark 0 n   ok
      0x10 read 73 -> 00 00, 0
      0x10 WRITE 02 00 01, 0
      0x10 read 40 -> 05 55, 0
  read_adc: GEN_CTRL_REG, ADC_SEQ, pointer 0x40; x range x vref / 4096 ok
    I/O0: read_adc_code 0, 0x555; read_adc 0, 0.833130 V
      0x10 WRITE 02 00 00, 0
  write_reg ADC_SEQ, the saved value: one write 02 hi lo         ok
      0x10 read 72 -> 00 00, 0
      0x10 WRITE 02 00 00, 0
  update_reg ADC_SEQ, mask 0: reads 0x72, writes what it read    ok
  ADC_SEQ reads its value from before                            ok
  after the conversions, get_dac of channel 0 reads as before    ok
```

y `level=inputs inputs=tested ... seq_restored=yes library_unexpected_writes=0 failed=0`
en `SUMMARY addr=`, una línea más,

```
SUMMARY inputs seq_before=0x0000 seq_after=0x0000 io0_code=0x555 io0_v=0.833130 dac_readback_after=ok
```

con `seq_before` igual a `seq_after`, `RESULT: PASS (0 failed, level inputs)`
y `exit=0`. Las tensiones son datos de la placa.

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -i NOT run`, `inputs=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `ABORTED: ...`, `inputs=aborted` | **Grave**: salió una escritura o una lectura que el paso no permite. Ver `AFTER ABORT` (de quién es cada escritura), `seq_restored=` y las líneas `WARNING: LIBRARY WRITE` (qué escribió la librería y qué quedó, sin restaurar). Parar, avisar a la persona responsable y traer la salida |
| `WARNING: ADC_SEQ NOT restored (was 0x....)` o `seq_restored=NO` | Avisar a la persona responsable **antes de arrancar el firmware**, con el valor del aviso. No restaurarlo a mano |
| `read_adc_code ...` o `read_adc ...` FAIL con `-EBADMSG (74)` | La palabra leída traía otra marca de canal. Anotar las tramas; parar e informar |
| `after the conversions, get_dac of channel 0 reads as before` FAIL, `dac_readback_after=BAD` | Después de convertir, la relectura del DAC no da lo mismo: es justamente la duda del datasheet. Anotar las tramas; parar e informar |
| `RESULT: FAIL (interrupted ...)` | Llegó una señal; ver `seq_restored=`. Informar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.6 Paso 3: salidas analógicas con su mismo código (con acuerdo)

**Advertencia.** Es la primera vez que el código que escribe un DAC
(`set_dac`) corre sobre el chip. Con la librería bien, ninguna tensión
cambia. **Si la librería tuviera un defecto, la escritura equivocada llega
al chip antes de que el control la detecte**: con `LDAC_MODE` = `00` esa
salida se mueve hasta que el programa la vuelve (unos milisegundos). Pedir
el acuerdo diciendo esto y qué hay conectado a cada salida DAC.

Correrlo solo si el paso 1 de ese chip dio `RESULT: PASS`, con el chip
seleccionado como en el paso 1, con `-v` y con el sí de la persona
responsable, después de leer 8.7.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`),
en cada canal que el chip tiene con `dac` (`DAC_CONFIG`): lee el registro de
entrada con `get_dac`, escribe esa misma tensión con `set_dac` (que lee
`GEN_CTRL_REG` y escribe `0x1n` con el código), y relee con `get_dac`. El
control del programa deja salir solo la escritura del código que se leyó, en
ese canal. **No toca ningún canal que no sea DAC. Ante el primer `FAIL` no
escribe ningún canal más.**

**No escribe nada** (y lo dice) si `LDAC_MODE` no es `00` ni `01`
(`outputs=skipped_ldac_mode`), si `ALL_DAC` es 1 (`outputs=skipped_all_dac`:
la escritura iría a todos los DAC) o si ningún canal es DAC
(`outputs=no_dac_channels`). Esos casos no son fallas.

Si la escritura que sale no es la esperada, o llega una señal, el programa
vuelve cada registro de entrada de DAC que haya cambiado al código que tenía
en el paso 1, con transferencias propias, y lo relee.

```sh
./ad5593r_check$S OPC -o > ad_o_K.txt 2>&1; echo "exit=$?" >> ad_o_K.txt
tail -n 14 ad_o_K.txt
```

**Si está bien.** La segunda línea termina en
`level outputs_same (WRITES each DAC with the code it holds)`. Después de lo
del paso 1, por cada canal DAC:

```
  DAC outputs (-o): each DAC channel written with the code it holds
    I/O1: code 0x800, 1.250000 V; set_dac 1.250000 V
      0x10 read 73 -> 00 00, 0
      0x10 WRITE 11 08 00, 0
  set_dac: GEN_CTRL_REG, then one write 1n hi lo of the same code ok
  ... get_dac reads back the same code and volts                 ok
    I/O1: reads back 0x800, 1.250000 V
```

y `level=outputs_same ... outputs=tested ... dac_restored=yes library_unexpected_writes=0 failed=0`
en `SUMMARY addr=`, una línea más,

```
SUMMARY outputs ldac_mode=00 all_dac=0 dac_channels=0x02 rewritten=1
```

con `rewritten` igual a la cantidad de canales DAC,
`RESULT: PASS (0 failed, level outputs_same)` y `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -o NOT run`, `outputs=not_run` | No se escribió nada. Parar e informar |
| `ABORTED: write not allowed ...`, `outputs=aborted` | **Grave**: la librería escribió otro código, otro canal u otro registro. Las líneas `WARNING: LIBRARY WRITE` dicen qué registro, con qué valor y qué lee ahora; un DAC lo vuelve el programa (`DAC n written back`), **cualquier otro registro queda como lo dejó la librería**. Parar, avisar a la persona responsable de inmediato con esas líneas, y no arrancar el firmware hasta que decida |
| `set_dac: ... same code` FAIL sin aborto (por ejemplo `-ERANGE`) | La librería no escribió (o el control lo habría abortado) y el programa no siguió con otro canal. Parar e informar |
| `WARNING: a DAC input register NOT restored` o `dac_restored=NO` | **Avisar de inmediato** a la persona responsable, con las líneas `DAC n written back`. No restaurarlo a mano |
| `... get_dac reads back the same code and volts` FAIL | Igual que el anterior |
| `outputs=skipped_ldac_mode`, `skipped_all_dac` o `no_dac_channels` | No se escribió nada. Anotar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.7 Qué puede pasar al reescribir el mismo código

Según la tabla (secciones 6 y 7.2 de `REGISTROS.md`) y el datasheet (p24,
p37), una escritura de DAC va al **registro de entrada**, y lo que pase con
la salida depende de `LDAC_MODE`:

- **`01`**: el valor queda en el registro de entrada y la salida no cambia.
  Escribir el mismo código deja todo igual.
- **`00`** (el de arranque): el registro de entrada se copia ya al registro
  del DAC y la salida toma ese código. Si los dos registros tenían lo mismo,
  la salida no se mueve. Pero **pueden no tenerlo**: si alguien escribió con
  `01` y después pasó a `00` sin un `10`, el datasheet no dice si ese cambio
  copió lo pendiente (D23, M11). En ese caso el registro de entrada (que es
  lo único que se puede leer) tiene un valor que la salida todavía no
  tiene, y **esta escritura lo aplicaría: la salida cambiaría** al valor que
  muestra `dac_input`. Por eso, si el firmware usa `LDAC_MODE` = `01` en
  algún momento (8.2, punto 7), este paso no se corre en un chip con
  `ldac_mode=00` sin hablarlo con la persona responsable.
- **`10`** vuelve solo a `01` después de copiar: no debería leerse nunca. Si
  se lee, o se lee `11` (sin definir), el programa no escribe.
- Con `ALL_DAC` = 1 la escritura iría a todos los DAC: el programa no
  escribe.
- Un DAC apagado (`dac_powered_down`) sigue en alta impedancia; al volver,
  toma «su valor anterior» (p26), que es el mismo.

### 8.8 Qué traer

| Archivo | Paso |
|---|---|
| `ad_md5.txt` | Verificación |
| `ad_1_K.txt` | 1, uno por chip |
| `ad_i_K.txt` | 2, si se corrió |
| `ad_o_K.txt` | 3, si se corrió |
| Las salidas de `mmio_check` de la selección | 0, si se usó |

```sh
cd /tmp
dmesg > ad_dmesg.txt 2>&1
tar -cf ad_resultados.tar ad_md5.txt ad_1_*.txt ad_i_*.txt ad_o_*.txt ad_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso y de cada chip; las líneas `FAIL` y `WARNING`
completas; qué pasos no se corrieron y por qué. En `CHIP EN ESTA PLACA`, sin
copiar código: el bus; cuántos AD5593R; cómo se selecciona cada uno (qué
maneja `A0`, qué valor y qué dirección queda para el elegido); la referencia
y su valor; cómo lee el firmware las entradas analógicas; y cómo configura
el firmware cada canal de cada chip (función, rango, qué hay conectado),
para compararlo con las líneas `SUMMARY channels` y `SUMMARY config`.

Lo que el proyecto necesita (`REGISTROS.md`, sección 10.4): los registros
de cada chip (M1: `SUMMARY regs`, `config`, `channels`), la relectura de los
DAC (M3: que `init` pase aunque el pin 0 o el 7 no sea DAC), y con `-i` las
conversiones y la relectura posterior (M5).

### 8.9 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | 8.2 | Selección, referencia y lectura de entradas averiguadas en el firmware | — | Un solo chip contestando; si no, no se sigue |
| ☐ | Copia | `md5sum ad5593r_check ad5593r_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 0 | Selección del chip `K` | Con acuerdo, si escribe la FPGA | El valor del firmware para ese chip |
| ☐ | 1 | `./ad5593r_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./ad5593r_check$S OPC -i` | Con acuerdo | `inputs=tested seq_restored=yes`, `dac_readback_after=ok`, `RESULT: PASS (... level inputs)` |
| ☐ | 3 | `./ad5593r_check$S OPC -o` | Con acuerdo, advertencia | `outputs=tested dac_restored=yes` (o un `skipped_...`), `RESULT: PASS (... level outputs_same)` |

(Se repiten 0 a 3 por cada chip.)

### 8.10 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. **Obligatoria** |
| `-a XX` | Dirección del chip seleccionado, en hex: `10` u `11`. **Obligatoria**: sale del firmware, y la otra no se toca nunca |
| `-v V` | Tensión de la referencia, en voltios, de 1 a 5,5. Por defecto 2,5 (y la línea `options:` dice `(default)`); obligatoria con `-i` y `-o` |
| `-i` | Convierte las entradas analógicas; escribe `ADC_SEQ` y lo vuelve a su valor |
| `-o` | Reescribe cada DAC con su propio código |

`-i` y `-o` no se combinan: un nivel por corrida. Opciones mal escritas dan
`RESULT: FAIL (bad options)` y el uso.

## 9. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/ad5593r    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/ad5593r     # .a y programa de placa
```

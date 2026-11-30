# `ad5593r`: AD5593R

Driver del AD5593R: ocho pines (`I/O0` a `I/O7`) configurables cada uno como
entrada analógica (ADC), salida analógica (DAC), pin digital, tres estados o
pull-down, más un sensor de temperatura, por I2C. El chip está en `0x10` o en
`0x11`, según el nivel de su pin `A0`. **Un pin configurado como salida
maneja una línea real de la placa: una escritura equivocada puede dañar lo
que tenga conectado.**

- Versión: `0.2.1` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libad5593r.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada registro, bit, formato, efecto y secuencia:
  [`REGISTROS.md`](REGISTROS.md). Este documento no la repite.
- Nada de esta versión corrió todavía contra el chip; el paso 5 de la
  guía (`-g`) sí corrió en un chip (8.9).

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
  analógicas, la temperatura, el nivel de las entradas digitales y la
  función de un pin no son un registro direccionable solo
  (`REGISTROS.md`, sección 9) y viven en la capa funcional.
- La instancia tiene solo `magic`, `bus` y `addr`.
- **Los 14 registros de control, de 16 bits, sin páginas**: `page` vale
  siempre 0 y `pages` es 0 en todos. `size` es 2, `unit` es `""` y `raw` es
  el valor como lo escribe el datasheet, `MSB << 8 | LSB`.
- `code` es el nibble del registro: `write_reg` usa el puntero de
  configuración (`code`) y `read_reg` el de relectura (`0x70 | code`). El
  descriptor no necesita saberlo.
- Flags comunes, con sus valores (`test/contract.c` los comprueba). Este
  chip usa `R`, `W`, `FMT_RAW`, `LIVE`, `EFFECT`, `DANGER` y `CLEARS`; los demás están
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
| `SW_RESET` | `0xF` | `W EFFECT DANGER CLEARS` | Reset: todos los registros a su valor de arranque, todos los pines a pull-down. Solo escritura |

`EFFECT` va en los registros que cambian una salida o la función de un pin.
`DANGER` (una herramienta lo escribe solo con confirmación explícita) va en
los que reconfiguran el chip: la función de los pines, `GEN_CTRL_REG`,
`PD_REF_CTRL` y el reset. Los datos de las salidas (`GPIO_OUTPUT`,
`LDAC_MODE`) llevan solo `EFFECT`. `CLEARS` va solo en el reset, que
devuelve todos los registros a su valor de arranque (como `REG_RESET` en
`sx1509b`). La regla, escrita sobre las secciones 4 y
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

/* AD5593R_FUNC_PULLDOWN, _ADC, _DAC, _DAC_ADC, _INPUT, _OUTPUT, _OPEN_DRAIN,
 * _TRISTATE, _OUTPUT_INPUT, _OPEN_DRAIN_INPUT; _OTHER solo al leer */
int ad5593r_get_function(struct ad5593r *dev, unsigned channel, unsigned *function);
int ad5593r_set_function(struct ad5593r *dev, unsigned channel, unsigned function);

int ad5593r_read_adc_code(struct ad5593r *dev, unsigned channel, unsigned *code);
int ad5593r_read_adc(struct ad5593r *dev, unsigned channel, float vref, float *volts);
int ad5593r_read_temperature(struct ad5593r *dev, float vref, float *celsius);
int ad5593r_set_dac(struct ad5593r *dev, unsigned channel, float vref, float volts);
int ad5593r_get_dac(struct ad5593r *dev, unsigned channel, float vref, float *volts);

int ad5593r_read_lines(struct ad5593r *dev, unsigned *levels);
int ad5593r_set_lines(struct ad5593r *dev, unsigned levels);
```

Ejemplo: un pin como salida analógica en 1,2 V y otro como entrada
analógica, con la referencia interna ya encendida.

```c
struct ad5593r dev;
float v;
int r;

r = ad5593r_init(&dev, bus, 0x10);                 /* solo lee; identificación débil */
if (!r)
	r = ad5593r_set_dac(&dev, 1, 2.5f, 1.2f);  /* primero el código... */
if (!r)
	r = ad5593r_set_function(&dev, 1, AD5593R_FUNC_DAC);  /* ...después el pin maneja */
if (!r)
	r = ad5593r_set_function(&dev, 3, AD5593R_FUNC_ADC);
if (!r)
	r = ad5593r_read_adc(&dev, 3, 2.5f, &v);   /* escribe ADC_SEQ = canal 3 */
```

Un uso dentro de una aplicación (identifica el chip, muestra la función de
cada pin y lee las entradas analógicas, lo que escribe `ADC_SEQ`) está en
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

1. La dirección tiene que ser `0x10` o `0x11`, las únicas del chip (el pin
   `A0` elige una u otra, p20); si no, `-ENODEV` sin tocar el bus (`-EINVAL`
   si pasa de `0x7F`).
2. La relectura de los registros de entrada de los DAC 0 y 7 (punteros
   `0x50` y `0x57`) tiene que traer la marca del datasheet: b15 = 1 y
   b[14:12] = el canal. Son dos canales con marcas distintas.

Son dos lecturas de puntero + dos bytes. Nunca lee el ADC (`0x40`: arranca
una conversión) ni punteros de escritura. Si una marca no coincide,
`-ENODEV`; un error del bus llega sin cambios; la instancia cambia solo si
todo salió bien. No guarda nada más.

**La identificación es débil.** El chip no tiene registro de identidad:
otro chip que conteste esos patrones pasa, y dos AD5593R en la misma
dirección contestan juntos sin que ninguna lectura lo note (la marca
sobrevive al AND cableado). Y puede dar `-ENODEV` con un AD5593R de verdad:
si la relectura de un pin que no es DAC no trajera la marca (está sin
medir, M3), o si se lee el DAC mientras corre una secuencia del ADC (el
datasheet lo prohíbe, p24, sin decir qué devuelve).

## 5. Capa funcional

Una función por cosa que hace el chip según el datasheet (`REGISTROS.md`,
sección 8). Todas con el bus tomado durante toda la secuencia.

| Función | Transacciones (en una toma del bus) | Efecto en el chip |
|---|---|---|
| `get_function(dev, ch, &f)` | Siete `R(0x7r)`: los registros de función | Ninguno |
| `set_function(dev, ch, f)` | Las siete lecturas; `W` de los registros de la función nueva; `W` de los viejos que tenían el bit | **Cambia la función del pin**: puede empezar a manejar la línea |
| `read_adc_code(dev, ch, &code)` | `W(0x02, 1 << ch)`, `R(0x40)` | **Escribe `ADC_SEQ`**: queda con el canal leído |
| `read_adc(dev, ch, vref, &volts)` | `R(0x73)`, `W(0x02, 1 << ch)`, `R(0x40)` | Ídem |
| `read_temperature(dev, vref, &celsius)` | `R(0x73)`, `W(0x02, 0x0100)`, `R(0x40)` | **Escribe `ADC_SEQ`**: queda con `TEMP` |
| `get_dac(dev, ch, vref, &volts)` | `R(0x73)`, `R(0x5ch)` | Ninguno |
| `set_dac(dev, ch, vref, volts)` | `R(0x73)`, `W(0x1ch, código)` | **Cambia una salida DAC** (según `LDAC_MODE` y `ALL_DAC`) |
| `read_lines(dev, &levels)` | `R(0x60)` | Ninguno |
| `set_lines(dev, levels)` | `W(0x09, levels)` | **Cambia las salidas digitales** |

(`R(p)` = puntero `p` y dos bytes; `W(p, v)` = puntero y los dos bytes de
`v`.)

### La función de un pin

| Constante | Registros con el bit del pin | Qué es |
|---|---|---|
| `AD5593R_FUNC_PULLDOWN` | `PULLDWN_CONFIG` | 85 kΩ a GND; el estado de arranque |
| `AD5593R_FUNC_ADC` | `ADC_CONFIG` | Entrada analógica |
| `AD5593R_FUNC_DAC` | `DAC_CONFIG` | Salida analógica |
| `AD5593R_FUNC_DAC_ADC` | `ADC_CONFIG`, `DAC_CONFIG` | Salida analógica que el ADC puede medir (p23) |
| `AD5593R_FUNC_INPUT` | `GPIO_INPUT` | Entrada digital |
| `AD5593R_FUNC_OUTPUT` | `GPIO_CONFIG` | Salida digital push-pull |
| `AD5593R_FUNC_OPEN_DRAIN` | `GPIO_CONFIG`, `GPIO_OPENDRAIN_CONFIG` | Salida digital de drenador abierto |
| `AD5593R_FUNC_TRISTATE` | `IO_TS_CONFIG` | Tres estados |
| `AD5593R_FUNC_OUTPUT_INPUT` | `GPIO_CONFIG`, `GPIO_INPUT` | Salida push-pull cuyo nivel lee `read_lines` (p23) |
| `AD5593R_FUNC_OPEN_DRAIN_INPUT` | `GPIO_CONFIG`, `GPIO_OPENDRAIN_CONFIG`, `GPIO_INPUT` | Ídem, de drenador abierto |
| `AD5593R_FUNC_OTHER` | Ninguna de las anteriores | Solo lo da `get_function` |

- **`get_function`** lee los siete registros de función y da la constante
  cuyo conjunto es exactamente el de los bits del pin. Da `OTHER` (no un
  error) si no hay ninguno: un pin sin ningún bit (qué hace no está
  especificado, D22), o con bits de varias funciones que no son una de las
  dos combinaciones del datasheet (puestos por la capa de registros, o un
  pull-down que no se borró al configurar el pin). En ese caso el pin tiene la
  última función que se escribió (p23) y los registros no dicen cuál fue: la
  aplicación que necesite el detalle los lee con `read_reg`.
- **`set_function`** lee los siete registros (cada uno tiene un bit por pin:
  para cambiar uno sin tocar los otros hay que leer, modificar y escribir),
  escribe el bit en los registros de la función nueva y después lo borra en
  los que lo tenían. Los otros pines conservan sus bits. No comprueba nada
  más: ni `IO_LOCK`, ni qué hay conectado, ni qué va a manejar el pin.
- **Orden de escritura** (`REGISTROS.md`, sección 8): la función nueva antes
  que el borrado, porque la última escritura le da la función al pin (p23) y
  al revés pasaría por «ningún bit», que no está especificado. Dentro de la
  función nueva: `GPIO_INPUT`, `ADC_CONFIG`, `DAC_CONFIG`,
  `GPIO_OPENDRAIN_CONFIG`, `GPIO_CONFIG`; así la función principal de las
  dos combinaciones (el DAC, la salida) es la última escrita. En el
  borrado, `GPIO_CONFIG` antes que `GPIO_OPENDRAIN_CONFIG`. Así, al entrar
  a drenador abierto o salir de él hacia algo que no es salida digital,
  ningún paso intermedio deja `GPIO_CONFIG` sin `GPIO_OPENDRAIN_CONFIG` en
  los registros. p41 pide el pin ya salida, pero un AD5593R real releyó el
  bit escrito antes (un chip, un pin; `REGISTROS.md`, D24; 8.9). Que el pin
  no maneje push-pull depende de que el chip aplique ese bit al pasar a
  salida: sin medir (M12). Si no lo aplicara, el pin quedaría push-pull
  desde la escritura de `GPIO_CONFIG`.

Riesgos de `set_function`, también en el header:

- **Un DAC maneja en el acto el código de su registro**: escribirlo antes con
  `set_dac`. Si el chip guarda un código escrito a un pin que todavía no es
  DAC: no especificado (D15).
- **Una salida digital maneja en el acto su bit de `GPIO_OUTPUT`**. Si el chip
  guarda ese bit mientras el pin no es salida: no especificado (D14).
- **Que un pin arranque en drenador abierto** al pasar a salida, con el bit
  de `GPIO_OPENDRAIN_CONFIG` escrito antes: sin medir (`REGISTROS.md`,
  M12). Ese chip guardó el bit (un chip, un pin; 8.9); si no lo aplicara,
  el pin sería push-pull y, con su bit de `GPIO_OUTPUT` en 1, manejaría un
  1 activo.
- **El bit de drenador abierto en un pin que no es salida**: al entrar a
  `OPEN_DRAIN` u `OPEN_DRAIN_INPUT`, la librería lo escribe mientras el pin
  todavía es DAC, ADC, entrada, pull-down o tres estados; al salir de
  drenador abierto hacia otra función, queda puesto hasta la última
  escritura (eso ya pasaba antes de la `0.2.1`). El datasheet no dice qué
  efecto tiene ese bit en un pin que no es salida (p41); lo medido es que se
  relee, no que no tenga efecto.
- Con `IO_LOCK` = 1 el chip ignora las escrituras sin dar error;
  `get_function` muestra que no cambió.
- Cada registro que escribe vuelve con los bits de los otros pines como se
  leyeron, así que también reescribe el bit de otros pines. Un pin con dos
  funciones (`DAC_ADC`, `OUTPUT_INPUT`, `OPEN_DRAIN_INPUT`) puede quedar con
  su última escritura en el registro de la función secundaria: por ejemplo,
  `set_function(0, DAC_ADC)` escribe `ADC_CONFIG` y después `DAC_CONFIG`, y
  un `set_function(1, ADC)` posterior reescribe `ADC_CONFIG` con el bit del
  pin 0. El datasheet no dice si eso cambia cuál de las dos funciones manda
  (D16); sin medir. Lo mismo vale para un pin con bits de varias funciones
  puestos por la capa de registros.

### Analógico y temperatura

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
  al par): menos de medio paso fuera de un extremo da ese extremo; medio
  paso exacto es un empate, que debajo de 0 da 0 y encima de 4095 da 4096,
  o sea `-ERANGE` (el fondo de escala, `rango × vref`, también). Más allá,
  `-ERANGE`. Un `-ERANGE` sale después de leer el rango, sin escribir nada.
- Temperatura: las dos fórmulas de p19, la de ganancia 1 y la de ganancia 2
  del ADC, según `ADC_RANGE`. Exactitud típica de ±3 °C (p5).
- **Marca**: cada palabra leída trae su origen en b[15:12] (ADC canal n:
  `0n`; DAC n: `1n`; temperatura: `1000`, la misma que el DAC 0, que el
  puntero distingue). Si no es la pedida, la función da `-EBADMSG` y no
  cambia sus salidas: es un error de la lectura, no un dato.
- **Tiempos.** El chip arranca la conversión en el ACK de la dirección de
  lectura (p18, p25). A 400 kHz o menos, entre el final de la escritura de
  `ADC_SEQ` y ese ACK pasan al menos 26 ciclos de SCL (65 µs), más que los
  500 ns de seguimiento de un canal; y el primer bit de dato (b11) sale en el
  quinto ciclo después del ACK (al menos 10 µs), más que los 2 µs de
  conversión de un canal. La librería no espera nada. **La temperatura sin
  el buffer del ADC** lleva 20 µs (p19): si se cuentan desde el ACK, son más
  que esos 10 µs a 400 kHz. Está sin medir (D6, D21, M5); con el buffer
  son 5 µs.

Riesgos, también en el header:

- `read_adc`, `read_adc_code` y `read_temperature` **pisan `ADC_SEQ`**: una
  secuencia que hubiera dejado otro programa se pierde (y restaurarla no
  devuelve la posición dentro de la secuencia). No miran si el pin es
  entrada analógica. Dejan `ADC_SEQ` con ese canal (o con `TEMP`), y el
  datasheet relee un DAC solo sin una secuencia en curso (p24): qué dan
  `get_dac` o `init` en ese estado está sin medir (D20; el paso 3 de la
  prueba en la placa lo mide).
- `set_dac` no mira si el pin es DAC; con `ALL_DAC` = 1 la escritura va a
  **todos** los DAC; con `LDAC_MODE` = `01` la salida no cambia hasta que se
  escriba `10`. Con `volts` NaN da `-EINVAL` sin tocar el bus.
- `get_dac` devuelve el registro de entrada: lo último escrito, que no es la
  salida mientras un valor espera el `LDAC`.

### Pines digitales

- `read_lines` da el LSB de la lectura con el puntero `0x60`: el pin n en el
  bit n. Solo valen los bits de los pines `INPUT`, `OUTPUT_INPUT` y
  `OPEN_DRAIN_INPUT` (en estos dos, el nivel real de la salida); qué traen
  los demás bits y el MSB no está especificado (D19, M4).
- `set_lines` escribe `GPIO_OUTPUT` entero **sin leer antes**, como
  `sx1509b_set_lines`: cada salida toma su bit, así que la aplicación arma
  el valor entero. El chip ignora los bits de los pines que no son salida
  (p26). Con drenador abierto, un 1 suelta la línea y un 0 la maneja en bajo.
  `levels` mayor que `0xFF` da `-ERANGE` sin tocar el bus.

**`set_function` y `set_lines` no se probaron en hardware.** En el PC se
prueban sus argumentos y la tabla de registros de cada función; el programa
de placa no cambia la función de ningún pin ni el valor de ninguna salida
(sección 8). Se prueban en una placa cuando se sepa qué hay conectado a un
pin que se pueda reconfigurar (`REGISTROS.md`, M12).

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic`, `NULL`; canal 8 o mayor; `vref` fuera de 1 a 5,5 V, infinito o NaN; `volts` NaN en `set_dac`; `set_function` con `OTHER` o un valor que no es una función |
| `-ERANGE` | `set_lines` con `levels` mayor que `0xFF` |

## 6. Qué se hace por registros

Lo que el chip tiene y la capa funcional no cubre se alcanza con
`read_reg`/`write_reg`/`update_reg`. Ninguna función de la sección 5 lo
necesita para funcionar: los rangos se leen, no se escriben, y la referencia
es un parámetro.

| Qué | Registro | Nota |
|---|---|---|
| Referencia interna | `PD_REF_CTRL` b9 (`EN_REF`) | Apagada en el reset. **Encendida maneja el pin `VREF`**: con una referencia externa conectada, pelean |
| Rango del ADC y de los DAC | `GEN_CTRL_REG` b5 y b4 | Comunes a todos los pines. Cambiar el de los DAC **duplica o divide por dos todas las salidas DAC** |
| `LDAC` (actualización simultánea de los DAC) | `LDAC_MODE` | `01`: `set_dac` queda en el registro de entrada; `10`: todas las salidas cambian a la vez y el modo vuelve solo a `01` |
| Escritura a todos los DAC | `GEN_CTRL_REG` b6 (`ALL_DAC`) | Con 1, cada `set_dac` va a todos los pines DAC |
| Apagado | `PD_REF_CTRL` b7–b0 (por DAC), b10 (`PD_ALL`) | Un DAC apagado queda en alta impedancia y al volver toma su valor anterior |
| Buffer y precarga del ADC | `GEN_CTRL_REG` b8, b9 | El buffer acorta la conversión de temperatura (5 µs contra 20 µs) |
| Bloqueo de la configuración | `GEN_CTRL_REG` b7 (`IO_LOCK`) | Las escrituras de función se ignoran sin error |
| Secuencias de varios canales, repetición | `ADC_SEQ` (`REP`, b9) | Las funciones convierten un canal por vez |
| Reset | `SW_RESET` = `0x0DAC` | Termina con el error de NACK aunque funcione; 250 µs sin SCL (sección 1) |

**Varios AD5593R en un bus.** El datasheet lo prevé: como `A0` se puede
cambiar en marcha, una placa puede tener varios chips y dejar a uno solo en
la dirección que se usa (p20). Seleccionarlo es de la aplicación, bajo
`i2c_lock`: toma el bus, fija los `A0`, llama a la librería (que trabaja con
el bus ya tomado, porque el mutex de `i2c` es recursivo) y suelta el bus.
Dos chips con el mismo `A0` contestan juntos: una escritura llega a los dos y
una lectura da el AND de los dos.

## 7. Pruebas de PC

`test/test_ad5593r.c`, sin framework y sin bus. `build.sh` la corre en
x86_64 con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. La
instancia «inicializada» sin chip, las conversiones, el armado de las
palabras y la tabla de funciones salen del header privado (`src/private.h`):
no se expone nada nuevo en el header público. Un `alarm()` de 60 s corta la
prueba si una llamada se cuelga en el bus falso.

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
  a 0,4 y 0,6 de paso, el empate al par, medio paso exacto fuera de cada
  extremo (0 abajo, `-ERANGE` arriba), el
  fondo de escala, infinitos y NaN (`-ERANGE` en la conversión; `set_dac`
  rechaza NaN antes, con `-EINVAL`), qué bits de `GEN_CTRL_REG` eligen cada
  rango, y los límites de `vref`.
- Temperatura: los ejemplos de `REGISTROS.md` (código 819 es 25 °C, 645 y
  1035 los extremos con ganancia 1; 409 y 410 con ganancia 2), y los 4096
  códigos de los dos rangos con las ocho referencias contra las dos fórmulas
  de p19 escritas tal como están en el datasheet.
- Funciones de un pin: los siete registros de función, los registros de cada
  constante contra una tabla escrita desde la sección 6 de `REGISTROS.md`,
  el orden de escritura (entrada antes que salida, ADC antes que DAC,
  drenador abierto antes que `GPIO_CONFIG` al ponerlos y después al
  borrarlos, y que ningún cambio entre funciones que no son push-pull pase
  por una salida push-pull), y los 128 patrones de bits: 10
  son una función y vuelven a ella, el resto es `OTHER`.
- Lo que escribe `set_function`, con la función pura de `src/private.h` que
  usa la librería: de los registros leídos, el canal y la función nueva, qué
  escrituras salen y en qué orden. Vectores: un pin que cambia de función y
  borra sus bits viejos, un pin al que ya tiene, y los dos casos en que
  configurar otro pin reescribe el bit de un pin `DAC_ADC` u
  `OUTPUT_INPUT`.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Los errores de argumentos de las secciones 3 y 5 (canal
  8 o mayor, función `OTHER` o desconocida, `set_lines` mayor que `0xFF`,
  referencias inválidas, salidas `NULL`), con las salidas sin cambio, e
  `init` con direcciones inválidas sin tocar el bus ni la instancia.

## 8. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

### 8.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `ad5593r_check OPC` | **Solo lee**: los registros de control, la función de cada pin (`get_function`) y los registros de entrada de los DAC. Lo único que escribe son bytes de puntero | **Solo lectura** |
| 2 | `ad5593r_check OPC -l` | Además lee el nivel de los pines configurados como entrada digital (puntero `0x60`) | **Solo lectura** |
| 3 | `ad5593r_check OPC -v V -i` | Además convierte los pines configurados como entrada analógica y el sensor de temperatura: **escribe `ADC_SEQ`**, y lo vuelve a su valor | **Con acuerdo** |
| 4 | `ad5593r_check OPC -v V -o` | Además escribe cada salida analógica **con el código que ya tiene** | **Con acuerdo**, con advertencia (8.7) |
| 5 | `ad5593r_check OPC -g P` | Además, en el pin `P`, que no es salida digital, **escribe su bit de `GPIO_OPENDRAIN_CONFIG`** en 1, lo relee y lo vuelve a su valor: una medición | **Con acuerdo**, el de más riesgo (8.9) |

**Ningún paso cambia la función de un pin ni el valor de una salida
digital** (`set_function` y `set_lines` se prueban solo en el PC, sección
5), ni un rango, la referencia, el modo de carga (`LDAC_MODE`) o el bloqueo,
ni resetea el chip. El paso 5 escribe un registro de función, pero solo el
bit de drenador abierto de un pin que no es salida digital; el datasheet no
dice qué efecto tiene ese bit en un pin así (8.9). Los pasos 2 a 5 hacen
primero todo lo del paso 1 y
**solo siguen si eso no tuvo ningún `FAIL`**; y se detienen en su primer
`FAIL`, sin pasar al pin siguiente. "Con acuerdo" quiere decir el sí de la
persona responsable de la placa, para ese comando y esa vez
(`docs/LAB.md`, regla 2).

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción de la librería pasa por un control propio del programa, que no
depende de la librería que se prueba. Lecturas: solo de puntero y dos bytes,
en la dirección de `-a`, de un registro de control (`0x70`, `0x72` a
`0x7D`) o de un registro de entrada de DAC (`0x50` a `0x57`); la lectura de
los pines digitales (`0x60`) solo en el paso 2; el ADC (`0x40`) solo en el
paso 3. Escrituras: ninguna en los pasos 1 y 2; en el 3, solo `ADC_SEQ` con
el canal de la conversión en curso, con `TEMP` o con el valor que tenía; en
el 4, solo el DAC del pin en curso con el código que tenía; en el 5, solo
`GPIO_OPENDRAIN_CONFIG`, con el bit del pin elegido en 1 o con el valor que
tenía. Ante la primera transacción fuera de eso:

- **no llama más a la librería**, y vuelve `ADC_SEQ` (paso 3), los
  registros de los DAC (paso 4) o `GPIO_OPENDRAIN_CONFIG` (paso 5) a su
  valor, con transferencias propias, si cambiaron;
- lista cada escritura que salió después del aborto, diciendo de quién es:
  `AFTER ABORT: ... (the program: restore)` o
  `(the LIBRARY: not expected)`;
- por **cada escritura de la librería que no correspondía** (la que causó el
  aborto y las que siguieron) imprime
  `WARNING: LIBRARY WRITE not expected: ...` con el registro, el valor
  escrito y lo que ese registro lee al final, y una línea
  `SUMMARY library_write register=... value=... now=...`; el total va en
  `library_unexpected_writes=` de `SUMMARY addr=`. **Lo que esas escrituras
  dejaron no lo restaura nadie** (salvo un DAC en el paso 4 o
  `GPIO_OPENDRAIN_CONFIG` en el paso 5);
- termina con `ABORTED: ...` y `RESULT: FAIL (aborted: ...)`.

La transacción que lo dispara ya llegó al chip: el control la detecta, no la
puede impedir. Y si fallan las pruebas sin bus (tabla, palabras,
conversiones, funciones, argumentos), **no abre el bus**.

### 8.2 Antes de empezar: qué averiguar en el firmware

Este chip maneja líneas de la placa, y la librería no sabe cuáles. Antes de
correr nada, buscar en el código del firmware (y en sus headers de
hardware), como pide `docs/LAB.md`, sin copiar código al informe:

1. **Qué placas** de las disponibles en el laboratorio tienen AD5593R.
2. Para cada una, **en qué bus** (`-b`) y **en qué dirección** (`-a`): `10`
   si el pin `A0` del chip está en 0, `11` si está en 1.
3. **Cómo configura el firmware cada pin**: qué función le da (entrada o
   salida analógica, entrada o salida digital, drenador abierto, tres
   estados, pull-down) y qué hay conectado; qué rangos (`GEN_CTRL_REG` b4 y
   b5).
4. **Qué referencia usa y de cuánto**: la interna (`PD_REF_CTRL` b9 en 1,
   2,5 V) o una externa en el pin `VREF`, con su tensión (`-v`).
5. **Qué usa el firmware del chip**: si lee entradas digitales (paso 2), si
   lee entradas analógicas o la temperatura y cómo (paso 3), si escribe
   salidas analógicas, y si usa la carga diferida de los DAC (`LDAC_MODE` en
   `01` o `10`) o `ALL_DAC` (paso 4).
6. **Cómo lee las entradas analógicas.** La librería escribe `ADC_SEQ` con un
   solo canal (o con `TEMP`) y lee una conversión con el puntero `0x40`. Si
   el firmware lo hace de otra forma (por ejemplo deja una secuencia de
   varios canales, con o sin repetición, y lee sin reescribir `ADC_SEQ`, o con
   lecturas sueltas sin puntero), **se informa y se le pregunta a la persona
   responsable antes de correr el paso 3**: el paso 3 cambia `ADC_SEQ` y el
   puntero del chip, y aunque vuelve `ADC_SEQ` a su valor, la secuencia
   empieza de nuevo por su primer canal.

Con eso se decide:

- **Solo se prueba lo que esa placa usa.** El paso 1 se corre siempre. El 2,
  si el firmware usa entradas digitales; el 3, si usa entradas analógicas o
  la temperatura; el 4, si usa salidas analógicas. Lo que la placa no usa
  queda sin probar, y se anota así en el informe. El 5 no depende de lo que
  use la placa: es una medición del chip, y se corre solo si la persona
  responsable lo acuerda y elige el pin (8.9).
- **Si la configuración del chip no se puede determinar desde el firmware,
  se corre solo el paso 1** (tampoco el 5). El propio paso 1 muestra la configuración que
  encontró, que es un dato para traer.
- Si no se sabe qué referencia usa, no se corren los pasos 3 y 4 (las
  tensiones del paso 1 se muestran con 2,5 V y no valen).

Además:

1. Tiene que haber pasado antes, en esta placa, `toolchain_check` (dice si se
   usan los binarios dinámicos o los estáticos): ver
   [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md), paso 1. **No
   hace falta correr `i2c_check` en el bus del AD5593R**, y no conviene: su
   escaneo hace una lectura suelta en `0x10` y `0x11`, que el chip
   interpreta según el último puntero.
2. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4), durante toda la prueba: el firmware
   podría escribir el chip en el medio.
3. **Si la placa tiene varios AD5593R que comparten dirección**, cada uno se
   prueba solo: antes de correr el programa hay que dejar a uno solo
   respondiendo en la dirección de `-a`, con lo que use el firmware para eso
   (el pin `A0` de cada chip). Eso es "con acuerdo" y se pide aparte, diciendo
   qué se va a escribir y qué otra cosa maneja eso mismo; el programa no
   selecciona nada y no puede saber qué chip contesta. Si no se puede
   determinar con certeza cómo dejar uno solo, no se corre ningún paso.

En los comandos de abajo, `OPC` son las opciones de la placa: `-b N` y, si el
chip está en `0x11`, `-a 11` (por defecto `10`); por ejemplo `-b 1` o
`-b 1 -a 11`. `-v` es la referencia en voltios, de 1 a 5,5, obligatoria en
los pasos 3 y 4. `P` es el pin del paso 5, de 0 a 7, que elige la persona
responsable. `K` es un nombre corto para los archivos (el chip, si hay más de
uno).

### 8.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `ad5593r_check` (dinámico) y
`ad5593r_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el
commit del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el
commit en su primera línea (`ad5593r_check 0.2.1+<commit> ...`), y tiene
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

### 8.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla,
palabras, conversiones, funciones, chequeos de argumentos contra una
instancia cuyo bus no es un adaptador real). Después, en la dirección de
`-a`, **solo lecturas** de puntero y dos bytes:

- `ad5593r_init`, con el tap mirando: `0x50` y `0x57` (la relectura de los
  DAC 0 y 7), nada más;
- los 13 registros de control legibles con `read_reg`, dos veces cada uno, y
  la configuración decodificada: los rangos, la referencia interna, el
  apagado de los DAC, el bloqueo, `ALL_DAC`, `LDAC_MODE` y la secuencia del
  ADC;
- `get_function` de los ocho pines (siete registros cada uno);
- `get_dac` de los ocho canales (`0x73` y `0x5n`): el registro de entrada de
  cada DAC, en voltios en los pines `dac` y `dac_adc`;
- una prueba de hilos: cuatro hilos sobre la misma instancia, 100 `get_dac`
  cada uno.

Según `REGISTROS.md` (sección 7.4), estas lecturas no tienen efecto en el
chip salvo **dejar el puntero** en el último valor leído. Ninguna arranca una
conversión.

```sh
./ad5593r_check$S OPC > ad_1_K.txt 2>&1; echo "exit=$?" >> ad_1_K.txt
tail -n 16 ad_1_K.txt
```

**Si está bien.** La primera línea es
`ad5593r_check 0.2.1+<hash> (i2c 0.1.0+<hash>)` y la segunda
`options: bus N, address 0x10 (default), vref 2.5000 V (default), level read_only (reads only, writes only pointer bytes)`
(con el bus y la dirección de `OPC`). Después:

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
  get_function of the eight pins
  get_function, pins 0-7: no error                               ok
  ... seven reads, one of each function register, as read before ok
  ... the function of the bits of each pin (REGISTROS.md section 6) ok
  configuration, as read
    ...
    I/O0: adc              (bits: adc)
    I/O1: dac              (bits: dac)
    I/O2: pulldown         (bits: pulldown)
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
SUMMARY addr=0x10 state=ok init_reads=2 init_writes=0 read_only_writes=0 vref_v=2.5000 level=read_only lines=skipped inputs=skipped outputs=skipped opendrain_probe=skipped seq_restored=n/a opendrain_restored=n/a dac_restored=n/a library_unexpected_writes=0 failed=0
SUMMARY regs nop=0x0000 adc_seq=0x0000 gen_ctrl=0x0000 adc_config=0x0001 dac_config=0x0002 pulldwn_config=0x00FC ldac_mode=0x0000 gpio_config=0x0000 gpio_output=0x0000 gpio_input=0x0000 pd_ref_ctrl=0x0200 opendrain_config=0x0000 io_ts_config=0x0000
SUMMARY config adc_range=x1 dac_range=x1 internal_ref=on pd_all=0 dac_powered_down=0x00 io_lock=0 all_dac=0 ldac_mode=00 adc_buffer=0 adc_precharge=0 seq_rep=0 seq_temp=0 seq_channels=0x00
SUMMARY functions io0=adc io1=dac io2=pulldown io3=pulldown io4=pulldown io5=pulldown io6=pulldown io7=pulldown
SUMMARY dac_input io0_code=0x000 io1_code=0x800 io1_v=1.250000 io2_code=0x000 io3_code=0x000 io4_code=0x000 io5_code=0x000 io6_code=0x000 io7_code=0x000
SUMMARY bus=1 open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

Cómo leer la configuración:

- `ioN=` es lo que da `get_function`: `pulldown`, `adc`, `dac`, `dac_adc`,
  `input`, `output`, `open_drain`, `tristate`, `output_input`,
  `open_drain_input`, u `other:` seguido de los bits que tiene el pin
  (`adc`, `dac`, `gpio_out`, `open_drain`, `gpio_in`, `tristate`,
  `pulldown`, unidos por `+`, o `none`). **`other` no es una falla**: es un
  pin sin bits o con bits de varias funciones, que toma la última que se
  escribió (p23). Se trae tal cual y se compara con lo que encontró en el
  firmware (8.2, punto 3).
- `dac_input` es el registro de entrada de cada DAC, no necesariamente la
  salida (con `ldac_mode=01` puede haber un valor esperando). `ioN_v` sale
  solo en los pines `dac` y `dac_adc`, y vale si `-v` es la referencia real.
- Las salidas digitales están en `gpio_output` de `SUMMARY regs`; el nivel de
  las entradas digitales lo lee el paso 2.
- Las líneas `note:` no son fallas.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer la salida |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer la salida |
| `RESULT: FAIL (bad options)` | Revisar `OPC` contra esta guía (falta `-b`, `-a` distinto de `10`/`11`, `-v` fuera de 1 a 5,5 o ausente con `-i`/`-o`, `-g` fuera de 0 a 7). No probar otras opciones por cuenta propia |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Si hay líneas `WARNING: LIBRARY WRITE`, la librería escribió el chip: cada una dice qué registro, con qué valor y qué lee ahora, y **nadie lo restauró**. Parar, no correr ningún otro paso, avisar a la persona responsable de inmediato con esas líneas, no arrancar el firmware hasta que decida, y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=`, `read_only_writes=` o `library_unexpected_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-ENOENT`: no existe ese bus; `-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no AD5593R at 0x..)` con `state=absent` | No contestó nada (`errno=-EREMOTEIO(121)` en DesignWare, `-EIO(5)` en OpenCores). ¿Bus o dirección equivocados? Parar e informar; no probar otras direcciones por cuenta propia |
| `state=not_ad5593r` | Contestó algo sin las marcas del AD5593R (las líneas `read` muestran los bytes). Puede ser otro chip; un AD5593R cuyo pin 0 o 7 no es DAC y no devuelve la marca (sin medir, M3); o un AD5593R con una secuencia del ADC corriendo (`REGISTROS.md`, p24). Parar e informar |
| `state=error` | Un error de bus que no es un NACK (por ejemplo `-ETIMEDOUT`). Parar e informar con la línea `init gives` |
| `... each reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `get_function ...` FAIL | Las líneas `I/On: get_function gives ...` y las tramas dicen qué pin y qué leyó. Parar e informar |
| `get_dac ...` o `threads: ...` FAIL | Parar e informar con las líneas de tramas que se imprimen arriba |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** todas las líneas `SUMMARY`: son la configuración de
cada pin tal como la dejó el firmware.

### 8.5 Paso 2: entradas digitales

Correrlo solo si el paso 1 dio `RESULT: PASS` y el firmware usa entradas
digitales (8.2, punto 5). Es de solo lectura: no hace falta acuerdo.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`):
si algún pin es `input`, `output_input` u `open_drain_input`, una sola
`read_lines` (puntero `0x60` y dos bytes). Si ninguno lo es, no lee nada
(`no pin is a digital input: nothing read`, `lines=no_input_pins`), y no es
falla.

```sh
./ad5593r_check$S OPC -l > ad_l_K.txt 2>&1; echo "exit=$?" >> ad_l_K.txt
tail -n 14 ad_l_K.txt
```

**Si está bien.** La segunda línea termina en
`level lines (reads only, also the digital inputs)`. Después de lo del
paso 1:

```
  digital inputs (-l): the pins that are input, output_input or open_drain_input
      0x10 read 60 -> 00 05, 0
  read_lines: one read, pointer 0x60, levels = the second byte   ok
    read_lines 0, levels 0x05; input pins 0x0C
```

y `level=lines lines=tested ... failed=0` en `SUMMARY addr=`, una línea más,

```
SUMMARY lines input_pins=0x0C levels=0x04 word=0x0005
```

`RESULT: PASS (0 failed, level lines)` y `exit=0`. `levels` es el nivel de
los pines de entrada (bit n = `I/On`); `word` es la palabra entera que leyó,
con los bits de los pines que no son entrada y el MSB, que el datasheet no
especifica: es un dato para traer (`REGISTROS.md`, M4).

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -l NOT run`, `lines=not_run` | Parar e informar, como un `FAIL` del paso 1 |
| `ABORTED: ...`, `lines=aborted` | **Grave**, como en el paso 1 |
| `read_lines: ...` FAIL | Anotar las tramas; parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.6 Paso 3: entradas analógicas y temperatura (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con la referencia conocida
(`-v`), si el firmware usa entradas analógicas o la temperatura, después de
haber averiguado cómo lee las entradas (8.2, punto 6) y con el sí de la
persona responsable.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`):

1. Lee `ADC_SEQ` y guarda su valor.
2. En cada pin que es `adc` o `dac_adc`, `read_adc_code` (escribe
   `ADC_SEQ` = ese canal y lee una conversión) y `read_adc` (lee antes
   `GEN_CTRL_REG`). **No toca ningún pin que no sea entrada analógica.** Si
   ninguno lo es, lo dice (`no pin is adc or dac_adc: only the
   temperature`) y sigue.
3. `read_temperature` (escribe `ADC_SEQ` = `TEMP`, `0x0100`, y lee una
   conversión). El sensor no depende de la función de ningún pin: el ADC se
   enciende solo para leerlo (p26).
4. Una relectura del DAC 0 (`get_dac`) con `ADC_SEQ` todavía como lo dejó
   la librería (`TEMP`), que es el estado en que queda el chip en una
   aplicación. El datasheet dice que un DAC se relee solo sin una secuencia
   en curso (p24) y no dice qué da si no: es una medición. Su resultado va en
   `SUMMARY dac_readback_in_sequence`; `0` o `-EBADMSG` (otra marca) no son
   falla, otro error sí.
5. Vuelve `ADC_SEQ` al valor guardado con `write_reg`, lo reescribe con
   `update_reg` (que lee y escribe lo mismo) y lo relee.

Ante el primer `FAIL` no sigue con el pin siguiente ni con la temperatura.

**Efecto en el chip**: solo `ADC_SEQ`, que elige qué convierte el ADC; no
cambia la función ni la salida de ningún pin. Si el firmware había dejado
una secuencia, vuelve a estar elegida, pero **empieza de nuevo por su primer
canal**. El puntero queda en la última lectura. Si el programa falla, el
control aborta o llega Ctrl-C, `SIGTERM`, `SIGHUP` o `SIGQUIT`, **igual
vuelve `ADC_SEQ` a su valor** (con transferencias propias, hasta tres
intentos); solo un `kill -9` o un corte en el medio lo dejarían con otra
secuencia.

```sh
./ad5593r_check$S OPC -v V -i > ad_i_K.txt 2>&1; echo "exit=$?" >> ad_i_K.txt
tail -n 16 ad_i_K.txt
```

**Si está bien.** La segunda línea termina en
`level inputs (WRITES ADC_SEQ to convert, then its value back)`. Después de
lo del paso 1:

```
  ADC inputs (-i): the pins that are adc or dac_adc, and the temperature
    ADC_SEQ before: 0x0000; ADC pins 0x01
      0x10 WRITE 02 00 01, 0
      0x10 read 40 -> 05 55, 0
  read_adc_code: ADC_SEQ = the channel, pointer 0x40, mark 0 n   ok
      0x10 read 73 -> 00 00, 0
      0x10 WRITE 02 00 01, 0
      0x10 read 40 -> 05 55, 0
  read_adc: GEN_CTRL_REG, ADC_SEQ, pointer 0x40; x range x vref / 4096 ok
    I/O0: read_adc_code 0, 0x555; read_adc 0, 0.833130 V
      0x10 read 73 -> 00 00, 0
      0x10 WRITE 02 01 00, 0
      0x10 read 40 -> 83 33, 0
  read_temperature: GEN_CTRL_REG, ADC_SEQ = TEMP, pointer 0x40, mark 8; p19 ok
    temperature: read_temperature 0, code 0x333, 25.00 C
      0x10 read 73 -> 00 00, 0
      0x10 read 50 -> 80 00, 0
    get_dac of channel 0 with ADC_SEQ 0x0100: 0, word 0x8000 (read-only part: 0x8000)
  get_dac with ADC_SEQ as the library left it: 0 or -EBADMSG     ok
      0x10 WRITE 02 00 00, 0
  write_reg ADC_SEQ, the saved value: one write 02 hi lo         ok
      0x10 read 72 -> 00 00, 0
      0x10 WRITE 02 00 00, 0
  update_reg ADC_SEQ, mask 0: reads 0x72, writes what it read    ok
  ADC_SEQ reads its value from before                            ok
```

y `level=inputs ... inputs=tested ... seq_restored=yes ... library_unexpected_writes=0 failed=0`
en `SUMMARY addr=`, dos líneas más,

```
SUMMARY inputs seq_before=0x0000 seq_after=0x0000 io0_code=0x555 io0_v=0.833130 temp_code=0x333 temp_c=25.00
SUMMARY dac_readback_in_sequence adc_seq=0x0100 result=0 word=0x8000 same_as_before=yes
```

con `seq_before` igual a `seq_after`, `RESULT: PASS (0 failed, level inputs)`
y `exit=0`. Las tensiones y la temperatura son datos de la placa. Una
temperatura fuera de −40 a +105 °C sale con una línea `note:` y no es falla,
pero se informa: puede ser la duda del datasheet sobre el tiempo de
conversión sin el buffer del ADC (`adc_buffer=0` en `SUMMARY config`;
`REGISTROS.md`, D21).

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -i NOT run`, `inputs=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `ABORTED: ...`, `inputs=aborted` | **Grave**: salió una escritura o una lectura que el paso no permite. Ver `AFTER ABORT` (de quién es cada escritura), `seq_restored=` y las líneas `WARNING: LIBRARY WRITE` (qué escribió la librería y qué quedó, sin restaurar). Parar, avisar a la persona responsable y traer la salida |
| `WARNING: ADC_SEQ NOT restored (was 0x....)` o `seq_restored=NO` | Avisar a la persona responsable **antes de arrancar el firmware**, con el valor del aviso. No restaurarlo a mano |
| `read_adc_code ...`, `read_adc ...` o `read_temperature ...` FAIL con `-EBADMSG (74)` | La palabra leída traía otra marca. Anotar las tramas; parar e informar |
| `result=-EBADMSG(74)` o `same_as_before=no` en `SUMMARY dac_readback_in_sequence` | No es falla: es el dato que se busca (qué da la relectura de un DAC con una secuencia elegida). Traerlo tal cual |
| `get_dac with ADC_SEQ as the library left it: 0 or -EBADMSG` FAIL | Otro error del bus en esa lectura. Anotar las tramas; parar e informar |
| `RESULT: FAIL (interrupted ...)` | Llegó una señal; ver `seq_restored=`. Informar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.7 Paso 4: salidas analógicas con su mismo código (con acuerdo)

**Advertencia.** Es la primera vez que el código que escribe un DAC
(`set_dac`) corre sobre el chip. Con la librería bien, la salida no cambia
**salvo** en el caso de 8.8: con `LDAC_MODE` = `00` y un valor que quedó
pendiente en el registro de entrada, la misma escritura lo aplica y la
salida pasa a ese valor. **Si la librería tuviera un defecto, la escritura equivocada llega
al chip antes de que el control la detecte**: con `LDAC_MODE` = `00` esa
salida se mueve hasta que el programa la vuelve (unos milisegundos). Pedir
el acuerdo diciendo esto y qué hay conectado a cada salida analógica.

Correrlo solo si el paso 1 dio `RESULT: PASS`, si el firmware usa salidas
analógicas, con `-v` y con el sí de la persona responsable, después de leer
8.8.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`),
en cada pin que es `dac` o `dac_adc`: lee el registro de entrada con
`get_dac`, escribe esa misma tensión con `set_dac` (que lee `GEN_CTRL_REG` y
escribe `0x1n` con el código), y relee con `get_dac`. El control del
programa deja salir solo la escritura del código que se leyó, en ese canal.
**No toca ningún pin que no sea DAC. Ante el primer `FAIL` no escribe ningún
pin más.**

**No escribe nada** (y lo dice) si `LDAC_MODE` no es `00` ni `01`
(`outputs=skipped_ldac_mode`), si `ALL_DAC` es 1 (`outputs=skipped_all_dac`:
la escritura iría a todos los DAC) o si ningún pin es DAC
(`outputs=no_dac_channels`). Esos casos no son fallas.

Si la escritura que sale no es la esperada, o llega una señal, el programa
vuelve el registro de entrada de cada pin que el paso escribió, si cambió, al
código que tenía en el paso 1, con transferencias propias, y lo relee. No
toca los DAC que el paso no escribió.

```sh
./ad5593r_check$S OPC -v V -o > ad_o_K.txt 2>&1; echo "exit=$?" >> ad_o_K.txt
tail -n 14 ad_o_K.txt
```

**Si está bien.** La segunda línea termina en
`level outputs_same (WRITES each DAC with the code it holds)`. Después de lo
del paso 1, por cada pin DAC:

```
  DAC outputs (-o): each pin that is dac or dac_adc written with the code it holds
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

con `rewritten` igual a la cantidad de pines DAC,
`RESULT: PASS (0 failed, level outputs_same)` y `exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -o NOT run`, `outputs=not_run` | No se escribió nada. Parar e informar |
| `ABORTED: write not allowed ...`, `outputs=aborted` | **Grave**: la librería escribió otro código, otro canal u otro registro. Las líneas `WARNING: LIBRARY WRITE` dicen qué registro, con qué valor y qué lee ahora; un DAC lo vuelve el programa (`DAC n written back`), **cualquier otro registro queda como lo dejó la librería**. Parar, avisar a la persona responsable de inmediato con esas líneas, y no arrancar el firmware hasta que decida |
| `set_dac: ... same code` FAIL sin aborto (por ejemplo `-ERANGE`) | La librería no escribió (o el control lo habría abortado) y el programa no siguió con otro pin. Parar e informar |
| `WARNING: a DAC input register NOT restored` o `dac_restored=NO` | **Avisar de inmediato** a la persona responsable, con las líneas `DAC n written back`. No restaurarlo a mano |
| `... get_dac reads back the same code and volts` FAIL | Igual que el anterior |
| `outputs=skipped_ldac_mode`, `skipped_all_dac` o `no_dac_channels` | No se escribió nada. Anotar |
| Cualquier otro `FAIL` | Parar e informar |

`SUMMARY outputs dac_channels=` muestra los bits de `DAC_CONFIG`, que
incluyen los pines `other` con el bit de DAC; el paso escribe solo los `dac`
y `dac_adc`.

### 8.8 Qué puede pasar al reescribir el mismo código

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
  algún momento (8.2, punto 5), este paso no se corre con `ldac_mode=00` sin
  hablarlo con la persona responsable.
- **`10`** vuelve solo a `01` después de copiar: no debería leerse nunca. Si
  se lee, o se lee `11` (sin definir), el programa no escribe.
- Con `ALL_DAC` = 1 la escritura iría a todos los DAC: el programa no
  escribe.
- Un DAC apagado (`dac_powered_down`) sigue en alta impedancia; al volver,
  toma «su valor anterior» (p26), que es el mismo.

### 8.9 Paso 5: el bit de drenador abierto en un pin que no es salida (con acuerdo)

**Qué mide y para qué sirve.** Hasta la `0.2.0`, para pasar un pin a
drenador abierto, `set_function` escribía primero `GPIO_CONFIG` (el pin
pasa a salida) y después `GPIO_OPENDRAIN_CONFIG`, como pide el datasheet
(p41, descripción del registro: el pin tiene que ser salida digital). Entre
las dos escrituras el pin manejaba la línea en push-pull un instante. El
datasheet no dice si el bit de `GPIO_OPENDRAIN_CONFIG` escrito **antes** de
que el pin sea salida queda guardado (`REGISTROS.md`, D24 y P12). Este paso
mide solo eso: si el registro conserva el bit al releerlo, en el pin elegido
y con la función que tiene. Era el dato que faltaba para decidir el orden.

**Resultado.** Medido en un AD5593R real, en un pin que no era salida
digital: `bit_kept=yes`, el chip guardó el bit. Desde la `0.2.1`,
`set_function` escribe `GPIO_OPENDRAIN_CONFIG` antes que `GPIO_CONFIG` al
entrar a drenador abierto, y borra `GPIO_CONFIG` antes al salir (sección
5). Que el pin arranque en drenador abierto al pasar a salida sigue sin
medir (`REGISTROS.md`, M12). El paso queda en la guía: sirve para medir
otro chip.

**Qué hay que saber antes.** Es el paso de más riesgo de la guía: escribe un
registro de configuración del chip. El pin lo elige la persona responsable de
la placa, y tiene que ser uno que **no** sea salida digital (en
`SUMMARY functions` del paso 1: ni `output`, ni `open_drain`, ni
`output_input`, ni `open_drain_input`, ni un `other` con `gpio_out`).
**El datasheet no dice qué efecto tiene ese bit en un pin que no es salida
digital** (sea DAC, ADC, entrada, pull-down o tres estados): p41 solo pide
que el pin sea salida digital. Por eso el pin tiene que ser uno **sin nada
conectado**. Si no hay ninguno, el paso se corre solo si la persona
responsable acepta de forma explícita el riesgo para lo que esté conectado a
ese pin; y un pin configurado como DAC o ADC no está cubierto por el
datasheet (tampoco ningún otro, pero en esos el pin está manejando o
midiendo algo). Pedir el acuerdo diciendo qué pin, qué función tiene, qué
hay conectado y esto último.

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el pin elegido por la
persona responsable y con su sí.

**Qué hace, además del paso 1** (solo si esa parte no tuvo ningún `FAIL`),
en el pin `P`, por la capa de registros:

1. Lee `GPIO_CONFIG` y `GPIO_OPENDRAIN_CONFIG`.
2. Si el pin es salida digital (su bit de `GPIO_CONFIG` en 1), si su bit de
   `GPIO_OPENDRAIN_CONFIG` ya está en 1, o si el chip está bloqueado
   (`IO_LOCK` en 1, que haría ignorar la escritura), **no escribe nada** y
   lo dice: `opendrain_probe=skipped_output`, `skipped_already_set` o
   `skipped_io_lock`. No son fallas.
3. Escribe `GPIO_OPENDRAIN_CONFIG` con el bit del pin en 1 y los demás como
   estaban.
4. Lo relee: si el bit sigue en 1, el chip lo guardó.
5. Lo vuelve al valor que tenía y lo relee.

**El pin nunca pasa a ser salida y no escribe ningún otro registro.** Ante
el primer `FAIL` no sigue. Si algo falla después de la escritura, el control
aborta o llega Ctrl-C, `SIGTERM`, `SIGHUP` o `SIGQUIT`, **igual vuelve
`GPIO_OPENDRAIN_CONFIG` a su valor** (con transferencias propias, hasta tres
intentos); solo un `kill -9` o un corte en el medio lo dejarían con el bit
puesto.

```sh
./ad5593r_check$S OPC -g P > ad_g_K.txt 2>&1; echo "exit=$?" >> ad_g_K.txt
tail -n 16 ad_g_K.txt
```

**Si está bien.** La segunda línea termina en
`level opendrain_probe (WRITES one bit of GPIO_OPENDRAIN_CONFIG, then its value back)`.
Después de lo del paso 1 (acá con `-g 2`):

```
  open-drain bit on I/O2, not a digital output (-g): kept or not?
      0x10 read 78 -> 00 00, 0
      0x10 read 7C -> 00 00, 0
    GPIO_CONFIG 0x0000, GPIO_OPENDRAIN_CONFIG 0x0000
      0x10 WRITE 0C 00 04, 0
  write_reg GPIO_OPENDRAIN_CONFIG, the pin's bit set: one write 0C hi lo ok
      0x10 read 7C -> 00 04, 0
  GPIO_OPENDRAIN_CONFIG read back after the write                ok
    wrote 0x0004, reads 0x0004: bit of I/O2 KEPT
      0x10 WRITE 0C 00 00, 0
  write_reg GPIO_OPENDRAIN_CONFIG, the saved value: one write 0C hi lo ok
      0x10 read 7C -> 00 00, 0
    GPIO_OPENDRAIN_CONFIG now: 0, 0x0000
  GPIO_OPENDRAIN_CONFIG reads its value from before              ok
```

y `level=opendrain_probe ... opendrain_probe=tested ... opendrain_restored=yes ... library_unexpected_writes=0 failed=0`
en `SUMMARY addr=`, una línea más,

```
SUMMARY opendrain pin=2 gpio_config=0x0000 before=0x0000 written=0x0004 read_back=0x0004 bit_kept=yes
```

`RESULT: PASS (0 failed, level opendrain_probe)` y `exit=0`.

**Cómo leer el resultado** (`bit_kept=` en `SUMMARY opendrain`; las dos
respuestas dan `PASS`, son el dato que se busca):

- `bit_kept=yes`: el chip guarda el bit aunque el pin no sea salida, como
  el chip ya medido (D24). No valida el orden de `set_function`: que el pin
  arranque en drenador abierto al habilitarlo después como salida no lo
  dice este paso, solo se ve con osciloscopio (`REGISTROS.md`, M12), y
  `set_function` no se prueba en la placa.
- `bit_kept=no` (en la línea de arriba, `NOT kept`): el chip no lo guarda.
  Contradice el chip ya medido y el orden de `set_function` desde la
  `0.2.1`: informarlo, y en ese chip no usar `set_function` hacia
  `OPEN_DRAIN` ni `OPEN_DRAIN_INPUT` hasta que se decida. Con la `0.2.1` el
  pin quedaría push-pull de forma permanente, no un instante.

| Qué se ve | Qué hacer |
|---|---|
| `the read-only part failed: -g NOT run`, `opendrain_probe=not_run` | No se escribió nada. Parar e informar |
| `opendrain_probe=skipped_output`, `skipped_already_set` o `skipped_io_lock` | No se escribió nada. Anotar; no elegir otro pin por cuenta propia: preguntarle a la persona responsable |
| `ABORTED: ...`, `opendrain_probe=aborted` | **Grave**: la librería escribió otro valor u otro registro. Las líneas `WARNING: LIBRARY WRITE` dicen qué registro, con qué valor y qué lee ahora; `GPIO_OPENDRAIN_CONFIG` lo vuelve el programa, **cualquier otro registro queda como lo dejó la librería**. Parar, avisar a la persona responsable de inmediato con esas líneas, y no arrancar el firmware hasta que decida |
| `WARNING: GPIO_OPENDRAIN_CONFIG NOT restored (was 0x....)` o `opendrain_restored=NO` | **Avisar de inmediato** a la persona responsable, con el valor del aviso y las líneas `GPIO_OPENDRAIN_CONFIG written back`. No restaurarlo a mano ni arrancar el firmware hasta que decida |
| `bit_kept=NOT_MEASURED` | La escritura o la relectura fallaron antes de medir: ver el `FAIL` y `opendrain_restored=`. Parar e informar |
| `RESULT: FAIL (interrupted ...)` | Llegó una señal; ver `opendrain_restored=`. Informar |
| Cualquier otro `FAIL` | Parar e informar |

### 8.10 Qué traer

| Archivo | Paso |
|---|---|
| `ad_md5.txt` | Verificación |
| `ad_1_K.txt` | 1 |
| `ad_l_K.txt` | 2, si se corrió |
| `ad_i_K.txt` | 3, si se corrió |
| `ad_o_K.txt` | 4, si se corrió |
| `ad_g_K.txt` | 5, si se corrió |

```sh
cd /tmp
dmesg > ad_dmesg.txt 2>&1
tar -cf ad_resultados.tar ad_md5.txt ad_1_*.txt ad_l_*.txt ad_i_*.txt ad_o_*.txt ad_g_*.txt ad_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: comando exacto, línea `RESULT`, `exit=` y todas las líneas
`SUMMARY` de cada paso; las líneas `FAIL` y `WARNING` completas; qué pasos no
se corrieron y por qué (también los que no corresponden porque la placa no
usa esa parte del chip). En `CHIP EN ESTA PLACA`, sin copiar código: el bus
y la dirección; la referencia y su valor; qué usa el firmware del chip y
cómo lee las entradas analógicas; cómo configura cada pin (función, rango,
qué hay conectado), para compararlo con las líneas `SUMMARY functions` y
`SUMMARY config`; si se corrió el paso 5, qué pin se eligió, qué función
tenía y qué hay conectado; y, si hubo que dejar a uno solo de varios chips,
cómo se hizo.

Lo que el proyecto necesita (`REGISTROS.md`, sección 10.4): los registros
(M1: `SUMMARY regs`, `config`, `functions`), la relectura de los DAC (M3:
que `init` pase aunque el pin 0 o el 7 no sea DAC), con `-l` la palabra
entera de `0x60` (M4), con `-i` las conversiones, la temperatura y la
relectura del DAC con la secuencia elegida (M5, D20), y con `-g` si el chip
guarda el bit de drenador abierto de un pin que no es salida
(`SUMMARY opendrain`: D24, ya medida en parte en un AD5593R real, se
repite en cada chip nuevo; M12 sigue abierta).

### 8.11 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | 8.2 | Bus, dirección, configuración de los pines, referencia y lectura de entradas averiguados en el firmware | — | Si la configuración no se sabe, solo el paso 1 |
| ☐ | Copia | `md5sum ad5593r_check ad5593r_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./ad5593r_check$S OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./ad5593r_check$S OPC -l` | Solo lectura | `lines=tested` (o `no_input_pins`), `RESULT: PASS (... level lines)` |
| ☐ | 3 | `./ad5593r_check$S OPC -v V -i` | Con acuerdo | `inputs=tested seq_restored=yes`, `SUMMARY dac_readback_in_sequence` (dato), `RESULT: PASS (... level inputs)` |
| ☐ | 4 | `./ad5593r_check$S OPC -v V -o` | Con acuerdo, advertencia | `outputs=tested dac_restored=yes` (o un `skipped_...`), `RESULT: PASS (... level outputs_same)` |
| ☐ | 5 | `./ad5593r_check$S OPC -g P` | Con acuerdo, pin elegido por la persona responsable | `opendrain_probe=tested opendrain_restored=yes` (o un `skipped_...`), `bit_kept=` (dato), `RESULT: PASS (... level opendrain_probe)` |

### 8.12 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. **Obligatoria** |
| `-a XX` | Dirección del chip, en hex: `10` (por defecto, `A0` en 0) u `11` (`A0` en 1) |
| `-v V` | Tensión de la referencia, en voltios, de 1 a 5,5. Por defecto 2,5 (y la línea `options:` dice `(default)`); obligatoria con `-i` y `-o` |
| `-l` | Lee el nivel de las entradas digitales; solo lectura |
| `-i` | Convierte las entradas analógicas y la temperatura; escribe `ADC_SEQ` y lo vuelve a su valor |
| `-o` | Reescribe cada DAC con su propio código |
| `-g P` | En el pin `P` (0 a 7), que no es salida digital: escribe su bit de `GPIO_OPENDRAIN_CONFIG` en 1, lo relee y lo vuelve a su valor |

`-l`, `-i`, `-o` y `-g` no se combinan: un nivel por corrida. Opciones mal
escritas dan `RESULT: FAIL (bad options)` y el uso.

## 9. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/ad5593r    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/ad5593r     # .a y programa de placa
```

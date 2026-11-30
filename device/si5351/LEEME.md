# `si5351`: generador de relojes Si5351A/B/C

Driver del Si5351A, Si5351B y Si5351C en 10-MSOP y 20-QFN: dos PLL, ocho
Multisynth y hasta ocho salidas de reloj, por I²C. Entra en el contrato
común de dispositivos (`device/ltc297x/LEEME.md`, sección 1) **sin
cambiarlo**.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias (`DEPENDS`): `bus/i2c`. Orden de link:
  `libsi5351.a libi2c.a -lpthread`, los `.a` por ruta.
- Fuente de cada registro, bit, ecuación y rango:
  [`REGISTROS.md`](REGISTROS.md) (datasheet y nota AN619). Este documento no
  la repite.
- El 16-QFN tiene otro mapa (AN1234) y queda fuera.
- **El chip no se puede identificar**: no tiene registro de identificación
  (sección 4).
- Nada de esta versión corrió todavía contra el chip.

## 1. Cómo entra en el contrato

`CONTRACT` dice `bus i2c` y `registers`. `test/contract.c` lo comprueba en
cada build de x86_64.

| Punto del contrato | En este chip |
|---|---|
| Instancia | `magic`, `bus`, `addr`; nada más |
| `page` | Siempre 0; otro valor da `-EINVAL`. `pages` vale 0 en todos los descriptores |
| Descriptor | Uno por registro documentado: **108**, todos de 1 byte, `unit` vacío. Nombres en la sección 2 |
| Flags comunes | `R`, `W`, `FMT_RAW`, `LIVE`, `EFFECT`, `DANGER`, `CLEARS`, con los valores comunes. `FMT_SCALED`, `SIGNED`, `NVM`, `NVM_WRITE`, `SLOW`, `READ_EFFECT` y `CONTEXT` están definidos (el contrato los pide) y ningún registro los lleva |
| `init` | Solo lee: un byte del registro 0 |

**Sin nivel `values`.** Ningún registro tiene por sí solo un valor físico:
cada divisor está repartido en varios registros (`P1`, `P2`, `P3` de 18 y
20 bits), y pasarlo a Hz necesita además la frecuencia del cristal o de
`CLKIN`, que el chip no sabe, y la cadena de fuentes (PLL, Multisynth, `R`).
Eso es la capa funcional, que recibe la referencia como argumento. Un
`read_value` por registro sería `-EOPNOTSUPP` en los 108.

## 2. API

`include/si5351.h` tiene los comentarios de cada función. Resumen:

```c
struct si5351 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;
};

struct si5351_status {
	unsigned sys_init, lol_a, lol_b, los_clkin, los_xtal, revid;
};

struct si5351_ref {             /* lo que el chip no sabe; 0 = no hay */
	float xtal_hz;
	float clkin_hz;         /* en el pin, antes de CLKIN_DIV */
};

/* clk de 0 a 7; pll SI5351_PLL_A (0) o SI5351_PLL_B (1); hz en Hz */
int si5351_read_status(struct si5351 *dev, struct si5351_status *status);
int si5351_get_output_enable(struct si5351 *dev, unsigned clk, unsigned *enabled);
int si5351_set_output_enable(struct si5351 *dev, unsigned clk, unsigned enabled);
int si5351_get_pll_freq(struct si5351 *dev, unsigned pll, const struct si5351_ref *ref, float *hz);
int si5351_set_pll_freq(struct si5351 *dev, unsigned pll, const struct si5351_ref *ref, float hz);
int si5351_reset_pll(struct si5351 *dev, unsigned pll);
int si5351_get_output_freq(struct si5351 *dev, unsigned clk, const struct si5351_ref *ref, float *hz);
int si5351_set_output_freq(struct si5351 *dev, unsigned clk, const struct si5351_ref *ref, float hz);
```

Ejemplo de lectura, con un cristal de 25 MHz:

```c
struct si5351 dev;
struct si5351_ref ref = { 25e6f, 0.0f };
float hz;
int r;

r = si5351_init(&dev, bus, 0x60);                   /* solo lee */
if (!r)
	r = si5351_get_output_freq(&dev, 0, &ref, &hz);
```

Ejemplo de cambio de un PLL, en el orden de la figura 10 del datasheet
(REGISTROS.md, 7.4), y de una salida:

```c
r = si5351_set_pll_freq(&dev, SI5351_PLL_A, &ref, 800e6f);  /* cambia relojes */
if (!r)
	r = si5351_reset_pll(&dev, SI5351_PLL_A);
if (!r)
	r = si5351_set_output_freq(&dev, 0, &ref, 100e6f);  /* 800 / 8 */
```

Por la capa de registros, lo que no tiene función propia:

```c
const struct si5351_reg *reg = si5351_reg_find(&dev, "CLK0_CONTROL");
uint32_t v;

r = si5351_read_reg(&dev, reg, 0, &v);
```

Los nombres son identificadores: el título de la AN619 en mayúsculas, con
cada tramo de otros caracteres cambiado por `_`; donde el título se repite
(divisores, spread spectrum, VCXO), los campos del registro.

| Identificador | Registro | Contenido |
|---|---|---|
| `DEVICE_STATUS` | 0 | `SYS_INIT`, `LOL_B`, `LOL_A`, `LOS_CLKIN`, `LOS_XTAL`, `REVID` |
| `INTERRUPT_STATUS_STICKY` | 1 | Los mismos, retenidos; se borran escribiendo 0 |
| `INTERRUPT_STATUS_MASK` | 2 | Máscaras del pin `INTR` |
| `OUTPUT_ENABLE_CONTROL` | 3 | `CLKx_OEB` |
| `OEB_PIN_ENABLE_CONTROL_MASK` | 9 | `OEB_MASKx` |
| `PLL_INPUT_SOURCE` | 15 | `CLKIN_DIV`, `PLLB_SRC`, `PLLA_SRC` |
| `CLKx_CONTROL` | 16–23 | `PDN`, `MSx_INT` (`FBA_INT`/`FBB_INT` en 22–23), `MSx_SRC`, `INV`, `SRC`, `IDRV` |
| `CLK3_0_DISABLE_STATE`, `CLK7_4_DISABLE_STATE` | 24, 25 | Estado de cada salida deshabilitada |
| `MSNA_*`, `MSNB_*` | 26–33, 34–41 | Divisor de realimentación de cada PLL: `MSNA_P3_15_8`, `MSNA_P3_7_0`, `MSNA_P1_17_16`, `MSNA_P1_15_8`, `MSNA_P1_7_0`, `MSNA_P3_P2_19_16`, `MSNA_P2_15_8`, `MSNA_P2_7_0` |
| `MSx_*` | 42 + 8·x, x = 0 a 5 | Igual, con `MSx_Rx_DIV_DIVBY4_P1_17_16` en el tercero |
| `MS6_P1_7_0`, `MS7_P1_7_0` | 90, 91 | Divisor entero de Multisynth 6 y 7 |
| `CLOCK_6_AND_7_OUTPUT_DIVIDER` | 92 | `R7_DIV`, `R6_DIV` |
| `SSC_EN_SSDN_P2_14_8` … `SS_NCLK_SSUP_P1_11_8` | 149–161 | Spread spectrum del PLLA |
| `VCXO_PARAM_7_0`, `_15_8`, `_21_16` | 162–164 | VCXO (Si5351B) |
| `CLKx_INITIAL_PHASE_OFFSET` | 165–170 | Fase inicial de CLK0–CLK5 |
| `PLL_RESET` | 177 | `PLLB_RST`, `PLLA_RST` |
| `CRYSTAL_INTERNAL_LOAD_CAPACITANCE` | 183 | `XTAL_CL` |
| `FANOUT_ENABLE` | 187 | `CLKIN_FANOUT_EN`, `XO_FANOUT_EN`, `MS_FANOUT_EN` |

## 3. Capa de registros de este chip

- La tabla está en `src/si5351.c`: los 108 registros que documenta la
  AN619. Los reservados (4–8, 10–14, 171–176, 178–182, 184–186, 188–255) y
  los que el mapa no menciona (93–148) no son descriptores.
- `write_reg` escribe un byte. `update_reg` lee y escribe con el bus tomado,
  y escribe siempre.
- Leer no tiene efecto en ningún registro.
- La AN619 pide valores fijos en algunos bits (`SS_NCLK` = `0000`, b[7:6]
  del 164 = `00`, b7 de 165–170 = 0, b[5:0] del 183 = `010010`): la capa de
  registros no los vigila; `update_reg` conserva lo que lee fuera de la
  máscara.

| Flag | Registros | Por qué |
|---|---|---|
| `LIVE` | `DEVICE_STATUS`, `INTERRUPT_STATUS_STICKY`, `PLL_RESET` | Estado; bits que se retienen solos; reset que se borra solo |
| `EFFECT` | Todos los escribibles | Cambian un reloj, una salida, un PLL o el pin `INTR` |
| `DANGER` | Todos los escribibles salvo 1 y 2 | Cambian, detienen o resetean un reloj que puede alimentar a la placa |
| `CLEARS` | `INTERRUPT_STATUS_STICKY` | Escribir un 0 borra el bit retenido |

### Qué rechaza (antes de tocar el bus)

| Error | Cuándo |
|---|---|
| `-EINVAL` | Instancia sin `magic` o sin bus, puntero `NULL`, descriptor que no es de esta librería, `page` distinto de 0, `update_reg` con `val` fuera de `mask`, salida mayor que 7, PLL mayor que 1, `enabled` distinto de 0 y 1, frecuencia NaN, referencia negativa, NaN o no finita |
| `-ERANGE` | `raw` o `mask` mayores que `0xFF` |

En el bus, el error de `i2c` sin cambios: un NACK es `-EREMOTEIO` o `-EIO`
según el adaptador.

## 4. `init`

**El Si5351 no tiene registro de identificación** (REGISTROS.md, sección 1).
`init` lee el registro 0 (`DEVICE_STATUS`), un byte, y nada más:

- Un error de bus llega sin cambios (un NACK si no hay nada).
- `SYS_INIT` = 1: `-EAGAIN`. El chip todavía copia la NVM a la RAM, y la
  AN619 desaconseja leer o escribir hasta que termine. Probar de nuevo.
- Si no, 0. No escribe nada. La instancia cambia solo si todo salió bien.

**Límite: `init` no identifica el chip y nunca da `-ENODEV`.** Solo
comprueba que algo contesta en esa dirección y que, si es un Si5351,
terminó de inicializar. Cualquier dispositivo que conteste ahí con el bit 7
del registro 0 en 0 pasa. No se mira el bit 2 reservado: su valor leído no
está garantizado (REGISTROS.md, sección 1). Tampoco se puede saber la
variante (A/B/C), el encapsulado ni si es una pieza preprogramada de
fábrica. Qué chip está en qué dirección lo sabe la aplicación.

## 5. Capa funcional

Salidas **0 a 7**, como el datasheet (`CLK0` a `CLK7`). En un 10-MSOP solo
existen `CLK0`–`CLK2`; las funciones aceptan las ocho (el mapa es el mismo) y
la librería no puede saber el encapsulado.

| Función | Transacciones | Efecto en el chip |
|---|---|---|
| `read_status(dev, &st)` | `R(0)` | Ninguno |
| `get_output_enable(dev, clk, &en)` | `R(3)` | Ninguno |
| `set_output_enable(dev, clk, en)` | `R(3)`, `W(3)` | **Habilita o deshabilita** la salida |
| `get_pll_freq(dev, pll, &ref, &hz)` | `R78(15)` | Ninguno |
| `set_pll_freq(dev, pll, &ref, hz)` | `R78(15)`, quizás `W(22/23)` antes, `W8(26/34)` | **Cambia el VCO** y todas sus salidas |
| `reset_pll(dev, pll)` | `R(177)`, `W(177)` | **Resetea** el PLL |
| `get_output_freq(dev, clk, &ref, &hz)` | `R78(15)` | Ninguno |
| `set_output_freq(dev, clk, &ref, hz)` | `R78(15)`, quizás `W(16+x)` antes, `W8(42+8x)`, quizás `W(16+x)` después; CLK6–7: `W(90/91)`, `W(92)` | **Cambia la frecuencia** de la salida |

(`R(n)` = un byte del registro n; `R78(15)` = una lectura de 78 bytes,
registros 15 a 92; `W8(n)` = 8 registros desde el n en una escritura.) Cada
secuencia, con el bus tomado.

- **Frecuencias en Hz, `float`**: 24 bits de mantisa. Hasta 16,7 MHz se
  expresa al hertz; a 200 MHz, en pasos de 16 Hz; un VCO de 600–900 MHz, en
  pasos de 64 Hz. Las cuentas internas: `P1`, `P2`, `P3` en enteros, la razón
  `a + b/c` como fracción exacta de enteros de 64 bits, y solo el paso a Hz
  en `double`. Sin `libm`.
- **La referencia** (`struct si5351_ref`): la frecuencia del cristal (o del
  reloj en `XA`) y la del pin `CLKIN`. El chip no las sabe. Una de las dos
  en 0 quiere decir que no está: una frecuencia que la necesita da
  `-ENODATA`. Con dos referencias (Si5351C) no hay ambigüedad: cada función
  lee qué fuente usa cada PLL (`PLLx_SRC`) y cada salida (`CLKx_SRC`).
- **`get_pll_freq`**: `fREF · (a + b/c)`, con `fREF` el cristal o
  `CLKIN / CLKIN_DIV`. En un Si5351B, el PLLB es el VCXO: da la frecuencia
  nominal, con `VC` en el centro.
- **`get_output_freq`**: sigue la cadena que dicen los registros: la fuente
  de la salida (cristal, `CLKIN`, Multisynth 0 o 4, o el propio), el PLL de
  ese Multisynth y el divisor `Rx` de la salida. Es la frecuencia que da la
  configuración, también para una salida deshabilitada o apagada. `CLKIN`
  como fuente directa se toma sin `CLKIN_DIV` (REGISTROS.md D9).
  `-ERANGE` para una configuración que el datasheet llama reservada o
  inválida.
- **`set_pll_freq`**: valida (VCO de 600 a 900 MHz, `a + b/c` de 15 a 90),
  calcula la fracción más cercana con `c` ≤ 1 048 575 y escribe los 8
  registros del divisor en una escritura. Con un divisor fraccional o impar
  pone antes `FBx_INT` = 0 (*deducción*: la AN619 p3 solo dice que con un
  entero par el modo entero "may be enabled"); con uno entero par lo deja
  como está. Lee antes el registro 15 porque la cuenta necesita saber la
  referencia del PLL. Si falla la escritura del bloque después de borrar
  `FBx_INT`, el PLL queda en modo fraccional con su divisor viejo. Riesgo:
  cambian todas las salidas de ese PLL.
  **No usarla con el PLLB de un Si5351B** (el VCXO): la AN619 (p3, p9) pide
  ahí `c` = 10⁶ fijo, y la librería elige su propio `c` y no puede saber la
  variante.
- **`reset_pll`**: pone en 1 `PLLA_RST` o `PLLB_RST`, conservando los bits
  reservados como los lee. Riesgo: las salidas de ese PLL se cortan o saltan
  hasta que engancha. **Es una función aparte**: `set_pll_freq` no resetea.
  El orden del datasheet (figura 10) es: escribir los divisores, después
  resetear los PLL, después habilitar las salidas.
- **`set_output_freq`**: usa el PLL que elige `MSx_SRC` (lo lee, con su
  frecuencia, porque la cuenta lo necesita); valida la salida (2,5 kHz a
  200 MHz) y elige el `Rx` más chico que deja el Multisynth en rango: 4 (con
  `DIVBY4`), 6, 8 o de 8 + 1/1 048 575 a 2048 en CLK0–5; par de 6 a 254 en
  CLK6–7. `MSx_INT` (CLK0–5): en 0 para un divisor fraccional o impar,
  escrito **antes** del bloque, para que nunca quede `INT` = 1 con un
  divisor fraccional (AN619 p20–p24); en 1 para el ÷4, **después** del
  bloque (AN619 p5); como está para otro entero par. Si falla una
  transferencia a mitad: en CLK0–5 puede quedar `MSx_INT` en 0 con el
  divisor viejo, o (÷4) el divisor nuevo con `MSx_INT` como estaba; en
  CLK6–7, el divisor nuevo con el `R6`/`R7` viejo. **No toca
  `CLKx_SRC`, `MSx_SRC`, `CLKx_PDN` ni la habilitación**: la salida muestra
  la frecuencia nueva solo si su fuente es su propio Multisynth. Riesgo: la
  salida cambia de frecuencia.
- **`set_output_enable`**: lee y escribe el registro 3. Lo que hace el pin
  depende además del pin `OEB` (registro 9), de `CLKx_PDN` y de un estado
  deshabilitado "nunca se deshabilita" (registros 24–25). Riesgo:
  deshabilitar detiene un reloj que puede alimentar a otros chips.

**Una función hace lo que dice su nombre y nada más.** Ningún `set_`
consulta el estado del chip para decidir si conviene: `set_pll_freq` y
`set_output_freq` leen los registros 15 a 92 solo porque sin la fuente y los
divisores no pueden hacer la cuenta, y escriben `FBx_INT`/`MSx_INT` con un
leer-modificar-escribir de un registro compartido.

### Criterios de la librería (para que el dueño los confirme)

El datasheet y la AN619 no los definen:

1. `init` da `-EAGAIN` con `SYS_INIT` = 1 y nunca `-ENODEV` (sección 4).
2. `reset_pll` conserva los bits reservados del 177 en lugar de escribir el
   `0xAC` del datasheet (REGISTROS.md D5), y el verbo es `reset_`, fuera de
   `read_`/`get_`/`set_`.
3. `set_pll_freq` y `set_output_freq` escriben el modo entero solo cuando el
   divisor lo exige; con un entero par lo dejan.
4. `set_output_freq` elige el `Rx` más chico posible y no cambia fuentes.
5. `CLKIN` como fuente directa de una salida, sin `CLKIN_DIV` (D9).
6. La fracción `b/c` es la más cercana con `c` ≤ 1 048 575 (fracciones
   continuas): exacta cuando existe (35,6 = 35 + 3/5; 12,5 = 12 + 1/2).
7. La salida mínima es 2,5 kHz, la del datasheet, y no 8 kHz (D7).

### Sin función propia (capa de registros)

| Qué | Registro, bits |
|---|---|
| Fuente de cada PLL y `CLKIN_DIV` | `PLL_INPUT_SOURCE` |
| Fuente de cada salida, PLL de cada Multisynth | `CLKx_CONTROL` b[3:2] `CLKx_SRC`, b5 `MSx_SRC` |
| Encender o apagar el driver de una salida | `CLKx_CONTROL` b7 `CLKx_PDN` |
| Corriente de salida | `CLKx_CONTROL` b[1:0] `CLKx_IDRV` |
| Inversión | `CLKx_CONTROL` b4 `CLKx_INV` |
| Estado de una salida deshabilitada | `CLK3_0_DISABLE_STATE`, `CLK7_4_DISABLE_STATE` |
| Control por el pin `OEB` | `OEB_PIN_ENABLE_CONTROL_MASK` |
| Bits retenidos y máscaras de `INTR` | `INTERRUPT_STATUS_STICKY`, `INTERRUPT_STATUS_MASK` |
| Spread spectrum | 149–161 |
| VCXO (Si5351B) | 162–164 |
| Fase inicial | `CLKx_INITIAL_PHASE_OFFSET` |
| Carga del cristal | `CRYSTAL_INTERNAL_LOAD_CAPACITANCE` |
| Fanout | `FANOUT_ENABLE` |

## 6. Pruebas de PC

`test/test_si5351.c`, sin framework y sin bus. `build.sh` la corre en
x86_64 con ASan y UBSan y contra el `.a`, y en armv7 bajo `qemu-arm`. Una
instancia "inicializada" sin chip se arma con el `magic` privado
(`src/private.h`); su bus es un buffer en cero que no es un adaptador. Un
`alarm()` de 60 s corta la prueba si una llamada se cuelga en ese bus falso.

- La tabla: **las 108 filas** comparadas campo por campo con una tabla
  esperada que genera `test/gen_rows.py` desde la sección 3 de
  `REGISTROS.md`, con reglas propias (en el script); además nombres y
  códigos únicos y cada registro documentado en exactamente un descriptor.
- Parámetros (`src/format.h`, el código que corre la capa funcional): la
  posición de `P1`, `P2`, `P3` en los 8 registros; las ecuaciones de la
  AN619 con valores hechos a mano (36 → `P1` 4096; 35 + 3/5 → 4044, 4, 5;
  34 + 254/625 → 3892, 12, 625; 6 → 256; 8 → 512; 2048 → 261632;
  8 + 1/1 048 575); 2000 divisores ida y vuelta exactos y dentro de 18/20
  bits; `P3` = 0 → `-ERANGE`; la aproximación de fracciones (exacta para
  35,6, 34,4064, 12,5, 27 + 7/9, 1406,25; π a 1e-11).
- Planes: VCO de 600 y 900 MHz desde 25 y 27 MHz, razones límite 15 y 90,
  fuera de rango `-ERANGE`; salidas con ÷4 (`DIVBY4`, `INT` en 1), 6, 8,
  impares (`INT` en 0), `R` 64 y 128, 2048, 2,5 kHz, 200 MHz, y los errores
  (7,5, 5, fuera de 2,5 kHz–200 MHz, demasiado lenta para `R` 128);
  Multisynth 6–7 con 6, 254, 256 como 128 con `R` 2, e impar, 4 o
  fraccional → `-ERANGE`.
- Imágenes de registros armadas a mano: cada fuente de salida (Multisynth
  propio, MS0, cristal, `CLKIN`, reservada, ÷4 desde el PLLB con
  `CLKIN_DIV`, MS6 con `R6`, `P3` = 0), contra un segundo decodificador
  escrito desde las descripciones de la AN619 (`ref_out_hz`); `-ENODATA`
  sin la referencia; MS6 impar o menor que 6 y `DIVBY4` = `01` → `-ERANGE`.
- Ida y vuelta: las frecuencias de la figura 11 del datasheet (125, 48,
  28,322, 74,25, 74,25/1,001, 24,576, 22,5792 y 33,3333 MHz) y 3 kHz,
  187,5 MHz y 1 MHz desde un VCO de 750 MHz con cristal de 27 MHz: plan,
  imagen y frecuencia leída, a menos de 1e-7, y los dos decodificadores
  iguales.
- Todas las funciones con una instancia en cero, con otro `magic`, sin bus y
  `NULL`: `-EINVAL`. Todos los errores de argumentos de la sección 3, con
  las salidas sin cambio; `init` con `NULL` no toca la instancia.

La AN619 no trae ejemplos numéricos de divisores: los vectores son las
ecuaciones calculadas a mano y las frecuencias de las figuras del datasheet.

## 7. Prueba en la placa

Esta sección alcanza sola para correr la prueba. Las reglas generales están
en [`docs/LAB.md`](../../docs/LAB.md) y valen también acá: ante el primer
`FAIL`, un cuelgue o una salida que esta guía no describe, **parar** y
traer lo que haya.

**Estos relojes pueden alimentar a toda la placa** (procesador, FPGA,
memorias, PHY). Una escritura equivocada puede colgarla. Por eso el único
paso que escribe toca un registro que no cambia ningún reloj.

### 7.1 Qué toca cada paso

| Paso | Comando | Qué hace en el chip | Tipo |
|---|---|---|---|
| 1 | `si5351_check -b N OPC` | **Solo lee**: los 108 registros documentados, uno por uno, y la ráfaga de los registros 15 a 92 | **Solo lectura** |
| 2 | `si5351_check -b N -m OPC` | Además escribe `INTERRUPT_STATUS_MASK` (registro 2) dos veces, **cada vez con el valor que ya tiene** | **Con acuerdo** |

Ningún paso cambia una frecuencia, resetea un PLL, ni habilita,
deshabilita o apaga una salida. El paso 2 hace primero todo lo del paso 1, y
**solo sigue si eso no tuvo ningún `FAIL`**; si no, lo dice (`the read-only
part failed: -m NOT run`, `write=not_run`) y no toca nada más. "Con acuerdo"
quiere decir el sí de la persona responsable de la placa, para ese comando y
esa vez (`docs/LAB.md`, regla 2).

**Por qué el registro 2.** Según la AN619 (p16), su único efecto es decidir
qué condiciones bajan el pin `INTR` (que solo tiene el Si5351C en 20-QFN):
no participa de ningún reloj. Reescribirlo con el mismo valor no cambia
nada que el datasheet describa. Ningún otro registro escribible cumple eso:
todos los demás tocan un reloj, una salida o los bits retenidos. Por eso no
hay un paso que reescriba, por ejemplo, la habilitación de una salida con
su mismo valor: el datasheet no dice que eso no la perturbe.

**Lo que el programa vigila por su cuenta.** Durante toda la corrida, cada
transacción pasa por un control propio del programa, que no depende de la
librería que se prueba. Con una lista propia de los registros documentados,
deja pasar solo: lecturas de un byte de un registro documentado, la lectura
de 78 bytes desde el registro 15, y escrituras solo en el paso 2, al
registro 2, con exactamente el valor que se leyó. Una transacción a otra
dirección, una lectura de un registro reservado, una que lea de más o
cualquier otra escritura **corta todo**: el programa no empieza ninguna
transferencia más (en el paso 2, una sola: relee el registro 2 para mostrar
cómo quedó). La llamada de la librería que estaba en curso termina, y en la
prueba de hilos también la que cada uno de los otros hilos ya había
empezado: pueden salir unas pocas transacciones más. Termina con `ABORTED: ...`, `state=aborted` y
`RESULT: FAIL (aborted: unexpected transaction; ...)`. La transacción que lo
dispara ya llegó al chip: el control la detecta, no la puede impedir. Y si
fallan las pruebas sin bus (vectores y argumentos), el programa **no abre el
bus**.

**Lo que queda sin probar en hardware** con esta guía: `set_output_enable`,
`set_pll_freq`, `reset_pll`, `set_output_freq` y toda escritura que no sea
el registro 2 con su mismo valor. Ninguna se puede probar sin cambiar un
reloj; habría que hacerlo en una placa donde el Si5351 no alimente nada
crítico, con un frecuencímetro, y con otra guía. La exactitud de las
frecuencias tampoco se prueba: el programa compara la librería con su
propio decodificador, no con el pin (eso es `REGISTROS.md`, M6).

### 7.2 Antes de empezar: qué averiguar en el firmware

Quien corre esta prueba tiene el código del firmware; esta guía no. Lo que
sigue **no se sabe** para ninguna placa y hay que buscarlo en el firmware (y
en sus headers de hardware), como pide `docs/LAB.md`:

1. **Qué placas** de las disponibles en el laboratorio tienen Si5351, y qué
   variante (A, B o C) y encapsulado (10-MSOP o 20-QFN). Si es una pieza
   preprogramada de fábrica, anotarlo (sin el código del número de parte).
   **Si es un 16-QFN, no se corre ningún paso**: tiene otro mapa de
   registros (AN1234), fuera del alcance de esta librería. Se informa así.
2. **En qué bus y en qué dirección** está. El Si5351 solo puede estar en
   `0x60`, o en `0x61` si es un Si5351A en 20-QFN con `A0` alto; el
   programa no acepta otra (`init` no puede identificar el chip, y en otra
   dirección leería, o con `-m` escribiría, un chip desconocido). El bus no
   tiene valor por defecto: `-b` es obligatorio. Si hay que habilitar algo
   antes (un traductor de nivel, un enable), anotarlo: el programa no lo
   hace.
3. **La frecuencia del cristal** (25 o 27 MHz según el datasheet, o la del
   reloj en `XA`) y, en un Si5351C, la de `CLKIN`. Sin eso el programa no
   calcula frecuencias.
4. **Si el firmware escribe el Si5351** al arrancar (configura PLL,
   divisores, salidas) o lo deja con la configuración de fábrica, y qué
   salidas usa y qué alimenta cada una.
5. Si el pin `INTR` (Si5351C) está conectado y a qué, y si el firmware usa
   el registro 2.

Con eso se decide:

- La placa y las opciones (`-b`, `-a`, `-x`, `-c`). En los comandos de
  abajo, `OPC` son las opciones que no son `-b`: por ejemplo `-x 25000000`,
  o `-a 61 -x 27000000`. No inventar direcciones (`docs/LAB.md`, regla 5).
- **Qué pasos corresponden. Solo se prueba lo que esa placa usa.**
  - El paso 1 se corre siempre que se sepan el bus y la dirección. Sin la
    frecuencia del cristal se corre igual, sin `-x`, y se informa que faltó.
  - El paso 2, solo si la persona responsable da el sí. Si `INTR` va a algo
    que el firmware atiende, avisarle antes.

Además:

6. Tienen que haber pasado antes, en esta placa, `toolchain_check` (dice si
   se usan los binarios dinámicos o los estáticos) e `i2c_check` del bus del
   Si5351: ver [`docs/PRUEBA_EN_PLACA.md`](../../docs/PRUEBA_EN_PLACA.md),
   pasos 1 y 3. Si no pasaron, no seguir.
7. El firmware detenido, con permiso de la persona responsable
   (`PRUEBA_EN_PLACA.md`, sección 4). Detener el firmware no detiene el
   Si5351: sus salidas siguen con lo que tienen.

### 7.3 Los binarios

Los de `prebuilt/armv7/`, que sube quien orquesta las pruebas (junto con la
fila de esta pieza en `docs/LAB.md`): `si5351_check` (dinámico) y
`si5351_check_static`, con sus sumas en `prebuilt/armv7/MD5SUMS` y el commit
del que salieron en `prebuilt/armv7/VERSION`. El programa imprime el commit
en su primera línea (`si5351_check 0.1.0+<commit> ...`), y tiene que ser el
mismo. Si los binarios no están, o el commit no coincide, parar y avisar: no
compilarlos en el lab ni usar binarios de otro lado.

Copiar los dos binarios y `prebuilt/armv7/MD5SUMS` a `/tmp` de la placa
(nunca a la SD; cómo, en `PRUEBA_EN_PLACA.md`, sección 3) y verificar:

```sh
cd /tmp
chmod +x si5351_check si5351_check_static
md5sum si5351_check si5351_check_static > si_md5.txt 2>&1
cat si_md5.txt
grep si5351_check MD5SUMS
```

Cada suma tiene que ser igual a la de su línea en `MD5SUMS`. Si no, copiar de
nuevo; no correr un binario cuya suma no coincide.

Definir `S` como en `PRUEBA_EN_PLACA.md` (paso 1): `S=` para los dinámicos,
`S=_static` para los estáticos.

### 7.4 Paso 1: solo lectura

**Qué emite.** Primero, sin tocar el bus, las pruebas de PC (tabla de
registros, divisores, chequeos de argumentos contra una instancia cuyo bus
no es un adaptador real). Después, en la dirección del chip, **solo
lecturas**:

- `si5351_init`, con el tap mirando: una lectura de un byte del registro 0,
  nada más;
- una lectura de cada uno de los 108 registros documentados, cada una de un
  byte; los que no cambian solos, dos veces;
- `get_pll_freq` de los dos PLL y `get_output_freq` de las ocho salidas: cada
  una, una lectura de 78 bytes desde el registro 15, que tiene que dar lo
  mismo que las lecturas de a un byte; el resultado, comparado con un
  segundo decodificador del programa;
- `read_status` y `get_output_enable` de las ocho salidas;
- una prueba de hilos: cuatro hilos sobre la misma instancia, cada uno con
  100 `read_status` y 100 `get_output_enable`.

**Ninguna escritura**: el programa lo comprueba con su control y lo dice en
`read_only_writes=0`.

```sh
./si5351_check$S -b N OPC > si_1.txt 2>&1; echo "exit=$?" >> si_1.txt
tail -n 20 si_1.txt
```

**Si está bien.** La primera línea es
`si5351_check 0.1.0+<hash> (i2c 0.1.0+<hash>)` y la segunda termina en
`level read_only (no writes)`. Después:

```
SUMMARY vectors_and_arguments failed=0
```

y luego (los valores son los del chip):

```
Chip at 0x60
  si5351_init, with the tap
    read 0, 1 bytes, 0
    init gives 0
  init: no write on the bus                                      ok
  init: one read of register 0, one byte, nothing else           ok
    Device Status 0x00 (bit 2 0, REVID 0)
  init: SYS_INIT 0 in what was read                              ok
  ...
      0 0x00 DEVICE_STATUS                      0x00
  ...
    108 registers read
  register layer: the 108 registers, no error                    ok
  ...
    CLK0: 0, 25000000.000 Hz
  ...
  get_pll_freq, get_output_freq: one 78-byte read from 15 each   ok
  ... the 78 bytes are the 108-register sweep's (M5)             ok
  ... results as the second decoder gives them from those bytes  ok
  ...
  read-only part: no write (guard)                               ok
  i2c_close                                                      ok
```

Y al final, las líneas `SUMMARY`:

```
SUMMARY addr=0x60 state=ok device_status=0x00 bit2=0 revid=0 init_reads=1 init_writes=0 read_only_writes=0 level=read_only write=skipped failed=0
SUMMARY status sys_init=0 lol_a=0 lol_b=0 los_clkin=0 los_xtal=0 revid=0
SUMMARY config sticky=0x.. mask=0x.. oeb=0x.. oeb_mask=0x.. pll_input_source=0x.. clkin_div=1 plla_src=xtal pllb_src=xtal disable_state_3_0=0x.. disable_state_7_4=0x.. pll_reset=0x.. xtal_cl=0x.. fanout=0x.. burst=same
SUMMARY plla p1=... p2=... p3=... fb_int=. hz=...
SUMMARY pllb ...
SUMMARY clk0 control=0x.. pdn=. ms_int=. ms_src=plla inv=. src=own idrv=8mA enabled=1 rdiv=0 ms_p1=... ms_p2=... ms_p3=... divby4=0 phoff=0 hz=...
(una línea por salida, clk0 a clk7)
SUMMARY bus=N open=ok chips_tested=1

RESULT: PASS (0 failed, level read_only)
exit=0
```

Sin `-x`, cada `hz=` dice `-ENODATA(61)` (falta la referencia) o
`-ERANGE(34)` (configuración reservada o inválida, por ejemplo una salida
sin usar con divisores en 0): **no son fallas**. Con `-x`, `hz=` es la
frecuencia que da la configuración. La configuración, las frecuencias, los
estados de `LOL`/`LOS`, `bit2` y `revid` son datos del chip, no fallas
(`bit2` y `revid` son la medición M1). Un campo que dice `NOT_READ` no se
pudo leer (barrido incompleto, ráfaga fallida o aborto): eso ya vino con un
`FAIL` antes. Los `p1`/`p2`/`p3`, `divby4`, `rdiv` y demás campos de las
líneas `pll` y `clk` salen del decodificador de bits de la librería
(`src/format.h`) aplicado a lo que leyó el barrido; solo las `hz=` se
comparan con el segundo decodificador del programa.

**Ante cada resultado malo:**

| Qué se ve | Qué hacer |
|---|---|
| `SUMMARY vectors_and_arguments failed=N`, N > 0, y `RESULT: FAIL (vectors or argument checks failed: bus NOT opened ...)` | Parar. No se tocó ningún bus. Traer `si_1.txt` |
| `RESULT: FAIL (timeout in the argument checks ...)` | Parar. Una llamada inválida llegó al bus falso (no tocó ningún chip). Traer `si_1.txt` |
| `RESULT: FAIL (bad options)` | Faltó `-b` o una opción está mal escrita. Corregir el comando según 7.2 |
| `ABORTED: ...` y `RESULT: FAIL (aborted: ...)` | **Grave**: la librería emitió algo que este paso no tenía que emitir (la línea `ABORTED` dice qué). Parar, no correr el paso 2, avisar a la persona responsable y traer la salida |
| `init: no write on the bus` FAIL, `init_writes=` mayor que 0, o `read_only_writes=` mayor que 0 | **Grave**, igual que el anterior |
| `RESULT: FAIL (nothing tested: cannot open /dev/i2c-N)` | El adaptador no se abrió: ver la línea `i2c_open:` (`-EBUSY`: ¿el firmware sigue corriendo?; `-EACCES`: falta ser root). Parar e informar |
| `RESULT: FAIL (nothing tested: no Si5351 at 0x..)` con `state=absent` | No contestó nada en esa dirección (`errno=` dice el código del NACK). ¿Bus o dirección equivocados? Parar y preguntar; no probar otras direcciones por cuenta propia |
| Ídem con `state=initializing` | `SYS_INIT` = 1: el chip estaba cargando su NVM (`device_status=` lo dice). Parar, guardar la salida e informar; no reintentar por cuenta propia |
| `... what does not change by itself reads the same twice` FAIL | Algo cambió la configuración durante la prueba: ¿el firmware sigue corriendo? Parar e informar |
| `... the 78 bytes are the 108-register sweep's` FAIL | La ráfaga de lectura dio otros bytes que las lecturas de a uno (`burst=DIFFERS_OR_NOT_READ`). Parar e informar: es un dato del chip que la librería necesita (M5) |
| `... results as the second decoder gives them` FAIL | La librería calculó distinto que el programa: la línea `second decoder` dice qué esperaba. Parar e informar |
| Cualquier otro `FAIL` | Parar e informar |

**El dato que importa:** las líneas `SUMMARY` (estado, configuración, cada
PLL y cada salida) y el bloque de registros. Si se puede medir la
frecuencia de alguna salida en el pin (frecuencímetro u osciloscopio), con
permiso, anotarla junto a su `hz=` (REGISTROS.md M6).

### 7.5 Paso 2: el registro 2 con su mismo valor (con acuerdo)

Correrlo solo si el paso 1 dio `RESULT: PASS`, con el firmware detenido y
con el sí de la persona responsable.

**Qué escribe** (solo si la parte del paso 1 no tuvo ningún `FAIL`): lee el
registro 2 una vez; el valor a escribir sale del byte que se vio en el bus.
Si no es el que leyó el barrido, **no escribe** (`write=skipped_moving`). Si
es el mismo, lo escribe **con el mismo valor**: una vez con `write_reg` (una
transacción de 2 bytes: registro, valor) y otra con `update_reg` (una
lectura y una escritura); después de cada una relee el registro y lo
compara. Si la primera no sale bien, no hace la segunda
(`write_reg failed: update_reg NOT run`).

Qué puede pasar en el chip: según la AN619, el registro 2 solo decide qué
condiciones bajan `INTR`; con el mismo valor, *se deduce* que nada cambia.
Es RAM del chip: un corte de alimentación vuelve a cargar lo de la NVM.

```sh
./si5351_check$S -b N -m OPC > si_m.txt 2>&1; echo "exit=$?" >> si_m.txt
tail -n 20 si_m.txt
```

**Si está bien.** La segunda línea termina en
`level mask_same (WRITES register 2 with its own value)`. Después de lo del
paso 1 (acá con el registro 2 en `0x00`):

```
  INTERRUPT_STATUS_MASK (-m): written twice with the value it holds
    register 2: 0 0x00 on the bus, 0x00 in the sweep
  register 2 read before writing it                              ok
      0x60 tx 02 00, rx 0:, 0
  write_reg: one write of register 2 and its value, nothing else ok
  ... reads back the same                                        ok
      0x60 tx 02, rx 1: 00, 0
      0x60 tx 02 00, rx 0:, 0
  update_reg: one read and one write of register 2, same value   ok
  ... reads back the same                                        ok
```

Y `level=mask_same write=tested failed=0` en la línea `SUMMARY addr=`, una
línea más,

```
SUMMARY write register=2 before=0x00 after=0x00
```

con `before` igual a `after`, `RESULT: PASS (0 failed, level mask_same)`,
`exit=0`.

| Qué se ve | Qué hacer |
|---|---|
| `ABORTED: write not allowed in this step ...`, `write=aborted` | **Grave**: salió una escritura con otro valor o a otro registro (la línea dice cuál). La línea `after the abort` y `SUMMARY write` dicen cómo quedó el registro 2. Parar, avisar a la persona responsable de inmediato y no arrancar el firmware hasta que decida |
| `... reads back the same` FAIL, o `before` distinto de `after` | Igual que el anterior: el registro quedó distinto. Avisar con la salida |
| `the read-only part failed: -m NOT run`, `write=not_run` | No se escribió nada. Parar e informar, como un `FAIL` del paso 1 |
| `write=skipped_moving` | No se escribió nada: el registro 2 cambió entre el barrido y la escritura. No es falla; anotar. No reintentar por cuenta propia |
| Cualquier otro `FAIL` | Parar e informar |

### 7.6 Qué traer

| Archivo | Paso |
|---|---|
| `si_md5.txt` | Verificación |
| `si_1.txt` | 1 |
| `si_m.txt` | 2, si se corrió |

```sh
cd /tmp
dmesg > si_dmesg.txt 2>&1
tar -cf si_resultados.tar si_md5.txt si_1.txt si_m.txt si_dmesg.txt
```

(sacar de la lista los que no se generaron). Y el informe con el formato de
`docs/LAB.md`: lo encontrado en el firmware (placa, variante y encapsulado,
bus, dirección, cristal y `CLKIN`, si el firmware lo configura, qué salidas
usa; sin copiar código), comando exacto, línea `RESULT`, `exit=` y todas las
líneas `SUMMARY` de cada paso; las líneas `FAIL` completas; qué pasos no se
corrieron y por qué.

Lo que el proyecto necesita de esta prueba (`REGISTROS.md`, sección 10): el
registro 0 (M1), el 177 (M2), la configuración de la pieza (las `SUMMARY
config`, `pll` y `clk`: M3), los bits reservados del bloque de registros
(M4), `burst=same` (M5), y, si se pudo medir alguna salida, su frecuencia
junto a `hz=` (M6).

### 7.7 Planilla

| ✓ | Paso | Comando | Tipo | Resultado esperado |
|---|---|---|---|---|
| ☐ | Firmware | Lo de 7.2 | — | Placa, variante, bus, dirección, cristal, `CLKIN`, salidas usadas |
| ☐ | Copia | `md5sum si5351_check si5351_check_static` | — | Iguales a `MD5SUMS` |
| ☐ | 1 | `./si5351_check$S -b N OPC` | Solo lectura | `read_only_writes=0`, `RESULT: PASS (... level read_only)` |
| ☐ | 2 | `./si5351_check$S -b N -m OPC` | Con acuerdo | `write=tested`, `RESULT: PASS (... level mask_same)` |

### 7.8 Opciones del programa

| Opción | Efecto |
|---|---|
| `-b N` | Bus `/dev/i2c-N`. **Obligatoria** |
| `-a XX` | Dirección del chip, en hex, una sola: `60` o `61`, las del datasheet. Por defecto `60` (`A0` en 0). Rechaza cualquier otra |
| `-x HZ` | Frecuencia del cristal (o del reloj en `XA`), en Hz (`25000000` o `25e6`), para calcular las frecuencias. Sin ella, no se calculan |
| `-c HZ` | Frecuencia en `CLKIN` (Si5351C), en Hz |
| `-m` | Reescribe el registro 2 con su propio valor, dos veces |

Opciones mal escritas, o sin `-b`, dan `RESULT: FAIL (bad options)` y el
uso.

## 8. Compilar

```bash
docker/run.sh ./build.sh x86_64 device/si5351    # pruebas de PC y contrato
docker/run.sh ./build.sh armv7 device/si5351     # .a y programa de placa
```

`test/gen_rows.py` regenera la tabla esperada de las pruebas cuando cambia
la sección 3 de `REGISTROS.md` (el build no lo corre).

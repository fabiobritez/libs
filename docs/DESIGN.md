# Diseño

La especificación completa y las razones de cada decisión están en
[`ideas.md`](../ideas.md). Este documento fija lo que es común a todas las
librerías: dónde va cada archivo, cómo se compila y qué forma tiene una API.
El detalle de cada librería está en su propio `LEEME.md`.

## Estructura del repositorio

```
bus/<lib>/            transportes: i2c, pmbus, spi, mmio, uart
device/<lib>/         dispositivos: uno por chip o familia
examples/reference/   aplicación de ejemplo, fuera de los paquetes
test/toolchain/       chequeo del toolchain en la placa
test/contract.c       control del contrato de dispositivos
docker/               entorno de build
build.sh              script de build
docs/DESIGN.md        este documento
PENDIENTES.md         estado y próximo paso
```

Cada librería tiene la misma forma:

```
<lib>/
  include/<lib>.h     único header público
  src/*.c             implementación
  test/test_<lib>.c   pruebas de PC, solo si hay funciones puras
  board/<lib>_check.c programa de prueba para la placa
  VERSION             una línea: 0.1.0
  DEPENDS             una librería por línea, en orden de link; puede estar vacío
  CHANGELOG.md
  LEEME.md            la API, cómo se prueba en la placa y cómo leer el resultado
```

## Build

Todo se compila dentro de la imagen de `docker/`:

```bash
docker/run.sh ./build.sh <target> <lib>
```

- `<target>` es `x86_64` o `armv7`. `<lib>` es la ruta de la librería
  (`bus/i2c`).
- El script compila primero las dependencias de `DEPENDS`. Ese archivo lista
  todas las dependencias, también las indirectas, en orden de link: para
  `device/ltc297x` es `bus/pmbus` y después `bus/i2c`.
- La salida va a `out/<target>/`: `include/`, `lib/lib<lib>.a` y `bin/`.
- En los dos targets comprueba que `VERSION` coincida con las macros del
  header y compila el header público solo, con `-std=gnu90 -pedantic`.
- En `x86_64` compila con `-std=c99 -pedantic -Wall -Wextra -Wconversion
  -Werror` y corre las pruebas de PC dos veces: con ASan y UBSan, y linkeadas
  contra el `.a`.
- En `armv7` compila con el GCC 4.8.3, corre las pruebas de PC bajo
  `qemu-arm`, verifica `nm -u` y `readelf -A`, y deja en `bin/` el programa de
  placa en dos versiones: dinámica y estática (`<lib>_check` y
  `<lib>_check_static`), con sus sumas MD5 y SHA-256.
- La versión lleva el commit: `<lib>_version()` devuelve `"0.1.0+<commit>"`.
  El script pasa el commit con `-D`; fuera de git vale `unknown`.

## Forma de una API de transporte

Los transportes que hablan con el kernel (`i2c`, `spi`, `mmio`, `uart`) se
usan igual:

- se abren por la ruta del dispositivo: `i2c_open("/dev/i2c-0", &bus)`,
  `spi_open("/dev/spidev2.0", &spi)`,
  `mmio_open("/dev/mem", 0xFF200000, 0x200000, &regs)`,
  `uart_open("/dev/ttyAL0", 115200, &uart)`;
- el handle es opaco y sale por el último parámetro;
- toda función devuelve `0` o `-errno`, y en error no cambia sus salidas;
- cada handle tiene un mutex recursivo, con `<lib>_lock` y `<lib>_unlock`
  para armar secuencias;
- el orden de los parámetros es siempre: handle, a quién, qué, salidas.

Un transporte no tiene structs públicos que declare el que llama, ni `enum`,
ni macros con argumentos.

Reglas que salieron de la primera revisión y valen para los tres:

- **Cerrar es como `close(2)` o `free`.** El que llama a `<lib>_close`
  garantiza que ningún otro hilo usa el handle, ni durante ni después. El
  `-EBUSY` que puede devolver es una ayuda para encontrar errores de uso, no
  una protección: sin un contador de referencias no hay forma de darla.
- **`<lib>_unlock` es el `unlock` del mutex recursivo**, sin contador propio.
  Soltar un handle que el hilo no tiene da `-EPERM`.
- **Un bus se abre una sola vez.** `i2c_open` y `spi_open` toman un `flock`
  exclusivo sobre el nodo, y una segunda apertura da `-EBUSY`, también desde
  otro proceso que use estas librerías. Dos handles serían dos mutex para un
  mismo bus. `mmio` no lo hace: varias ventanas sobre `/dev/mem` son el uso
  normal.
- **Un handle no se usa en el hijo después de `fork`.**
- **Lo que nadie pidió, no entra.** Un transporte solo crece, así que sacar
  es imposible y agregar es gratis. El tap y el corte están solo en `i2c`,
  que es donde la especificación los pide.

## Forma de un driver de dispositivo

Los dispositivos siguen un contrato común: una convención de nombres y
firmas, no un tipo compartido. El detalle (firmas, flags con sus valores,
qué comprueba el build) está en la sección 1 de
[`device/ltc297x/LEEME.md`](../device/ltc297x/LEEME.md), y lo controla
`test/contract.c`, que se compila y se corre una vez por dispositivo.

- Cada dispositivo tiene un archivo `CONTRACT` con el bus que usa (`pmbus`,
  `i2c`, `spi` o `mmio`) y los niveles que implementa (`registers`, `values`,
  `block`), y un `REGISTROS.md` con su tabla de registros hecha desde el
  datasheet, que se escribe y se revisa antes que el código.
- **Capa de registros**: igual en todos los chips. No vigila qué se escribe:
  los flags del descriptor le dicen a la herramienta qué es cada registro.
- **Capa funcional**: propia de cada chip, solo con lo que un uso real pide.
- **Una función hace lo que dice su nombre y nada más.** Un `set_` valida sus
  argumentos y escribe; no consulta antes el estado del chip. Si la operación
  tiene un riesgo, va comentado en una o dos frases junto a la función.
- **Conversiones que dependen de otro registro** (un rango, un modo):
  `decode` y `encode` no tocan el bus y dan `-EOPNOTSUPP`; `read_value` y
  `write_value` leen ese registro en la misma toma del bus. Nada se guarda en
  la instancia.
- El programa de placa de un dispositivo va por niveles, de solo lectura a
  escrituras, cada uno con su opción. Lleva su propia lista de lo que cada
  nivel puede emitir y aborta ante la primera transferencia que no esté en
  ella.

## Programas de placa

- No escriben a ningún chip por defecto. Lo que escribe se pide con una opción
  explícita, y el `LEEME.md` dice qué escribe y qué efecto tiene.
- Imprimen líneas con un formato fijo y terminan con `RESULT: PASS|FAIL`.
  El código de salida es 0 o 1.
- Corren también los vectores de las pruebas de PC.
- Se entregan en versión dinámica y estática, igual que `test/toolchain/`.

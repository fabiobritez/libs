# `mmio`: registros de la FPGA mapeados en memoria

Transporte para los registros de 32 bits de los componentes Avalon de la
FPGA (PIO y similares), que el Cyclone V alcanza por el bridge liviano
HPS-to-FPGA (`0xFF200000`, 2 MB) a través de `/dev/mem`. Cada handle es una
**ventana**: un rango de direcciones mapeado, y solo ese rango se puede
tocar.

- Versión: `0.1.0` (en desarrollo: la API puede cambiar hasta la `1.0.0`).
- Dependencias: ninguna (`DEPENDS` vacío). Linkear con `-lpthread`.
- Pruebas de PC en `test/test_mmio.c`, sobre un archivo común mapeado (ver
  [Pruebas de PC](#pruebas-de-pc)).

## API

```c
#include "mmio.h"

const char *mmio_version(void);                     /* "0.1.0+<commit>" */

int mmio_open(const char *path, unsigned long base, size_t size,
              struct mmio **out);                   /* "/dev/mem" */
int mmio_close(struct mmio *win);

int mmio_lock(struct mmio *win);
int mmio_unlock(struct mmio *win);

int mmio_read32(struct mmio *win, size_t offset, uint32_t *val);
int mmio_write32(struct mmio *win, size_t offset, uint32_t val);
int mmio_update32(struct mmio *win, size_t offset, uint32_t mask,
                  uint32_t val);
```

Ejemplo: un PIO en `0xFF200010` con la ventana de 16 bytes que le asignó
Platform Designer (base y tamaño sacados del diseño de la FPGA), un bit de
salida y una secuencia de dos registros.

```c
struct mmio *pio = NULL;
uint32_t in;
int r;

r = mmio_open("/dev/mem", 0xFF200010, 16, &pio);
if (r)
	return r;                    /* -EACCES, -EPERM, -EINVAL, ... */

r = mmio_read32(pio, 0x0, &in);                  /* data */
if (!r)
	r = mmio_update32(pio, 0x0, 1u << 3, 1u << 3);   /* sube el bit 3 */

if (!r)
	r = mmio_lock(pio);         /* nadie más usa la ventana hasta unlock */
if (!r) {
	r = mmio_write32(pio, 0x4, 0xff);           /* direction */
	if (!r)
		r = mmio_write32(pio, 0x0, 0x01);   /* data */
	mmio_unlock(pio);
}

mmio_close(pio);
return r;
```

### Reglas comunes

- Toda función devuelve `0` o `-errno`. **En error no escribe ninguna salida**
  (`*out`, `*val`).
- El orden de los parámetros es: ventana, offset, qué, salidas.
- Argumentos inválidos dan `-EINVAL` y **no tocan memoria**: ventana o
  salida `NULL`, offset que no es múltiplo de 4 o que cae fuera de la
  ventana.

### La ventana es la única protección

Un acceso a una dirección del bridge donde no hay componente **puede colgar
el bus del SoC** (ver [Lo que la librería no puede detectar](#lo-que-la-librería-no-puede-detectar)).
La librería no tiene forma de saber qué direcciones tienen componente: lo
único que controla es que cada acceso caiga dentro de la ventana. Por eso:

- **Abrir una ventana por componente, del tamaño exacto del componente**,
  con la base y el tamaño que Platform Designer asigna a ese componente en
  el diseño de la FPGA. El tamaño depende del componente y de cómo está
  configurado: un PIO simple ocupa 16 bytes, uno con registros de set y
  clear de bits ocupa más. Nunca el bridge entero.
- Abrir el bridge entero (`0xFF200000`, `0x200000`) funciona, pero entonces
  la ventana no protege nada: cualquier offset hasta 2 MB pasa.
- `offset` es relativo a `base`. Vale si es múltiplo de 4 y
  `offset + 4 <= size`. Cualquier otro da `-EINVAL` antes de tomar el mutex
  y antes de tocar memoria. La cuenta no desborda: `SIZE_MAX` también da
  `-EINVAL`.

### Apertura y cierre

`mmio_open(path, base, size, &win)` abre `path` y mapea `[base, base +
size)`. `base` es la dirección física (con `/dev/mem`) o la posición en el
archivo.

- **Argumentos** (todos dan `-EINVAL` sin abrir nada):
  - `base` y `size` múltiplos de 4: los registros son de 32 bits, y un
    acceso desalineado a memoria de dispositivo da una falla de alineación
    en ARM;
  - `size` distinto de cero: una ventana vacía no tiene registros;
  - el rango no da la vuelta: el último byte, `base + size - 1`, tiene que
    caber en `unsigned long`. Una ventana puede terminar justo en el tope
    (`0xFFFFF000` con `0x1000` en ARM);
  - las páginas que cubren la ventana tienen que caber en `size_t` y en
    `off_t`.
- **Solo se mapean las páginas de la ventana.** La librería vieja mapeaba
  64 MB por cada PIO. Acá se mapea desde la página que contiene `base` hasta
  la que contiene el último byte: una ventana de 16 bytes es una página de 4 KB;
  el bridge entero, exactamente 2 MB. Las pruebas lo comprueban leyendo
  `/proc/self/maps`.
- **`base` no necesita estar alineada a página.** La librería mapea desde
  la página que la contiene y suma la diferencia: el offset 0 es `base`, no
  el comienzo de la página. El resto de esa página queda mapeado (no se
  puede mapear menos que una página), pero no se alcanza por la API.
- **Offset de 64 bits.** En ARM de 32 bits `off_t` es de 32 bits con signo,
  y `0xFF200000` no entra. `src/mmio.c` se compila con
  `_FILE_OFFSET_BITS=64` (y falla al compilar si no tomó efecto), así que
  `mmap` es `mmap64`: `nm -u` de `libmmio.a` lo muestra. El que llama no
  necesita definir nada: `base` es `unsigned long`. Medido bajo `qemu-arm`:
  mapear `0xFF200000` de un archivo disperso de 4 GB funciona y los datos
  caen donde deben. (Nota: la glibc 2.19 de ARM pasa el offset al kernel
  desplazado sin signo, así que con `off_t` de 32 bits también funcionaba en
  la prueba; `_FILE_OFFSET_BITS=64` no depende de ese detalle.)
- **Flags**: `open(path, O_RDWR | O_SYNC | O_CLOEXEC)` y
  `mmap(PROT_READ | PROT_WRITE, MAP_SHARED)`. `O_SYNC` hace que `/dev/mem`
  mapee sin caché también la RAM; para las direcciones que no son RAM, como
  el bridge, Linux 4.1 en ARM ya mapea sin caché (ver [Accesos](#accesos)). `MAP_SHARED`: las escrituras van al dispositivo, no a una copia.
- **El descriptor se cierra apenas termina el `mmap`**: el mapeo guarda su
  propia referencia al archivo, y el handle no necesita el descriptor.
- **Errores**: el `errno` de `open` (`-ENOENT`, `-EACCES`, `-EISDIR`, ...) o
  el de `mmap` (`-ENODEV` si el archivo no se puede mapear, como
  `/dev/null`; `-EPERM` o `-EINVAL` si el kernel no deja mapear ese rango de
  `/dev/mem`, por ejemplo con `CONFIG_STRICT_DEVMEM`), sin cambios;
  `-ENOMEM` si no hay memoria para el handle.
- **Estados a medias**: si algo falla después de abrir, se deshace todo lo
  hecho (desmapear, cerrar), y `*out` no cambia. Las pruebas comprueban que
  un `open` fallido no deja descriptores abiertos.
- `mmio_open` **no lee ni escribe ningún registro**: mapear no genera
  accesos al bus.
- **`mmio_close` sigue el contrato de `close(2)` y `free`**: el que llama
  garantiza que ningún otro hilo usa la ventana, ni durante el cierre ni
  después. Un hilo bloqueado en la ventana mientras otro la cierra queda
  sobre memoria liberada; la librería no puede evitarlo.
- Como ayuda de depuración, **no como protección**: `mmio_close` destruye
  primero el mutex, y si la ventana sigue tomada (glibc da `EBUSY`) devuelve
  `-EBUSY` sin desmapear, y el handle sigue valiendo. Detecta algunos
  errores de uso (cerrar con la ventana tomada por el mismo hilo), no todos.
- Si no, desmapea y libera el handle siempre; un error de `munmap` se
  informa.
- **Con un archivo común** (las pruebas), la ventana tiene que estar dentro
  del archivo: el mapeo funciona igual, pero un acceso más allá del final da
  `SIGBUS`. La librería no lo controla, igual que con `/dev/mem`.

### Accesos

- **Un solo acceso de 32 bits por operación**: un `ldr` en `mmio_read32`, un
  `str` en `mmio_write32`, y en `mmio_update32` un `ldr` y después un `str`.
  El acceso es por un puntero `volatile uint32_t *` alineado: el compilador
  no lo parte, no lo repite, no lo elimina y no lo junta con otro.
  Verificado en el ensamblador del GCC 4.8.3 con `-O2` (`objdump -d` de
  `mmio.o`: un `ldr.w`/`str.w` por función, entre `pthread_mutex_lock` y
  `pthread_mutex_unlock`).
- El orden de bytes es el de la CPU: little-endian en el Cortex-A9, igual
  que el Avalon. `mmio_write32(w, 0, 0x11223344)` deja en memoria los bytes
  `44 33 22 11`; las pruebas lo comprueban releyendo el archivo con
  `read()`, también bajo `qemu-arm`.
- Toda función toma el mutex de la ventana alrededor del acceso, para que
  una secuencia bajo `mmio_lock` no se mezcle con accesos de otro hilo (un
  registro que se borra al leerlo, o un FIFO, no admite lecturas
  intercaladas).
- **La librería no agrega barreras de memoria, y entre accesos de un hilo
  no hacen falta**: según `arch/arm/mm/mmu.c` de Linux 4.1
  (`phys_mem_access_prot`), lo que no es RAM se mapea *strongly ordered*
  (`pgprot_noncached`), y esos accesos salen en el orden del programa.
- Si la aplicación necesita que una escritura **haya llegado** a la FPGA
  antes de medir un tiempo o de esperar una interrupción, o ordenar un
  acceso a la FPGA respecto de memoria normal compartida con ella (DMA),
  eso queda a su cargo.

### `mmio_update32`

`new = (old & ~mask) | (val & mask)`, con la ventana tomada: lee una vez y
escribe una vez, **siempre**, aunque el valor no cambie (con `mask = 0`
escribe lo que leyó). Así el bus ve siempre lo mismo, sin depender de los
datos.

No sirve para todos los registros: no usarla en registros con efecto al
leer (se borran al leer, sacan un dato de un FIFO) ni en registros donde
escribir 1 borra (*write-1-to-clear*, como el `edgecapture` de un PIO): la
escritura de vuelta borraría los otros bits. En esos casos, `mmio_write32`
con el valor exacto.

### Hilos y `mmio_lock`

- Cada handle tiene un mutex recursivo. `mmio_lock`/`mmio_unlock` toman la
  ventana para una secuencia de varios registros. Toda función toma la
  ventana aunque el que llama ya la tenga, así que se pueden anidar.
- `mmio_unlock` da `-EPERM` si el hilo que llama no tiene la ventana (o
  nadie la tiene): es el `EPERM` que da glibc para un mutex recursivo, sin
  contador propio.
- **Un handle no se usa en el hijo después de `fork()`**: el mapeo se
  hereda, pero el mutex puede haber quedado tomado por un hilo que en el
  hijo no existe. El hijo abre su propia ventana.
- Ninguna función de la librería toma más de un mutex.
- **Dos ventanas sobre la misma región tienen dos mutex distintos y no se
  excluyen entre sí.** La librería no lleva un registro de ventanas
  abiertas (a diferencia de `i2c`, que rechaza abrir dos veces el mismo
  adaptador): con `/dev/mem` no hay un dispositivo por componente que
  comparar, y dos ventanas pueden solaparse en parte. La aplicación abre
  una sola ventana por componente y la comparte entre sus hilos.
- Una secuencia que involucra dos componentes (dos ventanas) la arma la
  aplicación, tomando las dos ventanas siempre en el mismo orden.
- Con Go (cgo): **nunca dejar la ventana tomada entre dos llamadas cgo**. La
  secuencia entera va en una sola función C.

### Lo que la librería no puede detectar

Un acceso que el hardware no responde **no devuelve un error**. Según el
caso, en la placa:

- se cuelga la CPU esperando la respuesta (una dirección sin componente, el
  bridge en reset o la FPGA sin configurar), y con ella todo el sistema;
- o el bridge responde con error y el kernel mata el proceso con `SIGBUS`
  (un *external abort*).

La librería **no instala manejadores de señales**: un manejador de `SIGBUS`
no arregla un bus colgado, y cambiaría el comportamiento de la aplicación
entera. La protección es la ventana del tamaño exacto, con direcciones
sacadas del diseño de la FPGA.

### Por qué la ruta es un parámetro

- Misma forma que `i2c_open` y `spi_open` (`docs/DESIGN.md`).
- Permite probar la librería en el PC mapeando un archivo común. Eso **no es
  un emulador de la FPGA**: un archivo es memoria que siempre responde y
  guarda lo que se escribe. Sirve para probar los límites de la ventana, el
  mapeo, el orden de bytes y la exclusión entre hilos contra memoria real,
  no el comportamiento de ningún componente.

### Restricciones del header

- Compila solo con `-std=gnu90 -pedantic -Werror`, y como C++ (`extern "C"`).
  `build.sh` lo comprueba en cada build.
- Sin `enum`, sin macros con argumentos, sin campos de bits, sin structs
  públicos que declare el que llama, sin `typedef` de structs.
- Guard `DRIVERS_MMIO_H`. Versión en `MMIO_VERSION_MAJOR`, `_MINOR`,
  `_PATCH`.
- Compatible con cgo: tipos simples (`unsigned long`, `size_t`,
  `uint32_t`), handle opaco como puntero, sin macros que haya que llamar. El
  header no depende de `_FILE_OFFSET_BITS`: el que llama no ve `off_t`.

## Pruebas de PC

`test/test_mmio.c`, sin framework, sobre archivos temporales en `$TMPDIR`
(o `/tmp`). `build.sh` la corre con ASan y UBSan, contra el `.a`, y en
`armv7` compilada con el GCC 4.8.3 bajo `qemu-arm`. Prueba:

- errores de apertura: argumentos inválidos, desborde de `base + size`,
  ruta que no existe, directorio, `/dev/null` (falla el `mmap` después de un
  `open` bueno), archivo de solo lectura; salida sin cambio y ningún
  descriptor abierto después;
- `NULL` en cada función;
- lectura, escritura y update con máscara (máscara 0, parcial y completa),
  con el orden de bytes comprobado releyendo el archivo con `read()`;
- offsets desalineados o fuera de la ventana (`size`, `size + 4`,
  `SIZE_MAX`): `-EINVAL`, salida sin cambio y ningún byte del archivo
  cambiado;
- `base` no alineada a página y una ventana de varias páginas, con el
  tamaño mapeado comprobado en `/proc/self/maps`;
- base alta sobre un archivo disperso de 4 GB: `0xFF200000` con 2 MB,
  `0xFF200010` con 16 bytes y la última página antes de 4 GB;
- `lock`/`unlock` recursivo, `unlock` sin lock y desde otro hilo (`-EPERM`),
  `close` con la ventana tomada por el mismo hilo (`-EBUSY`, la ayuda de
  depuración);
- que `mmio_read32`, `mmio_write32` y `mmio_update32` de otro hilo esperan
  mientras la ventana está tomada y terminan después del `mmio_unlock`. El
  otro hilo avisa que arrancó antes de llamar (así la prueba no pasa por
  un hilo que todavía no corrió). Comprobado que detecta un `mmio_read32`
  sin mutex;
- 8 hilos haciendo `mmio_update32` sobre bits distintos del mismo registro
  (20000 vueltas de subir y bajar cada uno): ninguno ve su bit mal y al
  final no se perdió ninguno. (Comprobado que la prueba detecta el error:
  con `mmio_update32` sin mutex, falla.)
- **Tiempo límite**: un `alarm()` de 120 s. Un defecto de locking que
  cuelga termina con `RESULT: FAIL (timeout: a test hung)` en vez de colgar
  el build (comprobado con un `mmio_read32` que no suelta el mutex).

## Prueba en la placa: `mmio_check`

**Por defecto no accede a ningún registro de la FPGA.** Qué hace:

1. Corre las mismas pruebas de PC sobre archivos en `/tmp`. Es el único
   lugar donde corre el código que genera el GCC 4.8.3 en el Cortex-A9 de
   verdad (incluidos los 8 hilos en los dos núcleos). Usa un archivo
   disperso de 4 GB: en `tmpfs` ocupa solo las páginas escritas (unos
   pocos KB). Estas pruebas tienen el mismo tiempo límite de 120 s.
2. Abre y cierra una ventana sobre `/dev/mem` en `0xFF200000` (2 MB) y otra
   de 16 bytes en `0xFF200010`, **sin leer ni escribir**, e informa si el
   mapeo funciona y cuánto quedó mapeado según `/proc/self/maps`.
3. Solo si se pide:
   - `-r 0xADDR` lee el registro en esa dirección (se puede repetir);
   - `-w 0xADDR=0xVAL` **escribe** un registro (una sola vez).

   Cada acceso abre una ventana de 4 bytes en esa dirección, hace un
   acceso y la cierra (se mapea la página entera, pero por la API solo se
   alcanza esa palabra). Se ejecutan en el orden de la línea de comandos:
   para ver lo que escribió una `-w`, poner una `-r` de la misma dirección
   después. Antes de estos accesos se cancela el tiempo límite: un cuelgue
   ahí es del hardware, y una señal no lo arregla.

**Los números van en hexadecimal con `0x` adelante, obligatorio**
(`0xFF200010`). Cualquier otra forma no se acepta: `strtoul` leería
`0010` como octal (`0x8`), y una dirección equivocada puede no tener
componente. Las direcciones tienen que ser múltiplos de 4 y caer dentro
del bridge (`0xFF200000` a `0xFF3FFFFF`); los valores, en 32 bits. Si no, el
programa no arranca (`RESULT: FAIL (bad options)`).

### Riesgo de `-r` y `-w`

- **Leer una dirección donde no hay componente puede colgar la placa**
  entera, no solo el programa. Lo mismo si la FPGA no está configurada o el
  bridge está en reset. Leer no es inocuo: hay registros que se borran al
  leerlos.
- **Escribir cambia el hardware**: un PIO de salida mueve un pin real.
  Escribir solo con acuerdo del responsable de la placa, y sabiendo qué
  maneja ese registro.
- Las direcciones se sacan **del diseño de la FPGA** (Platform Designer:
  base del componente en el bridge liviano más el offset del registro según
  la hoja del componente), no por tanteo. Si el diseño tiene un componente
  *System ID* (`altera_avalon_sysid`), es el mejor primer registro para
  leer: el offset `0x0` tiene el ID que muestra Platform Designer.

### Opciones

| Opción | Efecto |
|---|---|
| `-r 0xADDR` | Lee el registro en `0xADDR`. Se puede repetir: `-r 0xFF200010 -r 0xFF200014` |
| `-w 0xADDR=0xVAL` | **Escribe** `0xVAL` en `0xADDR`. Una sola vez: `-w 0xFF200010=0x1` |
| `-t dir` | Directorio para los archivos temporales. Por defecto `/tmp` |
| `-d ruta` | Mapea otro archivo en vez de `/dev/mem`. Sirve para comprobar en un PC, con un archivo disperso, que `-r`/`-w` tocan exactamente la palabra pedida |

`-t` y `-d` aceptan rutas relativas y enlaces simbólicos: se resuelven con
`realpath()` antes de compararlas con `/proc/self/maps`.

### Compilar

```bash
docker/run.sh ./build.sh armv7 bus/mmio
```

Deja en `out/armv7/bin/` `mmio_check` (dinámico), `mmio_check_static` y las
sumas `mmio_check.MD5SUMS` y `mmio_check.SHA256SUMS`.

### Correr

Hace falta root (para `/dev/mem`), y permiso para correrlo. Los pasos 1 a
3 no acceden a la FPGA; el paso 4, sí.

1. Copiar `mmio_check` y `mmio_check_static` a `/tmp` de la placa. No a la
   SD.
2. En la placa:

   ```sh
   cd /tmp
   chmod +x mmio_check mmio_check_static
   md5sum mmio_check mmio_check_static
   ```

   La salida tiene que coincidir con `out/armv7/bin/mmio_check.MD5SUMS`. Usar el
   dinámico si `toolchain_check` dinámico pasó; si no, `mmio_check_static`.
3. Sin acceder a ningún registro:

   ```sh
   ./mmio_check > mmio.txt 2>&1; echo "exit=$?" >> mmio.txt
   ```

4. Solo con direcciones del diseño de la FPGA y con permiso, con el
   firmware detenido, una lectura por vez. Conviene mirar la salida en la
   consola mientras corre: si la placa se cuelga, `/tmp` se pierde con el
   reinicio, y la última línea en pantalla (`read  0x... ...` sin resultado)
   dice qué acceso fue.

   ```sh
   ./mmio_check -r 0xFF2XXXXX 2>&1 | tee mmio_r1.txt
   ```

   Y una escritura, solo con acuerdo, con la lectura antes y después:

   ```sh
   ./mmio_check -r 0xADDR -w 0xADDR=0xVAL -r 0xADDR 2>&1 | tee mmio_w.txt
   ```

   Con `tee` el código de salida es el de `tee`: vale la línea `RESULT`.
5. Traer de vuelta los `mmio*.txt`.

### Cómo leer el resultado

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS` y `exit=0` | La librería se comportó como dice este documento en todo lo que se pudo probar |
| Algún `FAIL` en las secciones de archivo (`Open errors` a `Locking and threads`) | El código del GCC 4.8.3 no hace lo mismo que en el PC: traer la salida completa |
| `RESULT: FAIL (timeout: a test hung)` | Una prueba sobre archivo se colgó (un defecto de locking): traer la salida completa |
| `create a sparse file of 4 GB ... FAIL` | `/tmp` no admite un archivo disperso de 4 GB (límite de `tmpfs` o `ulimit -f`). No es falla de la librería: repetir con `-t` en otro directorio |
| `read-only file: running as root ... (not checked)` | Normal: root abre cualquier archivo. No es falla |
| `... waits for mmio_unlock` con `FAIL` o `FINISHED while held` | Una función no respetó el `mmio_lock` de otro hilo: falla grave, avisar |
| `threads: ...` con `FAIL` | Se perdió una actualización entre hilos: falla grave, avisar |
| `final register 0x........ (expected 0xA50000FF)` | El valor final de la prueba de hilos. Distinto de lo esperado = actualización perdida |
| `open the whole bridge (2 MB) ... FAIL` con `-EACCES` | Falta permiso: correrlo como root |
| `... FAIL` con `-EPERM` o `-EINVAL` | El kernel no deja mapear ese rango de `/dev/mem` (`CONFIG_STRICT_DEVMEM` o el rango reservado por un driver). Es el dato a traer |
| `/proc/self/maps: N bytes ... mapped` | Tiene que ser `2097152` (2 MB): no se mapeó de más |
| `... maps one page` | La ventana de 16 bytes ocupa una página, no 64 MB como la librería vieja |
| `read  0xFF2..... = 0x........` | El valor leído. Comparar con lo esperado según el diseño (el ID del System ID, el estado de un PIO) |
| `read  0xFF2..... ...` y nada más, o la placa colgada | Ese acceso no tuvo respuesta: no hay componente en esa dirección, la FPGA no está configurada o el bridge está en reset |
| `Bus error` (el proceso muere) | El bridge respondió con error a ese acceso (`SIGBUS`) |
| `write 0xFF2.....: 0` | La escritura salió. Lo que hizo, lo dice la `-r` siguiente o el hardware |
| `RESULT: FAIL (bad options)` | Opciones mal escritas, un número sin `0x`, o una dirección fuera del bridge o desalineada: la salida muestra el uso |

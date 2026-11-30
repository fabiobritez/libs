# Prompt: librerías de drivers para las EVB, desde cero

Tu tarea es escribir librerías de drivers en C para placas de evaluación (EVB).
Empiezas sin código previo. Puedes buscar en internet y leer datasheets, hay un repo publico con los devices para los cuales vamos a hacer los drivers: 
https://github.com/fabiobritez/pdf2llm



 No hay emuladores ni modelos de los chips: todo se prueba directamente en la placa, a medida que se desarrolla. En el PC solo se prueban las funciones puras (formatos, CRC, PEC).
No tienes acceso a la placa: las pruebas las hace una persona con lo que tú le prepares.

## 1. Dónde van a correr

**La placa (medido):**

- SoC Intel/Altera Cyclone V: 2× Cortex-A9, armv7-a, hard-float (VFPv3, NEON), 1 GB de RAM.
- Linux 4.1 (Buildroot 2015.11), glibc 2.19, BusyBox 1.24. Sin compilador, sin Python 3, sin internet.
- `/tmp` es tmpfs. El reloj arranca en 1970.
- I2C con `i2c-dev`:
  - `/dev/i2c-0` y `/dev/i2c-1`: DesignWare (del HPS). `I2C_FUNCS = 0x0C7E0003`.
  - `/dev/i2c-2` y `/dev/i2c-3`: OpenCores (en la FPGA). `I2C_FUNCS = 0x0EFF0009`.
- Ningún adaptador hace SMBus block read. El DesignWare tampoco hace quick command. El PEC del kernel no funciona con `I2C_RDWR`.
- SPI con `spidev`: `spidev0.0` y `spidev1.0` (DesignWare, modo 1) y `spidev2.0` (Altera, modo 0, 20 MHz).
- FPGA: registros por `/dev/mem`, en el bridge liviano `0xFF200000` (2 MB). Un acceso a una dirección sin componente puede colgar el bus del SoC.
- La librería vieja usaba `flock` por dispositivo, y eso no excluye entre hilos del mismo proceso.

**Quién usa las librerías:**

| Consumidor | Compilador | Qué condiciona |
|---|---|---|
| Firmware de la placa (C, lo mantiene otro equipo) | GCC 4.8.3 Linaro 2014.04 (`arm-linux-gnueabihf`, `ld 2.24`), dialecto por defecto `gnu90-99` | Los `.a` tienen que linkear con ese `ld`. Los headers públicos compilan con `-std=gnu90` |
| `board_debug`: herramienta de bring-up, corre en la placa. El lenguaje está abierto (C o Go con cgo) y se decide con una prueba de concepto de cada uno | Si es Go: GCC 10.5 de crosstool-ng (glibc 2.19, armv7-a, vfpv3-d16, hard-float), link estático. Si es C: el mismo GCC 4.8.3 | Las librerías se mantienen compatibles con cgo para no cerrar esa opción: cgo no ve macros con argumentos. El tamaño de un `enum` no es fijo. Go reserva las instancias con `C.calloc`. C nunca llama a Go. Ningún lock de C queda tomado entre dos llamadas cgo |
| PC x86_64 (Linux) | GCC o clang del host | Pruebas de las funciones puras, con ASan y UBSan |

El firmware y `board_debug` nunca corren a la vez. No hace falta coordinación entre procesos.

Estas librerías reemplazan a las que hoy tiene el firmware en su repositorio. El firmware borra su `i2c` viejo en el mismo cambio en que incorpora las nuevas, y migra todo de una vez: el código viejo y el nuevo nunca se linkean en el mismo binario. Por eso los nombres van sin prefijo de proyecto.

## 2. Qué construir

Librerías estáticas en C99, versionadas una por una con SemVer:

- **Transportes (`bus/`)**: `i2c`, `pmbus` (sobre `i2c`), `spi`, `mmio`, `uart`.
- **Dispositivos (`device/`)**: una librería por chip o por familia compatible.
- **Ejemplo (`examples/reference/`)**: una aplicación de ejemplo, solo para la placa de interés. No es una librería: va separada, no se versiona como API ni entra en los paquetes. Contiene la descripción de la placa y el uso de cada dispositivo.

Orden: primero los transportes (`i2c`, `pmbus`, `spi`, `mmio`). Después los dispositivos, uno a uno: `ltc297x` (LTC2975, después LTC2972), `max31730`, `tps6287` y luego los demás (SX1509B, EMC2305, Si5351, AD5593R, ADS7953). Cada pieza se prueba en la placa antes de pasar a la siguiente.

## 3. Decisiones

Arquitectura:
- El codigo para usarlo (digamos, api o codigo que usan los otros programas deben ser legibles y comprensibles por humanos, y algo estandarizados para que elimine friccion).
- Un dispositivo incluye solo transportes, nunca otro dispositivo. No hay una librería base común.
- Un transporte solo crece: no se saca ni se cambia una función, un campo o un valor. Por eso un transporte no tiene structs públicos que declare el que llama.
- La regla anterior rige desde la `1.0.0` de cada transporte, que es la versión que adopta el firmware. Durante el desarrollo el transporte va en `0.x` y su API puede cambiar. Antes de la `1.0.0` de `i2c` tiene que haber pasado por la placa:
  - el `errno` de NACK medido en DesignWare y en OpenCores;
  - un chip PMBus funcionando (LTC2975): PAGE, PEC y block read;
  - un chip I2C que no sea PMBus (MAX31730 o TPS6287);
  - `board_debug` linkeando las librerías y usando el tap.

  `spi` y `mmio` siguen el mismo criterio, cada uno con su primer chip.
- Los drivers son simples y siguen los patrones de Linux y POSIX.
- No hay capa de placa en las librerías. Todo lo que es de una placa vive en la aplicación: qué chip está en qué bus y dirección, nombres de red, nominales, límites en % del nominal y pines de selección. Las librerías reciben valores del chip (canal, voltios).
- La descripción de una placa es fácil de leer al lado del esquemático: nombres de red y unidades en el nombre del campo. `examples/reference/` muestra cómo se escribe.

API:

- Handle opaco por bus (`struct i2c *`), pasado por puntero. Se abre con `i2c_open`.
- Las funciones devuelven `0` o `-errno`. El `errno` del kernel llega sin cambios. En error, las salidas no cambian.
- Un mutex recursivo por bus. `i2c_lock` y `i2c_unlock` toman el bus para una secuencia.
- `i2c_lock` es el mecanismo de composición. Una secuencia que involucra algo fuera del bus (un pin de la FPGA que selecciona un chip, un enable) la arma la aplicación entre `i2c_lock` y `i2c_unlock`. La librería no conoce muxes ni selecciones. Toda función de transporte y de dispositivo funciona con el bus ya tomado por el que llama. Si `board_debug` es Go, esa secuencia va en una sola función C, porque no puede quedar un lock tomado entre dos llamadas cgo.
- Todo pasa por una sola función `i2c_xfer(b, addr, tx, tx_len, rx, rx_len)`, que hace un solo `ioctl(I2C_RDWR)`: escribe, START repetido, lee. Las funciones SMBus (byte, word LSB primero, send byte, block read) se arman encima.
- Block read: leer `1 + max` bytes en una sola transferencia. Si el byte de cantidad es mayor que `max`, da `-EMSGSIZE`.
- Funciones para herramientas: un tap llamado después de cada transacción con el bus tomado (para el log de `board_debug`), y un corte que devuelve `-ESHUTDOWN` sin tocar el bus después de N timeouts seguidos.
- Reglas del tap:
  - la librería ofrece solo el callback. Guardar, filtrar o mostrar el log es de la aplicación;
  - el callback es una función C, nunca Go;
  - se llama con el bus tomado: tiene que ser corto y no puede llamar al bus;
  - los punteros a `tx` y `rx` valen solo durante la llamada: el que quiera guardarlos, los copia;
  - hay un solo tap por bus, y pasar `NULL` lo saca.
- `spi` tiene un tap con las mismas reglas, llamado después de cada transferencia. No tiene corte: en SPI el chip no contesta ACK ni hace esperar, así que no hay timeouts que contar. `mmio` no tiene tap ni corte hasta que la herramienta de bring-up lo pida.
- `uart` es un flujo de bytes sobre una tty (`termios`), sin protocolo: abre en modo crudo, 8N1, sin control de flujo, a una velocidad estándar, y la relee (`-EOPNOTSUPP` si el driver no la guardó). Escribir entrega todo al kernel; `uart_drain` espera aparte. Leer tiene un tiempo total, y vencerlo no es error: devuelve los bytes que llegaron. Tiene tap; no tiene corte.

`pmbus`:

- No guarda estado por dispositivo. Cada función recibe bus, dirección, flags (`PMBUS_PEC`) y página.
- Sin caché de PAGE: cada llamada paginada toma el bus, escribe PAGE, hace la operación y suelta el bus. Si PAGE falla, la operación no se hace.
- PEC por software (CRC-8, polinomio 0x07; incluye los bytes de dirección con su bit R/W). Un PEC malo da `-EBADMSG`.
- `poll_byte` espera un bit. Si no llega, da `-EBUSY`, no `-ETIMEDOUT`: ese código quiere decir bus trabado. Los tiempos se miden con `CLOCK_MONOTONIC`: el reloj de la placa arranca en 1970 y puede saltar cuando se pone en hora.
- Formatos L11 y L16 en `float`, sin `libm`. Decodificar es exacto. Codificar redondea, y fuera de rango da `-ERANGE`. DIRECT no se implementa: ningún chip de la lista lo usa, y se agrega cuando uno lo pida.

Dispositivos:

- Cada dispositivo tiene dos capas. La de registros es uniforme: sirve a las herramientas y como salida de escape. La funcional es propia de cada chip y es la que usa normalmente la aplicación.
- Capa de registros: un contrato común. Es una convención de nombres y firmas, no un tipo compartido: mismas funciones, mismos parámetros y mismos campos en el descriptor de registro; solo cambia el prefijo. Así la herramienta trata a todos los chips igual: con una plantilla de binding por chip si es Go, o con una tabla de funciones armada por macro si es C. Cada chip implementa los niveles que le corresponden:

  | Nivel | Funciones | Chips |
  |---|---|---|
  | Siempre | `init(dev, bus, addr)` | todos |
  | Mapa de registros | `reg_count`, `reg_at`, `reg_find`, `read_reg`, `write_reg`, `update_reg` | todos menos ADS7953 y M24C64 |
  | Valores físicos | `decode`, `encode`, `read_value`, `write_value` | LTC297x, MAX31730, TPS6287, EMC2305 |
  | Bloques | `read_block` | solo PMBus |

  `init` recibe el bus y la dirección del chip, en I2C y en SPI (la dirección es un dato fijo de la instancia); un chip SPI que no se direcciona la recibe igual, en 0. El descriptor de registro tiene nombre, unidad, código, tamaño, máscara de páginas y flags. Un chip sin páginas recibe igual el parámetro `page`, que vale 0.
- El contrato se controla compilando: un archivo común (`test/contract.c`) se compila una vez por chip en el PC y falla si una firma se desvió.
- El contrato se revisa con cada chip nuevo, hasta que el firmware adopte las librerías. Se da por cerrado cuando un chip que no sea PMBus entra sin cambiarlo.
- Capa funcional: funciones con nombre, propias de cada chip, pensadas en términos de lo que el chip hace y no de sus registros (leer la tensión de un canal, telemetría de un canal con una sola PAGE, historia de picos, fijar una frecuencia). Una función puede traducir un solo registro o agrupar varias transacciones. Reglas:
  - se arma sobre la capa de registros de la misma librería y da las mismas garantías: `0` o `-errno`, salidas sin cambio en error, y el bus tomado durante toda la secuencia;
  - habla en términos del chip (canal, voltios, hertz), no de la placa: los nombres de red y los límites en % del nominal son de la aplicación;
  - verbos fijos: `read_` para una medición, `get_` y `set_` para configuración. Una función hace lo que dice su verbo;
  - se agrega cuando un uso real la pide. No se genera una función por registro: lo que no tiene función se alcanza con `read_value` y `write_value`.
- La capa funcional no entra en el contrato: la herramienta la usa con código propio por chip.
- La aplicación declara la instancia. Un campo `magic` dice que `init` funcionó. Una instancia sin `magic` da `-EINVAL`.
- `init` solo lee: identifica el chip y da `-ENODEV` si no coincide. No escribe PAGE ni `CLEAR_FAULTS` ni configuración. Se usa para descubrir chips en direcciones desconocidas, y una escritura a ciegas puede escribir una EEPROM.
- Valores en `float`, en la unidad del datasheet (V, A, W, °C, ms, mΩ).
- El dispositivo no reserva memoria, no abre archivos y no tiene mutex propio. Usa el mutex del bus. Tampoco duerme por su cuenta: cuando hay que esperar al chip, la espera vive en `pmbus` (`poll_byte`). Toda función es segura con varios hilos sobre la misma instancia.
- Lo que conecta un chip con otro (un pin de selección, un enable) lo resuelve la aplicación, no el driver.

## 4. Convenciones

- C99 dentro de lo que compila GCC 4.8.3: sin `stdatomic.h`, sin `_Generic`, sin VLA, sin recursión.
- Headers públicos: compilan con `-std=gnu90 -pedantic`. No tienen `enum`, macros con argumentos ni campos de bits. Tienen `extern "C"`.
- Include guards `DRIVERS_<NOMBRE>_H`.
- Los nombres van sin prefijo de proyecto. Requisito de uso: estas librerías no se linkean en un binario que todavía tenga el `i2c` viejo del firmware (sección 1).
- El nombre de la librería es también el prefijo de su API: `libi2c.a`, `i2c_open`, `I2C_VERSION_MAJOR`. Los structs no tienen `typedef`.
- Versión en macros del header y en `<lib>_version()`, que devuelve `"1.0.0+<commit>"`.
- Lo que no es público es `static`.
- En el PC se compila con `-std=c99 -pedantic -Wall -Wextra -Wconversion -Werror`.
- Código y comentarios en inglés. Un comentario dice la intención, un límite o una razón. Documentación en español.

## 5. Trampas del hardware

- NACK: el `errno` depende del adaptador. DesignWare da `-EREMOTEIO` y OpenCores probablemente `-EIO`. Está sin medir: no asumas un solo código.
- Bus trabado: un chip I2C puro (Si5351, SX1509B, EEPROM) que queda tirando SDA a 0 no se recupera solo. Un chip SMBus suelta el bus solo al vencer su timeout: 25 a 35 ms en general, y 200 a 280 ms en un LTC2975 con el timeout largo, que es su valor de fábrica. El EMC2305 trae el timeout deshabilitado de fábrica. El timeout del adaptador es de alrededor de 1 s, así que escanear un bus trabado tarda unos 112 s.
- Escaneo: usar lecturas de un byte, como `i2cdetect -r`, y no quick command. Excepción: en una dirección donde puede haber un LTC2975 (`0x5C` a `0x64` con la base de fábrica), una lectura de un byte suelta es un comando mal formado: el chip marca `STATUS_CML` y baja `ALERTB`. Ahí se lee un registro sin efectos (`MFR_COMMON`). Tampoco se lee `0x0C`, la dirección de alerta de SMBus.
- Chips detrás de un traductor de nivel con enable: si el enable está bajo, el chip no responde aunque tenga alimentación. Distinguir "ausente" de "bloqueado" es tarea de la aplicación, que conoce el enable: la librería solo informa el NACK.
- Varios chips en la misma dirección: en una placa hay tres AD5593R en `0x10`, separados por un pin `A0` que maneja la FPGA. La aplicación selecciona el chip y habla con él bajo `i2c_lock` (sección 3).
- LTC2975 (tiene 130 comandos; la tabla completa, con la página del datasheet de cada dato, está en `device/ltc297x/REGISTROS.md`):
  - Responde también en la dirección global `0x5B`.
  - `MFR_SPECIAL_ID` vale `0x0226` según el datasheet, que no dice qué bits identifican al chip. La máscara `0xFFF0` (`0x0220` en el LTC2975, `0x0310` en el LTC2972) es la que usa el driver de Linux.
  - `VOUT_MODE` es fijo: L16 con exponente −13.
  - El chip acepta PEC con el bit `pec_en` de `MFR_CONFIG_ALL` en 0 ("PEC is accepted but not required"). El driver usa PEC siempre: así no depende de ese bit, e `init` no tiene que leerlo. Qué hace el chip con una escritura sin PEC cuando `pec_en` está en 1 no figura en el datasheet: medirlo en la placa.
  - Mientras está ocupado da NACK al byte de comando de todo menos `MFR_COMMON`, y además deja marcada una falla BUSY y baja `ALERTB`. Esperar el bit "not busy" antes de cada escritura, y después de un comando lento esperar de nuevo: con el bus tomado en los comandos de RAM, y con el bus libre en los de EEPROM.
  - Tiempos de ocupado: solo `STORE_USER_ALL` tiene un máximo (4,1 s). Los comandos de RAM tienen valores típicos (menos de 500 µs), sin máximo: el tiempo de espera lo elige el driver con margen.
  - El chip se pone ocupado por su cuenta unos 20 ms cuando guarda un fault log (al apagarse un canal por falla). Mirar `MFR_COMMON` antes no alcanza: ante un NACK, el driver vuelve a leer `MFR_COMMON` antes de dar el chip por ausente.
  - `CLEAR_FAULTS`, un reset y el encendido de un canal borran `MFR_*_PEAK` y `MFR_*_MIN`. Si se quiere historia de picos, el driver la guarda en la instancia.
  - El datasheet dice que `MFR_VOUT_PEAK` vuelve a "0xF800 (0.0)", pero en L16 eso es 7,75 V. Medirlo en la placa.
  - Timeout de SMBus: 25 ms típico y 35 ms máximo, o 200 y 280 ms con el timeout largo, que es el valor de fábrica de `MFR_CONFIG_ALL`. Leer `MFR_FAULT_LOG` (255 bytes) puede pasar el corto.
- El firmware viejo usaba pausas fijas (`usleep(200)` y `usleep(1000)`) después de escribir las ganancias de calibración. Reemplazarlas por la espera de `MFR_COMMON`.
- Errores de la librería vieja que no hay que repetir:
  - usar un handle que no abrió;
  - mapear 64 MB por cada PIO: mapear solo las páginas de la ventana;
  - perder el error de PAGE y devolver el dato de otra página;
  - devolver un código de error fijo en vez del `errno`;
  - pasar structs de bus por valor;
  - una función "set" que en realidad leía.

## 6. Datos de una placa de referencia

Sirven para los ejemplos y la prueba en la placa:

| Bus | Chip | Dirección |
|---|---|---|
| `i2c-0` | LTC2975 A, B, C (4 canales cada uno) | `0x5C`, `0x5F`, `0x62`. Para C, el emulador del firmware usa `0x5E`: confirmar |
| `i2c-0` | MAX31730 (temperatura local y 3 remotas) | `0x1C` |
| `i2c-1` | TPS6287 (VDDC de DSP0, DSP1, DSP2) | `0x44`, `0x47`, `0x46` |
| `i2c-1` | SX1509B, EMC2305 | `0x3E` y `0x3F`, `0x4D` |
| `i2c-2` | Si5351, EEPROM del módulo óptico | `0x60`, `0x50` |

Configuración actual del firmware para cada canal del LTC2975:

- Límites en función del nominal: OV fault ×1,40, OV warn ×1,37, UV warn ×0,63, UV fault ×0,60, margin ×1,35 y ×0,65, power good ×0,96 y ×0,94, `VOUT_MAX` ×1,8 (el ejemplo usa ×1,40, igual a la falla OV: decisión del 2026-11-30).
- `TON_RISE` 20 ms, `TON_MAX` 30 ms, OT 100 y 95 °C, UT −40 °C, `VIN_ON` 3,1 V y `VIN_OFF` 2,9 V.
- Nominales: VDDC 0,55 V, VDDM 0,75 V, VDDA12 1,2 V, VDDA18 1,8 V.

Todos son valores de referencia de una aplicación: van en el ejemplo, nunca fijos en una librería. Una librería solo fija lo que sale del datasheet de su chip.

TPS6287: la variante que se usa en general es `TPS6287B30LA0WRZVR` (30 A, sufijo LA0). `VSET = (V - 0,4) / paso`. El paso depende del rango de `CONTROL2[3:2]`: es 2,5 mV en el rango `01`, que es con el que arranca la LA0, y ahí `VSET` vale 60 para 0,55 V. En otro rango, ese mismo 60 es 0,475 V o 0,70 V: toda conversión entre `VSET` y voltios lee antes el rango del chip. El pin EN a veces va fijo y a veces lo maneja otro pin. El pin PG a veces va solo a un LED y a veces además a un pin que lo monitorea; cambiar la tensión por I2C puede bajarlo un instante, y qué se hace con eso es asunto de la aplicación.

## 7. Pruebas y build

- No hay emuladores: lo que toca un bus se prueba en la placa (sección 8). En el PC solo se prueban las funciones puras: formatos, CRC-8 y PEC.
- Cada librería con funciones puras tiene `test/test_<lib>.c`, sin framework externo. Cada prueba de PC corre dos veces en x86_64: con ASan y UBSan, y linkeada contra el `.a`. Corre además compilada con el GCC 4.8.3, bajo `qemu-arm`.
- Cada librería tiene además un programa de prueba para la placa. Prueba cada función pública e incluye errores pasados sin cambio, salidas que no cambian en error, `init` que no escribe (comprobado con el tap) y varios hilos con páginas distintas sin ninguna lectura de la página equivocada. Corre también los vectores de las pruebas de PC (CRC-8, PEC, L11, L16): es el único lugar donde se prueba el código que genera el GCC 4.8.3.
- Pruebas de formatos: los 65536 códigos L11 y L16, y los ejemplos del datasheet. Vectores:
  - CRC-8 de `"123456789"` = `0xF4`;
  - PEC de `B8 00 01` = `0xBC`;
  - L11 `0xD280` = 10,0, `0xBA00` = 1,0, `0x8000` = 0;
  - L16 `0x2000` = 1,0 V.
- Un script de build compila una librería y sus dependencias en orden (archivo `DEPENDS`) para un target. Comprueba que `VERSION` coincida con el header, compila cada header público solo con `gnu90`, y en x86_64 corre las pruebas de PC y el control de contrato de cada dispositivo.
- Entorno de build: la imagen Docker de `docker/`, que se usa con `docker/run.sh <comando>`. Trae el GCC 4.8.3 Linaro 2014.04 con su glibc 2.19, el GCC del PC con ASan y UBSan, y `qemu-arm` para ejecutar binarios ARM en el PC. El archivo de Linaro ya no está en línea: `docker/fetch-toolchain.sh` baja el toolchain del Wayback Machine y comprueba su SHA-256.
- Target armv7: se compila con el GCC 4.8.3 de esa imagen. Verificar:
  - `nm -u` solo muestra glibc 2.19, pthread y `__aeabi_*`;
  - `readelf -A` muestra hard-float (`Tag_ABI_VFP_args`).

  Si puedes armar crosstool-ng con la configuración de la sección 1, prueba también el link con GCC 10.5.
- Orden de link: dispositivo, `pmbus`, `i2c`, `-lpthread`. Linkear los `.a` por ruta y no con `-li2c`: el paquete `libi2c-dev` de i2c-tools instala otro `libi2c.a`.
- Un tag por librería (`i2c/v1.0.0`) y un `CHANGELOG.md` por librería. Un paquete `.tar.gz` por target con `include/`, `lib/`, `VERSION` y sha256. El `VERSION` del paquete lista la versión de cada librería: es la combinación que se probó en la placa. El ejemplo no va en los paquetes: se entrega aparte, como código fuente. El repositorio de paquetes (Artifactory) todavía no está definido.

## 8. Prueba en la placa (la hace una persona)

Antes de la primera librería se corre `test/toolchain/`: un programa que no toca ningún bus y confirma que un binario del GCC 4.8.3 arranca en la placa (instrucciones en su `LEEME.md`).

La placa es el único lugar donde se prueban los buses y los chips. Para cada librería, prepara el programa de prueba y las instrucciones para correrlo. El primero, el de `i2c`, es de solo lectura. El programa:

- lee la identidad de los chips;
- mide el `errno` de un NACK en cada adaptador;
- <!-- TODO: texto no visible en las fotos (línea cortada por el panel de la terminal y parte no fotografiada). Completar desde el original. -->

<!-- TODO: falta un tramo entre la foto 9 y la foto 10. -->

- Copiar a `/tmp` y no a la SD.
- Detener el firmware antes, y solo con permiso.
- No hacer escrituras a chips sin acuerdo: en un LTC2975, una escritura cambia una tensión real.

## 9. Forma de trabajar

- Antes de codificar un chip, escribe la tabla de registros desde el datasheet.
- La capa funcional de un chip sale de su datasheet: ofrece lo que el chip hace, en unidades físicas, no lo que usa una placa ni lo que hace hoy el firmware. Todo el chip queda alcanzable por la capa de registros; la capa funcional se amplía cuando una aplicación lo pide.
- Antes de dar por terminada la capa funcional, escribe el fragmento de `examples/reference/` que la usa. El ejemplo muestra el uso con valores de referencia; no define qué funciones hay.
- Mantén tres documentos:
  - `docs/DESIGN.md`: especificación y razones;
  - `PENDIENTES.md`: estado y próximo paso;
  - `CHANGELOG.md` de cada librería.
- Pregunta al usuario antes de cambiar una decisión de la sección 3.
- Los datos de la sección 6 son de referencia, de ninguna placa en particular. Cuando uno queda fuera de lo que especifica el datasheet, se anota junto al valor en el ejemplo; no es una pregunta para el usuario.
- Referencias útiles:
  - kernel de Linux: `Documentation/i2c/dev-interface`, `i2c/fault-codes`, `drivers/hwmon/pmbus/pmbus_core.c`, `ltc2978.c`;
  - especificaciones: PMBus 1.3 partes I y II, SMBus 3.x, NXP UM10204;
  - ADI: LTpowerPlay y Linduino (`LT_PMBus`), nota AN135.

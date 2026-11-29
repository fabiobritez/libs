# Chequeo del toolchain en la placa

`toolchain_check` confirma que un binario compilado con el GCC 4.8.3 del
proyecto arranca y funciona en la EVB. Es el paso previo a cualquier librería.

No abre ningún bus ni dispositivo: solo prueba el entorno de C (cargador
dinámico, glibc, hard-float, pthread, relojes) e informa cómo ve el sistema.
Por eso **no hace falta detener el firmware** para correrlo.

## Compilar

Desde la raíz del proyecto:

```bash
docker/run.sh test/toolchain/build.sh
```

Deja en `test/toolchain/out/`:

| Archivo | Para qué |
|---|---|
| `toolchain_check` | Binario para la placa, linkeado dinámico |
| `toolchain_check_static` | El mismo, linkeado estático |
| `toolchain_check_pc` | Versión de PC, con ASan y UBSan |
| `MD5SUMS`, `SHA256SUMS` | Para comprobar la copia |

El script ya corre los tres en el PC (los de ARM bajo `qemu-arm`) y corta si
alguno falla.

## Correr en la placa

1. Copiar `toolchain_check` y `toolchain_check_static` a `/tmp` de la placa.
   No a la SD.
2. En la placa:

   ```sh
   cd /tmp
   chmod +x toolchain_check toolchain_check_static
   md5sum toolchain_check toolchain_check_static
   ./toolchain_check > check_dyn.txt 2>&1; echo "exit=$?" >> check_dyn.txt
   ./toolchain_check_static > check_static.txt 2>&1; echo "exit=$?" >> check_static.txt
   ```

   La salida de `md5sum` tiene que coincidir con `out/MD5SUMS`.
3. Traer de vuelta `check_dyn.txt` y `check_static.txt`.

## Cómo leer el resultado

| Qué se ve | Qué significa |
|---|---|
| `RESULT: PASS` en los dos | El toolchain sirve tal como está |
| El dinámico da `not found` y el estático pasa | En la placa falta `/lib/ld-linux-armhf.so.3` o la glibc no coincide. Los programas de prueba se linkean estáticos |
| `Illegal instruction` | Los flags de CPU no coinciden con el procesador |
| Ninguno arranca | Revisar la copia con `md5sum` |
| Algún `FAIL` en `Checks` | El binario corre pero calcula mal: avisar antes de seguir |

La sección `System` no aprueba ni desaprueba, solo informa:

- los nodos `/dev/i2c-*`, `/dev/spidev*` y `/dev/mem` deberían figurar
  presentes;
- un reloj de pared cercano a 0 es normal: la placa arranca en 1970.

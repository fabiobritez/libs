# Librerías de drivers para las EVB

Librerías estáticas en C99 para placas de evaluación con SoC Cyclone V y
Linux 4.1: transportes (`i2c`, `pmbus`, `spi`, `mmio`) y un driver por chip.

- [`ideas.md`](ideas.md): especificación y decisiones.
- [`docs/DESIGN.md`](docs/DESIGN.md): estructura del repositorio y build.
- [`PENDIENTES.md`](PENDIENTES.md): estado y próximo paso.
- [`DUDAS.md`](DUDAS.md): lo que está sin responder, y quién lo puede responder.
- [`docs/PRUEBA_EN_PLACA.md`](docs/PRUEBA_EN_PLACA.md): cómo correr las pruebas en la EVB.
- [`docs/LAB.md`](docs/LAB.md): reglas para quien corre las pruebas en el laboratorio, y formato del informe.

## Compilar

Hace falta Docker. La primera vez se arma la imagen con el GCC 4.8.3 del
firmware:

```bash
docker/run.sh ./build.sh armv7 bus/i2c
```

Los binarios para la placa quedan en `out/armv7/bin/`. Cada librería explica
en su `LEEME.md` cómo correr su prueba en la placa.

## Probar en la placa sin compilar

En `prebuilt/armv7/` están los programas de prueba ya compilados. Alcanza con
clonar el repositorio, copiarlos a `/tmp` de la placa y seguir
[`docs/PRUEBA_EN_PLACA.md`](docs/PRUEBA_EN_PLACA.md).

#!/bin/sh
# Runs a command inside the build image, with the project mounted at /work.
# Usage: docker/run.sh [command...]     (no command: interactive shell)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
image=evb-drivers-build

if ! docker image inspect "$image" >/dev/null 2>&1; then
    "$here/fetch-toolchain.sh"
    docker build -t "$image" "$here"
fi

tty=
[ -t 0 ] && tty=-it

[ $# -eq 0 ] && set -- bash

# Files created inside belong to the calling user, not to root.
exec docker run --rm $tty \
    -u "$(id -u):$(id -g)" \
    -v "$root":/work -w /work \
    "$image" "$@"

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

# The image has no git: the commit for <lib>_version() is computed here.
# --exclude='*' keeps tags out: "i2c/v1.0.0" is not valid SemVer metadata.
commit=$(git -C "$root" describe --always --dirty --exclude='*' 2>/dev/null) ||
    commit=

# Files created inside belong to the calling user, not to root.
exec docker run --rm $tty \
    ${commit:+-e COMMIT="$commit"} \
    -u "$(id -u):$(id -g)" \
    -v "$root":/work -w /work \
    "$image" "$@"

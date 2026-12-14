#!/usr/bin/env bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

export VITASDK="${VITASDK:-/c/progs/vitasdk}"
export PATH="$VITASDK/bin:/ucrt64/bin:/usr/bin:$PATH"

cd "$PROJECT_DIR"
if [[ "$1" == "clean" ]]; then
  rm -rf "$PROJECT_DIR/build/vita"
fi

cmake --preset vita
cmake --build --preset vita --target ICOMIC1.vpk
ls -lh "$PROJECT_DIR/build/vita/ICOMIC1.vpk"

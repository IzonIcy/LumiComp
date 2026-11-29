#!/bin/sh

# Unit test for the string index. The module is not part of the compiler's
# public surface, so this compiles it on its own and checks that positions
# survive growth, that a duplicate insert replaces rather than duplicates, and
# that the empty index behaves.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
COMPILER=${CC:-cc}
TMP_DIR=$(mktemp -d)

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

"$COMPILER" -I"$ROOT_DIR/include" -std=c11 -Wall -Wextra -Wpedantic \
    "$ROOT_DIR/tests/string_index_smoke.c" \
    "$ROOT_DIR/src/ccompiler/string_index.c" \
    "$ROOT_DIR/src/ccompiler/util.c" \
    -o "$TMP_DIR/string_index_smoke"

"$TMP_DIR/string_index_smoke"

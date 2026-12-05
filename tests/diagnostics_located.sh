#!/bin/sh

# Every diagnostic from a full build carries a file, a line, and a column.
#
# tests/diagnostic_location.sh runs the `check` stage over tests/*.c and
# examples/*.c. This check covers what that one cannot see: the programs under
# tests/surface/, which fail at the backend, and the rows of
# tests/invariants/manifest.tsv that must be refused. Every "error:" line on
# stderr has to start with path:line:column; a message without a location is
# unusable in an editor and fails here.
#
# Driver failures that are not about a source location, such as a missing
# input file, are out of scope: the corpus is made of files that exist.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
FAILURES=0
CHECKED=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if [ ! -x "$BINARY" ]; then
    echo "diagnostics: $BINARY is missing, run make first" >&2
    exit 1
fi

# The invariant cases that must be refused are the other diagnostics the
# compiler is required to produce.
awk -F"$(printf '\t')" '!/^#/ && $4 ~ /^REFUSE:/ { print $1 }' \
    "$ROOT_DIR/tests/invariants/manifest.tsv" \
    | sed "s|^|$ROOT_DIR/tests/invariants/|; s|$|.c|" >"$TMP_DIR/refused"

for source_file in \
    "$ROOT_DIR"/tests/*_fail.c \
    "$ROOT_DIR"/tests/surface/*.c \
    "$ROOT_DIR"/examples/lexer_errors.c \
    "$ROOT_DIR"/tests/test_error.c; do
    if [ ! -f "$source_file" ]; then
        continue
    fi
    CHECKED=$((CHECKED + 1))

    set +e
    "$BINARY" build "$source_file" "$TMP_DIR/out.bin" >"$TMP_DIR/stdout" 2>"$TMP_DIR/stderr"
    set -e

    if [ ! -s "$TMP_DIR/stderr" ]; then
        echo "diagnostics: $(basename "$source_file") produced no diagnostic, expected one" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    grep -E '(error|warning): ' "$TMP_DIR/stderr" >"$TMP_DIR/messages" || true
    if [ ! -s "$TMP_DIR/messages" ]; then
        echo "diagnostics: $(basename "$source_file") produced no 'error:' or 'warning:' line" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if grep -Ev '^[^:]+:[0-9]+:[0-9]+: (error|warning): ' "$TMP_DIR/messages" >"$TMP_DIR/unlocated"; then
        echo "diagnostics: $(basename "$source_file") has a message without a location" >&2
        cat "$TMP_DIR/unlocated" >&2
        FAILURES=$((FAILURES + 1))
    fi
done

while IFS= read -r source_file; do
    if [ ! -f "$source_file" ]; then
        echo "diagnostics: $(basename "$source_file") is refused by the manifest but missing" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi
    CHECKED=$((CHECKED + 1))

    set +e
    "$BINARY" build "$source_file" "$TMP_DIR/out.bin" >"$TMP_DIR/stdout" 2>"$TMP_DIR/stderr"
    set -e

    grep -E '(error|warning): ' "$TMP_DIR/stderr" >"$TMP_DIR/messages" || true
    if [ ! -s "$TMP_DIR/messages" ]; then
        echo "diagnostics: $(basename "$source_file") is refused by the manifest but reported nothing" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi
    if grep -Ev '^[^:]+:[0-9]+:[0-9]+: (error|warning): ' "$TMP_DIR/messages" >"$TMP_DIR/unlocated"; then
        echo "diagnostics: $(basename "$source_file") has a message without a location" >&2
        cat "$TMP_DIR/unlocated" >&2
        FAILURES=$((FAILURES + 1))
    fi
done <"$TMP_DIR/refused"

if [ "$CHECKED" -eq 0 ]; then
    echo "diagnostics: no failing programs found, the corpus paths moved" >&2
    exit 1
fi

if [ "$FAILURES" -ne 0 ]; then
    echo "diagnostics: $FAILURES of $CHECKED programs failed the location check" >&2
    exit 1
fi

echo "diagnostics: $CHECKED programs report located diagnostics"

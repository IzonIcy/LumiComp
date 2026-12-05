#!/bin/sh

# Asserts the advertised surface: every program in tests/surface/ is valid C
# that LumiComp rejects for the stated reason.
#
# tests/surface/manifest.tsv is the only place a gap is declared. Each row pins
# the exit status and the text of the diagnostic a program must produce, so a
# gap either keeps its behaviour or this check fails. Nothing here restates the
# list: README.md and the docs link to this manifest instead of copying it.
#
# Usage: surface_diff.sh

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
MANIFEST="$ROOT_DIR/tests/surface/manifest.tsv"
TMP_DIR=$(mktemp -d)
FIELD=$(printf '\037')
FAILURES=0
CHECKED=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if [ ! -x "$BINARY" ]; then
    echo "surface: $BINARY is missing, run make first" >&2
    exit 1
fi

awk -F"$(printf '\t')" -v OFS="$FIELD" '
    /^#/ { next }
    NF == 0 { next }
    NF != 5 {
        printf "surface manifest line %d: %d fields, expected 5\n", FNR, NF > "/dev/stderr"
        bad = 1
        next
    }
    { print $1, $2, $3, $4, $5 }
    END { exit bad }
' "$MANIFEST" >"$TMP_DIR/rows"

awk -F"$FIELD" '{ print $1 }' "$TMP_DIR/rows" >"$TMP_DIR/names"

while read -r name; do
    if [ ! -f "$ROOT_DIR/tests/surface/$name.c" ]; then
        echo "surface manifest declares '$name', but tests/surface/$name.c is missing" >&2
        FAILURES=$((FAILURES + 1))
    fi
done <"$TMP_DIR/names"

for source_file in "$ROOT_DIR"/tests/surface/*.c; do
    if ! grep -Fqx "$(basename "$source_file" .c)" "$TMP_DIR/names"; then
        echo "tests/surface/$(basename "$source_file") has no manifest row" >&2
        FAILURES=$((FAILURES + 1))
    fi
done

while IFS="$FIELD" read -r name feature expected_exit message clang_verdict; do
    source_file="$ROOT_DIR/tests/surface/$name.c"
    if [ ! -f "$source_file" ]; then
        continue
    fi
    CHECKED=$((CHECKED + 1))

    set +e
    "$BINARY" build "$source_file" "$TMP_DIR/$name.bin" >"$TMP_DIR/$name.out" 2>"$TMP_DIR/$name.err"
    actual_exit=$?
    set -e

    if [ "$actual_exit" != "$expected_exit" ]; then
        echo "surface case '$name' ($feature): expected exit $expected_exit, saw $actual_exit" >&2
        cat "$TMP_DIR/$name.err" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if ! grep -Fq -- "$message" "$TMP_DIR/$name.err"; then
        echo "surface case '$name' ($feature): diagnostic does not mention '$message'" >&2
        cat "$TMP_DIR/$name.err" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if [ "$clang_verdict" = "reject" ]; then
        if command -v clang >/dev/null 2>&1; then
            if clang -std=c11 -fsyntax-only "$source_file" >"$TMP_DIR/$name.clang" 2>&1; then
                echo "surface case '$name' ($feature): clang accepts the program, so the refusal is a LumiComp extension" >&2
                FAILURES=$((FAILURES + 1))
            fi
        fi
        continue
    fi

    if [ "$clang_verdict" = "accept" ]; then
        if ! command -v clang >/dev/null 2>&1; then
            continue
        fi
        if ! clang -std=c11 -fsyntax-only "$source_file" >"$TMP_DIR/$name.clang" 2>&1; then
            echo "surface case '$name' ($feature): clang rejects the program, so it does not show a LumiComp gap" >&2
            cat "$TMP_DIR/$name.clang" >&2
            FAILURES=$((FAILURES + 1))
        fi
    fi
done <"$TMP_DIR/rows"

if [ "$FAILURES" -ne 0 ]; then
    echo "surface check: $FAILURES of $CHECKED cases failed" >&2
    exit 1
fi

echo "surface check: $CHECKED gaps match the manifest"

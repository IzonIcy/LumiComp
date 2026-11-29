#!/bin/sh

# Differential property harness. A generator writes a batch of programs from a
# fixed seed, and every one of them has to reach the same stdout and the same
# exit status through the backend as through the host compiler. The generators
# live in tests/gen/ and each one states the property it covers at the top.

set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <generator.awk> <case count>" >&2
    exit 1
fi

GENERATOR=$1
CASES=$2

case "$GENERATOR" in
    /*) ;;
    *) GENERATOR=$(CDPATH= cd -- "$(dirname "$GENERATOR")" && pwd)/$(basename "$GENERATOR") ;;
esac

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
FAILURES=0
RUNS=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if ! command -v clang >/dev/null 2>&1; then
    echo "skipping generated differential check (clang not installed)"
    exit 0
fi

awk -v outdir="$TMP_DIR" -v count="$CASES" -f "$GENERATOR"

for source_file in "$TMP_DIR"/case_*.c; do
    name=$(basename "$source_file" .c)
    RUNS=$((RUNS + 1))

    if ! "$BINARY" build "$source_file" "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.build" 2>&1; then
        echo "generated case '$name': backend failed to build $source_file" >&2
        cat "$TMP_DIR/$name.build" >&2
        cat "$source_file" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if ! clang -std=c11 -O0 "$source_file" -o "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.clang" 2>&1; then
        echo "generated case '$name': clang could not build $source_file" >&2
        cat "$TMP_DIR/$name.clang" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    set +e
    "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.ours.out"
    ours_status=$?
    "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.reference.out"
    reference_status=$?
    set -e

    if [ "$ours_status" -ne "$reference_status" ]; then
        echo "generated case '$name': exit status $ours_status, clang exited $reference_status" >&2
        cat "$source_file" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if ! diff -u "$TMP_DIR/$name.reference.out" "$TMP_DIR/$name.ours.out" >"$TMP_DIR/$name.diff" 2>&1; then
        echo "generated case '$name': stdout differs from clang" >&2
        cat "$TMP_DIR/$name.diff" >&2
        cat "$source_file" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi
done

if [ "$FAILURES" -ne 0 ]; then
    echo "generated differential check: $FAILURES of $RUNS cases failed" >&2
    exit 1
fi

echo "generated differential check passed ($RUNS cases, $(basename "$GENERATOR"))"

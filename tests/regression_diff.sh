#!/bin/sh

# Regression differential test: every program under tests/regressions runs
# through the backend and through the host compiler, and the two have to agree
# on stdout and exit status.
#
# Each case here is a miscompile that the suite could not see before, either
# because nothing executed the program or because no test covered the construct.
# The program prints one line per failed check and returns the number of
# failures, so agreement with clang is the whole assertion.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
FAILURES=0
CASES=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if ! command -v clang >/dev/null 2>&1; then
    echo "skipping regression differential check (clang not installed)"
    exit 0
fi

for source_file in "$ROOT_DIR"/tests/regressions/*.c; do
    name=$(basename "$source_file" .c)
    CASES=$((CASES + 1))

    if ! "$BINARY" build "$source_file" "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.build" 2>&1; then
        echo "regression case '$name': backend failed to build $source_file" >&2
        cat "$TMP_DIR/$name.build" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if ! clang -std=c11 -O0 "$source_file" -o "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.clang" 2>&1; then
        echo "regression case '$name': clang could not build $source_file" >&2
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
        echo "regression case '$name': exit status $ours_status, clang exited $reference_status" >&2
        echo "--- LumiComp output ---" >&2
        cat "$TMP_DIR/$name.ours.out" >&2
        echo "--- clang output ---" >&2
        cat "$TMP_DIR/$name.reference.out" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if ! diff -u "$TMP_DIR/$name.reference.out" "$TMP_DIR/$name.ours.out" >"$TMP_DIR/$name.diff" 2>&1; then
        echo "regression case '$name': stdout differs from clang" >&2
        cat "$TMP_DIR/$name.diff" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi
done

if [ "$FAILURES" -ne 0 ]; then
    echo "regression differential check: $FAILURES of $CASES cases failed" >&2
    exit 1
fi

echo "regression differential check passed ($CASES cases)"

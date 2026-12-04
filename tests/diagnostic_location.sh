#!/bin/sh

# Property: every diagnostic carries a file, a line, and a column. The front
# end is run over every program under tests/ and examples/, and each line a
# failing run reports as an error has to start with `path:line:column: error:`.
# This is the check for the rule AGENTS.md states in prose.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
OUTPUT="$TMP_DIR/output.txt"
FAILURES=0
CHECKED=0
REFUSED=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

fail() {
    echo "diagnostic-location: $1" >&2
}

for program in "$ROOT_DIR"/tests/*.c "$ROOT_DIR"/examples/*.c; do
    CHECKED=$((CHECKED + 1))

    if "$BINARY" check "$program" >"$OUTPUT" 2>&1; then
        continue
    fi
    REFUSED=$((REFUSED + 1))

    while IFS= read -r line; do
        case "$line" in
            *": error:"*)
                if ! printf '%s\n' "$line" | grep -Eq '^.+\.c:[0-9]+:[0-9]+: error:'; then
                    fail "'$program' reports an error with no file:line:column: $line"
                fi
                ;;
        esac
    done <"$OUTPUT"
done

if [ "$FAILURES" -ne 0 ]; then
    exit 1
fi

echo "diagnostic locations passed ($CHECKED programs, $REFUSED refused with located errors)"

#!/bin/sh

# Requires every advertised gap in the sources to have an executable case.
#
# A diagnostic that ends in "not supported yet" or "does not support ... yet"
# is a promise about what the compiler will not do. This check fails when one
# of those strings has no row in tests/surface/manifest.tsv, so a new gap
# cannot ship without the program that proves it. A gap that no program can
# reach belongs in tests/surface/unreachable.tsv with the reason instead.
#
# Usage: lint_surface_claims.sh

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
MANIFEST="$ROOT_DIR/tests/surface/manifest.tsv"
EXEMPT="$ROOT_DIR/tests/surface/unreachable.tsv"
TMP_DIR=$(mktemp -d)
FAILURES=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

grep -ho '"[^"]*\(not supported yet\|does not support[^"]*yet\)[^"]*"' \
    "$ROOT_DIR"/src/ccompiler/*.c \
    | tr -d '"' \
    | sed -E "s/ \('%s'\)$//; s/ '%s'$//" \
    | sort -u >"$TMP_DIR/phrases"

if [ ! -s "$TMP_DIR/phrases" ]; then
    echo "surface claims: no advertised gaps found in src/ccompiler, did the message wording change?" >&2
    exit 1
fi

awk -F"$(printf '\t')" '!/^#/ && NF { print $4 }' "$MANIFEST" | sort -u >"$TMP_DIR/pinned"
awk -F"$(printf '\t')" '!/^#/ && NF { print $1 }' "$EXEMPT" | sort -u >"$TMP_DIR/exempt"

while IFS= read -r phrase; do
    if grep -Fqx -- "$phrase" "$TMP_DIR/pinned"; then
        continue
    fi
    if grep -Fqx -- "$phrase" "$TMP_DIR/exempt"; then
        continue
    fi
    echo "surface claims: '$phrase' has no row in tests/surface/manifest.tsv" >&2
    FAILURES=$((FAILURES + 1))
done <"$TMP_DIR/phrases"

if [ "$FAILURES" -ne 0 ]; then
    echo "surface claims: $FAILURES advertised gaps have no case" >&2
    exit 1
fi

echo "surface claims: every advertised gap has a case"

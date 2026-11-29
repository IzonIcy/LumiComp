#!/bin/sh

# Differential check for the invariants recorded in docs/invariants.md.
#
# tests/invariants/manifest.tsv is the only place a case is declared: it gives
# the invariant each program demonstrates and the exit status and stdout that
# LumiComp and clang must each produce for it. Every row is asserted exactly
# for both compilers, so a case that starts disagreeing for a reason other than
# the one written down fails here.
#
# A LumiComp stdout cell that begins with REFUSE: declares a case the backend
# must reject. The text after the prefix is a substring its diagnostic must
# contain, clang must still accept and run the program, and the row runs under
# `make invariants-refuse`. Every other row must have identical compiler
# columns and runs under `make test`.
#
# Usage: invariants_diff.sh agree   rows the two compilers must agree on
#        invariants_diff.sh refuse  rows LumiComp must refuse and clang accept

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
MANIFEST="$ROOT_DIR/tests/invariants/manifest.tsv"
MODE=${1:-agree}
TMP_DIR=$(mktemp -d)
FIELD=$(printf '\037')
FAILURES=0
CHECKED=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if [ "$MODE" != "agree" ] && [ "$MODE" != "refuse" ]; then
    echo "invariants: unknown mode '$MODE', expected agree or refuse" >&2
    exit 2
fi

if ! command -v clang >/dev/null 2>&1; then
    echo "skipping invariants differential check (clang not installed)"
    exit 0
fi

awk -F"$(printf '\t')" -v OFS="$FIELD" '
    /^#/ { next }
    NF == 0 { next }
    NF != 7 {
        printf "manifest line %d: %d fields, expected 7\n", FNR, NF > "/dev/stderr"
        bad = 1
        next
    }
    { print $1, $2, $3, $4, $5, $6, $7 }
    END { exit bad }
' "$MANIFEST" >"$TMP_DIR/rows"
awk -F"$FIELD" '{ print $1 }' "$TMP_DIR/rows" >"$TMP_DIR/names"

while read -r name; do
    if [ ! -f "$ROOT_DIR/tests/invariants/$name.c" ]; then
        echo "manifest declares '$name', but tests/invariants/$name.c is missing" >&2
        FAILURES=$((FAILURES + 1))
    fi
done <"$TMP_DIR/names"

for source_file in "$ROOT_DIR"/tests/invariants/*.c; do
    if ! grep -Fqx "$(basename "$source_file" .c)" "$TMP_DIR/names"; then
        echo "tests/invariants/$(basename "$source_file") has no row in the manifest" >&2
        FAILURES=$((FAILURES + 1))
    fi
done

# A row is either a refusal, declared by its REFUSE: marker, or an agreement,
# declared by identical compiler columns. Anything else is a stale expectation
# and must fail whichever mode is running.
while IFS="$FIELD" read -r name invariant lumicomp_exit lumicomp_stdout clang_exit clang_stdout severity; do
    case "$lumicomp_stdout" in
        REFUSE:*)
            ;;
        *)
            if [ "$lumicomp_exit" != "$clang_exit" ] || [ "$lumicomp_stdout" != "$clang_stdout" ]; then
                echo "invariant case '$name': rows must agree or be marked REFUSE:, not $lumicomp_exit/[${lumicomp_stdout}] vs $clang_exit/[${clang_stdout}]" >&2
                FAILURES=$((FAILURES + 1))
            fi
            ;;
    esac
done <"$TMP_DIR/rows"

# Writes the expected stdout to $TMP_DIR/expected and compares the whole
# outcome, exit status included, against one compiler's run of one case.
assert_exact() {
    label=$1
    expected_exit=$2
    actual_exit=$3
    expected_output=$4
    actual_output=$5

    printf '%b' "$expected_output" >"$TMP_DIR/expected"
    if [ "$expected_exit" = "$actual_exit" ] && cmp -s "$TMP_DIR/expected" "$actual_output"; then
        return 0
    fi

    echo "invariant case '$name': $label expected exit $expected_exit, saw $actual_exit" >&2
    if ! cmp -s "$TMP_DIR/expected" "$actual_output"; then
        diff -u "$TMP_DIR/expected" "$actual_output" >&2 || true
    fi
    return 1
}

while IFS="$FIELD" read -r name invariant lumicomp_exit lumicomp_stdout clang_exit clang_stdout severity; do
    source_file="$ROOT_DIR/tests/invariants/$name.c"
    if [ ! -f "$source_file" ]; then
        continue
    fi

    refusal=""
    case "$lumicomp_stdout" in
        REFUSE:*) refusal=${lumicomp_stdout#REFUSE:} ;;
    esac

    case_ok=0
    if [ -n "$refusal" ]; then
        if [ "$MODE" != "refuse" ]; then
            continue
        fi
        CHECKED=$((CHECKED + 1))

        set +e
        "$BINARY" build "$source_file" "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.ours.out" 2>"$TMP_DIR/$name.ours.err"
        ours_status=$?
        set -e

        assert_exact "LumiComp" "$lumicomp_exit" "$ours_status" "" "$TMP_DIR/$name.ours.out" || case_ok=1
        if ! grep -Fq -- "$refusal" "$TMP_DIR/$name.ours.err"; then
            echo "invariant case '$name': LumiComp diagnostic does not mention '$refusal'" >&2
            cat "$TMP_DIR/$name.ours.err" >&2
            case_ok=1
        fi
    else
        if [ "$MODE" != "agree" ]; then
            continue
        fi
        CHECKED=$((CHECKED + 1))
    fi

    set +e
    if [ -z "$refusal" ]; then
        "$BINARY" build "$source_file" "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.ours.out" 2>"$TMP_DIR/$name.ours.err"
        ours_status=$?
        if [ "$ours_status" -eq 0 ]; then
            "$TMP_DIR/$name.ours" >>"$TMP_DIR/$name.ours.out" 2>&1
            ours_status=$?
        fi
    fi
    clang -std=c11 -O0 "$source_file" -o "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.reference.build" 2>&1
    reference_status=$?
    if [ "$reference_status" -eq 0 ]; then
        "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.reference.out" 2>&1
        reference_status=$?
    fi
    set -e

    if [ ! -x "$TMP_DIR/$name.reference" ]; then
        echo "invariant case '$name': clang could not build it" >&2
        cat "$TMP_DIR/$name.reference.build" >&2
        FAILURES=$((FAILURES + 1))
        continue
    fi

    if [ -z "$refusal" ]; then
        assert_exact "LumiComp" "$lumicomp_exit" "$ours_status" "$lumicomp_stdout" "$TMP_DIR/$name.ours.out" || case_ok=1
    fi
    assert_exact "clang" "$clang_exit" "$reference_status" "$clang_stdout" "$TMP_DIR/$name.reference.out" || case_ok=1
    if [ "$case_ok" -ne 0 ]; then
        FAILURES=$((FAILURES + 1))
    fi
done <"$TMP_DIR/rows"

if [ "$CHECKED" -eq 0 ]; then
    echo "invariants differential check: no manifest rows apply to mode '$MODE'" >&2
    exit 1
fi

if [ "$FAILURES" -ne 0 ]; then
    echo "invariants differential check ($MODE): $FAILURES of $CHECKED cases failed" >&2
    exit 1
fi

echo "invariants differential check ($MODE): $CHECKED cases match the manifest"

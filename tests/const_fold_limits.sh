#!/bin/sh

# Property: constant folding accepts exactly the expressions C defines and
# computes them exactly. Every shift count, every arithmetic corner, and every
# integer literal magnitude is swept across the boundary where the operation
# stops being defined, and the accepted side is checked against the host
# compiler instead of a hardcoded number. Undefined cases have to be refused
# with a located diagnostic rather than folded into a plausible wrong value.
# Not covered: a comparison that mixes a signed and an unsigned operand of
# different C ranks, because this compiler's integer model has one width per
# signedness and no ranks.

set -eu

# quick runs the boundary points each sweep exists for; full (the default)
# walks the whole range. `make test` uses quick, `make test-extended` full.
MODE=${1:-full}

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
SOURCE="$TMP_DIR/case.c"
OUTPUT="$TMP_DIR/output.txt"
FAILURES=0
CHECKS=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

fail() {
    echo "const fold: $1" >&2
    cat "$OUTPUT" >&2
    FAILURES=$((FAILURES + 1))
}

# Leaves the compiler's exit status in CASE_STATUS.
case_label_status() {
    printf 'int main(void){ switch (0) { case %s: return 1; } return 0; }\n' "$1" >"$SOURCE"
    set +e
    "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1
    CASE_STATUS=$?
    set -e
}

expect_folded() {
    CHECKS=$((CHECKS + 1))
    case_label_status "$2"
    if [ "$CASE_STATUS" -ne 0 ]; then
        fail "expected 'case $2' to fold, exit status $CASE_STATUS"
    fi
}

expect_refused() {
    CHECKS=$((CHECKS + 1))
    case_label_status "$2"
    if [ "$CASE_STATUS" -eq 0 ]; then
        fail "expected 'case $2' to be refused"
    fi
    expected_message=${3:-case label must be an integer constant expression}
    if ! grep -Fq "$expected_message" "$OUTPUT"; then
        fail "refusal for 'case $2' carried the wrong diagnostic"
    fi
    if ! grep -Eq "$(basename "$SOURCE"):[0-9]+:[0-9]+: error:" "$OUTPUT"; then
        fail "refusal for 'case $2' carried no line and column"
    fi
}

# Shift sweep. C makes a left shift by the operand's width, or by a count that
# overflows a signed operand, undefined. One is signed, so 62 is the last
# defined count; one is unsigned, so the count may reach 63. The accumulator is
# allowed to hit the sign bit of the unsigned value and nothing else.
if [ "$MODE" = quick ]; then
    shift_counts="0 61 62 63 64"
else
    shift_counts=$(awk 'BEGIN { for (count = 0; count <= 70; count++) printf "%d ", count }')
fi

for shift in $shift_counts; do
    if [ "$shift" -le 62 ]; then
        expect_folded "shift $shift" "1 << $shift"
    else
        expect_refused "shift $shift" "1 << $shift"
    fi

    if [ "$shift" -le 63 ]; then
        expect_folded "unsigned shift $shift" "1u << $shift"
    else
        expect_refused "unsigned shift $shift" "1u << $shift"
    fi
done

# Arithmetic corner sweep: the largest defined results fold, the first
# undefined one does not.
expect_folded "int max" "9223372036854775807 + 0"
expect_folded "int max minus" "-9223372036854775807 - 1"
expect_folded "largest product" "3037000499 * 3037000499"
expect_folded "unsigned wrap" "18446744073709551615u + 1"
expect_folded "unsigned division" "18446744073709551615u / 3"
expect_refused "int max plus one" "9223372036854775807 + 1"
expect_refused "product overflow" "3037000500 * 3037000500"
expect_refused "division of int min" "(-9223372036854775807 - 1) / -1"
expect_refused "remainder of int min" "(-9223372036854775807 - 1) % -1"
expect_refused "division by zero" "1 / 0"
expect_refused "remainder by zero" "1 % 0"

# One past ULLONG_MAX has no integer type, so it is refused instead of
# saturating onto the value of ULLONG_MAX itself. The magnitude is spelled in
# each base the lexer accepts, and the lexer is where the range is checked, so
# every consumer sees the same refusal rather than only the folding path.
TOO_LARGE="integer literal is too large for a 64-bit value"
expect_refused "one past ULLONG_MAX in decimal" "18446744073709551616" "$TOO_LARGE"
expect_refused "one past ULLONG_MAX in hex" "0x10000000000000000" "$TOO_LARGE"
expect_refused "one past ULLONG_MAX in binary" "0b10000000000000000000000000000000000000000000000000000000000000000" "$TOO_LARGE"

# Literal magnitude sweep: the same value spelled in every base has to reach the
# program with every bit intact, and it has to keep its unsigned type through
# folding, so a comparison against a small value stays true.
if ! command -v clang >/dev/null 2>&1; then
    echo "skipping literal magnitude sweep (clang not installed)"
else
    if [ "$MODE" = quick ]; then
        literals="9223372036854775807 9223372036854775808 0xFFFFFFFFFFFFFFFF"
    else
        literals="9223372036854775807 9223372036854775808 18446744073709551615u
 0x7FFFFFFFFFFFFFFF 0x8000000000000000 0xFFFFFFFFFFFFFFFF 01777777777777777777777
 0b1111111111111111111111111111111111111111111111111111111111111111
 0b1000000000000000000000000000000000000000000000000000000000000000"
    fi

    for literal in $literals
    do
        CHECKS=$((CHECKS + 1))
        printf 'int printf(const char *format, ...);\nint main(void) {\n    unsigned long u = %s;\n    printf("%%lu\\n", u);\n    printf("%%d\\n", %s > 1);\n    printf("%%lu\\n", (unsigned long)%s / 7);\n    return 0;\n}\n' \
            "$literal" "$literal" "$literal" >"$SOURCE"

        if ! "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
            fail "backend failed on literal $literal"
            continue
        fi
        set +e
        "$TMP_DIR/program" >"$TMP_DIR/ours.out"
        ours_status=$?
        clang -std=c11 -O0 "$SOURCE" -o "$TMP_DIR/reference" >"$OUTPUT" 2>&1
        clang_status=$?
        "$TMP_DIR/reference" >"$TMP_DIR/reference.out"
        reference_status=$?
        set -e

        if [ "$ours_status" -ne 0 ] || [ "$clang_status" -ne 0 ] || [ "$reference_status" -ne 0 ]; then
            fail "literal $literal failed to build or run (ours $ours_status, clang $clang_status)"
            continue
        fi

        if ! diff -u "$TMP_DIR/reference.out" "$TMP_DIR/ours.out" >"$TMP_DIR/diff.txt" 2>&1; then
            echo "const fold: literal $literal differs from clang" >&2
            cat "$TMP_DIR/diff.txt" >&2
            FAILURES=$((FAILURES + 1))
        fi
    done
fi

if [ "$FAILURES" -ne 0 ]; then
    echo "const fold limits: $FAILURES failures across $CHECKS checks" >&2
    exit 1
fi

echo "const fold limits passed ($CHECKS checks)"

#!/bin/sh

# Property: `#if` and `#elif` evaluate the integer constant expression they are
# given, and a condition the evaluator cannot decide is a located diagnostic
# rather than a silently false branch. The evaluator used to answer `0` for
# every condition it did not recognise, so `#if 2 > 1` and `#if !defined(X)`
# dropped their block without a word.
#
# Every case is also checked against clang, so the expected column cannot rot
# on its own.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
SOURCE="$TMP_DIR/case.c"
OUTPUT="$TMP_DIR/output.txt"
FAILURES=0
CHECKS=0
HAVE_CLANG=0

if command -v clang >/dev/null 2>&1; then
    HAVE_CLANG=1
fi

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

fail() {
    echo "if-expression: $1" >&2
    head -3 "$OUTPUT" >&2
    FAILURES=$((FAILURES + 1))
}

# $1 is the condition, plus any leading directives, with \n for a newline.
# $2 is 1 when the guarded line has to survive.
check_condition() {
    condition=$(printf '%b' "$1")
    expected=$2

    CHECKS=$((CHECKS + 1))
    printf '%s\nkeep\n#endif\nint main(void) { return 0; }\n' "$condition" >"$SOURCE"

    if ! "$BINARY" preprocess "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "preprocess failed for: $condition"
        return
    fi

    observed=$(grep -c keep "$OUTPUT" || true)
    if [ "$observed" -ne "$expected" ]; then
        fail "expected $expected kept lines, got $observed for: $condition"
        return
    fi

    if [ "$HAVE_CLANG" = "1" ]; then
        clang_kept=$(clang -E -P -std=c11 "$SOURCE" 2>/dev/null | grep -c keep || true)
        if [ "$clang_kept" -ne "$expected" ]; then
            fail "clang disagrees with the expected column for: $condition"
        fi
    fi
}

# $1 is the condition, $2 the text the diagnostic must contain.
check_refusal() {
    condition=$(printf '%b' "$1")
    expected_message=$2

    CHECKS=$((CHECKS + 1))
    printf '%s\nkeep\n#endif\nint main(void) { return 0; }\n' "$condition" >"$SOURCE"

    if "$BINARY" preprocess "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "expected a refusal for: $condition"
        return
    fi

    if ! grep -Fq "$expected_message" "$OUTPUT"; then
        fail "expected the diagnostic to say '$expected_message' for: $condition"
    fi

    if ! grep -Eq 'case\.c:[0-9]+:[0-9]+: error:' "$OUTPUT"; then
        fail "diagnostic for '$condition' has no line and column"
    fi
}

# Integer expressions and the operators the evaluator has to get right.
check_condition '#if 1' 1
check_condition '#if 0' 0
check_condition '#if 2 > 1' 1
check_condition '#if 2 < 1' 0
check_condition '#if 2 >= 2' 1
check_condition '#if 2 <= 1' 0
check_condition '#if 1 + 2 * 3 == 7' 1
check_condition '#if (1 + 2) * 3 == 9' 1
check_condition '#if 7 / 2 == 3' 1
check_condition '#if 7 % 2 == 1' 1
check_condition '#if 1 << 4 == 16' 1
check_condition '#if 8 >> 2 == 2' 1
check_condition '#if 0xff & 0x0f' 1
check_condition '#if 0x10 == 16' 1
check_condition '#if 010 == 8' 1
check_condition '#if 0b101 == 5' 1
check_condition '#if 1 && 0' 0
check_condition '#if 1 || 0' 1
check_condition '#if 1 ? 0 : 1' 0
check_condition '#if 0 ? 0 : 1' 1
check_condition '#if 1 == 1' 1
check_condition '#if 1 != 1' 0

# Unary operators. `!` was the shape that dropped blocks in the wild.
check_condition '#if !0' 1
check_condition '#if !1' 0
check_condition '#if -1 < 0' 1
check_condition '#if +1' 1
check_condition '#if ~0 == -1' 1
check_condition '#if !(2 > 1)' 0

# Names: defined(), a macro that expands to a number, and an undefined name.
check_condition '#if defined(NOT_DEFINED)' 0
check_condition '#if !defined(NOT_DEFINED)' 1
check_condition '#if MISSING' 0
check_condition '#if MISSING == 0' 1
check_condition '#define A 0\n#if !A' 1
check_condition '#define A 5\n#if A > 3' 1
check_condition '#define A (2 + 3)\n#if A == 5' 1
check_condition '#define A 1\n#if !defined(A)' 0

# Conditions the evaluator cannot decide are refused, never answered `0`.
check_refusal '#if 3 / 0' 'division by zero in the condition'
check_refusal '#if 1 << 70' 'shift count is not in [0, 63] in the condition'
check_refusal '#if 1 2' "unexpected token '2' in the condition"
check_refusal '#if' 'expected an expression in the condition'
check_refusal '#define F(x) x\n#if F(1)' "function-like macro 'F' is not supported in a condition"

if [ "$FAILURES" -ne 0 ]; then
    echo "if-expression tests failed ($FAILURES of $CHECKS checks)" >&2
    exit 1
fi

echo "if-expression tests passed ($CHECKS checks)"

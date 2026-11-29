#!/bin/sh

# Property: nesting depth is capped at every level the parser recurses, the cap
# is high enough for real programs, and input past it is a diagnostic rather
# than a stack overflow. The cap's exact value is not pinned, only that a
# cutoff exists in a sane range, that it is monotone, that one level past it is
# refused with the right message, and that the accepted side still compiles and
# runs. Depths far past the cap must not crash and must not flood diagnostics.

set -eu

# quick checks the bracket the cap is asserted to sit in; full (the default)
# searches for each shape's exact cap. `make test` uses quick.
MODE=${1:-full}

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
SOURCE="$TMP_DIR/nested.c"
OUTPUT="$TMP_DIR/output.txt"
FAILURES=0
CHECKS=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

fail() {
    echo "nesting: $1" >&2
    head -3 "$OUTPUT" >&2
    FAILURES=$((FAILURES + 1))
}

# Writes a program nested `depth` levels deep in one of three shapes: blocks,
# dangling ifs (which recurse without ever opening a block), or parentheses.
write_program() {
    # One token per line: a diagnostic echoes the source line it points at, so
    # a deep program on one line would turn the report into megabytes.
    awk -v kind="$1" -v depth="$2" 'BEGIN {
        if (kind == "braces") {
            print "int main(void) {"
            for (i = 0; i < depth; i++) print "{"
            print "return 0;"
            for (i = 0; i < depth; i++) print "}"
            print "}"
        } else if (kind == "ifs") {
            print "int main(void) {"
            for (i = 0; i < depth; i++) print "if (1)"
            print "return 0;"
            print "return 1;"
            print "}"
        } else {
            print "int main(void) { return"
            for (i = 0; i < depth; i++) print "("
            print "1"
            for (i = 0; i < depth; i++) print ")"
            print "; }"
        }
    }' >"$SOURCE"
}

# The ends of the range the cap is allowed to sit in: the shallow end is
# accepted, one past the deep end is refused. Cheap, and it holds for any cap
# in that range without pinning the cap's value.
expect_bracket_ends() {
    kind=$1
    expected_message=$2

    CHECKS=$((CHECKS + 1))
    write_program "$kind" 128
    if ! "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "$kind at depth 128 was refused"
    fi

    CHECKS=$((CHECKS + 1))
    write_program "$kind" 257
    if "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "$kind at depth 257 was accepted"
    elif ! grep -Fq "$expected_message" "$OUTPUT"; then
        fail "$kind at depth 257 reported the wrong reason"
    fi
}

# Highest depth the parser still accepts, searched over the whole plausible
# range so the test never assumes where the cap sits.
measure_cap() {
    low=1
    high=512
    while [ "$low" -lt "$high" ]; do
        middle=$(((low + high + 1) / 2))
        write_program "$1" "$middle"
        if "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1; then
            low=$middle
        else
            high=$((middle - 1))
        fi
    done
    echo "$low"
}

expect_cap_between() {
    kind=$1
    expected_message=$2

    if [ "$MODE" = quick ]; then
        expect_bracket_ends "$kind" "$expected_message"
        return
    fi

    CHECKS=$((CHECKS + 1))
    cap=$(measure_cap "$kind")
    if [ "$cap" -lt 128 ] || [ "$cap" -gt 256 ]; then
        echo "nesting: $kind cap is $cap, expected between 128 and 256" >&2
        FAILURES=$((FAILURES + 1))
        return
    fi

    write_program "$kind" "$cap"
    if ! "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "$kind at its own cap ($cap) was refused"
        return
    fi

    past=$((cap + 1))
    CHECKS=$((CHECKS + 1))
    write_program "$kind" "$past"
    if "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "$kind at cap plus one ($past) was accepted"
    elif ! grep -Fq "$expected_message" "$OUTPUT"; then
        fail "$kind at cap plus one ($past) reported the wrong reason"
    fi

    # The deepest accepted shape has to be a program, not only a parse.
    if [ "$kind" = "braces" ]; then
        CHECKS=$((CHECKS + 1))
        write_program "$kind" "$cap"
        if ! "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
            fail "$kind at its cap did not build"
        else
            set +e
            "$TMP_DIR/program"
            status=$?
            set -e
            if [ "$status" -ne 0 ]; then
                fail "$kind at its cap built a program that exited $status"
            fi
        fi
    fi
}

# A depth that used to exhaust the 8MB parser stack. Past the cap it has to be
# an ordinary diagnostic: exit code 1, not a signal, and one reported error.
expect_no_crash() {
    kind=$1
    expected_message=$2
    CHECKS=$((CHECKS + 1))
    write_program "$kind" 20000

    set +e
    "$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1
    status=$?
    set -e

    if [ "$status" -eq 0 ]; then
        fail "$kind at depth 20000 was accepted"
        return
    fi
    if [ "$status" -gt 127 ]; then
        fail "$kind at depth 20000 died on a signal (status $status)"
        return
    fi
    if [ "$status" -ne 1 ]; then
        fail "$kind at depth 20000 exited $status, expected 1"
        return
    fi
    if ! grep -Fq "$expected_message" "$OUTPUT"; then
        fail "$kind at depth 20000 reported the wrong reason"
    fi
}

expect_cap_between braces "statement nesting too deep"
expect_cap_between ifs "statement nesting too deep"
expect_cap_between parens "expression nesting too deep"

expect_no_crash braces "statement nesting too deep"
expect_no_crash ifs "statement nesting too deep"
expect_no_crash parens "expression nesting too deep"

# Diagnostics are capped per stage, so a file with hundreds of independent
# errors terminates with a bounded report instead of unbounded output.
CHECKS=$((CHECKS + 1))
awk 'BEGIN {
    printf "int main(void) { "
    for (i = 0; i < 400; i++) printf "missing%d = %d; ", i, i
    printf "return 0; }\n"
}' >"$SOURCE"

set +e
"$BINARY" check "$SOURCE" >"$OUTPUT" 2>&1
status=$?
set -e

if [ "$status" -ne 1 ]; then
    fail "400 independent errors exited $status, expected 1"
else
    reported=$(grep -c "error:" "$OUTPUT" || true)
    if [ "$reported" -gt 202 ]; then
        fail "400 independent errors produced $reported diagnostics, expected the cap"
    fi
    if ! grep -Fq "further diagnostics suppressed" "$OUTPUT"; then
        fail "400 independent errors produced no suppression notice"
    fi
fi

if [ "$FAILURES" -ne 0 ]; then
    echo "nesting limits: $FAILURES failures across $CHECKS checks" >&2
    exit 1
fi

echo "nesting limits passed ($CHECKS checks)"

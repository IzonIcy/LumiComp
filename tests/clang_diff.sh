#!/bin/sh

# Differential check against clang, in three groups.
#
#   run     both compilers build the program and run it, and the two have to
#           agree on stdout and exit status. A compiler that accepts a program
#           and then miscompiles it only shows up here.
#   check   both compilers accept the program's syntax and semantics. Use this
#           for a case the backend is not expected to lower yet.
#   reject  both compilers reject the program.
#
# The earlier version of this script only ran `check` and `clang
# -fsyntax-only`, so a program that compiled and did the wrong thing stayed
# green. tests/pointer_arith_ok.c is the case that proved it.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BINARY="$ROOT_DIR/build/bin/C-Compiler"
TMP_DIR=$(mktemp -d)
CC_OUTPUT="$TMP_DIR/cc-output.txt"
CLANG_OUTPUT="$TMP_DIR/clang-output.txt"
FAILURES=0
CASES=0

cleanup() {
    rm -rf "$TMP_DIR"
}

trap cleanup EXIT INT TERM

if ! command -v clang >/dev/null 2>&1; then
    echo "skipping clang differential check (clang not installed)"
    exit 0
fi

run_case() {
    input_file=$1
    name=$(printf '%s' "$input_file" | tr '/' '_')
    CASES=$((CASES + 1))

    if ! "$BINARY" build "$ROOT_DIR/$input_file" "$TMP_DIR/$name.ours" >"$CC_OUTPUT" 2>&1; then
        echo "clang differential mismatch for $input_file: LumiComp failed to build it" >&2
        cat "$CC_OUTPUT" >&2
        FAILURES=$((FAILURES + 1))
        return
    fi

    if ! clang -std=c11 -O0 "$ROOT_DIR/$input_file" -o "$TMP_DIR/$name.reference" >"$CLANG_OUTPUT" 2>&1; then
        echo "clang differential mismatch for $input_file: clang failed to build it" >&2
        cat "$CLANG_OUTPUT" >&2
        FAILURES=$((FAILURES + 1))
        return
    fi

    set +e
    "$TMP_DIR/$name.ours" >"$TMP_DIR/$name.ours.out"
    ours_status=$?
    "$TMP_DIR/$name.reference" >"$TMP_DIR/$name.reference.out"
    reference_status=$?
    set -e

    if [ "$ours_status" -ne "$reference_status" ]; then
        echo "clang differential mismatch for $input_file: exit status $ours_status, clang exited $reference_status" >&2
        echo "--- LumiComp output ---" >&2
        cat "$TMP_DIR/$name.ours.out" >&2
        echo "--- clang output ---" >&2
        cat "$TMP_DIR/$name.reference.out" >&2
        FAILURES=$((FAILURES + 1))
        return
    fi

    if ! diff -u "$TMP_DIR/$name.reference.out" "$TMP_DIR/$name.ours.out" >"$TMP_DIR/$name.diff" 2>&1; then
        echo "clang differential mismatch for $input_file: stdout differs from clang" >&2
        cat "$TMP_DIR/$name.diff" >&2
        FAILURES=$((FAILURES + 1))
    fi
}

check_case() {
    input_file=$1
    CASES=$((CASES + 1))

    set +e
    "$BINARY" check "$ROOT_DIR/$input_file" >"$CC_OUTPUT" 2>&1
    cc_status=$?
    clang -std=c11 -fsyntax-only "$ROOT_DIR/$input_file" >"$CLANG_OUTPUT" 2>&1
    clang_status=$?
    set -e

    cc_ok=0
    clang_ok=0
    if [ "$cc_status" -eq 0 ]; then
        cc_ok=1
    fi
    if [ "$clang_status" -eq 0 ]; then
        clang_ok=1
    fi

    if [ "$cc_ok" -ne "$clang_ok" ]; then
        echo "clang differential mismatch for $input_file" >&2
        echo "--- C-Compiler output ---" >&2
        cat "$CC_OUTPUT" >&2
        echo "--- clang output ---" >&2
        cat "$CLANG_OUTPUT" >&2
        FAILURES=$((FAILURES + 1))
    fi
}

reject_case() {
    input_file=$1
    CASES=$((CASES + 1))

    set +e
    "$BINARY" check "$ROOT_DIR/$input_file" >"$CC_OUTPUT" 2>&1
    cc_status=$?
    clang -std=c11 -fsyntax-only "$ROOT_DIR/$input_file" >"$CLANG_OUTPUT" 2>&1
    clang_status=$?
    set -e

    if [ "$cc_status" -eq 0 ] || [ "$clang_status" -eq 0 ]; then
        echo "clang differential mismatch for $input_file: both compilers must reject it" >&2
        echo "--- C-Compiler output ---" >&2
        cat "$CC_OUTPUT" >&2
        echo "--- clang output ---" >&2
        cat "$CLANG_OUTPUT" >&2
        FAILURES=$((FAILURES + 1))
    fi
}

while IFS=' ' read -r group input_file; do
    if [ -z "$group" ] || [ "${group#\#}" != "$group" ]; then
        continue
    fi
    case "$group" in
        run) run_case "$input_file" ;;
        check) check_case "$input_file" ;;
        reject) reject_case "$input_file" ;;
        *)
            echo "clang differential check: unknown group '$group' for $input_file" >&2
            FAILURES=$((FAILURES + 1))
            ;;
    esac
done <<'EOF'
# build, run, and behave the same in both compilers
run tests/typedef_chain_ok.c
run tests/pointer_arith_ok.c
run tests/cast_ok.c
# front end only: the backend does not lower struct values by value yet
check tests/struct_usage_ok.c
# rejected by both compilers
reject tests/test_error.c
reject tests/struct_usage_fail.c
EOF

if [ "$FAILURES" -ne 0 ]; then
    echo "clang differential check: $FAILURES of $CASES cases failed" >&2
    exit 1
fi

echo "clang differential check passed ($CASES cases)"

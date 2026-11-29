#!/bin/sh

# Property: an array declaration either becomes an object of exactly the size
# its dimensions spell, or it is refused with a located diagnostic. The sweeps
# walk the dimension count up to the backend's limit, the byte size up to the
# frame limit, and the size product up to and past the point where it stops
# fitting in a size_t. Anything accepted has to behave like the host compiler's
# build of the same program, and a local object that does not fit must not be
# emitted as a frame with the wrong size.

set -eu

# quick walks the boundary of each sweep; full (the default) walks the whole
# range. `make test` uses quick, `make test-extended` full.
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
    echo "array shapes: $1" >&2
    head -3 "$OUTPUT" >&2
    FAILURES=$((FAILURES + 1))
}

# Builds the source and, when it builds, compares the program's output with the
# host compiler's. Returns 0 when the two agree.
agrees_with_clang() {
    if ! "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
        return 1
    fi
    if ! clang -std=c11 -O0 "$SOURCE" -o "$TMP_DIR/reference" >"$OUTPUT" 2>&1; then
        return 1
    fi
    set +e
    "$TMP_DIR/program" >"$TMP_DIR/ours.out"
    ours_status=$?
    "$TMP_DIR/reference" >"$TMP_DIR/reference.out"
    reference_status=$?
    set -e
    if [ "$ours_status" -ne "$reference_status" ]; then
        fail "exit status $ours_status, clang exited $reference_status"
        return 1
    fi
    if ! diff -u "$TMP_DIR/reference.out" "$TMP_DIR/ours.out" >"$TMP_DIR/diff.txt" 2>&1; then
        echo "array shapes: output differs from clang" >&2
        cat "$TMP_DIR/diff.txt" >&2
        return 1
    fi
    return 0
}

has_diagnostic() {
    if ! grep -Fq "$1" "$OUTPUT"; then
        fail "missing diagnostic '$1'"
        return 1
    fi
    if ! grep -Eq "$(basename "$SOURCE"):[0-9]+:[0-9]+: error:" "$OUTPUT"; then
        fail "diagnostic carried no line and column"
        return 1
    fi
    return 0
}

# Dimension count sweep. Objects up to four dimensions have to work and read
# back the value that was stored; a fifth is the first shape the backend cannot
# express, so it is a diagnostic and not a silently smaller object.
if [ "$MODE" = quick ]; then
    dimension_counts="3 4 5"
else
    dimension_counts=$(awk 'BEGIN { for (count = 1; count <= 8; count++) printf "%d ", count }')
fi

for dimensions in $dimension_counts; do
    CHECKS=$((CHECKS + 1))
    dims=$(awk -v n="$dimensions" 'BEGIN { for (i = 0; i < n; i++) printf "[2]" }')
    subscripts=$(awk -v n="$dimensions" 'BEGIN { for (i = 0; i < n; i++) printf "[1]" }')
    printf 'int printf(const char *format, ...);\nint box%s;\nint main(void) {\n    box%s = 7;\n    printf("%%d\\n", box%s);\n    return 0;\n}\n' \
        "$dims" "$subscripts" "$subscripts" >"$SOURCE"

    if [ "$dimensions" -le 4 ]; then
        if ! agrees_with_clang; then
            fail "$dimensions dimensions did not build or agree with clang"
        fi
    else
        if "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
            fail "$dimensions dimensions were accepted"
        else
            has_diagnostic "more than 4 dimensions" || true
        fi
    fi
done

# Frame boundary sweep. A local object at or past the frame limit has to be a
# diagnostic naming the limit; one under it has to build a program that runs
# correctly, which is the case the overflowing slot arithmetic used to break.
sweep_frame_limit() {
    element=$1
    bytes=$2
    low=$3
    high=$4
    step=$5
    size=$low
    while [ "$size" -le "$high" ]; do
        CHECKS=$((CHECKS + 1))
        count=$((size / bytes))
        printf 'int printf(const char *format, ...);\nint main(void) {\n    %s shelf[%d];\n    shelf[0] = 7;\n    shelf[%d] = 1;\n    printf("%%d\\n", (int)shelf[0] + (int)shelf[%d]);\n    return 0;\n}\n' \
            "$element" "$count" "$((count - 1))" "$((count - 1))" >"$SOURCE"

        if [ "$count" -lt 1 ]; then
            size=$((size + step))
            continue
        fi

        set +e
        "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1
        status=$?
        set -e

        if [ "$status" -eq 0 ]; then
            # Seven plus one is eight for any element type, and eight is what
            # the frame returns when the object occupies the space it claims.
            set +e
            "$TMP_DIR/program" >"$TMP_DIR/ours.out"
            run_status=$?
            set -e
            expected=8
            if [ "$run_status" -ne 0 ]; then
                fail "$element[$count] ($size bytes) built a program that exited $run_status"
            elif [ "$(cat "$TMP_DIR/ours.out")" != "$expected" ]; then
                fail "$element[$count] ($size bytes) printed $(cat "$TMP_DIR/ours.out"), expected $expected"
            fi
        else
            if ! grep -Fq "2048 byte" "$OUTPUT"; then
                fail "$element[$count] ($size bytes) was refused for the wrong reason"
            fi
        fi
        size=$((size + step))
    done
}

if [ "$MODE" = quick ]; then
    sweep_frame_limit char 1 1984 2064 64
    sweep_frame_limit int 4 1936 2112 128
    sweep_frame_limit double 8 1920 2112 256
else
    sweep_frame_limit char 1 1984 2064 16
    sweep_frame_limit int 4 1936 2112 32
    sweep_frame_limit double 8 1920 2112 64
fi

# Objects far past the frame limit used to overflow the slot arithmetic, so the
# frame came out smaller than the object and the program built and then ran off
# its own frame. Any size here is either a diagnostic naming the limit or a
# program that stores and reads back both ends of the object.
for count in 18000000000 100000000000 1000000000000; do
    CHECKS=$((CHECKS + 1))
    printf 'int printf(const char *format, ...);\nint main(void) {\n    char shelf[%d];\n    shelf[0] = 7;\n    shelf[%d] = 1;\n    printf("%%d\\n", (int)shelf[0] + (int)shelf[%d]);\n    return 0;\n}\n' \
        "$count" "$((count - 1))" "$((count - 1))" >"$SOURCE"

    set +e
    "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1
    status=$?
    set -e

    if [ "$status" -eq 0 ]; then
        set +e
        "$TMP_DIR/program" >"$TMP_DIR/ours.out"
        run_status=$?
        set -e
        if [ "$run_status" -ne 0 ]; then
            fail "a $count byte local built a program that exited $run_status"
        elif [ "$(cat "$TMP_DIR/ours.out")" != "8" ]; then
            fail "a $count byte local printed $(cat "$TMP_DIR/ours.out"), expected 8"
        fi
    elif ! grep -Fq "2048 byte" "$OUTPUT"; then
        fail "a $count byte local was refused for the wrong reason"
    fi
done

# Size product sweep. A product that cannot be represented is refused instead
# of wrapping to something small enough to pass the size checks.
if [ "$MODE" = quick ]; then
    overflow_shapes="[65536][65536][65536][65536] [3037000500][3037000500]"
else
    overflow_shapes="[65536][65536][65536][65536] [65536][65536][65536][32768]
 [2000000000][2000000000][2000000000] [1000000000][1000000000][1000000000]
 [4294967296][4294967296] [3037000500][3037000500]"
fi

for dims in $overflow_shapes
do
    CHECKS=$((CHECKS + 1))
    printf 'int printf(const char *format, ...);\nint cube%s;\nint main(void) {\n    cube%s = 1;\n    printf("%%d\\n", 1);\n    return 0;\n}\n' \
        "$dims" "$(printf '%s' "$dims" | sed 's/\[[0-9]*\]/[0]/g')" >"$SOURCE"

    if "$BINARY" codegen --target=x86_64 "$SOURCE" >"$OUTPUT" 2>&1; then
        fail "dimensions $dims were accepted although the size product overflows"
    else
        has_diagnostic "array type is too large" || true
    fi
done

# The largest product that still fits is not rejected for overflowing, so the
# check rejects exactly the case it is meant to.
CHECKS=$((CHECKS + 1))
printf 'char byte_cube[65536][65536][65536][32767];\nint main(void) { return 0; }\n' >"$SOURCE"
if ! "$BINARY" codegen --target=x86_64 "$SOURCE" >"$OUTPUT" 2>&1; then
    if grep -Fq "array type is too large" "$OUTPUT"; then
        fail "a size product that fits was rejected as overflowing"
    else
        fail "a size product that fits was rejected for an unrelated reason"
    fi
fi

# A typedef of an array type cannot be carried by the backend, so every use of
# it has to be refused loudly. Resolving it to a pointer, as it once did, makes
# the subscripts index the wrong object.
CHECKS=$((CHECKS + 1))
printf 'typedef int row[4];\nrow values[2];\nint main(void) {\n    values[0][1] = 3;\n    return values[0][1];\n}\n' >"$SOURCE"
if "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
    fail "a typedef of an array type at file scope was accepted"
else
    has_diagnostic "typedefs of array types" || true
fi

CHECKS=$((CHECKS + 1))
printf 'typedef int row[4];\nint main(void) {\n    row local;\n    local[2] = 9;\n    return local[2];\n}\n' >"$SOURCE"
if "$BINARY" build "$SOURCE" "$TMP_DIR/program" >"$OUTPUT" 2>&1; then
    fail "a typedef of an array type in a block was accepted"
else
    has_diagnostic "typedefs of array types" || true
fi

# A pointer typedef is a different type and has to keep working.
CHECKS=$((CHECKS + 1))
printf 'int printf(const char *format, ...);\ntypedef int *int_pointer;\nint main(void) {\n    int value = 7;\n    int_pointer pointer = &value;\n    printf("%%d\\n", *pointer);\n    return 0;\n}\n' >"$SOURCE"
if ! agrees_with_clang; then
    fail "a typedef of a pointer type did not build or agree with clang"
fi

if [ "$FAILURES" -ne 0 ]; then
    echo "array shape limits: $FAILURES failures across $CHECKS checks" >&2
    exit 1
fi

echo "array shape limits passed ($CHECKS checks)"

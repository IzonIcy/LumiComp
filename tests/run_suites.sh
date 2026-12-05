#!/bin/sh

# Runs the suites `make test` names, JOBS at a time. Every suite makes its own
# mktemp dir and reads no state another suite writes, so the order is free.
# Usage: sh tests/run_suites.sh   (JOBS=n overrides the CPU count)

set -u

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
JOBS=${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
WORK=$(mktemp -d)

cleanup() {
    rm -rf "$WORK"
}

trap cleanup EXIT INT TERM

now_ms() {
    perl -MTime::HiRes=time -e 'printf "%d", time * 1000'
}

# One suite per subshell. The result line is short enough that appending it to
# the shared file is a single write, so concurrent runners cannot interleave.
launch() {
    index=$1
    entry=$2

    (
        set -- $entry
        script=$1
        shift
        began=$(now_ms)
        if sh "$ROOT_DIR/tests/$script" "$@" >"$WORK/$index.log" 2>&1; then
            verdict=ok
        else
            verdict=FAIL
        fi
        printf '%s\t%s\t%s\t%s\n' "$verdict" "$index" "$entry" "$(( $(now_ms) - began ))" >>"$WORK/results"
    ) &
}

index=0
launched=0

while IFS= read -r entry; do
    [ -n "$entry" ] || continue
    index=$((index + 1))
    launch "$index" "$entry"
    launched=$((launched + 1))

    if [ "$launched" -ge "$JOBS" ]; then
        wait
        launched=0
    fi
done <<EOF
string_index_smoke.sh
data_driven_smoke.sh
lexer_smoke.sh
parser_smoke.sh
preprocessor_smoke.sh
diagnostic_location.sh
diagnostics_located.sh
preprocessor_if_smoke.sh
sema_smoke.sh
codegen_smoke.sh
golden_smoke.sh
assembly_e2e.sh
array_diff.sh
float_diff.sh
regression_diff.sh
clang_diff.sh
const_fold_limits.sh quick
nesting_limits.sh quick
array_shape_limits.sh quick
program_diff_gen.sh tests/gen/float_programs.awk 3
program_diff_gen.sh tests/gen/wide_programs.awk 2
program_diff_gen.sh tests/gen/pointer_programs.awk 2
invariants_diff.sh agree
surface_diff.sh
lint_surface_claims.sh
EOF

wait

failures=0
suite_ms=0
suite_count=0

while IFS='	' read -r verdict suite_index entry elapsed; do
    suite_count=$((suite_count + 1))
    suite_ms=$((suite_ms + elapsed))
    [ "$verdict" = "FAIL" ] || continue
    failures=$((failures + 1))
    printf '\n=== %s failed ===\n' "$entry"
    cat "$WORK/$suite_index.log"
done <"$WORK/results"

if [ "$failures" -ne 0 ]; then
    echo "suite run failed: $failures of $suite_count suites"
    exit 1
fi

echo "all suites passed ($suite_count suites, ${suite_ms}ms of suite time, $JOBS at a time)"

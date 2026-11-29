#!/bin/sh

# Times the compiler's own stages on a generated translation unit, side by side
# for two builds. Run `make` first.
# Usage: scripts/bench.sh [baseline] [candidate] [function count]

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BASELINE=${1:-$ROOT_DIR/build/bin/C-Compiler}
CANDIDATE=${2:-$ROOT_DIR/build/bin/C-Compiler}
FUNCTIONS=${3:-6000}
SOURCE=$(mktemp -t ccompiler-bench).c
REPORT=$(mktemp -t ccompiler-bench-time)

cleanup() {
    rm -f "$SOURCE" "$REPORT"
}

trap cleanup EXIT INT TERM

for binary in "$BASELINE" "$CANDIDATE"; do
    if [ ! -x "$binary" ]; then
        echo "error: $binary is missing, run 'make' first" >&2
        exit 1
    fi
done

awk -v count="$FUNCTIONS" 'BEGIN {
    print "int g0;"
    for (i = 0; i < count; i++) {
        printf "int f%d(int a, int b) { int c; c = a + b * %d; if (c > 100) { c = c - %d; } return c; }\n", i, i % 97, i % 13
    }
}' > "$SOURCE"

# Times one run with a perl clock: no second interpreter start per sample, so
# the floor is the stage itself. The stage's output is discarded and the
# elapsed milliseconds land in $REPORT.
time_run() {
    perl -MTime::HiRes=time -e '
        my ($binary, $stage, $source, $report) = @ARGV;

        open(STDOUT, ">", "/dev/null") or die "cannot redirect stdout: $!";
        my $start = time;
        system { $binary } $binary, $stage, $source;
        open my $handle, ">", $report or die "cannot write $report: $!";
        printf $handle "%d\n", (time - $start) * 1000 + 0.5;
    ' "$1" "$2" "$SOURCE" "$REPORT"

    cat "$REPORT"
}

best_of_three() {
    best=''

    for run in 1 2 3; do
        elapsed=$(time_run "$1" "$2")
        if [ -z "$best" ] || [ "$elapsed" -lt "$best" ]; then
            best=$elapsed
        fi
    done

    echo "$best"
}

echo "$FUNCTIONS functions, $(wc -c < "$SOURCE" | tr -d ' ') bytes"
echo "baseline:  $BASELINE"
echo "candidate: $CANDIDATE"
echo

# Warm the page cache and the allocator before the first timed run.
for stage in lex check codegen; do
    time_run "$BASELINE" "$stage" >/dev/null
    time_run "$CANDIDATE" "$stage" >/dev/null
done

printf '%-8s %12s %12s\n' stage baseline candidate

for stage in lex check codegen; do
    baseline_ms=$(best_of_three "$BASELINE" "$stage")
    candidate_ms=$(best_of_three "$CANDIDATE" "$stage")
    printf '%-8s %10sms %10sms\n' "$stage" "$baseline_ms" "$candidate_ms"
done

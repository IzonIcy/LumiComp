/* Invariant: every call argument reaches the callee. The old backend sliced
 * the argument list into an eight-entry array, so a ninth argument was dropped
 * before the guard could see it and the callee read a register the caller
 * never loaded. It is refused now: sema counts the arguments against the
 * registers the backend has and reports the limit at the call, and the
 * definition carries its own check. This case is the refusal half of the
 * record, so it runs under `make invariants-refuse`. */

#include "invariants.h"

double sum9(double a, double b, double c, double d, double e, double f, double g, double h, double i) {
    return a + b + c + d + e + f + g + h + i;
}

int main(void) {
    double total;

    total = sum9(1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 128.0, 256.0);
    CHECK(total == 511.0, "sum9(1, 2, 4, 8, 16, 32, 64, 128, 256)");
    return invariants_result();
}

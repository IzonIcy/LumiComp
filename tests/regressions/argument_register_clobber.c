/* Invariant: staging one call argument never clobbers a register that already
 * holds another. The unsigned-64-to-double conversion in
 * cc_asm_load_double_value writes %rcx, which is the fourth integer argument
 * register, so a later double argument destroys the fourth integer one. */

#include "invariants.h"

double mix(int a, int b, int c, int d, double x) {
    return d + x;
}

int main(void) {
    unsigned long long wide = 16;
    double result;

    result = mix(1, 2, 3, 7, wide);
    CHECK_EQ(result, 23.0, "mix(1, 2, 3, 7, 16)");
    return invariants_result();
}

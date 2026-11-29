/* Invariant: storing into a _Bool stores 0 or 1. cc_asm_store_place and
 * cc_asm_store_integer write %al unchanged for a one-byte object. */

#include "invariants.h"

int main(void) {
    _Bool flag = 2;
    _Bool zero = 0;
    int combined;

    combined = flag + zero * 10;
    CHECK_EQ(combined, 1, "flag + zero * 10");
    return invariants_result();
}

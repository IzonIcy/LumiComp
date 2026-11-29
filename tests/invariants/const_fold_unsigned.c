/* Invariant: constant folding preserves the operands' signedness and width.
 * The old literal parser clamped at LLONG_MAX and ignored the `u` suffix, and
 * the fold ran every operator in signed long long. Both keep the unsigned bit
 * now. */

#include "invariants.h"

int main(void) {
    CHECK(0xffffffffffffffffu % 3 == 0, "0xffffffffffffffffu % 3");
    CHECK_EQ(0x8000000000000000u > 0x7fffffffffffffffu, 1, "0x8000000000000000u > 0x7fffffffffffffffu");
    CHECK_EQ(0xffffffffffffffffu / 2, 0x7fffffffffffffff, "0xffffffffffffffffu / 2");
    return invariants_result();
}

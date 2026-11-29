/* Invariant: constant folding preserves the operands' signedness and width.
 * cc_parse_integer_literal parses decimal and hexadecimal literals through
 * strtoll, which clamps at LLONG_MAX and ignores the `u` suffix, and
 * cc_try_fold_binary_constant folds every operator in signed long long. */

#include "invariants.h"

int main(void) {
    CHECK(0xffffffffffffffffu % 3 == 0, "0xffffffffffffffffu % 3");
    CHECK_EQ(0x8000000000000000u > 0x7fffffffffffffffu, 1, "0x8000000000000000u > 0x7fffffffffffffffu");
    CHECK_EQ(0xffffffffffffffffu / 2, 0x7fffffffffffffff, "0xffffffffffffffffu / 2");
    return invariants_result();
}

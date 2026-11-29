/* Invariant: a cast constrains the value it wraps, and constant folding keeps
 * that constraint. cc_eval_const_integer_expr returns a cast's operand
 * untouched, so the narrowing is lost. */

#include "invariants.h"

int main(void) {
    CHECK_EQ((char)300 + 1, 45, "(char)300 + 1");
    CHECK_EQ((unsigned char)-1 > 0, 1, "(unsigned char)-1 > 0");
    CHECK_EQ((short)70000, 4464, "(short)70000");
    return invariants_result();
}

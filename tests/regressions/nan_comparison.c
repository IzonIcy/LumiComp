/* Invariant: a relational comparison is false when either operand is NaN.
 * cc_asm_emit_binary uses setb and setbe for < and <=, and ucomisd sets CF on
 * unordered, so both report true for NaN. seta and setae read CF and ZF, and
 * unordered sets both, so > and >= report false correctly; their checks pin
 * that, so a fix that breaks one of them fails this case too. */

#include "invariants.h"

int main(void) {
    double nan_value = 0.0 / 0.0;

    CHECK(!(nan_value < 1.0), "nan < 1.0");
    CHECK(!(nan_value <= 1.0), "nan <= 1.0");
    CHECK(!(nan_value > 1.0), "nan > 1.0");
    CHECK(!(nan_value >= 1.0), "nan >= 1.0");
    CHECK(!(nan_value == nan_value), "nan == nan");
    CHECK(nan_value != nan_value, "nan != nan");
    return invariants_result();
}

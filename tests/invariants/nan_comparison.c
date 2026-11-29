/* Invariant: a relational comparison is false when either operand is NaN.
 * The old </<= used setb/setbe, which read CF, and ucomisd sets CF on
 * unordered, so both reported true. They now mask the carry result with the
 * parity flag. The other four checks pin the operators that were already
 * right, so a fix that breaks one fails this case too. */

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

/* Invariant: every type name in the IR resolves to the declaration it came
 * from. The old backend collected only translation-unit typedefs and treated
 * an unknown name as int, so a function-local typedef of double became an int.
 * Codegen now resolves typedef names against the scope it is emitting, so the
 * IR carries only spelled types. Each check is a separate consequence of the
 * old fallback: the truncated store and the integer addition. */

#include "invariants.h"

int main(void) {
    typedef double real;
    real x = 1.5;
    real y = 2.0;

    CHECK(x == 1.5, "x == 1.5 after real x = 1.5");
    CHECK(x + y == 3.5, "x + y == 3.5 for real 1.5 and 2.0");
    return invariants_result();
}

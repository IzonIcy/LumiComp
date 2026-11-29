/* Invariant: every type name in the IR resolves to the declaration it came
 * from. cc_asm_collect_typedefs only walks translation-unit declarations, and
 * cc_asm_type_from_identifier silently treats an unknown name as int.
 *
 * Each check is a separate consequence of the same fallback: the store
 * truncates the initializer, and the addition runs in integer arithmetic. A
 * fix that lands one and not the other changes which checks fire. */

#include "invariants.h"

int main(void) {
    typedef double real;
    real x = 1.5;
    real y = 2.0;

    CHECK(x == 1.5, "x == 1.5 after real x = 1.5");
    CHECK(x + y == 3.5, "x + y == 3.5 for real 1.5 and 2.0");
    return invariants_result();
}

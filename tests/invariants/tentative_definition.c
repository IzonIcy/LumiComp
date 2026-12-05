/* Invariant: a file-scope object declared more than once is one object. A
 * declaration without an initializer is tentative, so `int counter; int
 * counter;` and `extern int limit;` before `int limit = 7;` both name the
 * object the other declaration names. Sema used to reject every repeat and
 * the code generator emitted a second `global` line; cc_add_symbol_to_current_
 * scope now merges a repeat that agrees on the type, and cc_codegen_declaration
 * names each object in the IR once. */

#include "invariants.h"

int counter;
int counter;

extern int limit;
int limit = 7;

int shared = 3;
extern int shared;

int main(void) {
    counter = 2;
    counter = counter + 1;
    CHECK_EQ(counter, 3, "two tentative declarations name one object");
    CHECK_EQ(limit, 7, "a definition fills the extern declaration");
    CHECK_EQ(shared, 3, "a declaration after the definition keeps the value");

    shared = 4;
    CHECK_EQ(shared, 4, "the merged object still stores");
    return invariants_result();
}

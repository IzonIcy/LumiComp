/* Bounded proof of the array-size arithmetic in src/ccompiler/x86.c.
 *
 * x86_type_slice.h is generated from x86.c by extract_type_slice.sh, so this
 * harness runs the real cc_asm_type_size and cc_asm_type_size_overflowed
 * rather than a copy. Property: for every object type the backend can build (a
 * scalar with a nonzero size, zero to four dimensions, each at least 1), when
 * cc_asm_type_size_overflowed() says no, cc_asm_type_size() returns the exact
 * product. The four steps are written out so the proof needs no unwinding. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

unsigned int nondet_uint(void);

#include "x86_type_slice.h"

static size_t exact_step(size_t product, size_t dimension) {
    size_t step;

    step = product * dimension;
    __CPROVER_assert(
        (unsigned __int128)product * (unsigned __int128)dimension == (unsigned __int128)step,
        "dimension product does not wrap");
    return step;
}

int main(void) {
    CCAsmType type;
    size_t exact;

    memset(&type, 0, sizeof(type));
    type.scalar = (CCAsmScalar)(CC_ASM_SCALAR_BOOL + nondet_uint() % 10);
    type.pointer_depth = 0;
    type.array_dim_count = nondet_uint() % (CC_ASM_MAX_ARRAY_DIMS + 1);
    if (type.array_dim_count > 0) {
        type.array_dims[0] = nondet_uint();
        __CPROVER_assume(type.array_dims[0] >= 1);
    }
    if (type.array_dim_count > 1) {
        type.array_dims[1] = nondet_uint();
        __CPROVER_assume(type.array_dims[1] >= 1);
    }
    if (type.array_dim_count > 2) {
        type.array_dims[2] = nondet_uint();
        __CPROVER_assume(type.array_dims[2] >= 1);
    }
    if (type.array_dim_count > 3) {
        type.array_dims[3] = nondet_uint();
        __CPROVER_assume(type.array_dims[3] >= 1);
    }

    __CPROVER_assume(!cc_asm_type_size_overflowed(type));

    exact = cc_asm_scalar_size(type.scalar);
    if (type.array_dim_count > 0) {
        exact = exact_step(exact, type.array_dims[0]);
    }
    if (type.array_dim_count > 1) {
        exact = exact_step(exact, type.array_dims[1]);
    }
    if (type.array_dim_count > 2) {
        exact = exact_step(exact, type.array_dims[2]);
    }
    if (type.array_dim_count > 3) {
        exact = exact_step(exact, type.array_dims[3]);
    }

    __CPROVER_assert(cc_asm_type_size(type) == exact, "type_size returns the checked product");
    __CPROVER_assert(exact != 0, "a sized object type has a nonzero size");
    return 0;
}

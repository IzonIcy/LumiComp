/* Exhaustive check of the array-size arithmetic in src/ccompiler/x86.c over a
 * bounded domain, since the CBMC proof of the same property does not converge
 * in a useful time budget.
 *
 * x86_type_slice.h is generated from x86.c by extract_type_slice.sh, so the
 * functions under test are the real ones. Two sweeps run:
 *
 *   1. Every tuple of four dimensions in 1..LIMIT, where no product comes near
 *      the overflow boundary.
 *   2. Every tuple of four dimensions drawn from a set of boundary values,
 *      including SIZE_MAX, where the overflow check decides both ways.
 *
 * In both, when cc_asm_type_size_overflowed() says no, cc_asm_type_size()
 * must return the exact 128-bit product and a nonzero size. The second sweep
 * also checks the other direction: when the check says yes, the exact product
 * must not fit in size_t. Build and run:
 *
 *   sh extract_type_slice.sh
 *   cc -std=c11 -I. array_size_exhaustive.c -o array_size_exhaustive
 *   ./array_size_exhaustive
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "x86_type_slice.h"

#define LIMIT 64

#define U128_MAX ((unsigned __int128)-1)

static const CCAsmScalar scalars[] = {
    CC_ASM_SCALAR_BOOL, CC_ASM_SCALAR_I8, CC_ASM_SCALAR_U8,
    CC_ASM_SCALAR_I16, CC_ASM_SCALAR_U16, CC_ASM_SCALAR_I32,
    CC_ASM_SCALAR_U32, CC_ASM_SCALAR_I64, CC_ASM_SCALAR_U64,
    CC_ASM_SCALAR_F32, CC_ASM_SCALAR_F64
};

static const size_t boundary_dims[] = {
    1, 2, 3, 4, 5, 8, 17, 64, 255, 256, 65535, 65536,
    1000000007, 0x7fffffffUL, 0x80000000UL, 0xffffffffUL,
    0x100000000UL, 0x7fffffffffffffffUL, 0xffffffffffffffffUL
};

static CCAsmType make_type(CCAsmScalar scalar, size_t d0, size_t d1, size_t d2, size_t d3) {
    CCAsmType type;

    memset(&type, 0, sizeof(type));
    type.scalar = scalar;
    type.array_dim_count = 4;
    type.array_dims[0] = d0;
    type.array_dims[1] = d1;
    type.array_dims[2] = d2;
    type.array_dims[3] = d3;
    return type;
}

static bool multiply_fits(unsigned __int128 *product, size_t factor) {
    if (*product > U128_MAX / factor) {
        return false;
    }

    *product *= factor;
    return true;
}

int main(void) {
    size_t scalar_index;
    size_t checked = 0;
    size_t accepted = 0;
    size_t rejected = 0;

    for (scalar_index = 0; scalar_index < sizeof(scalars) / sizeof(scalars[0]); scalar_index++) {
        size_t d0;
        size_t d1;
        size_t d2;
        size_t d3;

        for (d0 = 1; d0 <= LIMIT; d0++) {
            for (d1 = 1; d1 <= LIMIT; d1++) {
                for (d2 = 1; d2 <= LIMIT; d2++) {
                    for (d3 = 1; d3 <= LIMIT; d3++) {
                        CCAsmType type;
                        unsigned __int128 exact;
                        size_t got;

                        type = make_type(scalars[scalar_index], d0, d1, d2, d3);
                        exact = (unsigned __int128)cc_asm_scalar_size(type.scalar) * d0 * d1 * d2 * d3;
                        if (cc_asm_type_size_overflowed(type)) {
                            continue;
                        }
                        got = cc_asm_type_size(type);
                        if ((unsigned __int128)got != exact || got == 0) {
                            printf("mismatch scalar=%d dims=%zu,%zu,%zu,%zu size=%zu\n",
                                (int)type.scalar, d0, d1, d2, d3, got);
                            return 1;
                        }
                        checked++;
                    }
                }
            }
        }
    }

    for (scalar_index = 0; scalar_index < sizeof(scalars) / sizeof(scalars[0]); scalar_index++) {
        size_t d0;
        size_t d1;
        size_t d2;
        size_t d3;

        for (d0 = 0; d0 < sizeof(boundary_dims) / sizeof(boundary_dims[0]); d0++) {
            for (d1 = 0; d1 < sizeof(boundary_dims) / sizeof(boundary_dims[0]); d1++) {
                for (d2 = 0; d2 < sizeof(boundary_dims) / sizeof(boundary_dims[0]); d2++) {
                    for (d3 = 0; d3 < sizeof(boundary_dims) / sizeof(boundary_dims[0]); d3++) {
                        CCAsmType type;
                        unsigned __int128 exact;
                        size_t got;

                        type = make_type(
                            scalars[scalar_index],
                            boundary_dims[d0], boundary_dims[d1],
                            boundary_dims[d2], boundary_dims[d3]
                        );
                        exact = cc_asm_scalar_size(type.scalar);
                        if (!multiply_fits(&exact, type.array_dims[0])
                            || !multiply_fits(&exact, type.array_dims[1])
                            || !multiply_fits(&exact, type.array_dims[2])
                            || !multiply_fits(&exact, type.array_dims[3])) {
                            if (!cc_asm_type_size_overflowed(type)) {
                                printf("missed overflow scalar=%d dims=%zu,%zu,%zu,%zu\n",
                                    (int)type.scalar,
                                    type.array_dims[0], type.array_dims[1],
                                    type.array_dims[2], type.array_dims[3]);
                                return 1;
                            }
                            rejected++;
                            continue;
                        }
                        if (cc_asm_type_size_overflowed(type)) {
                            if (exact <= (unsigned __int128)SIZE_MAX) {
                                printf("false rejection scalar=%d dims=%zu,%zu,%zu,%zu size=%zu\n",
                                    (int)type.scalar,
                                    type.array_dims[0], type.array_dims[1],
                                    type.array_dims[2], type.array_dims[3], (size_t)exact);
                                return 1;
                            }
                            rejected++;
                            continue;
                        }
                        got = cc_asm_type_size(type);
                        if ((unsigned __int128)got != exact || got == 0) {
                            printf("boundary mismatch scalar=%d dims=%zu,%zu,%zu,%zu size=%zu\n",
                                (int)type.scalar,
                                type.array_dims[0], type.array_dims[1],
                                type.array_dims[2], type.array_dims[3], got);
                            return 1;
                        }
                        accepted++;
                    }
                }
            }
        }
    }

    printf("array size arithmetic agrees with the exact product in %zu cases\n", checked);
    printf("boundary sweep accepts %zu cases and rejects %zu without a false verdict\n", accepted, rejected);
    return 0;
}

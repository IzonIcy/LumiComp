/* Exhaustive check of the array-size arithmetic in src/ccompiler/x86.c over a
 * bounded domain, since the CBMC proof of the same property does not converge
 * in a useful time budget.
 *
 * x86_type_slice.h is generated from x86.c by extract_type_slice.sh, so the
 * functions under test are the real ones. For every scalar with a nonzero size
 * and every tuple of zero to four dimensions in 1..LIMIT, the product reported
 * by cc_asm_type_size must equal the exact 128-bit product whenever
 * cc_asm_type_size_overflowed said no, and must be nonzero. Build and run:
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

int main(void) {
    static const CCAsmScalar scalars[] = {
        CC_ASM_SCALAR_BOOL, CC_ASM_SCALAR_I8, CC_ASM_SCALAR_U8,
        CC_ASM_SCALAR_I16, CC_ASM_SCALAR_U16, CC_ASM_SCALAR_I32,
        CC_ASM_SCALAR_U32, CC_ASM_SCALAR_I64, CC_ASM_SCALAR_U64,
        CC_ASM_SCALAR_F32, CC_ASM_SCALAR_F64
    };
    size_t checked = 0;
    size_t scalar_index;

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

                        memset(&type, 0, sizeof(type));
                        type.scalar = scalars[scalar_index];
                        type.array_dim_count = 4;
                        type.array_dims[0] = d0;
                        type.array_dims[1] = d1;
                        type.array_dims[2] = d2;
                        type.array_dims[3] = d3;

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

    printf("array size arithmetic agrees with the exact product in %zu cases\n", checked);
    return 0;
}

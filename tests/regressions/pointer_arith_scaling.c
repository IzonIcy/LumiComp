/* Invariant: a pointer's arithmetic scales by the size of its target type, so
 * `p + 3` for an `int *` advances three ints and `*(p + 3)` is `arr[3]`.
 * sema accepts the expression and returns the pointer type; x86.c lowers the
 * `add` to a bare `addq` with no scaling by the target size. */

#include "invariants.h"

int main(void) {
    int arr[5];
    int *p;
    int *q;

    arr[0] = 1;
    arr[1] = 2;
    arr[2] = 3;
    arr[3] = 4;
    arr[4] = 5;

    p = arr;
    q = p + 3;
    *q = 7;

    CHECK_EQ(arr[3], 7, "arr[3] after *(p + 3) = 7");
    CHECK_EQ(arr[0], 1, "arr[0] after *(p + 3) = 7");
    return invariants_result();
}

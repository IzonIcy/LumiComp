/* Invariant: a pointer's arithmetic scales by the size of its target type.
 * The subscript path always scaled correctly; it stays here so the two forms
 * of the same address computation are pinned side by side. */

#include "invariants.h"

int main(void) {
    int arr[5];
    int *p;

    arr[0] = 1;
    arr[1] = 2;
    arr[2] = 3;
    arr[3] = 4;
    arr[4] = 5;

    p = arr;
    p[3] = 7;

    CHECK_EQ(arr[3], 7, "arr[3] after p[3] = 7");
    CHECK_EQ(arr[4], 5, "arr[4] after p[3] = 7");
    return invariants_result();
}

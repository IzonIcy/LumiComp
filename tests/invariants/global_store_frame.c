/* Invariant: a store to a global writes the global, not a stack slot. The old
 * backend gave a global a private local slot when the body assigned to it, and
 * with no frame to hold it the slot sat below %rsp where the next call
 * overwrote it. Storing and then calling a function that uses the stack
 * exposes it: this program returns 0 only when the global survives the call. */

int g;

int clobber(void) {
    int a[8];

    a[0] = 1;
    a[1] = 2;
    a[2] = 3;
    a[3] = 4;
    a[4] = 5;
    a[5] = 6;
    a[6] = 7;
    a[7] = 8;
    return a[0] + a[1] + a[2] + a[3] + a[4] + a[5] + a[6] + a[7];
}

int main(void) {
    g = 42;
    clobber();
    if (g == 42) {
        return 0;
    }
    return 1;
}

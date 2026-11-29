/* Invariant: every live value sits in its stack slot at a call and %rsp is a
 * multiple of 16. A variadic callee spills argument registers with aligned SSE
 * stores, so a misaligned stack faults here instead of staying quiet. */

int printf(const char *format, ...);

int main(void) {
    double d = 1.5;

    printf("value=%f\n", d);
    return 0;
}

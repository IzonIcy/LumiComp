/* Invariant: a function definition has at most six integer parameters, the
 * number of integer argument registers. The old prologue indexed a six-entry
 * register table by the running parameter counter with no bound check, so a
 * seventh integer parameter read past the table and emitted an instruction the
 * assembler rejected. Sema now counts the parameters and refuses the
 * definition with a located diagnostic. main never calls seven, so the
 * refusal is the definition's alone and nothing here runs. */

int seven(int a, int b, int c, int d, int e, int f, int g) {
    return g;
}

int main(void) {
    return 0;
}

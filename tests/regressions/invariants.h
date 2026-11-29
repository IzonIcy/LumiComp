/* Shared scaffold for the invariant cases. Every case ends in
 * invariants_result(), which returns the number of failed checks, so
 * manifest.tsv can assert an exact exit status per case.
 *
 * The counter is reached through its address because these programs are
 * compiled by the compiler under test, and a store to a global from a callee
 * is one of the things it gets wrong. The preprocessor also has no stringify
 * operator, so a check names itself. */

#ifndef INVARIANTS_H
#define INVARIANTS_H

int printf(const char *format, ...);

static int invariant_failures;

static void invariant_check(int *failures, int passed, const char *expression, double observed, int has_expected, double expected) {
    if (passed) {
        return;
    }
    *failures = *failures + 1;
    if (has_expected) {
        printf("%s: observed %g, expected %g\n", expression, observed, expected);
    } else {
        printf("%s: observed %g\n", expression, observed);
    }
}

#define CHECK(expr, text) invariant_check(&invariant_failures, (expr), text, 0.0, 0, 0.0)
#define CHECK_EQ(actual, expected, text) invariant_check(&invariant_failures, (double)(actual) == (double)(expected), text, (double)(actual), 1, (double)(expected))

static int invariants_result(void) {
    return invariant_failures;
}

#endif

/* Invariant: sizeof yields the byte count of its operand's type as a long
 * constant, and an operand that is an expression is never evaluated. The
 * front end used to hand the backend an operator it could not lower; semantic
 * analysis now records the byte count on the expression and code generation
 * emits it as an immediate. */

#include "invariants.h"

static int calls;
int global_array[5];
int global_grid[2][3];

static int bump(void) {
    calls = calls + 1;
    return 7;
}

static int parameter_size(int values[4]) {
    return (int)sizeof(values);
}

int main(void) {
    int array[4];
    int grid[2][3];
    long wide = 3;

    CHECK_EQ(sizeof(char), 1, "sizeof(char)");
    CHECK_EQ(sizeof(int), 4, "sizeof(int)");
    CHECK_EQ(sizeof(long), 8, "sizeof(long)");
    CHECK_EQ(sizeof(float), 4, "sizeof(float)");
    CHECK_EQ(sizeof(double), 8, "sizeof(double)");
    CHECK_EQ(sizeof(int *), 8, "sizeof(int *)");
    CHECK_EQ(sizeof(void *), 8, "sizeof(void *)");
    CHECK_EQ(sizeof(array), 16, "sizeof a local array object");
    CHECK_EQ(sizeof grid, 24, "sizeof a multi-dimensional array object");
    CHECK_EQ(sizeof(global_array), 20, "sizeof a global array object");
    CHECK_EQ(sizeof(global_grid[1]), 12, "sizeof a row of a global grid");
    CHECK_EQ(sizeof(*grid), 12, "sizeof a dereferenced grid");
    CHECK_EQ(sizeof(grid[0][1]), 4, "sizeof an element");
    CHECK_EQ(sizeof(int[3]), 12, "sizeof an array type name");
    CHECK_EQ(sizeof(1 + wide), 8, "sizeof an expression of type long");
    CHECK_EQ(parameter_size(array), 8, "sizeof an array parameter is a pointer");
    CHECK_EQ(sizeof(bump()), 4, "sizeof a call expression");
    CHECK_EQ(sizeof(calls = 9), 4, "sizeof an assignment expression");
    CHECK_EQ(calls, 0, "sizeof did not evaluate its operand");
    return invariants_result();
}

/* Regression: the width of an indirect load comes from the pointee type. Every
 * `load` used to read eight bytes, so `*(p + 0)` on an `int *` picked up the
 * neighbouring int and `*double_pointer` was fetched as an integer. */

int printf(const char *format, ...);

int main(void) {
    int values[3];
    int *p;
    long wide;
    long *wide_pointer;
    double real;
    double *real_pointer;
    char *bytes;

    values[0] = 11;
    values[1] = 22;
    values[2] = 33;
    p = values;
    wide = 1099511627776;
    wide_pointer = &wide;
    real = 2.5;
    real_pointer = &real;
    bytes = (char *)p;

    printf("%d %d %d %ld %f\n", *p, *(p + 0) + *(p + 1), *(p + 2), *wide_pointer, *real_pointer);
    printf("%d\n", *bytes);

    return *(p + 1) - 22;
}

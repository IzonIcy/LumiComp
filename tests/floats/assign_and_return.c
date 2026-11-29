int printf(const char *format, ...);

double as_double(int value) {
    return value;
}

int as_int(double value) {
    return value;
}

int main(void) {
    int i = 7;
    double d;

    d = i;
    printf("assign=%d\n", (int)(d * 2));

    d = 3;
    printf("literal=%d\n", (int)(d + 0.5));

    i = 2.75;
    printf("truncate=%d\n", i);

    printf("return=%d %d\n", (int)(as_double(9) * 2), as_int(4.9));
    return 0;
}

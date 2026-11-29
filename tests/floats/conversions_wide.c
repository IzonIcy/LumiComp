int printf(const char *format, ...);

int main(void) {
    unsigned long large = 1000000000;
    int negative = -3;
    char letter = 65;
    unsigned int wide = 4000000000;
    double d;
    unsigned int small;

    d = large;
    printf("large=%d\n", (int)(d / 1000000));

    d = negative;
    printf("negative=%d\n", (int)(d * 2));

    d = letter;
    printf("letter=%d\n", (int)d);

    d = wide;
    printf("wide=%d\n", (int)(d / 1000000));

    small = 3.9;
    printf("small=%d\n", (int)small);
    return 0;
}

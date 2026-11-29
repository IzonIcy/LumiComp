int printf(const char *format, ...);

int main(void) {
    int i = 3;
    double d = 1.5;
    double total;

    total = i * d;
    printf("mul=%d\n", (int)(total * 2));

    total = d * i;
    printf("rmul=%d\n", (int)(total * 2));

    total = i + d;
    printf("add=%d\n", (int)(total * 2));

    total = i / 2.0;
    printf("div=%d\n", (int)(total * 2));

    total = d - i;
    printf("sub=%d\n", (int)(total * 2));

    total = i * 2;
    printf("intmul=%d\n", (int)total);
    return 0;
}

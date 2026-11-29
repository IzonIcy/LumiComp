int printf(const char *format, ...);

int main(void) {
    int i = 5;
    double d = 2.25;

    printf("up=%d\n", (int)((double)i * 2));
    printf("down=%d\n", (int)d);
    printf("long=%d\n", (int)(long)d);
    printf("char=%d\n", (int)(char)65);
    printf("cond=%d\n", (double)i > 4.5);
    return 0;
}

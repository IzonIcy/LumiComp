int printf(const char *format, ...);

double scaled(int value) {
    return value * 2.5;
}

int halved(double value) {
    return value / 2;
}

int main(void) {
    printf("scaled=%d\n", (int)(scaled(4) * 2));
    printf("halved=%d\n", halved(9.0));
    printf("printf=%d\n", (int)(1.5 * 4));
    return 0;
}

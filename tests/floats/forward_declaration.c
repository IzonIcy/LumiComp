int printf(const char *format, ...);

double later(int value);

int main(void) {
    printf("forward=%d\n", (int)(later(3) * 2));
    return 0;
}

double later(int value) {
    return value * 1.5;
}

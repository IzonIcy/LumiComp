int printf(const char *format, ...);

int main(void) {
    int i = 3;
    double d = 1.5;
    int hits = 0;

    if (i > d) {
        hits = hits + 1;
    }
    if (d < i) {
        hits = hits + 1;
    }
    if (i == 3.0) {
        hits = hits + 1;
    }
    if (d != 1.5) {
        hits = hits + 100;
    }
    if (-2 < d) {
        hits = hits + 1;
    }

    printf("hits=%d\n", hits);
    return 0;
}

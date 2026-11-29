int printf(const char *format, ...);

int squares[6];

int main(void) {
    int i;

    for (i = 0; i < 6; i++) {
        squares[i] = i * i;
    }

    printf("squares=%d %d %d\n", squares[0], squares[3], squares[5]);
    return 0;
}

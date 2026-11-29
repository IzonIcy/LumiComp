int printf(const char *format, ...);

int cube[2][3][4];

int main(void) {
    int plane;
    int row;
    int column;
    int total = 0;

    for (plane = 0; plane < 2; plane++) {
        for (row = 0; row < 3; row++) {
            for (column = 0; column < 4; column++) {
                cube[plane][row][column] = plane * 100 + row * 10 + column;
                total += cube[plane][row][column];
            }
        }
    }

    printf("cube=%d %d %d total=%d\n", cube[0][0][0], cube[1][2][3], cube[1][0][2], total);
    return 0;
}

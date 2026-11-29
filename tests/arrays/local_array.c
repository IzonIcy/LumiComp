int printf(const char *format, ...);

int pairs[3][2];

int describe(int *values, int count) {
    int i;
    int total = 0;

    for (i = 0; i < count; i++) {
        total += values[i];
    }

    return total;
}

int main(void) {
    int local[4];
    int shed[2][3];
    int *alias;
    int row;
    int column;

    local[0] = 4;
    local[1] = 5;
    local[2] = 6;
    local[3] = 7;
    alias = local;

    for (row = 0; row < 2; row++) {
        for (column = 0; column < 3; column++) {
            shed[row][column] = row + column;
        }
    }

    pairs[0][0] = alias[1];
    pairs[2][1] = shed[1][2];

    printf("local=%d %d shed=%d %d\n", local[0], alias[3], shed[0][2], shed[1][0]);
    printf("pairs=%d %d sum=%d\n", pairs[0][0], pairs[2][1], describe(shed[1], 3));
    return 0;
}

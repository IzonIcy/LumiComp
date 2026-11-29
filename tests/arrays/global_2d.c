int printf(const char *format, ...);

int grid[4][5];

int main(void) {
    int row;
    int column;
    int total = 0;

    for (row = 0; row < 4; row++) {
        for (column = 0; column < 5; column++) {
            grid[row][column] = row * 10 + column;
        }
    }

    for (row = 0; row < 4; row++) {
        total += grid[row][4 - row];
    }

    printf("corners=%d %d total=%d\n", grid[0][0], grid[3][4], total);
    return 0;
}

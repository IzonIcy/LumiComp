int printf(const char *format, ...);

int table[3][4];

int sum_row(int *row, int count) {
    int i;
    int total = 0;

    for (i = 0; i < count; i++) {
        total += row[i];
    }

    return total;
}

int main(void) {
    int row;
    int column;
    int *second;

    for (row = 0; row < 3; row++) {
        for (column = 0; column < 4; column++) {
            table[row][column] = row * 4 + column;
        }
    }

    second = table[1];

    printf("row0=%d row2=%d second=%d %d\n", sum_row(table[0], 4), sum_row(table[2], 4), second[0], second[3]);
    return 0;
}

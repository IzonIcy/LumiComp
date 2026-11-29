/* Regression: a store to a global variable addresses the global, not a stack
 * slot that happens to carry its name. The emit-time destination resolver used
 * to search locals only, so every assignment to a global stored to a fresh slot
 * that the frame never covered. */

int printf(const char *format, ...);

int counter;
long total;
char flag;

int read_counter(void) {
    return counter;
}

void set_counter(int value) {
    counter = value;
}

void add_total(long value) {
    total = total + value;
}

int main(void) {
    counter = 4;
    set_counter(9);
    total = 1;
    add_total(41);
    flag = 7;

    printf("%d %d %ld %d\n", counter, read_counter(), total, flag);
    return counter + (int)total + flag;
}

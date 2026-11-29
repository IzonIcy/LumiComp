int printf(const char *format, ...);

double samples[4];
int counts[2];

int main(void) {
    int i;
    double total = 0;

    for (i = 0; i < 4; i++) {
        samples[i] = i * 1.25;
    }

    counts[0] = samples[3] * 2;
    counts[1] = 2.5 * 2;

    for (i = 0; i < 4; i++) {
        total = total + samples[i];
    }

    printf("counts=%d %d total=%d\n", counts[0], counts[1], (int)(total * 4));
    return 0;
}

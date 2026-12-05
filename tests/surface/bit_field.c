struct flags { unsigned a : 1; unsigned b : 2; };

int main(void) {
    struct flags f;
    f.a = 1;
    return (int)f.a - 1;
}

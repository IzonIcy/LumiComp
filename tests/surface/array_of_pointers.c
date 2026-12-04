int main(void) {
    int a[2];
    int *p[2];
    p[0] = a;
    return p[0][0];
}

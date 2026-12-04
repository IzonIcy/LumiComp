int main(void) {
    int a[2];
    int (*p)[2] = &a;
    return (*p)[0];
}

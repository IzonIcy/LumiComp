struct opaque;

int main(void) {
    struct opaque *p;
    struct opaque *q;

    q = p + 1;
    return q == p;
}

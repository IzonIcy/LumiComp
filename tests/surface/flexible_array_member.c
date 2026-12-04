struct blob { int count; int data[]; };

int main(void) {
    struct blob b;
    b.count = 0;
    return b.count;
}

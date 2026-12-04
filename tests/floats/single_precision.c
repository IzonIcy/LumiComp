int main(void) {
    float a = 1.5f;
    float b = a * 2.0f;
    float c = b - 0.25f;
    float whole = 3;

    if (c != 2.75f) {
        return 1;
    }
    if (!(c > a)) {
        return 2;
    }
    if ((whole + 1.0f) != 4.0f) {
        return 3;
    }

    return 0;
}

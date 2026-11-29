# Generates one C program per case around the wide integer types. Every
# statement reads a value back through printf in the type it was declared with,
# so a backend that drops the declared type shows up as a different number:
# a 64-bit result truncated to 32 bits, or unsigned arithmetic done as signed.

BEGIN {
    count = (count == "") ? 10 : count + 0
    outdir = (outdir == "") ? "." : outdir

    split("9223372036854775807 9223372036854775808 18446744073709551615 4294967296 8589934591 1000000000000000000 7223372036854775807 1234567890123456789", wide, " ")
    split("4000000000 3000000000 2147483648 4294967295 2500000000 123456789", unsigned32, " ")
    split("7 -11 3 12345 -4096 65537", small, " ")

    for (case_number = 0; case_number < count; case_number++) {
        seed = 4409 + case_number * 6151
        if (seed >= 2147483647) {
            seed = 1
        }

        path = sprintf("%s/case_%02d.c", outdir, case_number)
        printf "int printf(const char *format, ...);\n\n" > path
        printf "long long g_scaled(int seed) { return 4294967296 * (long long)seed + 7; }\n" >> path
        printf "unsigned int g_wrapped(unsigned int left, unsigned int right) { return left + right; }\n" >> path
        printf "long long g_product(long long left, long long right) { return left * right; }\n\n" >> path

        printf "int main(void) {\n" >> path
        printf "    long long wide = 0;\n" >> path
        printf "    unsigned long bigger = 0;\n" >> path
        printf "    unsigned int wrapped = 0;\n" >> path
        printf "    int narrow = 0;\n" >> path

        statements = 7 + rnd(4)
        for (step = 0; step < statements; step++) {
            draw = rnd(14)
            literal = pick_wide()
            other = pick_wide()
            small_literal = pick_small()
            posed = pick_unsigned32()
            spare = pick_unsigned32()

            if (draw == 0) {
                printf "    wide = %su;\n", literal >> path
                printf "    printf(\"case%d wide=%%lld\\n\", wide);\n", step >> path
            } else if (draw == 1) {
                printf "    wide = %su;\n", literal >> path
                printf "    printf(\"case%d quot=%%lld\\n\", wide / %d);\n", step, small_positive() >> path
            } else if (draw == 2) {
                printf "    printf(\"case%d scaled=%%lld\\n\", g_scaled(%d));\n", step, small_positive() >> path
            } else if (draw == 3) {
                printf "    printf(\"case%d scaledcmp=%%d\\n\", g_scaled(2) > 4294967295);\n", step >> path
            } else if (draw == 4) {
                printf "    wrapped = %du;\n", posed >> path
                printf "    wrapped = wrapped + %du;\n", spare >> path
                printf "    printf(\"case%d wrapped=%%u\\n\", wrapped);\n", step >> path
            } else if (draw == 5) {
                printf "    wrapped = %du;\n", posed >> path
                printf "    printf(\"case%d above=%%d\\n\", wrapped > %du);\n", step, spare >> path
            } else if (draw == 6) {
                printf "    wrapped = %du;\n", posed >> path
                printf "    printf(\"case%d shrink=%%d\\n\", (int)(wrapped / 1000000));\n", step >> path
            } else if (draw == 7) {
                printf "    narrow = %d;\n", small_literal >> path
                printf "    wide = narrow;\n", "" >> path
                printf "    printf(\"case%d widen=%%lld\\n\", wide * 4294967297);\n", step >> path
            } else if (draw == 8) {
                printf "    printf(\"case%d product=%%lld\\n\", g_product(%d, %d));\n", step, small_literal, small_positive() >> path
            } else if (draw == 9) {
                printf "    bigger = %su;\n", other >> path
                printf "    printf(\"case%d udiv=%%lu\\n\", bigger / %d);\n", step, small_positive() >> path
            } else if (draw == 10) {
                printf "    bigger = %su;\n", other >> path
                printf "    printf(\"case%d ushift=%%lu\\n\", bigger >> %d);\n", step, 1 + rnd(8) >> path
            } else if (draw == 11) {
                printf "    printf(\"case%d uret=%%u\\n\", g_wrapped(%du, %du));\n", step, posed, spare >> path
            } else if (draw == 12) {
                printf "    wide = %su;\n", literal >> path
                printf "    printf(\"case%d masked=%%lld\\n\", (wide & 4294967295) | %d);\n", step, small_positive() >> path
            } else {
                printf "    printf(\"case%d ubound=%%d\\n\", %su > %d);\n", step, literal, small_positive() >> path
            }
        }

        printf "    return 0;\n" >> path
        printf "}\n" >> path
        close(path)
    }
}

function rnd(limit) {
    seed = (seed * 16807) % 2147483647
    return int((seed / 2147483647) * limit)
}

function pick_wide() {
    return wide[rnd(8) + 1]
}

function pick_unsigned32() {
    return unsigned32[rnd(6) + 1]
}

function pick_small() {
    return small[rnd(6) + 1]
}

function small_positive() {
    value = small[rnd(6) + 1]
    return (value < 0) ? -value : value
}

# Generates one C program per case. Every statement moves a value between an
# integer type and a double, and prints an integer only, so the backend's output
# is comparable with the host compiler's. Nothing depends on the order of the
# statements: each one writes its temporaries before reading them.

BEGIN {
    count = (count == "") ? 12 : count + 0
    outdir = (outdir == "") ? "." : outdir

    split("1.5 2.25 0.5 100.0 -3.75 7.0 0.125 3.0 16.5 -0.25", doubles, " ")
    split("3 -7 11 2 41 -19 5 -13 9", ints, " ")
    split("4000000000 3000000000 2147483648 123456789", unsigneds, " ")

    for (case_number = 0; case_number < count; case_number++) {
        seed = 1709 + case_number * 7919
        if (seed >= 2147483647) {
            seed = 1
        }

        path = sprintf("%s/case_%02d.c", outdir, case_number)
        printf "int printf(const char *format, ...);\n\n" > path
        printf "double g_scale(int pixel, double factor) { return pixel * factor; }\n" >> path
        printf "int g_trunc(double amount) { return amount; }\n" >> path
        printf "double g_pick(int flag, double left, int right) { if (flag) { return left; } return right; }\n\n" >> path

        printf "int main(void) {\n" >> path
        printf "    int base = %d;\n", pick_ints() >> path
        printf "    unsigned int wide = %du;\n", pick_unsigneds() >> path
        printf "    double cell;\n" >> path
        printf "    int whole;\n" >> path
        printf "    double boxes[3];\n" >> path

        statements = 7 + rnd(4)
        for (step = 0; step < statements; step++) {
            draw = rnd(14)
            left = pick_ints()
            right = pick_ints()
            factor = pick_doubles()
            other = pick_doubles()
            if (step % 2 == 0) {
                cell = "cell"
            } else {
                cell = "boxes[1]"
            }

            if (draw == 0) {
                printf "    %s = base * %s;\n", cell, factor >> path
                printf "    printf(\"case%d mul=%%d\\n\", (int)(%s * 8));\n", step, cell >> path
            } else if (draw == 1) {
                printf "    %s = %s * base;\n", cell, factor >> path
                printf "    printf(\"case%d rsub=%%d\\n\", (int)(%s - base));\n", step, cell >> path
            } else if (draw == 2) {
                printf "    %s = base / %s;\n", cell, factor >> path
                printf "    printf(\"case%d quot=%%d\\n\", (int)(%s * 16));\n", step, cell >> path
            } else if (draw == 3) {
                printf "    whole = %s;\n", other >> path
                printf "    printf(\"case%d trunc=%%d\\n\", whole);\n", step >> path
            } else if (draw == 4) {
                printf "    %s = base + %s;\n", cell, factor >> path
                printf "    %s = %s - base;\n", cell, cell >> path
                printf "    printf(\"case%d mixed=%%d\\n\", (int)(%s * 32));\n", step, cell >> path
            } else if (draw == 5) {
                printf "    printf(\"case%d lt=%%d\\n\", base < %s);\n", step, factor >> path
                printf "    printf(\"case%d gt=%%d\\n\", base > %s);\n", step, other >> path
            } else if (draw == 6) {
                printf "    printf(\"case%d eq=%%d\\n\", base == %s);\n", step, factor >> path
            } else if (draw == 7) {
                printf "    printf(\"case%d scale=%%d\\n\", (int)(g_scale(base, %s) * 4));\n", step, factor >> path
            } else if (draw == 8) {
                printf "    printf(\"case%d narrow=%%d\\n\", g_trunc(%s));\n", step, factor >> path
            } else if (draw == 9) {
                printf "    %s = base;\n", cell >> path
                printf "    %s = %s / 4;\n", cell, cell >> path
                printf "    printf(\"case%d widen=%%d\\n\", (int)(%s * 64));\n", step, cell >> path
            } else if (draw == 10) {
                printf "    %s = wide;\n", cell >> path
                printf "    printf(\"case%d usigned=%%d\\n\", (int)(%s / 1000000));\n", step, cell >> path
            } else if (draw == 11) {
                printf "    %s = -base;\n", cell >> path
                printf "    %s = %s * %s;\n", cell, cell, factor >> path
                printf "    printf(\"case%d negated=%%d\\n\", (int)(%s * 8));\n", step, cell >> path
            } else if (draw == 12) {
                printf "    printf(\"case%d pick=%%d\\n\", (int)(g_pick(%d, %s, %d) * 2));\n", step, left % 2 + 1, factor, right >> path
            } else {
                printf "    %s = (double)base + (double)%s;\n", cell, right >> path
                printf "    printf(\"case%d casts=%%d\\n\", (int)(%s * 8));\n", step, cell >> path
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

function pick_ints() {
    return ints[rnd(9) + 1]
}

function pick_doubles() {
    return doubles[rnd(10) + 1]
}

function pick_unsigneds() {
    return unsigneds[rnd(4) + 1]
}

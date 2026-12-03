# Generates one C program per case around pointer arithmetic. Every statement
# reaches an array element twice, once through `*(p + k)` and once through
# `p[k]` or `arr[k]`, and prints the value it read. A backend that scales one
# form and not the other shows up as a different number in the output.

BEGIN {
    count = (count == "") ? 12 : count + 0
    outdir = (outdir == "") ? "." : outdir

    split("1 2 3 5 7 11 13 17", values, " ")

    for (case_number = 0; case_number < count; case_number++) {
        seed = 6151 + case_number * 7919
        if (seed >= 2147483647) {
            seed = 1
        }

        path = sprintf("%s/case_%02d.c", outdir, case_number)
        printf "int printf(const char *format, ...);\n\n" > path
        printf "int main(void) {\n" >> path
        printf "    int arr[8];\n" >> path
        printf "    int *p;\n" >> path

        for (slot = 0; slot < 8; slot++) {
            printf "    arr[%d] = %d;\n", slot, values[slot + 1] >> path
        }

        statements = 8 + rnd(5)
        for (step = 0; step < statements; step++) {
            draw = rnd(6)
            base = rnd(6)
            offset = 1 + rnd(7 - base)
            value = values[rnd(8) + 1]

            if (draw == 0) {
                printf "    p = arr + %d;\n", base >> path
                printf "    printf(\"case%d deref=%%d\\n\", *(p + %d));\n", step, offset >> path
            } else if (draw == 1) {
                printf "    p = arr + %d;\n", base >> path
                printf "    printf(\"case%d sub=%%d\\n\", p[%d]);\n", step, offset >> path
            } else if (draw == 2) {
                printf "    *(arr + %d) = %d;\n", base + offset, value >> path
                printf "    printf(\"case%d write=%%d\\n\", arr[%d]);\n", step, base + offset >> path
            } else if (draw == 3) {
                printf "    p = &arr[%d];\n", base >> path
                printf "    *(p + %d) = %d;\n", offset, value >> path
                printf "    printf(\"case%d store=%%d\\n\", arr[%d]);\n", step, base + offset >> path
            } else if (draw == 4) {
                printf "    arr[%d] = %d;\n", base, value >> path
                printf "    printf(\"case%d read=%%d\\n\", *(arr + %d));\n", step, base >> path
            } else {
                printf "    p = arr;\n" >> path
                printf "    p = p + %d;\n", base >> path
                printf "    printf(\"case%d moved=%%d\\n\", *p);\n", step >> path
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

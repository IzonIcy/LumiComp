#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "ccompiler/string_index.h"

/* 1000 names take the table through its initial capacity (64) and five
 * growths, to 2048. */
#define NAME_COUNT 1000

static char names[NAME_COUNT][16];
static int failures;

static void expect(bool condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "string index smoke: %s\n", message);
        failures++;
    }
}

static void reset_index(CCStringIndex *index) {
    memset(index, 0, sizeof(*index));
}

static void prepare_names(void) {
    size_t index;

    for (index = 0; index < NAME_COUNT; index++) {
        snprintf(names[index], sizeof(names[index]), "name%zu", index);
    }
}

static void check_empty_index(void) {
    CCStringIndex index;

    reset_index(&index);
    expect(cc_string_index_find(&index, "missing") == CC_STRING_INDEX_NONE, "empty index finds nothing");
    expect(cc_string_index_find(&index, NULL) == CC_STRING_INDEX_NONE, "empty index tolerates a null name");
    cc_string_index_free(&index);
}

static void check_growth(void) {
    CCStringIndex index;
    size_t position;

    reset_index(&index);
    for (position = 0; position < NAME_COUNT; position++) {
        cc_string_index_insert(&index, names[position], position);
    }

    for (position = 0; position < NAME_COUNT; position++) {
        expect(
            cc_string_index_find(&index, names[position]) == position,
            "every name resolves to its own position after growing"
        );
    }

    expect(
        cc_string_index_find(&index, "absent") == CC_STRING_INDEX_NONE,
        "a missing name resolves to CC_STRING_INDEX_NONE"
    );
    expect(cc_string_index_find(&index, NULL) == CC_STRING_INDEX_NONE, "a null name resolves to CC_STRING_INDEX_NONE");

    cc_string_index_free(&index);
}

static void check_duplicate(void) {
    CCStringIndex index;
    size_t position;

    reset_index(&index);
    cc_string_index_insert(&index, "duplicate", 3);
    cc_string_index_insert(&index, "duplicate", 41);
    expect(cc_string_index_find(&index, "duplicate") == 41, "a duplicate insert replaces the registered position");

    for (position = 0; position < NAME_COUNT; position++) {
        cc_string_index_insert(&index, names[position], position);
    }

    expect(cc_string_index_find(&index, "duplicate") == 41, "the replacement survives a rehash");
    expect(cc_string_index_find(&index, names[NAME_COUNT - 1]) == NAME_COUNT - 1, "growth does not disturb other names");

    cc_string_index_free(&index);
}

static void check_zeroed_free(void) {
    CCStringIndex index;

    reset_index(&index);
    cc_string_index_free(&index);
    cc_string_index_free(&index);
    expect(cc_string_index_find(&index, "missing") == CC_STRING_INDEX_NONE, "freeing a zeroed index leaves it empty");

    cc_string_index_insert(&index, "reused", 9);
    expect(cc_string_index_find(&index, "reused") == 9, "a freed index accepts new entries");
    cc_string_index_free(&index);
}

int main(void) {
    prepare_names();

    check_empty_index();
    check_growth();
    check_duplicate();
    check_zeroed_free();

    if (failures != 0) {
        fprintf(stderr, "string index smoke: %d failures\n", failures);
        return 1;
    }

    printf("string index smoke test passed\n");
    return 0;
}

#include "ccompiler/string_index.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ccompiler/util.h"

/* FNV-1a. Names here are short identifiers, so the loop cost is noise next
 * to the strcmp scan it replaces. */
static size_t cc_string_index_hash(const char *text) {
    uint64_t hash;
    const unsigned char *cursor;

    hash = UINT64_C(14695981039346656037);
    for (cursor = (const unsigned char *)text; *cursor != '\0'; cursor++) {
        hash ^= (uint64_t)*cursor;
        hash *= UINT64_C(1099511628211);
    }

    return (size_t)hash;
}

static void cc_string_index_rehash(CCStringIndex *index, size_t new_capacity) {
    CCStringIndexEntry *old_entries;
    size_t old_capacity;
    size_t slot;

    old_entries = index->entries;
    old_capacity = index->capacity;

    index->entries = cc_reallocate_or_die(NULL, new_capacity * sizeof(*index->entries));
    memset(index->entries, 0, new_capacity * sizeof(*index->entries));
    index->capacity = new_capacity;

    for (slot = 0; slot < old_capacity; slot++) {
        size_t target;

        if (old_entries[slot].name == NULL) {
            continue;
        }

        target = cc_string_index_hash(old_entries[slot].name) & (new_capacity - 1);
        while (index->entries[target].name != NULL) {
            target = (target + 1) & (new_capacity - 1);
        }
        index->entries[target] = old_entries[slot];
    }

    free(old_entries);
}

/* Returns the slot holding name, or the empty slot name belongs in. */
static size_t cc_string_index_probe(const CCStringIndex *index, const char *name) {
    size_t slot;

    slot = cc_string_index_hash(name) & (index->capacity - 1);
    while (index->entries[slot].name != NULL) {
        if (strcmp(index->entries[slot].name, name) == 0) {
            break;
        }
        slot = (slot + 1) & (index->capacity - 1);
    }

    return slot;
}

void cc_string_index_free(CCStringIndex *index) {
    free(index->entries);
    index->entries = NULL;
    index->capacity = 0;
    index->count = 0;
}

size_t cc_string_index_find(const CCStringIndex *index, const char *name) {
    size_t slot;

    if (index->capacity == 0 || name == NULL) {
        return CC_STRING_INDEX_NONE;
    }

    slot = cc_string_index_probe(index, name);
    if (index->entries[slot].name == NULL) {
        return CC_STRING_INDEX_NONE;
    }

    return index->entries[slot].position;
}

void cc_string_index_insert(CCStringIndex *index, const char *name, size_t position) {
    size_t slot;

    if (index->capacity != 0) {
        slot = cc_string_index_probe(index, name);
        if (index->entries[slot].name != NULL) {
            index->entries[slot].position = position;
            return;
        }
    }

    if ((index->count + 1) * 2 > index->capacity) {
        cc_string_index_rehash(index, index->capacity == 0 ? 64 : index->capacity * 2);
    }

    slot = cc_string_index_probe(index, name);
    index->entries[slot].name = name;
    index->entries[slot].position = position;
    index->count++;
}

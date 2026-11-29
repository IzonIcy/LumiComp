#ifndef CCOMPILER_STRING_INDEX_H
#define CCOMPILER_STRING_INDEX_H

#include <stddef.h>

/* Maps a borrowed name to a position in a caller-owned array of entries.
 * Scopes grow without bound in a large translation unit, so a linear scan
 * per lookup turns declaration checking and name binding quadratic.
 *
 * Zero-initialise the index before first use. A zeroed index is empty and
 * may be freed. */
typedef struct {
    const char *name;
    size_t position;
} CCStringIndexEntry;

typedef struct {
    CCStringIndexEntry *entries;
    size_t capacity;
    size_t count;
} CCStringIndex;

#define CC_STRING_INDEX_NONE ((size_t)-1)

/* Frees the table and leaves the index empty, so freeing a zeroed or already
 * freed index is safe. */
void cc_string_index_free(CCStringIndex *index);

/* Returns the position registered for name, or CC_STRING_INDEX_NONE. name is
 * borrowed for the length of the call and may be NULL. */
size_t cc_string_index_find(const CCStringIndex *index, const char *name);

/* Registers position for name, replacing the position of a name that is
 * already registered. The index borrows name; the caller keeps it alive and
 * unchanged, and name must not be NULL. */
void cc_string_index_insert(CCStringIndex *index, const char *name, size_t position);

#endif

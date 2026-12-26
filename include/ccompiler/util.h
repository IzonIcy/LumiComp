#ifndef CCOMPILER_UTIL_H
#define CCOMPILER_UTIL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

/* Growable byte buffer used by the stages that render text. */
typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} CCStringBuilder;

void cc_builder_append_range(CCStringBuilder *builder, const char *text, size_t length);
void cc_builder_append_cstring(CCStringBuilder *builder, const char *text);
void cc_builder_append_char(CCStringBuilder *builder, char ch);
/* Appends formatted text, growing the builder when the result does not fit
 * the stack buffer. Returns false when the format itself fails. */
bool cc_builder_append_vformat(CCStringBuilder *builder, const char *format, va_list args);
bool cc_builder_append_vformat_line(CCStringBuilder *builder, const char *format, va_list args);
char *cc_builder_take_string(CCStringBuilder *builder);

typedef struct {
    char *data;
    size_t length;
} CCLoadedFile;

/* Why a file could not be loaded. The boundary decides what to print. */
typedef enum {
    CC_FILE_OK = 0,
    CC_FILE_OPEN_FAILED,
    CC_FILE_NOT_REGULAR,
    CC_FILE_SEEK_FAILED,
    CC_FILE_LENGTH_FAILED,
    CC_FILE_REWIND_FAILED,
    CC_FILE_SHORT_READ,
    CC_FILE_TOO_LARGE
} CCFileStatus;

/* Reads the whole file at path into memory. Only regular files are readable:
 * the length of anything else comes from the filesystem and cannot be trusted. */
CCFileStatus cc_read_file(const char *path, CCLoadedFile *file);
bool cc_is_regular_file(const char *path);
void cc_free_loaded_file(CCLoadedFile *file);

/* Next capacity for a doubling array: initial when empty, else twice the
 * current capacity. Callers reallocate their own storage. */
size_t cc_next_capacity(size_t capacity, size_t initial);

void *cc_reallocate_or_die(void *memory, size_t size);
char *cc_duplicate_string(const char *text);
char *cc_duplicate_range(const char *text, size_t length);
char *cc_format_message(const char *format, va_list args);
char *cc_format_string(const char *format, ...);

/* Grows a doubling array to hold one more element when it is full. */
#define CC_GROW(items, count, capacity, initial) do {                  \
    if ((count) == (capacity)) {                                       \
        (capacity) = cc_next_capacity((capacity), (initial));           \
        (items) = cc_reallocate_or_die((items), (capacity) * sizeof(*(items))); \
    }                                                                  \
} while (0)

#endif

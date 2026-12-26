#include "ccompiler/util.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

bool cc_is_regular_file(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 && S_ISREG(status.st_mode);
}

CCFileStatus cc_read_file(const char *path, CCLoadedFile *file) {
    FILE *stream;
    struct stat status;
    long file_length;
    size_t bytes_read;

    memset(file, 0, sizeof(*file));

    /* A directory opens fine, and fseek/ftell then report a length for it that
     * on Linux reaches LONG_MAX, so the allocation below asks for 2^63 bytes.
     * Refuse anything that is not a regular file before opening it, which also
     * keeps a FIFO from blocking the open. A missing path falls through so
     * fopen can report why. */
    if (stat(path, &status) == 0 && !S_ISREG(status.st_mode)) {
        return CC_FILE_NOT_REGULAR;
    }

    stream = fopen(path, "rb");
    if (stream == NULL) {
        return CC_FILE_OPEN_FAILED;
    }

    if (fseek(stream, 0, SEEK_END) != 0) {
        fclose(stream);
        return CC_FILE_SEEK_FAILED;
    }

    file_length = ftell(stream);
    if (file_length < 0) {
        fclose(stream);
        return CC_FILE_LENGTH_FAILED;
    }

    if ((uint64_t)file_length > UINT32_MAX) {
        fclose(stream);
        return CC_FILE_TOO_LARGE;
    }

    if (fseek(stream, 0, SEEK_SET) != 0) {
        fclose(stream);
        return CC_FILE_REWIND_FAILED;
    }

    file->data = cc_reallocate_or_die(NULL, (size_t)file_length + 1);
    bytes_read = fread(file->data, 1, (size_t)file_length, stream);
    fclose(stream);

    if (bytes_read != (size_t)file_length) {
        free(file->data);
        file->data = NULL;
        return CC_FILE_SHORT_READ;
    }

    file->data[file_length] = '\0';
    file->length = (size_t)file_length;
    return CC_FILE_OK;
}

void cc_free_loaded_file(CCLoadedFile *file) {
    free(file->data);
    file->data = NULL;
    file->length = 0;
}

size_t cc_next_capacity(size_t capacity, size_t initial) {
    return capacity == 0 ? initial : capacity * 2;
}

void *cc_reallocate_or_die(void *memory, size_t size) {
    void *result;

    if (size == 0) {
        size = 1;
    }

    result = realloc(memory, size);
    if (result == NULL) {
        fprintf(stderr, "fatal: out of memory\n");
        exit(EXIT_FAILURE);
    }

    return result;
}

static void cc_builder_reserve(CCStringBuilder *builder, size_t extra) {
    size_t required;
    size_t new_capacity;

    required = builder->length + extra + 1;
    if (required <= builder->capacity) {
        return;
    }

    new_capacity = builder->capacity == 0 ? 128 : builder->capacity;
    while (new_capacity < required) {
        new_capacity *= 2;
    }

    builder->data = cc_reallocate_or_die(builder->data, new_capacity);
    builder->capacity = new_capacity;
}

void cc_builder_append_range(CCStringBuilder *builder, const char *text, size_t length) {
    cc_builder_reserve(builder, length);

    if (length > 0) {
        memcpy(builder->data + builder->length, text, length);
    }
    builder->length += length;
    builder->data[builder->length] = '\0';
}

void cc_builder_append_cstring(CCStringBuilder *builder, const char *text) {
    cc_builder_append_range(builder, text, strlen(text));
}

void cc_builder_append_char(CCStringBuilder *builder, char ch) {
    cc_builder_append_range(builder, &ch, 1);
}

bool cc_builder_append_vformat(CCStringBuilder *builder, const char *format, va_list args) {
    va_list copy;
    int needed;
    size_t available;

    va_copy(copy, args);
    cc_builder_reserve(builder, 256);
    available = builder->capacity - builder->length;
    needed = vsnprintf(builder->data + builder->length, available, format, args);

    if (needed < 0) {
        va_end(copy);
        return false;
    }

    if ((size_t)needed >= available) {
        cc_builder_reserve(builder, (size_t)needed);
        vsnprintf(builder->data + builder->length, builder->capacity - builder->length, format, copy);
    }
    builder->length += (size_t)needed;
    va_end(copy);
    return true;
}

bool cc_builder_append_vformat_line(CCStringBuilder *builder, const char *format, va_list args) {
    if (!cc_builder_append_vformat(builder, format, args)) {
        return false;
    }
    cc_builder_append_char(builder, '\n');
    return true;
}

char *cc_builder_take_string(CCStringBuilder *builder) {
    char *data;

    if (builder->data == NULL) {
        data = cc_duplicate_string("");
    } else {
        data = builder->data;
    }

    builder->data = NULL;
    builder->length = 0;
    builder->capacity = 0;
    return data;
}

char *cc_duplicate_string(const char *text) {
    size_t length;
    char *copy;

    length = strlen(text) + 1;
    copy = cc_reallocate_or_die(NULL, length);
    memcpy(copy, text, length);
    return copy;
}

char *cc_duplicate_range(const char *text, size_t length) {
    char *copy;

    copy = cc_reallocate_or_die(NULL, length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

char *cc_format_message(const char *format, va_list args) {
    char stack_buffer[256];
    char *heap_buffer;
    int needed;
    va_list copy;

    va_copy(copy, args);
    needed = vsnprintf(stack_buffer, sizeof(stack_buffer), format, args);

    if (needed < 0) {
        va_end(copy);
        return cc_duplicate_string("<format_error>");
    }

    if ((size_t)needed < sizeof(stack_buffer)) {
        va_end(copy);
        return cc_duplicate_string(stack_buffer);
    }

    heap_buffer = cc_reallocate_or_die(NULL, (size_t)needed + 1);
    vsnprintf(heap_buffer, (size_t)needed + 1, format, copy);
    va_end(copy);
    return heap_buffer;
}

char *cc_format_string(const char *format, ...) {
    char *message;
    va_list args;

    va_start(args, format);
    message = cc_format_message(format, args);
    va_end(args);
    return message;
}

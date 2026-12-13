#include "ccompiler/diagnostic.h"
#include "ccompiler/util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *cc_source_path(const CCSourceView *source) {
    if (source->path == NULL || source->path[0] == '\0') {
        return "<input>";
    }

    return source->path;
}

static const char *cc_diagnostic_path(const CCSourceView *source, const CCDiagnostic *diagnostic) {
    if (diagnostic->path != NULL && diagnostic->path[0] != '\0') {
        return diagnostic->path;
    }

    return cc_source_path(source);
}

static size_t cc_clamp_offset(const CCSourceView *source, size_t offset) {
    if (offset > source->length) {
        return source->length;
    }

    return offset;
}

static size_t cc_find_line_start(const CCSourceView *source, size_t offset) {
    size_t index;

    index = cc_clamp_offset(source, offset);
    while (index > 0 && source->text[index - 1] != '\n' && source->text[index - 1] != '\r') {
        index--;
    }

    return index;
}

static size_t cc_find_line_end(const CCSourceView *source, size_t offset) {
    size_t index;

    index = cc_clamp_offset(source, offset);
    while (index < source->length && source->text[index] != '\n' && source->text[index] != '\r') {
        index++;
    }

    return index;
}

void cc_print_diagnostics(
    FILE *out,
    const CCSourceView *source,
    const CCDiagnostic *diagnostics,
    size_t diagnostic_count
) {
    size_t index;

    for (index = 0; index < diagnostic_count; index++) {
        const CCDiagnostic *diagnostic;
        const char *diagnostic_path;
        bool can_print_source_line;
        size_t line_start;
        size_t line_end;
        size_t underline_length;
        size_t caret_index;

        diagnostic = &diagnostics[index];
        diagnostic_path = cc_diagnostic_path(source, diagnostic);
        can_print_source_line = source->text != NULL
            && source->length > 0
            && strcmp(diagnostic_path, cc_source_path(source)) == 0;

        fprintf(
            out,
            "%s:%zu:%zu: %s: %s\n",
            diagnostic_path,
            diagnostic->span.line,
            diagnostic->span.column,
            "error",
            diagnostic->message
        );

        if (!can_print_source_line) {
            continue;
        }

        line_start = cc_find_line_start(source, diagnostic->span.offset);
        line_end = cc_find_line_end(source, diagnostic->span.offset);
        underline_length = diagnostic->span.length == 0 ? 1 : diagnostic->span.length;

        if (diagnostic->span.offset + underline_length > line_end) {
            underline_length = line_end > diagnostic->span.offset ? line_end - diagnostic->span.offset : 1;
        }

        fwrite(source->text + line_start, 1, line_end - line_start, out);
        fputc('\n', out);

        for (caret_index = line_start; caret_index < diagnostic->span.offset; caret_index++) {
            fputc(source->text[caret_index] == '\t' ? '\t' : ' ', out);
        }

        fputc('^', out);
        for (caret_index = 1; caret_index < underline_length; caret_index++) {
            fputc('~', out);
        }
        fputc('\n', out);
    }
}

static void cc_append_diagnostic(CCDiagnosticBuffer *buffer, CCSpan span, const char *path, char *message) {
    CCDiagnostic *entry;

    CC_GROW(buffer->items, buffer->count, buffer->capacity, 8);

    entry = &buffer->items[buffer->count];
    entry->span = span;
    entry->path = path == NULL ? NULL : cc_duplicate_string(path);
    entry->message = message;
    buffer->count++;
}

/* Returns true if another diagnostic may be recorded. The first call past
 * the cap records a single overflow notice; later calls are dropped.
 * Guards against unbounded memory growth from error cascades on
 * pathological input (e.g. deeply nested or non-advancing parse errors). */
static bool cc_diagnostic_buffer_can_add(CCDiagnosticBuffer *buffer) {
    if (buffer->count < CC_MAX_DIAGNOSTICS) {
        return true;
    }

    if (buffer->count == CC_MAX_DIAGNOSTICS) {
        buffer->items[buffer->count].span = (CCSpan){0};
        buffer->items[buffer->count].path = NULL;
        buffer->items[buffer->count].message = cc_duplicate_string("too many errors; further diagnostics suppressed");
        buffer->count++;
    }

    return false;
}

void cc_diagnostic_buffer_vadd(
    CCDiagnosticBuffer *buffer,
    CCSpan span,
    size_t source_length,
    const char *path,
    const char *format,
    va_list args
) {
    if (!cc_diagnostic_buffer_can_add(buffer)) {
        return;
    }

    if (span.length == 0 && span.offset < source_length) {
        span.length = 1;
    }

    cc_append_diagnostic(buffer, span, path, cc_format_message(format, args));
}

void cc_diagnostic_buffer_free(CCDiagnosticBuffer *buffer) {
    size_t index;

    for (index = 0; index < buffer->count; index++) {
        free(buffer->items[index].path);
        free(buffer->items[index].message);
    }

    free(buffer->items);
    memset(buffer, 0, sizeof(*buffer));
}

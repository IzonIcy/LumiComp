#ifndef CCOMPILER_DIAGNOSTIC_H
#define CCOMPILER_DIAGNOSTIC_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "ccompiler/token.h"

typedef struct {
    const char *path;
    const char *text;
    size_t length;
} CCSourceView;

typedef struct {
    CCSpan span;
    char *path;
    char *message;
} CCDiagnostic;

typedef struct {
    CCDiagnostic *items;
    size_t count;
    size_t capacity;
} CCDiagnosticBuffer;

/* Cap on diagnostics per stage. Keep below 256: diagnostic buffers double
 * from 8 slots, so capacity always exceeds the cap when it is hit. */
#define CC_MAX_DIAGNOSTICS 200

/* Records one diagnostic against span, extending a zero-length span to one
 * character where the source has one. The message is formatted into a fresh
 * string the buffer owns afterwards; path is copied when non-NULL. */
void cc_diagnostic_buffer_vadd(
    CCDiagnosticBuffer *buffer,
    CCSpan span,
    size_t source_length,
    const char *path,
    const char *format,
    va_list args
);

/* Frees what the buffer owns and leaves it empty. Freeing a zeroed buffer is
 * safe. */
void cc_diagnostic_buffer_free(CCDiagnosticBuffer *buffer);

void cc_print_diagnostics(
    FILE *out,
    const CCSourceView *source,
    const CCDiagnostic *diagnostics,
    size_t diagnostic_count
);

#endif

#ifndef CCOMPILER_LEXER_H
#define CCOMPILER_LEXER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "ccompiler/diagnostic.h"

typedef struct {
    CCToken *items;
    size_t count;
    size_t capacity;
} CCTokenBuffer;

typedef struct {
    CCSourceView source;
    CCTokenBuffer tokens;
    CCDiagnosticBuffer diagnostics;
} CCLexResult;

/* Character classes for C identifiers. */
bool cc_is_identifier_start(char ch);
bool cc_is_identifier_part(char ch);

void cc_lex_source(const CCSourceView *source, CCLexResult *result);
void cc_lex_result_free(CCLexResult *result);

#endif

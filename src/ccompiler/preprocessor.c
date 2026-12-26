#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L

#include "ccompiler/preprocessor.h"
#include "ccompiler/string_index.h"
#include "ccompiler/util.h"

#include <ctype.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define CC_ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define CC_MAX_MACRO_EXPANSION_DEPTH 32
#define CC_MAX_INCLUDE_DEPTH 200
#define CC_PATH_BUFFER_SIZE 4096

typedef struct {
    char *name;
    bool is_function_like;
    char **parameters;
    size_t parameter_count;
    char *replacement;
    bool expanding;
} CCMacro;

typedef struct {
    bool parent_active;
    bool current_active;
    bool branch_taken;
} CCConditionalFrame;

typedef struct {
    char **paths;
    size_t count;
    size_t capacity;
} CCPragmaOnceSet;

typedef struct {
    CCDiagnosticBuffer diagnostics;
    CCMacro *macros;
    size_t macro_count;
    size_t macro_capacity;
    CCStringIndex macro_index;
    CCConditionalFrame *conditionals;
    size_t conditional_count;
    size_t conditional_capacity;
    CCPragmaOnceSet pragma_once_files;
    size_t include_depth;
    bool in_block_comment;
} CCPreprocessor;



static void cc_add_diagnostic(
    CCPreprocessor *preprocessor,
    const char *path,
    size_t offset,
    size_t line,
    size_t column,
    size_t length,
    const char *format,
    ...
) {
    CCSpan span;
    va_list args;

    span.offset = (uint32_t)offset;
    span.line = (uint32_t)line;
    span.column = (uint32_t)column;
    span.length = (uint32_t)(length == 0 ? 1 : length);

    va_start(args, format);
    cc_diagnostic_buffer_vadd(&preprocessor->diagnostics, span, length, path, format, args);
    va_end(args);
}

static bool cc_pragma_once_contains(const CCPragmaOnceSet *set, const char *path) {
    size_t i;

    for (i = 0; i < set->count; i++) {
        if (strcmp(set->paths[i], path) == 0) {
            return true;
        }
    }

    return false;
}

static void cc_pragma_once_add(CCPragmaOnceSet *set, const char *path) {
    if (cc_pragma_once_contains(set, path)) {
        return;
    }

    CC_GROW(set->paths, set->count, set->capacity, 8);

    set->paths[set->count] = cc_duplicate_string(path);
    set->count++;
}

static void cc_pragma_once_free(CCPragmaOnceSet *set) {
    size_t i;

    for (i = 0; i < set->count; i++) {
        free(set->paths[i]);
    }

    free(set->paths);
    set->paths = NULL;
    set->count = 0;
    set->capacity = 0;
}

static char *cc_get_canonical_path(const char *path) {
    char *canonical;
    char resolved[CC_PATH_BUFFER_SIZE];

    if (realpath(path, resolved) == NULL) {
        return cc_duplicate_string(path);
    }

    canonical = cc_duplicate_string(resolved);
    return canonical;
}


static void cc_free_macro(CCMacro *macro) {
    size_t index;

    free(macro->name);
    for (index = 0; index < macro->parameter_count; index++) {
        free(macro->parameters[index]);
    }
    free(macro->parameters);
    free(macro->replacement);

    macro->name = NULL;
    macro->parameters = NULL;
    macro->replacement = NULL;
    macro->parameter_count = 0;
}

static CCMacro *cc_find_macro(CCPreprocessor *preprocessor, const char *name) {
    size_t position;

    position = cc_string_index_find(&preprocessor->macro_index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &preprocessor->macros[position];
}

static void cc_rebuild_macro_index(CCPreprocessor *preprocessor) {
    size_t index;

    cc_string_index_free(&preprocessor->macro_index);
    for (index = 0; index < preprocessor->macro_count; index++) {
        cc_string_index_insert(&preprocessor->macro_index, preprocessor->macros[index].name, index);
    }
}

static void cc_remove_macro(CCPreprocessor *preprocessor, const char *name) {
    size_t position;

    position = cc_string_index_find(&preprocessor->macro_index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return;
    }

    cc_free_macro(&preprocessor->macros[position]);
    memmove(
        &preprocessor->macros[position],
        &preprocessor->macros[position + 1],
        (preprocessor->macro_count - position - 1) * sizeof(*preprocessor->macros)
    );
    preprocessor->macro_count--;
    cc_rebuild_macro_index(preprocessor);
}

static void cc_store_macro(CCPreprocessor *preprocessor, CCMacro macro) {
    CCMacro *existing;

    existing = cc_find_macro(preprocessor, macro.name);
    if (existing != NULL) {
        cc_free_macro(existing);
        *existing = macro;
        cc_rebuild_macro_index(preprocessor);
        return;
    }

    CC_GROW(preprocessor->macros, preprocessor->macro_count, preprocessor->macro_capacity, 8);

    preprocessor->macros[preprocessor->macro_count] = macro;
    cc_string_index_insert(&preprocessor->macro_index, macro.name, preprocessor->macro_count);
    preprocessor->macro_count++;
}

static size_t cc_skip_spaces(const char *text, size_t length, size_t index) {
    while (index < length && (text[index] == ' ' || text[index] == '\t')) {
        index++;
    }

    return index;
}

static bool cc_current_block_active(const CCPreprocessor *preprocessor) {
    if (preprocessor->conditional_count == 0) {
        return true;
    }

    return preprocessor->conditionals[preprocessor->conditional_count - 1].current_active;
}

static bool cc_parse_identifier(
    const char *text,
    size_t length,
    size_t *index,
    char **identifier
) {
    size_t start;

    if (*index >= length || !cc_is_identifier_start(text[*index])) {
        return false;
    }

    start = *index;
    (*index)++;
    while (*index < length && cc_is_identifier_part(text[*index])) {
        (*index)++;
    }

    *identifier = cc_duplicate_range(text + start, *index - start);
    return true;
}

static bool cc_resolve_include_path(
    const char *including_path,
    const char *include_name,
    bool search_local_directory,
    char resolved_path[CC_PATH_BUFFER_SIZE]
) {
    const char *slash;
    size_t prefix_length;

    if (include_name == NULL || include_name[0] == '\0') {
        return false;
    }

    if (include_name[0] == '/') {
        if (strlen(include_name) + 1 > CC_PATH_BUFFER_SIZE) {
            return false;
        }
        strcpy(resolved_path, include_name);
        return true;
    }

    if (!search_local_directory) {
        return false;
    }

    slash = strrchr(including_path, '/');
    if (slash == NULL) {
        prefix_length = 0;
    } else {
        prefix_length = (size_t)(slash - including_path + 1);
    }

    if (prefix_length + strlen(include_name) + 1 > CC_PATH_BUFFER_SIZE) {
        return false;
    }

    memcpy(resolved_path, including_path, prefix_length);
    strcpy(resolved_path + prefix_length, include_name);
    return true;
}

static bool cc_parse_include_name(
    const char *text,
    size_t length,
    size_t *index,
    char **include_name
) {
    char delimiter;
    size_t start;

    *index = cc_skip_spaces(text, length, *index);
    if (*index >= length || (text[*index] != '"' && text[*index] != '<')) {
        return false;
    }

    delimiter = text[*index];
    (*index)++;
    start = *index;

    while (*index < length && text[*index] != (delimiter == '<' ? '>' : '"')) {
        (*index)++;
    }

    if (*index >= length) {
        return false;
    }

    *include_name = cc_duplicate_range(text + start, *index - start);
    (*index)++;
    return true;
}

static bool cc_parse_macro_parameters(
    const char *text,
    size_t length,
    size_t *index,
    char ***parameters,
    size_t *parameter_count
) {
    char **items;
    size_t count;
    size_t capacity;

    items = NULL;
    count = 0;
    capacity = 0;

    if (*index >= length || text[*index] != '(') {
        *parameters = NULL;
        *parameter_count = 0;
        return false;
    }

    (*index)++;
    *index = cc_skip_spaces(text, length, *index);

    while (*index < length && text[*index] != ')') {
        char *parameter;

        if (!cc_parse_identifier(text, length, index, &parameter)) {
            goto fail;
        }

        CC_GROW(items, count, capacity, 4);

        items[count++] = parameter;
        *index = cc_skip_spaces(text, length, *index);

        if (*index < length && text[*index] == ',') {
            (*index)++;
            *index = cc_skip_spaces(text, length, *index);
            continue;
        }

        break;
    }

    if (*index >= length || text[*index] != ')') {
        goto fail;
    }

    (*index)++;
    *parameters = items;
    *parameter_count = count;
    return true;

fail:
    while (count > 0) {
        free(items[--count]);
    }
    free(items);
    *parameters = NULL;
    *parameter_count = 0;
    return false;
}

static char *cc_trim_argument_copy(const char *text, size_t length) {
    size_t start;
    size_t end;

    start = 0;
    end = length;

    while (start < end && isspace((unsigned char)text[start]) != 0) {
        start++;
    }

    while (end > start && isspace((unsigned char)text[end - 1]) != 0) {
        end--;
    }

    return cc_duplicate_range(text + start, end - start);
}

static bool cc_parse_macro_arguments(
    const char *text,
    size_t length,
    size_t *index,
    char ***arguments,
    size_t *argument_count
) {
    char **items;
    size_t count;
    size_t capacity;
    size_t argument_start;
    size_t depth;
    bool in_string;
    bool in_char;

    items = NULL;
    count = 0;
    capacity = 0;

    *index = cc_skip_spaces(text, length, *index);
    if (*index >= length || text[*index] != '(') {
        *arguments = NULL;
        *argument_count = 0;
        return false;
    }

    (*index)++;
    argument_start = *index;
    depth = 1;
    in_string = false;
    in_char = false;

    while (*index < length) {
        char ch;

        ch = text[*index];

        if ((in_string || in_char) && ch == '\\' && *index + 1 < length) {
            *index += 2;
            continue;
        }

        if (!in_char && ch == '"') {
            in_string = !in_string;
            (*index)++;
            continue;
        }

        if (!in_string && ch == '\'') {
            in_char = !in_char;
            (*index)++;
            continue;
        }

        if (in_string || in_char) {
            (*index)++;
            continue;
        }

        if (ch == '(') {
            depth++;
        } else if (ch == ')') {
            depth--;
            if (depth == 0) {
                char *argument;

                argument = cc_trim_argument_copy(text + argument_start, *index - argument_start);
                CC_GROW(items, count, capacity, 4);
                items[count++] = argument;
                (*index)++;
                *arguments = items;
                *argument_count = count == 1 && items[0][0] == '\0' ? 0 : count;
                if (*argument_count == 0) {
                    free(items[0]);
                    free(items);
                    *arguments = NULL;
                }
                return true;
            }
        } else if (ch == ',' && depth == 1) {
            char *argument;

            argument = cc_trim_argument_copy(text + argument_start, *index - argument_start);
            CC_GROW(items, count, capacity, 4);
            items[count++] = argument;
            (*index)++;
            argument_start = *index;
            continue;
        }

        (*index)++;
    }

    while (count > 0) {
        free(items[--count]);
    }
    free(items);
    *arguments = NULL;
    *argument_count = 0;
    return false;
}

static ssize_t cc_find_parameter_index(const CCMacro *macro, const char *identifier) {
    size_t index;

    for (index = 0; index < macro->parameter_count; index++) {
        if (strcmp(macro->parameters[index], identifier) == 0) {
            return (ssize_t)index;
        }
    }

    return -1;
}

static char *cc_collapse_token_paste(char *text) {
    CCStringBuilder builder;
    size_t index;

    memset(&builder, 0, sizeof(builder));
    index = 0;

    while (text[index] != '\0') {
        if (text[index] == '#' && text[index + 1] == '#') {
            while (builder.length > 0 && isspace((unsigned char)builder.data[builder.length - 1]) != 0) {
                builder.length--;
            }
            if (builder.data != NULL) {
                builder.data[builder.length] = '\0';
            }

            index += 2;
            while (text[index] != '\0' && isspace((unsigned char)text[index]) != 0) {
                index++;
            }
            continue;
        }

        cc_builder_append_char(&builder, text[index]);
        index++;
    }

    free(text);
    return cc_builder_take_string(&builder);
}

static char *cc_substitute_macro_arguments(const CCMacro *macro, char **arguments, size_t argument_count) {
    CCStringBuilder builder;
    size_t index;

    memset(&builder, 0, sizeof(builder));
    index = 0;

    while (macro->replacement[index] != '\0') {
        if (cc_is_identifier_start(macro->replacement[index])) {
            size_t start;
            size_t end;
            char *identifier;
            ssize_t parameter_index;

            start = index;
            index++;
            while (cc_is_identifier_part(macro->replacement[index])) {
                index++;
            }
            end = index;

            identifier = cc_duplicate_range(macro->replacement + start, end - start);
            parameter_index = cc_find_parameter_index(macro, identifier);
            if (parameter_index >= 0 && (size_t)parameter_index < argument_count) {
                cc_builder_append_cstring(&builder, arguments[parameter_index]);
            } else {
                cc_builder_append_range(&builder, macro->replacement + start, end - start);
            }
            free(identifier);
            continue;
        }

        cc_builder_append_char(&builder, macro->replacement[index]);
        index++;
    }

    return cc_collapse_token_paste(cc_builder_take_string(&builder));
}

static char *cc_expand_text(CCPreprocessor *preprocessor, const char *text, size_t depth);

static char cc_text_char(const char *text, size_t length, size_t index) {
    char ch;

    if (text == NULL || index >= length) {
        return '\0';
    }

    ch = '\0';
    memcpy(&ch, text + index, sizeof(ch));
    return ch;
}

static char *cc_expand_function_macro(
    CCPreprocessor *preprocessor,
    CCMacro *macro,
    const char *text,
    size_t *index,
    size_t depth
) {
    char **arguments;
    size_t argument_count;
    char *substituted;
    char *expanded;
    size_t argument_index;

    arguments = NULL;
    argument_count = 0;

    if (!cc_parse_macro_arguments(text, strlen(text), index, &arguments, &argument_count)) {
        return cc_duplicate_string(macro->name);
    }

    if (argument_count != macro->parameter_count) {
        for (argument_index = 0; argument_index < argument_count; argument_index++) {
            free(arguments[argument_index]);
        }
        free(arguments);
        return cc_duplicate_string(macro->name);
    }

    substituted = cc_substitute_macro_arguments(macro, arguments, argument_count);
    macro->expanding = true;
    expanded = cc_expand_text(preprocessor, substituted, depth + 1);
    macro->expanding = false;

    free(substituted);
    for (argument_index = 0; argument_index < argument_count; argument_index++) {
        free(arguments[argument_index]);
    }
    free(arguments);
    return expanded;
}

static char *cc_expand_text(CCPreprocessor *preprocessor, const char *text, size_t depth) {
    CCStringBuilder builder;
    size_t index;
    size_t length;

    if (text == NULL) {
        return cc_duplicate_string("");
    }

    if (depth > CC_MAX_MACRO_EXPANSION_DEPTH) {
        return cc_duplicate_string(text);
    }

    memset(&builder, 0, sizeof(builder));
    index = 0;
    length = strlen(text);

    while (index < length) {
        char ch;

        ch = cc_text_char(text, length, index);

        if (preprocessor->in_block_comment) {
            if (index + 1 < length && ch == '*' && cc_text_char(text, length, index + 1) == '/') {
                cc_builder_append_range(&builder, "*/", 2);
                preprocessor->in_block_comment = false;
                index += 2;
            } else {
                cc_builder_append_char(&builder, ch);
                index++;
            }
            continue;
        }

        if (index + 1 < length && ch == '/' && cc_text_char(text, length, index + 1) == '*') {
            cc_builder_append_range(&builder, "/*", 2);
            preprocessor->in_block_comment = true;
            index += 2;
            continue;
        }

        if (index + 1 < length && ch == '/' && cc_text_char(text, length, index + 1) == '/') {
            cc_builder_append_range(&builder, text + index, length - index);
            break;
        }

        if (ch == '"' || ch == '\'') {
            char terminator;

            terminator = ch;
            cc_builder_append_char(&builder, ch);
            index++;

            while (index < length) {
                char inner_ch;

                inner_ch = cc_text_char(text, length, index);
                cc_builder_append_char(&builder, inner_ch);
                if (inner_ch == '\\' && index + 1 < length) {
                    index++;
                    cc_builder_append_char(&builder, cc_text_char(text, length, index));
                } else if (inner_ch == terminator) {
                    index++;
                    break;
                }
                index++;
            }
            continue;
        }

        if (cc_is_identifier_start(ch)) {
            size_t start;
            size_t name_end;
            size_t name_length;
            char stack_buffer[128];
            char *identifier;
            CCMacro *macro;

            start = index;
            index++;
            while (index < length && cc_is_identifier_part(cc_text_char(text, length, index))) {
                index++;
            }
            name_end = index;
            name_length = name_end - start;

            if (name_length < sizeof(stack_buffer)) {
                identifier = stack_buffer;
            } else {
                identifier = cc_reallocate_or_die(NULL, name_length + 1);
            }
            memcpy(identifier, text + start, name_length);
            identifier[name_length] = '\0';
            macro = cc_find_macro(preprocessor, identifier);
            if (macro == NULL || macro->expanding) {
                cc_builder_append_range(&builder, text + start, name_length);
                if (identifier != stack_buffer) {
                    free(identifier);
                }
                continue;
            }

            if (!macro->is_function_like) {
                char *expanded;

                macro->expanding = true;
                expanded = cc_expand_text(preprocessor, macro->replacement, depth + 1);
                macro->expanding = false;
                cc_builder_append_cstring(&builder, expanded);
                free(expanded);
                if (identifier != stack_buffer) {
                    free(identifier);
                }
                continue;
            }

            {
                size_t after_name;
                char *expanded;

                after_name = cc_skip_spaces(text, length, name_end);
                if (after_name >= length || text[after_name] != '(') {
                    cc_builder_append_range(&builder, text + start, name_length);
                    if (identifier != stack_buffer) {
                        free(identifier);
                    }
                    continue;
                }

                index = after_name;
                expanded = cc_expand_function_macro(preprocessor, macro, text, &index, depth);
                cc_builder_append_cstring(&builder, expanded);
                free(expanded);
            }

            if (identifier != stack_buffer) {
                free(identifier);
            }
            continue;
        }

        cc_builder_append_char(&builder, ch);
        index++;
    }

    return cc_builder_take_string(&builder);
}

static void cc_process_define(
    CCPreprocessor *preprocessor,
    const char *path,
    const char *line_text,
    size_t line_length,
    size_t line_offset,
    size_t line_number
) {
    size_t index;
    CCMacro macro;

    memset(&macro, 0, sizeof(macro));
    index = 0;

    index = cc_skip_spaces(line_text, line_length, index);
    if (!cc_parse_identifier(line_text, line_length, &index, &macro.name)) {
        cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "expected macro name after #define");
        return;
    }

    if (index < line_length && line_text[index] == '(') {
        macro.is_function_like = true;
        if (!cc_parse_macro_parameters(line_text, line_length, &index, &macro.parameters, &macro.parameter_count)) {
            cc_add_diagnostic(
                preprocessor,
                path,
                line_offset,
                line_number,
                index + 1,
                1,
                "invalid function-like macro parameters"
            );
            cc_free_macro(&macro);
            return;
        }
    }

    index = cc_skip_spaces(line_text, line_length, index);
    macro.replacement = cc_duplicate_range(line_text + index, line_length - index);
    cc_store_macro(preprocessor, macro);
}

static void cc_process_conditional(
    CCPreprocessor *preprocessor,
    bool condition,
    bool is_else_branch
) {
    CCConditionalFrame *frame;
    bool parent_active;

    if (is_else_branch) {
        if (preprocessor->conditional_count == 0) {
            return;
        }

        frame = &preprocessor->conditionals[preprocessor->conditional_count - 1];
        frame->current_active = frame->parent_active && !frame->branch_taken;
        frame->branch_taken = true;
        return;
    }

    CC_GROW(preprocessor->conditionals, preprocessor->conditional_count, preprocessor->conditional_capacity, 8);

    parent_active = cc_current_block_active(preprocessor);
    frame = &preprocessor->conditionals[preprocessor->conditional_count++];
    frame->parent_active = parent_active;
    frame->current_active = frame->parent_active && condition;
    frame->branch_taken = condition;
}

/* `#if` and `#elif` evaluate an integer constant expression over the macros
 * defined so far. A condition the evaluator cannot decide is a diagnostic,
 * never a silently false branch: skipping a guarded block changes the program
 * the compiler emits. */

#define CC_MAX_IF_DEPTH 16

typedef struct {
    CCPreprocessor *preprocessor;
    const char *path;
    size_t line_offset;
    size_t line_number;
    size_t column_base;
    const char *text;
    size_t length;
    size_t index;
    size_t depth;
    bool failed;
} CCIfExpression;

typedef struct {
    const char *op;
    size_t length;
    int precedence;
} CCIfOperator;

/* Longest first, so `<<` is not read as two `<`. */
static const CCIfOperator cc_if_operators[] = {
    {"||", 2, 1},
    {"&&", 2, 2},
    {"==", 2, 6},
    {"!=", 2, 6},
    {"<=", 2, 7},
    {">=", 2, 7},
    {"<<", 2, 8},
    {">>", 2, 8},
    {"|", 1, 3},
    {"^", 1, 4},
    {"&", 1, 5},
    {"<", 1, 7},
    {">", 1, 7},
    {"+", 1, 9},
    {"-", 1, 9},
    {"*", 1, 10},
    {"/", 1, 10},
    {"%", 1, 10},
};

static long long cc_if_parse_conditional(CCIfExpression *expression);

static void cc_if_skip_spaces(CCIfExpression *expression) {
    while (expression->index < expression->length && isspace((unsigned char)expression->text[expression->index])) {
        expression->index++;
    }
}

static void cc_if_fail(CCIfExpression *expression, const char *format, ...) {
    va_list args;

    if (expression->failed) {
        return;
    }
    expression->failed = true;

    va_start(args, format);
    cc_diagnostic_buffer_vadd(
        &expression->preprocessor->diagnostics,
        (CCSpan){
            .offset = (uint32_t)expression->line_offset,
            .line = (uint32_t)expression->line_number,
            .column = (uint32_t)(expression->column_base + expression->index + 1),
            .length = 1,
        },
        1,
        expression->path,
        format,
        args
    );
    va_end(args);
}

static unsigned long long cc_if_apply_binary(CCIfExpression *expression, const char *op, unsigned long long left, unsigned long long right) {
    if (strcmp(op, "||") == 0) {
        return (left != 0) || (right != 0);
    }
    if (strcmp(op, "&&") == 0) {
        return (left != 0) && (right != 0);
    }
    if (strcmp(op, "|") == 0) {
        return left | right;
    }
    if (strcmp(op, "^") == 0) {
        return left ^ right;
    }
    if (strcmp(op, "&") == 0) {
        return left & right;
    }
    if (strcmp(op, "==") == 0) {
        return left == right;
    }
    if (strcmp(op, "!=") == 0) {
        return left != right;
    }
    if (strcmp(op, "<") == 0) {
        return (long long)left < (long long)right;
    }
    if (strcmp(op, ">") == 0) {
        return (long long)left > (long long)right;
    }
    if (strcmp(op, "<=") == 0) {
        return (long long)left <= (long long)right;
    }
    if (strcmp(op, ">=") == 0) {
        return (long long)left >= (long long)right;
    }
    if (strcmp(op, "<<") == 0) {
        if (right >= 64) {
            cc_if_fail(expression, "shift count is not in [0, 63] in the condition");
            return 0;
        }
        return left << right;
    }
    if (strcmp(op, ">>") == 0) {
        if (right >= 64) {
            cc_if_fail(expression, "shift count is not in [0, 63] in the condition");
            return 0;
        }
        return (long long)left >> right;
    }
    if (strcmp(op, "+") == 0) {
        return left + right;
    }
    if (strcmp(op, "-") == 0) {
        return left - right;
    }
    if (strcmp(op, "*") == 0) {
        return left * right;
    }
    if (strcmp(op, "/") == 0 || strcmp(op, "%") == 0) {
        if (right == 0) {
            cc_if_fail(expression, "division by zero in the condition");
            return 0;
        }
        if (op[0] == '/') {
            return (long long)left / (long long)right;
        }
        return (long long)left % (long long)right;
    }

    cc_if_fail(expression, "unsupported operator '%s' in the condition", op);
    return 0;
}

static unsigned long long cc_if_parse_number(CCIfExpression *expression) {
    unsigned long long value;
    unsigned base;
    size_t start;

    start = expression->index;
    base = 10;

    if (expression->text[expression->index] == '0' && expression->index + 1 < expression->length) {
        char marker;

        marker = expression->text[expression->index + 1];
        if (marker == 'x' || marker == 'X') {
            base = 16;
            expression->index += 2;
        } else if (marker == 'b' || marker == 'B') {
            base = 2;
            expression->index += 2;
        } else {
            base = 8;
            expression->index += 1;
        }
    }

    value = 0;
    while (expression->index < expression->length) {
        unsigned digit;
        char ch;

        ch = expression->text[expression->index];
        if (ch >= '0' && ch <= '9') {
            digit = (unsigned)(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = (unsigned)(ch - 'a') + 10;
        } else if (ch >= 'A' && ch <= 'F') {
            digit = (unsigned)(ch - 'A') + 10;
        } else {
            break;
        }
        if (digit >= base) {
            break;
        }
        if (value > (ULLONG_MAX - digit) / base) {
            cc_if_fail(expression, "integer literal in the condition is too large");
            return 0;
        }
        value = value * base + digit;
        expression->index++;
    }

    if (expression->index == start) {
        cc_if_fail(expression, "expected a number in the condition");
        return 0;
    }

    while (expression->index < expression->length) {
        char ch;

        ch = expression->text[expression->index];
        if (ch == 'u' || ch == 'U' || ch == 'l' || ch == 'L') {
            expression->index++;
            continue;
        }
        break;
    }

    return value;
}

static unsigned long long cc_if_parse_primary(CCIfExpression *expression) {
    cc_if_skip_spaces(expression);
    if (expression->index >= expression->length) {
        cc_if_fail(expression, "expected an expression in the condition");
        return 0;
    }

    if (expression->text[expression->index] == '(') {
        unsigned long long value;

        expression->index++;
        value = cc_if_parse_conditional(expression);
        cc_if_skip_spaces(expression);
        if (expression->index < expression->length && expression->text[expression->index] == ')') {
            expression->index++;
        } else {
            cc_if_fail(expression, "expected ')' in the condition");
        }
        return value;
    }

    if (isdigit((unsigned char)expression->text[expression->index])) {
        return cc_if_parse_number(expression);
    }

    if (isalpha((unsigned char)expression->text[expression->index]) || expression->text[expression->index] == '_') {
        size_t start;
        char *name;
        CCMacro *macro;

        start = expression->index;
        while (expression->index < expression->length
            && cc_is_identifier_part(expression->text[expression->index])) {
            expression->index++;
        }
        name = cc_duplicate_range(expression->text + start, expression->index - start);

        if (strcmp(name, "defined") == 0) {
            bool parenthesised;
            size_t operanded_start;
            char *operand;
            bool result;

            cc_if_skip_spaces(expression);
            parenthesised = expression->index < expression->length && expression->text[expression->index] == '(';
            if (parenthesised) {
                expression->index++;
                cc_if_skip_spaces(expression);
            }
            operanded_start = expression->index;
            if (expression->index >= expression->length
                || !(isalpha((unsigned char)expression->text[expression->index])
                    || expression->text[expression->index] == '_')) {
                free(name);
                cc_if_fail(expression, "expected a macro name after 'defined'");
                return 0;
            }
            while (expression->index < expression->length
                && cc_is_identifier_part(expression->text[expression->index])) {
                expression->index++;
            }
            operand = cc_duplicate_range(expression->text + operanded_start, expression->index - operanded_start);
            result = cc_find_macro(expression->preprocessor, operand) != NULL;
            free(operand);
            free(name);

            if (parenthesised) {
                cc_if_skip_spaces(expression);
                if (expression->index < expression->length && expression->text[expression->index] == ')') {
                    expression->index++;
                } else {
                    cc_if_fail(expression, "expected ')' after the macro name");
                    return 0;
                }
            }
            return result ? 1 : 0;
        }

        macro = cc_find_macro(expression->preprocessor, name);
        if (macro == NULL) {
            free(name);
            /* C11 6.10.1p4: an identifier with no definition evaluates to 0. */
            return 0;
        }

        if (macro->is_function_like) {
            cc_if_fail(expression, "function-like macro '%s' is not supported in a condition", name);
            free(name);
            return 0;
        }

        if (macro->replacement[0] == '\0') {
            cc_if_fail(expression, "macro '%s' expands to nothing in the condition", name);
            free(name);
            return 0;
        }

        if (expression->depth >= CC_MAX_IF_DEPTH) {
            cc_if_fail(expression, "macro '%s' nests too deeply in the condition", name);
            free(name);
            return 0;
        }

        {
            CCIfExpression nested;
            unsigned long long value;

            /* The replacement is evaluated where the name is used, so a bad
             * replacement reports the line that depends on it. */
            nested = *expression;
            nested.text = macro->replacement;
            nested.length = strlen(macro->replacement);
            nested.index = 0;
            nested.depth = expression->depth + 1;
            value = cc_if_parse_conditional(&nested);
            cc_if_skip_spaces(&nested);
            if (!nested.failed && nested.index < nested.length) {
                cc_if_fail(&nested, "macro '%s' does not expand to an expression", name);
            }
            if (nested.failed) {
                expression->failed = true;
                free(name);
                return 0;
            }
            free(name);
            return value;
        }
    }

    cc_if_fail(expression, "unsupported token '%c' in the condition", expression->text[expression->index]);
    expression->index++;
    return 0;
}

static unsigned long long cc_if_parse_unary(CCIfExpression *expression) {
    cc_if_skip_spaces(expression);
    if (expression->index >= expression->length) {
        cc_if_fail(expression, "expected an expression in the condition");
        return 0;
    }

    if (expression->text[expression->index] == '!') {
        expression->index++;
        return cc_if_parse_unary(expression) == 0;
    }
    if (expression->text[expression->index] == '~') {
        expression->index++;
        return ~cc_if_parse_unary(expression);
    }
    if (expression->text[expression->index] == '-') {
        expression->index++;
        return (unsigned long long)-(long long)cc_if_parse_unary(expression);
    }
    if (expression->text[expression->index] == '+') {
        expression->index++;
        return cc_if_parse_unary(expression);
    }

    return cc_if_parse_primary(expression);
}

static unsigned long long cc_if_parse_binary(CCIfExpression *expression, int min_precedence) {
    unsigned long long left;

    left = cc_if_parse_unary(expression);

    for (;;) {
        const CCIfOperator *match;
        size_t operator_index;
        unsigned long long right;

        cc_if_skip_spaces(expression);
        if (expression->index >= expression->length) {
            return left;
        }

        match = NULL;
        for (operator_index = 0; operator_index < CC_ARRAY_COUNT(cc_if_operators); operator_index++) {
            const CCIfOperator *candidate;

            candidate = &cc_if_operators[operator_index];
            if (expression->index + candidate->length > expression->length) {
                continue;
            }
            if (strncmp(expression->text + expression->index, candidate->op, candidate->length) == 0) {
                match = candidate;
                break;
            }
        }

        if (match == NULL || match->precedence < min_precedence) {
            return left;
        }

        expression->index += match->length;
        right = cc_if_parse_binary(expression, match->precedence + 1);
        left = cc_if_apply_binary(expression, match->op, left, right);
    }
}

static long long cc_if_parse_conditional(CCIfExpression *expression) {
    unsigned long long condition;

    condition = cc_if_parse_binary(expression, 1);
    cc_if_skip_spaces(expression);
    if (expression->index < expression->length && expression->text[expression->index] == '?') {
        unsigned long long when_true;
        unsigned long long when_false;

        expression->index++;
        when_true = cc_if_parse_conditional(expression);
        cc_if_skip_spaces(expression);
        if (expression->index < expression->length && expression->text[expression->index] == ':') {
            expression->index++;
        } else {
            cc_if_fail(expression, "expected ':' in the condition");
            return 0;
        }
        when_false = cc_if_parse_conditional(expression);
        return condition != 0 ? when_true : when_false;
    }

    return (long long)condition;
}

static bool cc_simple_if_condition(
    CCPreprocessor *preprocessor,
    const char *path,
    size_t line_offset,
    size_t line_number,
    const char *text,
    size_t length,
    size_t column_base
) {
    CCIfExpression expression;
    long long value;

    memset(&expression, 0, sizeof(expression));
    expression.preprocessor = preprocessor;
    expression.path = path;
    expression.line_offset = line_offset;
    expression.line_number = line_number;
    expression.column_base = column_base;
    expression.text = text;
    expression.length = length;

    value = cc_if_parse_conditional(&expression);
    cc_if_skip_spaces(&expression);
    if (!expression.failed && expression.index < expression.length) {
        cc_if_fail(&expression, "unexpected token '%c' in the condition", expression.text[expression.index]);
    }

    if (expression.failed) {
        return false;
    }
    return value != 0;
}

static void cc_preprocess_path(CCPreprocessor *preprocessor, const char *path, CCStringBuilder *output);

static void cc_process_directive(
    CCPreprocessor *preprocessor,
    const char *path,
    const char *line_text,
    size_t line_length,
    size_t line_offset,
    size_t line_number,
    CCStringBuilder *output
) {
    char *directive;
    size_t index;
    bool active;

    index = 0;
    active = cc_current_block_active(preprocessor);

    index = cc_skip_spaces(line_text, line_length, index);
    if (index >= line_length || line_text[index] != '#') {
        if (active) {
            char *expanded;
            char *line_copy;

            line_copy = cc_duplicate_range(line_text, line_length);
            expanded = cc_expand_text(preprocessor, line_copy, 0);
            cc_builder_append_cstring(output, expanded);
            free(line_copy);
            free(expanded);
        }
        cc_builder_append_char(output, '\n');
        return;
    }

    index++;
    index = cc_skip_spaces(line_text, line_length, index);

    if (!cc_parse_identifier(line_text, line_length, &index, &directive)) {
        cc_builder_append_char(output, '\n');
        return;
    }

    if (strcmp(directive, "include") == 0) {
        char *include_name;
        char resolved_path[CC_PATH_BUFFER_SIZE];

        if (active) {
            include_name = NULL;
            if (!cc_parse_include_name(line_text, line_length, &index, &include_name)) {
                cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "expected include path in quotes or angle brackets");
            } else if (!cc_resolve_include_path(path, include_name, true, resolved_path) || access(resolved_path, R_OK) != 0) {
                cc_add_diagnostic(
                    preprocessor,
                    path,
                    line_offset,
                    line_number,
                    1,
                    1,
                    "unable to open include '%s'",
                    include_name
                );
            } else if (!cc_is_regular_file(resolved_path)) {
                cc_add_diagnostic(
                    preprocessor,
                    path,
                    line_offset,
                    line_number,
                    1,
                    1,
                    "include '%s' is not a regular file",
                    include_name
                );
            } else {
                cc_preprocess_path(preprocessor, resolved_path, output);
            }
            free(include_name);
        }
        free(directive);
        return;
    }

    if (strcmp(directive, "define") == 0) {
        if (active) {
            cc_process_define(preprocessor, path, line_text + index, line_length - index, line_offset, line_number);
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "undef") == 0) {
        char *macro_name;

        if (active) {
            macro_name = NULL;
            index = cc_skip_spaces(line_text, line_length, index);
            if (cc_parse_identifier(line_text, line_length, &index, &macro_name)) {
                cc_remove_macro(preprocessor, macro_name);
            } else {
                cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "expected macro name after #undef");
            }
            free(macro_name);
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "ifdef") == 0 || strcmp(directive, "ifndef") == 0) {
        char *macro_name;
        bool condition;

        macro_name = NULL;
        index = cc_skip_spaces(line_text, line_length, index);
        if (!cc_parse_identifier(line_text, line_length, &index, &macro_name)) {
            cc_add_diagnostic(
                preprocessor,
                path,
                line_offset,
                line_number,
                1,
                1,
                "expected macro name after #%s",
                directive
            );
            condition = false;
        } else {
            condition = cc_find_macro(preprocessor, macro_name) != NULL;
            if (strcmp(directive, "ifndef") == 0) {
                condition = !condition;
            }
        }

        cc_process_conditional(preprocessor, condition, false);
        free(macro_name);
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "if") == 0) {
        bool condition;

        condition = cc_simple_if_condition(
            preprocessor,
            path,
            line_offset,
            line_number,
            line_text + index,
            line_length - index,
            index
        );
        cc_process_conditional(preprocessor, condition, false);
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "elif") == 0) {
        bool condition;
        CCConditionalFrame *frame;

        if (preprocessor->conditional_count == 0) {
            cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "#elif without matching #if");
            cc_builder_append_char(output, '\n');
            free(directive);
            return;
        }

        frame = &preprocessor->conditionals[preprocessor->conditional_count - 1];
        condition = cc_simple_if_condition(
            preprocessor,
            path,
            line_offset,
            line_number,
            line_text + index,
            line_length - index,
            index
        );
        frame->current_active = frame->parent_active && !frame->branch_taken && condition;
        if (condition) {
            frame->branch_taken = true;
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "else") == 0) {
        if (preprocessor->conditional_count == 0) {
            cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "#else without matching #if");
        } else {
            cc_process_conditional(preprocessor, false, true);
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "endif") == 0) {
        if (preprocessor->conditional_count == 0) {
            cc_add_diagnostic(preprocessor, path, line_offset, line_number, 1, 1, "#endif without matching #if");
        } else {
            preprocessor->conditional_count--;
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (strcmp(directive, "pragma") == 0) {
        char *pragma_name;

        if (active) {
            pragma_name = NULL;
            index = cc_skip_spaces(line_text, line_length, index);
            if (cc_parse_identifier(line_text, line_length, &index, &pragma_name)) {
                if (strcmp(pragma_name, "once") == 0) {
                    char *canonical_path = cc_get_canonical_path(path);
                    cc_pragma_once_add(&preprocessor->pragma_once_files, canonical_path);
                    free(canonical_path);
                }
            }
            free(pragma_name);
        }
        cc_builder_append_char(output, '\n');
        free(directive);
        return;
    }

    if (active) {
        cc_add_diagnostic(
            preprocessor,
            path,
            line_offset,
            line_number,
            1,
            1,
            "unsupported preprocessor directive #%s",
            directive
        );
    }
    cc_builder_append_char(output, '\n');
    free(directive);
}

static void cc_preprocess_path(CCPreprocessor *preprocessor, const char *path, CCStringBuilder *output) {
    CCLoadedFile file;
    size_t index;
    size_t line_number;
    char *canonical_path;

    /* Self-including or mutually recursive headers would otherwise recurse
     * until the stack dies; cap the nesting like macro expansion. */
    if (preprocessor->include_depth >= CC_MAX_INCLUDE_DEPTH) {
        cc_add_diagnostic(preprocessor, path, 0, 1, 1, 1, "include nesting too deep");
        return;
    }

    canonical_path = cc_get_canonical_path(path);
    if (cc_pragma_once_contains(&preprocessor->pragma_once_files, canonical_path)) {
        free(canonical_path);
        return;
    }
    free(canonical_path);

    if (cc_read_file(path, &file) != CC_FILE_OK) {
        cc_add_diagnostic(preprocessor, path, 0, 1, 1, 1, "unable to open source file");
        return;
    }

    preprocessor->include_depth++;

    index = 0;
    line_number = 1;

    while (index < file.length) {
        size_t line_start;
        size_t line_end;
        const char *line_text;
        size_t line_length;

        line_start = index;
        while (index < file.length && file.data[index] != '\n' && file.data[index] != '\r') {
            index++;
        }
        line_end = index;
        line_text = file.data + line_start;
        line_length = line_end - line_start;

        cc_process_directive(preprocessor, path, line_text, line_length, line_start, line_number, output);

        if (index < file.length && file.data[index] == '\r') {
            index++;
            if (index < file.length && file.data[index] == '\n') {
                index++;
            }
        } else if (index < file.length && file.data[index] == '\n') {
            index++;
        }

        line_number++;
    }

    preprocessor->include_depth--;
    cc_free_loaded_file(&file);
}

void cc_preprocess_file(const char *path, CCPreprocessResult *result) {
    CCPreprocessor preprocessor;
    CCStringBuilder output;

    memset(&preprocessor, 0, sizeof(preprocessor));
    memset(&output, 0, sizeof(output));

    cc_preprocess_path(&preprocessor, path, &output);

    if (preprocessor.conditional_count > 0) {
        cc_add_diagnostic(&preprocessor, path, 0, 1, 1, 1, "unterminated conditional directive");
    }

    memset(result, 0, sizeof(*result));
    result->text = cc_builder_take_string(&output);
    result->source.path = path;
    result->source.text = NULL;
    result->source.length = 0;
    result->diagnostics = preprocessor.diagnostics;

    while (preprocessor.macro_count > 0) {
        cc_free_macro(&preprocessor.macros[--preprocessor.macro_count]);
    }
    cc_string_index_free(&preprocessor.macro_index);
    free(preprocessor.macros);
    free(preprocessor.conditionals);
    cc_pragma_once_free(&preprocessor.pragma_once_files);
}

void cc_preprocess_result_free(CCPreprocessResult *result) {
    cc_diagnostic_buffer_free(&result->diagnostics);

    free(result->text);
    result->text = NULL;
    result->source.text = NULL;
    result->source.length = 0;
}

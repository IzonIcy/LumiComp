#include "ccompiler/codegen.h"
#include "ccompiler/sema.h"
#include "ccompiler/string_index.h"
#include "ccompiler/util.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *break_label;
    char *continue_label;
} CCControlContext;

typedef struct {
    char *source_name;
    char *emitted_name;
} CCNameBinding;

/* The spelled type a typedef name stands for. Kept beside the local names so a
 * block-scope typedef is visible exactly where the declaration is. */
typedef struct {
    char *name;
    char *spelled;
} CCTypedefBinding;

typedef struct {
    CCNameBinding *items;
    size_t count;
    size_t capacity;
    CCStringIndex index;
} CCNameTable;

typedef struct {
    CCTypedefBinding *items;
    size_t count;
    size_t capacity;
    CCStringIndex index;
} CCTypedefTable;

/* Owns one scope's local names and typedefs with an index over each, so a
 * binding cannot be added without being findable. Zeroed storage is empty. */
typedef struct {
    CCNameTable bindings;
    CCTypedefTable typedefs;
} CCNameScope;

typedef struct {
    const CCAstNode **case_nodes;
    long long *case_values;
    size_t case_count;
    size_t case_capacity;
    const CCAstNode *default_node;
} CCSwitchLayout;

typedef struct {
    const CCParseResult *parse_result;
    CCDiagnosticBuffer diagnostics;
    CCStringBuilder output;
    size_t temp_counter;
    size_t label_counter;
    CCControlContext *control_stack;
    size_t control_count;
    size_t control_capacity;
    CCNameScope *name_scopes;
    size_t name_scope_count;
    size_t name_scope_capacity;
    size_t unique_name_counter;
    const char *current_function_name;
    CCStringIndex declared_globals;
} CCCodegenContext;


static void cc_add_diagnostic(CCCodegenContext *context, CCSpan span, const char *format, ...) {
    va_list args;

    va_start(args, format);
    cc_diagnostic_buffer_vadd(&context->diagnostics, span, context->parse_result->source.length, NULL, format, args);
    va_end(args);
}

static void cc_emit_line(CCCodegenContext *context, const char *format, ...) {
    char stack_buffer[256];
    char *heap_buffer;
    int needed;
    va_list args;
    va_list copy;

    va_start(args, format);
    va_copy(copy, args);
    needed = vsnprintf(stack_buffer, sizeof(stack_buffer), format, args);
    va_end(args);

    if (needed < 0) {
        va_end(copy);
        return;
    }

    if ((size_t)needed < sizeof(stack_buffer)) {
        cc_builder_append_cstring(&context->output, stack_buffer);
    } else {
        heap_buffer = cc_reallocate_or_die(NULL, (size_t)needed + 1);
        vsnprintf(heap_buffer, (size_t)needed + 1, format, copy);
        cc_builder_append_cstring(&context->output, heap_buffer);
        free(heap_buffer);
    }
    va_end(copy);

    cc_builder_append_char(&context->output, '\n');
}

static char *cc_new_temp(CCCodegenContext *context) {
    char buffer[32];

    snprintf(buffer, sizeof(buffer), "t%zu", context->temp_counter++);
    return cc_duplicate_string(buffer);
}

static char *cc_new_label(CCCodegenContext *context, const char *prefix) {
    return cc_format_string("%s.%zu", prefix, context->label_counter++);
}

static void cc_push_control(CCCodegenContext *context, char *break_label, char *continue_label) {
    CC_GROW(context->control_stack, context->control_count, context->control_capacity, 4);

    context->control_stack[context->control_count].break_label = break_label;
    context->control_stack[context->control_count].continue_label = continue_label;
    context->control_count++;
}

static void cc_pop_control(CCCodegenContext *context) {
    if (context->control_count == 0) {
        return;
    }

    context->control_count--;
}

static const char *cc_current_break_label(const CCCodegenContext *context) {
    size_t index;

    for (index = context->control_count; index > 0; index--) {
        if (context->control_stack[index - 1].break_label != NULL) {
            return context->control_stack[index - 1].break_label;
        }
    }

    return NULL;
}

static void cc_push_name_scope(CCCodegenContext *context) {
    CC_GROW(context->name_scopes, context->name_scope_count, context->name_scope_capacity, 4);

    memset(&context->name_scopes[context->name_scope_count], 0, sizeof(context->name_scopes[0]));
    context->name_scope_count++;
}

/* Returns the slot the next binding occupies, growing the array when it is
 * full. */
static CCNameBinding *cc_name_table_slot(CCNameTable *table) {
    CC_GROW(table->items, table->count, table->capacity, 8);

    return table->items + table->count;
}

static CCNameBinding *cc_name_table_add(CCNameTable *table, const char *source_name, const char *emitted_name) {
    CCNameBinding *binding;

    binding = cc_name_table_slot(table);
    binding->source_name = cc_duplicate_string(source_name);
    binding->emitted_name = cc_duplicate_string(emitted_name);
    cc_string_index_insert(&table->index, binding->source_name, table->count);
    table->count++;
    return binding;
}

static const CCNameBinding *cc_name_table_find_const(const CCNameTable *table, const char *source_name) {
    size_t position;

    position = cc_string_index_find(&table->index, source_name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &table->items[position];
}

static void cc_name_table_free(CCNameTable *table) {
    size_t index;

    for (index = 0; index < table->count; index++) {
        free(table->items[index].source_name);
        free(table->items[index].emitted_name);
    }

    cc_string_index_free(&table->index);
    free(table->items);
    memset(table, 0, sizeof(*table));
}

/* Returns the slot the next typedef binding occupies, growing the array when
 * it is full. */
static CCTypedefBinding *cc_typedef_table_slot(CCTypedefTable *table) {
    CC_GROW(table->items, table->count, table->capacity, 8);

    return table->items + table->count;
}

static CCTypedefBinding *cc_typedef_table_add(CCTypedefTable *table, const char *name, const char *spelled) {
    CCTypedefBinding *binding;

    binding = cc_typedef_table_slot(table);
    binding->name = cc_duplicate_string(name);
    binding->spelled = cc_duplicate_string(spelled);
    cc_string_index_insert(&table->index, binding->name, table->count);
    table->count++;
    return binding;
}

static const CCTypedefBinding *cc_typedef_table_find_const(const CCTypedefTable *table, const char *name) {
    size_t position;

    position = cc_string_index_find(&table->index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &table->items[position];
}

static void cc_typedef_table_free(CCTypedefTable *table) {
    size_t index;

    for (index = 0; index < table->count; index++) {
        free(table->items[index].name);
        free(table->items[index].spelled);
    }

    cc_string_index_free(&table->index);
    free(table->items);
    memset(table, 0, sizeof(*table));
}

static void cc_pop_name_scope(CCCodegenContext *context) {
    CCNameScope *scope;

    if (context->name_scope_count == 0) {
        return;
    }

    context->name_scope_count--;
    scope = &context->name_scopes[context->name_scope_count];
    cc_name_table_free(&scope->bindings);
    cc_typedef_table_free(&scope->typedefs);
}

static CCNameScope *cc_current_name_scope(CCCodegenContext *context) {
    if (context->name_scope_count == 0) {
        return NULL;
    }

    return &context->name_scopes[context->name_scope_count - 1];
}

static const char *cc_lookup_emitted_name(const CCCodegenContext *context, const char *source_name) {
    size_t scope_index;

    if (source_name == NULL) {
        return NULL;
    }

    for (scope_index = context->name_scope_count; scope_index > 0; scope_index--) {
        const CCNameBinding *binding;

        binding = cc_name_table_find_const(&context->name_scopes[scope_index - 1].bindings, source_name);
        if (binding != NULL) {
            return binding->emitted_name;
        }
    }

    return NULL;
}

static char *cc_bind_local_name(CCCodegenContext *context, const char *source_name) {
    CCNameScope *scope;
    const char *existing;
    char *emitted_name;

    if (source_name == NULL || source_name[0] == '\0') {
        return NULL;
    }

    scope = cc_current_name_scope(context);
    if (scope == NULL) {
        return cc_duplicate_string(source_name);
    }

    existing = cc_lookup_emitted_name(context, source_name);
    if (existing == NULL) {
        emitted_name = cc_duplicate_string(source_name);
    } else {
        emitted_name = cc_format_string("%s.%zu", source_name, context->unique_name_counter++);
    }

    cc_name_table_add(&scope->bindings, source_name, emitted_name);
    return emitted_name;
}

/* The spelled type a typedef name refers to, or NULL. A scope that binds the
 * name as an object shadows the typedef, the way C scoping works. */
static const char *cc_lookup_typedef_spelling(const CCCodegenContext *context, const char *name) {
    size_t scope_index;

    if (name == NULL) {
        return NULL;
    }

    for (scope_index = context->name_scope_count; scope_index > 0; scope_index--) {
        const CCNameScope *scope;
        const CCTypedefBinding *binding;

        scope = &context->name_scopes[scope_index - 1];
        if (cc_name_table_find_const(&scope->bindings, name) != NULL) {
            return NULL;
        }

        binding = cc_typedef_table_find_const(&scope->typedefs, name);
        if (binding != NULL) {
            return binding->spelled;
        }
    }

    return NULL;
}

static void cc_bind_typedef_name(CCCodegenContext *context, const char *name, const char *spelled) {
    CCNameScope *scope;

    if (name == NULL || name[0] == '\0' || spelled == NULL) {
        return;
    }

    scope = cc_current_name_scope(context);
    if (scope == NULL) {
        return;
    }

    cc_typedef_table_add(&scope->typedefs, name, spelled);
}

/* Replaces every typedef name in a spelled type with the type it stands for. */
static char *cc_resolve_typedef_names(CCCodegenContext *context, const char *text) {
    CCStringBuilder builder;
    const char *cursor;
    bool replaced;

    memset(&builder, 0, sizeof(builder));
    replaced = false;
    cursor = text;
    while (*cursor != '\0') {
        const char *start;
        char *word;
        const char *spelled;

        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        start = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
            cursor++;
        }
        if (cursor == start) {
            break;
        }

        word = cc_duplicate_range(start, (size_t)(cursor - start));
        spelled = cc_lookup_typedef_spelling(context, word);
        if (builder.data != NULL) {
            cc_builder_append_char(&builder, ' ');
        }
        cc_builder_append_cstring(&builder, spelled == NULL ? word : spelled);
        if (spelled != NULL) {
            replaced = true;
        }
        free(word);
    }

    if (!replaced) {
        free(builder.data);
        return cc_duplicate_string(text);
    }

    return cc_builder_take_string(&builder);
}

/* A typedef name in a declaration is replaced by the type it names, so the IR
 * carries only spelled types. */
static char *cc_render_base_type(CCCodegenContext *context, const CCAstNode *specifiers) {
    char *joined;
    char *resolved;

    joined = cc_ast_join_specifiers(specifiers);
    resolved = cc_resolve_typedef_names(context, joined);
    free(joined);
    return resolved;
}

static const char *cc_current_continue_label(const CCCodegenContext *context) {
    size_t index;

    for (index = context->control_count; index > 0; index--) {
        if (context->control_stack[index - 1].continue_label != NULL) {
            return context->control_stack[index - 1].continue_label;
        }
    }

    return NULL;
}

static char *cc_user_label_name(const CCCodegenContext *context, const char *label_name) {
    return cc_format_string(
        "label.%s.%s",
        context->current_function_name == NULL ? "anonymous" : context->current_function_name,
        label_name == NULL ? "unnamed" : label_name
    );
}

static char *cc_case_label_name(const CCAstNode *statement) {
    return cc_format_string("switch.case.%zu", statement == NULL ? 0 : statement->span.offset);
}

static char *cc_default_label_name(const CCAstNode *statement) {
    return cc_format_string("switch.default.%zu", statement == NULL ? 0 : statement->span.offset);
}

#include "codegen_switch.inc"


static const CCAstNode *cc_find_parameter_list(const CCAstNode *declarator) {
    size_t index;

    if (declarator == NULL) {
        return NULL;
    }

    for (index = 0; index < declarator->child_count; index++) {
        if (declarator->children[index]->kind == CC_AST_PARAMETER_LIST) {
            return declarator->children[index];
        }
    }

    return NULL;
}

#define CC_CODEGEN_MAX_ARRAY_DIMS 4

typedef struct {
    size_t pointer_count;
    size_t dims[CC_CODEGEN_MAX_ARRAY_DIMS];
    size_t dim_count;
    bool sizes_known;
    bool too_many_dims;
} CCDeclaratorShape;

static void cc_collect_declarator_shape(const CCAstNode *declarator, CCDeclaratorShape *shape) {
    size_t index;

    if (declarator == NULL) {
        return;
    }

    for (index = 0; index < declarator->child_count; index++) {
        const CCAstNode *child;

        child = declarator->children[index];
        if (child->kind == CC_AST_POINTER) {
            shape->pointer_count++;
        } else if (child->kind == CC_AST_ARRAY_DECLARATOR) {
            const CCAstNode *size;
            const char *cursor;
            size_t value;
            bool digits;

            size = child->child_count > 0 ? child->children[0] : NULL;
            value = 0;
            digits = size != NULL && size->text != NULL && size->text[0] != '\0';
            for (cursor = digits ? size->text : ""; *cursor != '\0'; cursor++) {
                if (*cursor < '0' || *cursor > '9') {
                    digits = false;
                    break;
                }
                value = value * 10 + (size_t)(*cursor - '0');
            }

            if (!digits || value == 0) {
                shape->sizes_known = false;
                continue;
            }
            if (shape->dim_count >= CC_CODEGEN_MAX_ARRAY_DIMS) {
                shape->too_many_dims = true;
                continue;
            }

            shape->dims[shape->dim_count] = value;
            shape->dim_count++;
        } else if (child->kind == CC_AST_DECLARATOR) {
            cc_collect_declarator_shape(child, shape);
        }
    }
}


/* An array keeps its dimensions in the IR so the backend can compute strides.
 * A parameter or a return type decays to a pointer, the way C does. */
static char *cc_render_declarator_type(
    CCCodegenContext *context,
    const CCAstNode *specifiers,
    const CCAstNode *declarator,
    bool decay_arrays
) {
    char *base_type;
    CCDeclaratorShape shape;
    CCStringBuilder builder;
    size_t index;
    size_t star_count;

    base_type = cc_render_base_type(context, specifiers);
    memset(&shape, 0, sizeof(shape));
    shape.sizes_known = true;
    cc_collect_declarator_shape(declarator, &shape);

    memset(&builder, 0, sizeof(builder));
    cc_builder_append_cstring(&builder, base_type);

    if (declarator != NULL && shape.too_many_dims) {
        cc_add_diagnostic(context, declarator->span, "arrays with more than 4 dimensions are not supported yet");
    } else if (declarator != NULL && shape.dim_count > 0 && shape.pointer_count > 0) {
        cc_add_diagnostic(context, declarator->span, "declarators that mix pointers and arrays are not supported yet");
    } else if (declarator != NULL && shape.dim_count > 0 && !shape.sizes_known) {
        cc_add_diagnostic(context, declarator->span, "arrays without a constant size are not supported yet");
    } else if (declarator != NULL && decay_arrays && shape.dim_count > 1) {
        cc_add_diagnostic(context, declarator->span, "multi-dimensional array parameters are not supported yet");
    }

    if (shape.dim_count > 0 && shape.pointer_count == 0 && shape.sizes_known && !decay_arrays) {
        for (index = 0; index < shape.dim_count; index++) {
            char size_text[32];

            snprintf(size_text, sizeof(size_text), "[%zu]", shape.dims[index]);
            cc_builder_append_cstring(&builder, size_text);
        }
    } else {
        star_count = shape.pointer_count + shape.dim_count;

        for (index = 0; index < star_count; index++) {
            cc_builder_append_cstring(&builder, " *");
        }
    }

    free(base_type);
    return cc_builder_take_string(&builder);
}

/* Records the type each name in a typedef declaration stands for, in the scope
 * the declaration sits in. The spelled type is already resolved, so a chain of
 * typedefs ends at a type the backend knows. */
static void cc_register_typedefs(CCCodegenContext *context, const CCAstNode *specifiers, const CCAstNode *declaration) {
    CCDeclaratorShape shape;
    size_t index;

    for (index = 1; index < declaration->child_count; index++) {
        const CCAstNode *init_declarator;
        const CCAstNode *declarator;
        char *spelled;

        init_declarator = declaration->children[index];
        if (init_declarator->kind != CC_AST_INIT_DECLARATOR || init_declarator->child_count == 0) {
            continue;
        }

        declarator = init_declarator->children[0];
        if (declarator->kind != CC_AST_DECLARATOR || declarator->text == NULL) {
            continue;
        }

        /* A typedef of an array type names dims that belong after the
         * declarator's own, which spelled text cannot express; the IR keeps the
         * name and the backend reports that it cannot resolve it. */
        memset(&shape, 0, sizeof(shape));
        shape.sizes_known = true;
        cc_collect_declarator_shape(declarator, &shape);
        if (shape.dim_count > 0 || shape.too_many_dims) {
            continue;
        }

        spelled = cc_render_declarator_type(context, specifiers, declarator, false);
        cc_bind_typedef_name(context, declarator->text, spelled);
        free(spelled);
    }
}


static char *cc_render_type_name_node(CCCodegenContext *context, const CCAstNode *type_name) {
    const CCAstNode *specifiers;
    const CCAstNode *declarator;
    size_t index;

    specifiers = NULL;
    declarator = NULL;

    if (type_name == NULL) {
        return cc_duplicate_string("int");
    }

    for (index = 0; index < type_name->child_count; index++) {
        if (type_name->children[index]->kind == CC_AST_DECLARATION_SPECIFIERS) {
            specifiers = type_name->children[index];
        } else if (type_name->children[index]->kind == CC_AST_DECLARATOR) {
            declarator = type_name->children[index];
        }
    }

    return cc_render_declarator_type(context, specifiers, declarator, true);
}

static const char *cc_binary_opcode(const char *text) {
    if (text == NULL) {
        return "op";
    }
    if (strcmp(text, "+") == 0) {
        return "add";
    }
    if (strcmp(text, "-") == 0) {
        return "sub";
    }
    if (strcmp(text, "*") == 0) {
        return "mul";
    }
    if (strcmp(text, "/") == 0) {
        return "div";
    }
    if (strcmp(text, "%") == 0) {
        return "mod";
    }
    if (strcmp(text, "<<") == 0) {
        return "shl";
    }
    if (strcmp(text, ">>") == 0) {
        return "shr";
    }
    if (strcmp(text, "&") == 0) {
        return "bitand";
    }
    if (strcmp(text, "|") == 0) {
        return "bitor";
    }
    if (strcmp(text, "^") == 0) {
        return "bitxor";
    }
    if (strcmp(text, "&&") == 0) {
        return "and";
    }
    if (strcmp(text, "||") == 0) {
        return "or";
    }
    if (strcmp(text, "==") == 0) {
        return "eq";
    }
    if (strcmp(text, "!=") == 0) {
        return "ne";
    }
    if (strcmp(text, "<") == 0) {
        return "lt";
    }
    if (strcmp(text, "<=") == 0) {
        return "le";
    }
    if (strcmp(text, ">") == 0) {
        return "gt";
    }
    if (strcmp(text, ">=") == 0) {
        return "ge";
    }
    if (strcmp(text, ",") == 0) {
        return "comma";
    }

    return "op";
}

static const char *cc_compound_assignment_opcode(const char *text) {
    if (text == NULL) {
        return NULL;
    }
    if (strcmp(text, "+=") == 0) {
        return "add";
    }
    if (strcmp(text, "-=") == 0) {
        return "sub";
    }
    if (strcmp(text, "*=") == 0) {
        return "mul";
    }
    if (strcmp(text, "/=") == 0) {
        return "div";
    }
    if (strcmp(text, "%=") == 0) {
        return "mod";
    }
    if (strcmp(text, "<<=") == 0) {
        return "shl";
    }
    if (strcmp(text, ">>=") == 0) {
        return "shr";
    }
    if (strcmp(text, "&=") == 0) {
        return "bitand";
    }
    if (strcmp(text, "|=") == 0) {
        return "bitor";
    }
    if (strcmp(text, "^=") == 0) {
        return "bitxor";
    }
    return NULL;
}

static bool cc_is_assignment_operator(const char *text) {
    return text != NULL
        && (strcmp(text, "=") == 0 || cc_compound_assignment_opcode(text) != NULL);
}

static char *cc_codegen_expression(CCCodegenContext *context, const CCAstNode *expression);
static void cc_codegen_compound_statement(CCCodegenContext *context, const CCAstNode *statement, bool push_scope);
static char *cc_render_declarator_type(
    CCCodegenContext *context,
    const CCAstNode *specifiers,
    const CCAstNode *declarator,
    bool decay_arrays
);

static char *cc_codegen_place_expression(CCCodegenContext *context, const CCAstNode *expression) {
    if (expression == NULL) {
        return cc_duplicate_string("<invalid>");
    }

    switch (expression->kind) {
        case CC_AST_IDENTIFIER: {
            const char *emitted_name;

            if (expression->text == NULL) {
                return cc_duplicate_string("<unnamed>");
            }

            emitted_name = cc_lookup_emitted_name(context, expression->text);
            return emitted_name == NULL ? cc_duplicate_string(expression->text) : cc_duplicate_string(emitted_name);
        }
        case CC_AST_SUBSCRIPT_EXPRESSION: {
            char *base;
            char *index;
            char *place;

            if (expression->child_count < 2) {
                cc_add_diagnostic(context, expression->span, "malformed subscript expression");
                return cc_duplicate_string("<invalid_subscript>");
            }

            if (expression->children[0]->kind == CC_AST_IDENTIFIER
                || expression->children[0]->kind == CC_AST_SUBSCRIPT_EXPRESSION) {
                base = cc_codegen_place_expression(context, expression->children[0]);
            } else {
                base = cc_codegen_expression(context, expression->children[0]);
            }
            index = cc_codegen_expression(context, expression->children[1]);
            place = cc_format_string("%s[%s]", base, index);
            free(base);
            free(index);
            return place;
        }
        case CC_AST_MEMBER_EXPRESSION: {
            char *base;
            char *place;
            const char *field_name;

            if (expression->child_count < 2) {
                cc_add_diagnostic(context, expression->span, "malformed member expression");
                return cc_duplicate_string("<invalid_member>");
            }

            base = cc_codegen_expression(context, expression->children[0]);
            field_name = expression->children[1]->text == NULL ? "<field>" : expression->children[1]->text;
            place = cc_format_string(
                "%s%s%s",
                base,
                expression->text == NULL ? "." : expression->text,
                field_name
            );
            free(base);
            return place;
        }
        case CC_AST_UNARY_EXPRESSION:
            if (expression->text != NULL && strcmp(expression->text, "star") == 0 && expression->child_count > 0) {
                char *pointer_expr;
                char *place;

                pointer_expr = cc_codegen_expression(context, expression->children[0]);
                place = cc_format_string("*%s", pointer_expr);
                free(pointer_expr);
                return place;
            }
            break;
        default:
            break;
    }

    cc_add_diagnostic(context, expression->span, "unsupported assignment target in code generation");
    return cc_duplicate_string("<invalid_lvalue>");
}

static char *cc_codegen_conditional_expression(CCCodegenContext *context, const CCAstNode *expression) {
    char *condition_value;
    char *then_label;
    char *else_label;
    char *merge_label;
    char *result;
    char *then_value;
    char *else_value;

    condition_value = cc_codegen_expression(context, expression->children[0]);
    then_label = cc_new_label(context, "cond.then");
    else_label = cc_new_label(context, "cond.else");
    merge_label = cc_new_label(context, "cond.end");
    result = cc_new_temp(context);

    cc_emit_line(context, "  cjump %s, %s, %s", condition_value, then_label, else_label);
    cc_emit_line(context, "%s:", then_label);
    then_value = cc_codegen_expression(context, expression->children[1]);
    cc_emit_line(context, "  %s = %s", result, then_value);
    cc_emit_line(context, "  jump %s", merge_label);
    cc_emit_line(context, "%s:", else_label);
    else_value = cc_codegen_expression(context, expression->children[2]);
    cc_emit_line(context, "  %s = %s", result, else_value);
    cc_emit_line(context, "  jump %s", merge_label);
    cc_emit_line(context, "%s:", merge_label);

    free(condition_value);
    free(then_label);
    free(else_label);
    free(merge_label);
    free(then_value);
    free(else_value);
    return result;
}

static char *cc_codegen_expression(CCCodegenContext *context, const CCAstNode *expression) {
    CCConstValue folded;

    if (expression == NULL) {
        return cc_duplicate_string("<null>");
    }

    folded = cc_eval_const_integer_expr(expression);
    if (folded.ok) {
        return cc_format_string("%lld", folded.value);
    }

    switch (expression->kind) {
        case CC_AST_IDENTIFIER: {
            const char *emitted_name;

            if (expression->text == NULL) {
                return cc_duplicate_string("<value>");
            }

            emitted_name = cc_lookup_emitted_name(context, expression->text);
            return emitted_name == NULL ? cc_duplicate_string(expression->text) : cc_duplicate_string(emitted_name);
        }
        case CC_AST_LITERAL:
            return expression->text == NULL ? cc_duplicate_string("<value>") : cc_duplicate_string(expression->text);
        case CC_AST_UNARY_EXPRESSION: {
            char *operand;
            char *place;
            char *temp;

            if (expression->child_count == 0) {
                return cc_duplicate_string("<invalid_unary>");
            }

            if (expression->text != NULL
                && (strcmp(expression->text, "increment") == 0
                    || strcmp(expression->text, "decrement") == 0
                    || strcmp(expression->text, "post++") == 0
                    || strcmp(expression->text, "post--") == 0)) {
                bool is_postfix;
                const char *opcode;
                const char *step;

                place = cc_codegen_place_expression(context, expression->children[0]);
                is_postfix = strcmp(expression->text, "post++") == 0 || strcmp(expression->text, "post--") == 0;
                opcode = (strcmp(expression->text, "decrement") == 0 || strcmp(expression->text, "post--") == 0)
                    ? "sub"
                    : "add";
                step = "1";

                if (is_postfix) {
                    temp = cc_new_temp(context);
                    cc_emit_line(context, "  %s = %s", temp, place);
                    cc_emit_line(context, "  %s = %s %s, %s", place, opcode, place, step);
                    free(place);
                    return temp;
                }

                cc_emit_line(context, "  %s = %s %s, %s", place, opcode, place, step);
                return place;
            }

            operand = cc_codegen_expression(context, expression->children[0]);
            temp = cc_new_temp(context);

            if (expression->text != NULL && strcmp(expression->text, "ampersand") == 0) {
                place = cc_codegen_place_expression(context, expression->children[0]);
                cc_emit_line(context, "  %s = addr %s", temp, place);
                free(place);
            } else if (expression->text != NULL && strcmp(expression->text, "star") == 0) {
                cc_emit_line(context, "  %s = load %s", temp, operand);
            } else if (expression->text != NULL && strcmp(expression->text, "bang") == 0) {
                cc_emit_line(context, "  %s = not %s", temp, operand);
            } else if (expression->text != NULL && strcmp(expression->text, "tilde") == 0) {
                cc_emit_line(context, "  %s = bitnot %s", temp, operand);
            } else if (expression->text != NULL && strcmp(expression->text, "plus") == 0) {
                cc_emit_line(context, "  %s = identity %s", temp, operand);
            } else if (expression->text != NULL && strcmp(expression->text, "minus") == 0) {
                cc_emit_line(context, "  %s = neg %s", temp, operand);
            } else if (expression->text != NULL
                && (strcmp(expression->text, "kw_sizeof") == 0 || strcmp(expression->text, "kw__Alignof") == 0)) {
                cc_emit_line(context, "  %s = %s %s", temp, expression->text, operand);
            } else {
                cc_emit_line(context, "  %s = %s %s", temp, expression->text == NULL ? "unary" : expression->text, operand);
            }

            free(operand);
            return temp;
        }
        case CC_AST_BINARY_EXPRESSION: {
            char *left_value;
            char *right_value;
            char *result;
            char *place;
            const char *opcode;

            if (expression->child_count < 2) {
                return cc_duplicate_string("<invalid_binary>");
            }

            if (cc_is_assignment_operator(expression->text)) {
                place = cc_codegen_place_expression(context, expression->children[0]);
                right_value = cc_codegen_expression(context, expression->children[1]);

                if (strcmp(expression->text, "=") == 0) {
                    cc_emit_line(context, "  %s = %s", place, right_value);
                    free(right_value);
                    return place;
                }

                opcode = cc_compound_assignment_opcode(expression->text);
                result = cc_new_temp(context);
                cc_emit_line(context, "  %s = %s %s, %s", result, opcode == NULL ? "op" : opcode, place, right_value);
                cc_emit_line(context, "  %s = %s", place, result);
                free(place);
                free(right_value);
                return result;
            }

            if (expression->text != NULL && strcmp(expression->text, ",") == 0) {
                left_value = cc_codegen_expression(context, expression->children[0]);
                right_value = cc_codegen_expression(context, expression->children[1]);
                free(left_value);
                return right_value;
            }

            left_value = cc_codegen_expression(context, expression->children[0]);
            right_value = cc_codegen_expression(context, expression->children[1]);
            result = cc_new_temp(context);
            cc_emit_line(
                context,
                "  %s = %s %s, %s",
                result,
                cc_binary_opcode(expression->text),
                left_value,
                right_value
            );
            free(left_value);
            free(right_value);
            return result;
        }
        case CC_AST_CONDITIONAL_EXPRESSION:
            if (expression->child_count < 3) {
                return cc_duplicate_string("<invalid_conditional>");
            }
            return cc_codegen_conditional_expression(context, expression);
        case CC_AST_CALL_EXPRESSION: {
            CCStringBuilder builder;
            char *callee;
            char *result;
            size_t index;

            memset(&builder, 0, sizeof(builder));
            callee = expression->child_count > 0 ? cc_codegen_expression(context, expression->children[0]) : cc_duplicate_string("<callee>");
            cc_builder_append_cstring(&builder, callee);
            cc_builder_append_char(&builder, '(');

            if (expression->child_count > 1 && expression->children[1]->kind == CC_AST_ARGUMENT_LIST) {
                for (index = 0; index < expression->children[1]->child_count; index++) {
                    char *argument;

                    if (index > 0) {
                        cc_builder_append_cstring(&builder, ", ");
                    }

                    argument = cc_codegen_expression(context, expression->children[1]->children[index]);
                    cc_builder_append_cstring(&builder, argument);
                    free(argument);
                }
            }

            cc_builder_append_char(&builder, ')');
            result = cc_new_temp(context);
            cc_emit_line(context, "  %s = call %s", result, builder.data == NULL ? callee : builder.data);
            free(callee);
            free(builder.data);
            return result;
        }
        case CC_AST_SUBSCRIPT_EXPRESSION: {
            char *place;
            char *result;

            place = cc_codegen_place_expression(context, expression);
            result = cc_new_temp(context);
            cc_emit_line(context, "  %s = load %s", result, place);
            free(place);
            return result;
        }
        case CC_AST_MEMBER_EXPRESSION: {
            char *place;
            char *result;

            place = cc_codegen_place_expression(context, expression);
            result = cc_new_temp(context);
            cc_emit_line(context, "  %s = load %s", result, place);
            free(place);
            return result;
        }
        case CC_AST_CAST_EXPRESSION: {
            char *type_name;
            char *operand;
            char *result;

            if (expression->child_count < 2) {
                return cc_duplicate_string("<invalid_cast>");
            }

            type_name = cc_render_type_name_node(context, expression->children[0]);
            operand = cc_codegen_expression(context, expression->children[1]);
            result = cc_new_temp(context);
            cc_emit_line(context, "  %s = cast %s, %s", result, type_name, operand);
            free(type_name);
            free(operand);
            return result;
        }
        default:
            cc_add_diagnostic(context, expression->span, "unsupported expression in code generation");
            return cc_duplicate_string("<unsupported_expr>");
    }
}

static void cc_codegen_statement(CCCodegenContext *context, const CCAstNode *statement);

static void cc_codegen_declaration(CCCodegenContext *context, const CCAstNode *declaration, bool file_scope) {
    const CCAstNode *specifiers;
    size_t index;

    specifiers = declaration->child_count > 0 ? declaration->children[0] : NULL;
    if (cc_ast_specifiers_contain_text(specifiers, "typedef")) {
        cc_register_typedefs(context, specifiers, declaration);
        return;
    }

    for (index = 1; index < declaration->child_count; index++) {
        const CCAstNode *init_declarator;
        const CCAstNode *declarator;
        const CCAstNode *initializer;
        char *type_name;
        char *value;
        char *emitted_name;

        init_declarator = declaration->children[index];
        if (init_declarator->kind != CC_AST_INIT_DECLARATOR || init_declarator->child_count == 0) {
            continue;
        }

        declarator = init_declarator->children[0];
        initializer = init_declarator->child_count > 1 ? init_declarator->children[1] : NULL;
        type_name = cc_render_declarator_type(context, specifiers, declarator, false);

        if (declarator->text == NULL) {
            free(type_name);
            continue;
        }

        if (file_scope && cc_find_parameter_list(declarator) != NULL) {
            CCStringBuilder signature;
            const CCAstNode *parameter_list;
            size_t parameter_index;

            memset(&signature, 0, sizeof(signature));
            cc_builder_append_cstring(&signature, declarator->text);
            cc_builder_append_char(&signature, '(');
            parameter_list = cc_find_parameter_list(declarator);
            if (parameter_list != NULL) {
                for (parameter_index = 0; parameter_index < parameter_list->child_count; parameter_index++) {
                    const CCAstNode *parameter;
                    const CCAstNode *parameter_specifiers;
                    const CCAstNode *parameter_declarator;
                    size_t child_index;
                    char *parameter_type;

                    parameter = parameter_list->children[parameter_index];
                    if (parameter_index > 0) {
                        cc_builder_append_cstring(&signature, ", ");
                    }

                    if (parameter->text != NULL) {
                        cc_builder_append_cstring(&signature, parameter->text);
                        continue;
                    }

                    parameter_specifiers = NULL;
                    parameter_declarator = NULL;
                    for (child_index = 0; child_index < parameter->child_count; child_index++) {
                        if (parameter->children[child_index]->kind == CC_AST_DECLARATION_SPECIFIERS) {
                            parameter_specifiers = parameter->children[child_index];
                        } else if (parameter->children[child_index]->kind == CC_AST_DECLARATOR) {
                            parameter_declarator = parameter->children[child_index];
                        }
                    }

                    parameter_type = cc_render_declarator_type(context, parameter_specifiers, parameter_declarator, true);
                    if (parameter_declarator != NULL && parameter_declarator->text != NULL) {
                        cc_builder_append_cstring(&signature, parameter_declarator->text);
                        cc_builder_append_cstring(&signature, ": ");
                    }
                    cc_builder_append_cstring(&signature, parameter_type);
                    free(parameter_type);
                }
            }
            cc_builder_append_char(&signature, ')');
            cc_emit_line(context, "declare %s -> %s", signature.data, type_name);
            free(signature.data);
            free(type_name);
            continue;
        }

        if (file_scope) {
            /* A name can be declared more than once at file scope: a repeat
             * without an initializer is tentative. The IR names the object
             * once, so the second declaration emits neither storage nor a
             * second label. */
            if (cc_string_index_find(&context->declared_globals, declarator->text) == CC_STRING_INDEX_NONE) {
                cc_string_index_insert(
                    &context->declared_globals,
                    declarator->text,
                    context->declared_globals.count
                );
                cc_emit_line(context, "global %s : %s", declarator->text, type_name);
            }
            emitted_name = cc_duplicate_string(declarator->text);
        } else {
            emitted_name = cc_bind_local_name(context, declarator->text);
            cc_emit_line(
                context,
                "  var %s : %s",
                emitted_name == NULL ? declarator->text : emitted_name,
                type_name
            );
        }

        if (initializer != NULL) {
            value = cc_codegen_expression(context, initializer);
            cc_emit_line(
                context,
                "  %s = %s",
                emitted_name == NULL ? declarator->text : emitted_name,
                value
            );
            free(value);
        }

        free(emitted_name);
        free(type_name);
    }
}

static void cc_codegen_compound_statement(CCCodegenContext *context, const CCAstNode *statement, bool push_scope) {
    size_t index;

    if (statement == NULL) {
        return;
    }

    if (push_scope) {
        cc_push_name_scope(context);
    }

    for (index = 0; index < statement->child_count; index++) {
        cc_codegen_statement(context, statement->children[index]);
    }

    if (push_scope) {
        cc_pop_name_scope(context);
    }
}

static void cc_codegen_if_statement(CCCodegenContext *context, const CCAstNode *statement) {
    char *condition;
    char *then_label;
    char *else_label;
    char *merge_label;
    bool has_else;

    condition = cc_codegen_expression(context, statement->children[0]);
    then_label = cc_new_label(context, "if.then");
    merge_label = cc_new_label(context, "if.end");
    has_else = statement->child_count > 2;
    else_label = has_else ? cc_new_label(context, "if.else") : cc_duplicate_string(merge_label);

    cc_emit_line(context, "  cjump %s, %s, %s", condition, then_label, else_label);
    cc_emit_line(context, "%s:", then_label);
    cc_codegen_statement(context, statement->children[1]);
    cc_emit_line(context, "  jump %s", merge_label);

    if (has_else) {
        cc_emit_line(context, "%s:", else_label);
        cc_codegen_statement(context, statement->children[2]);
        cc_emit_line(context, "  jump %s", merge_label);
    }

    cc_emit_line(context, "%s:", merge_label);

    free(condition);
    free(then_label);
    free(else_label);
    free(merge_label);
}

static void cc_codegen_while_statement(CCCodegenContext *context, const CCAstNode *statement) {
    char *condition_label;
    char *body_label;
    char *end_label;
    char *condition;

    condition_label = cc_new_label(context, "while.cond");
    body_label = cc_new_label(context, "while.body");
    end_label = cc_new_label(context, "while.end");

    cc_push_control(context, end_label, condition_label);
    cc_emit_line(context, "  jump %s", condition_label);
    cc_emit_line(context, "%s:", condition_label);
    condition = cc_codegen_expression(context, statement->children[0]);
    cc_emit_line(context, "  cjump %s, %s, %s", condition, body_label, end_label);
    cc_emit_line(context, "%s:", body_label);
    cc_codegen_statement(context, statement->children[1]);
    cc_emit_line(context, "  jump %s", condition_label);
    cc_emit_line(context, "%s:", end_label);
    cc_pop_control(context);

    free(condition);
    free(condition_label);
    free(body_label);
    free(end_label);
}

static void cc_codegen_do_while_statement(CCCodegenContext *context, const CCAstNode *statement) {
    char *body_label;
    char *condition_label;
    char *end_label;
    char *condition;

    body_label = cc_new_label(context, "do.body");
    condition_label = cc_new_label(context, "do.cond");
    end_label = cc_new_label(context, "do.end");

    cc_push_control(context, end_label, condition_label);
    cc_emit_line(context, "%s:", body_label);
    if (statement->child_count > 0) {
        cc_codegen_statement(context, statement->children[0]);
    }
    cc_emit_line(context, "%s:", condition_label);
    condition = statement->child_count > 1
        ? cc_codegen_expression(context, statement->children[1])
        : cc_duplicate_string("1");
    cc_emit_line(context, "  cjump %s, %s, %s", condition, body_label, end_label);
    cc_emit_line(context, "%s:", end_label);
    cc_pop_control(context);

    free(body_label);
    free(condition_label);
    free(end_label);
    free(condition);
}

static void cc_codegen_for_statement(CCCodegenContext *context, const CCAstNode *statement) {
    const CCAstNode *body;
    const CCAstNode *condition_node;
    const CCAstNode *iteration_node;
    char *condition_label;
    char *body_label;
    char *iteration_label;
    char *end_label;
    char *condition;
    size_t middle_count;

    if (statement->child_count == 0) {
        return;
    }

    cc_push_name_scope(context);

    body = statement->children[statement->child_count - 1];
    middle_count = statement->child_count - 1;
    condition_node = middle_count > 1 ? statement->children[1] : NULL;
    iteration_node = middle_count > 2 ? statement->children[2] : NULL;

    if (statement->children[0]->kind == CC_AST_DECLARATION) {
        cc_codegen_declaration(context, statement->children[0], false);
    } else if (statement->children[0]->kind == CC_AST_EXPRESSION_STATEMENT) {
        if (statement->children[0]->child_count > 0) {
            char *value;

            value = cc_codegen_expression(context, statement->children[0]->children[0]);
            free(value);
        }
    }

    condition_label = cc_new_label(context, "for.cond");
    body_label = cc_new_label(context, "for.body");
    iteration_label = cc_new_label(context, "for.iter");
    end_label = cc_new_label(context, "for.end");

    cc_push_control(context, end_label, iteration_label);
    cc_emit_line(context, "  jump %s", condition_label);
    cc_emit_line(context, "%s:", condition_label);

    if (condition_node != NULL && condition_node->kind != CC_AST_EMPTY_STATEMENT) {
        condition = cc_codegen_expression(context, condition_node);
        cc_emit_line(context, "  cjump %s, %s, %s", condition, body_label, end_label);
        free(condition);
    } else {
        cc_emit_line(context, "  jump %s", body_label);
    }

    cc_emit_line(context, "%s:", body_label);
    cc_codegen_statement(context, body);
    cc_emit_line(context, "  jump %s", iteration_label);
    cc_emit_line(context, "%s:", iteration_label);

    if (iteration_node != NULL) {
        char *value;

        value = cc_codegen_expression(context, iteration_node);
        free(value);
    }

    cc_emit_line(context, "  jump %s", condition_label);
    cc_emit_line(context, "%s:", end_label);
    cc_pop_control(context);
    cc_pop_name_scope(context);

    free(condition_label);
    free(body_label);
    free(iteration_label);
    free(end_label);
}

static void cc_codegen_switch_statement(CCCodegenContext *context, const CCAstNode *statement) {
    CCSwitchLayout layout;
    char *switch_value;
    char *dispatch_label;
    char *end_label;
    size_t index;

    if (statement->child_count < 2) {
        cc_add_diagnostic(context, statement->span, "malformed switch statement in code generation");
        return;
    }

    memset(&layout, 0, sizeof(layout));
    cc_collect_switch_layout(context, &layout, statement->children[1]);
    switch_value = cc_codegen_expression(context, statement->children[0]);
    dispatch_label = cc_new_label(context, "switch.dispatch");
    end_label = cc_new_label(context, "switch.end");

    cc_push_control(context, end_label, NULL);
    cc_emit_line(context, "  jump %s", dispatch_label);
    cc_codegen_statement(context, statement->children[1]);
    cc_emit_line(context, "  jump %s", end_label);
    cc_emit_line(context, "%s:", dispatch_label);

    if (layout.case_count == 0) {
        if (layout.default_node != NULL) {
            char *default_label;

            default_label = cc_default_label_name(layout.default_node);
            cc_emit_line(context, "  jump %s", default_label);
            free(default_label);
        } else {
            cc_emit_line(context, "  jump %s", end_label);
        }
    } else {
        for (index = 0; index < layout.case_count; index++) {
            char *next_label;
            char *case_label;
            char *compare_temp;
            char *case_value;
            bool has_next_case;

            has_next_case = index + 1 < layout.case_count;
            if (has_next_case) {
                next_label = cc_new_label(context, "switch.check");
            } else if (layout.default_node != NULL) {
                next_label = cc_default_label_name(layout.default_node);
            } else {
                next_label = cc_duplicate_string(end_label);
            }

            case_label = cc_case_label_name(layout.case_nodes[index]);
            compare_temp = cc_new_temp(context);
            case_value = cc_format_string("%lld", layout.case_values[index]);
            cc_emit_line(context, "  %s = eq %s, %s", compare_temp, switch_value, case_value);
            cc_emit_line(context, "  cjump %s, %s, %s", compare_temp, case_label, next_label);

            if (has_next_case) {
                cc_emit_line(context, "%s:", next_label);
            }

            free(next_label);
            free(case_label);
            free(compare_temp);
            free(case_value);
        }
    }

    cc_emit_line(context, "%s:", end_label);
    cc_pop_control(context);

    cc_free_switch_layout(&layout);
    free(switch_value);
    free(dispatch_label);
    free(end_label);
}

static void cc_codegen_statement(CCCodegenContext *context, const CCAstNode *statement) {
    if (statement == NULL) {
        return;
    }

    switch (statement->kind) {
        case CC_AST_COMPOUND_STATEMENT:
            cc_codegen_compound_statement(context, statement, true);
            break;
        case CC_AST_DECLARATION:
            cc_codegen_declaration(context, statement, false);
            break;
        case CC_AST_IF_STATEMENT:
            if (statement->child_count >= 2) {
                cc_codegen_if_statement(context, statement);
            }
            break;
        case CC_AST_WHILE_STATEMENT:
            if (statement->child_count >= 2) {
                cc_codegen_while_statement(context, statement);
            }
            break;
        case CC_AST_DO_WHILE_STATEMENT:
            cc_codegen_do_while_statement(context, statement);
            break;
        case CC_AST_FOR_STATEMENT:
            cc_codegen_for_statement(context, statement);
            break;
        case CC_AST_SWITCH_STATEMENT:
            cc_codegen_switch_statement(context, statement);
            break;
        case CC_AST_CASE_STATEMENT: {
            char *label_name;

            label_name = cc_case_label_name(statement);
            cc_emit_line(context, "%s:", label_name);
            if (statement->child_count > 1) {
                cc_codegen_statement(context, statement->children[1]);
            }
            free(label_name);
            break;
        }
        case CC_AST_DEFAULT_STATEMENT: {
            char *label_name;

            label_name = cc_default_label_name(statement);
            cc_emit_line(context, "%s:", label_name);
            if (statement->child_count > 0) {
                cc_codegen_statement(context, statement->children[0]);
            }
            free(label_name);
            break;
        }
        case CC_AST_GOTO_STATEMENT: {
            char *label_name;

            label_name = cc_user_label_name(context, statement->text);
            cc_emit_line(context, "  jump %s", label_name);
            free(label_name);
            break;
        }
        case CC_AST_LABEL_STATEMENT: {
            char *label_name;

            label_name = cc_user_label_name(context, statement->text);
            cc_emit_line(context, "%s:", label_name);
            if (statement->child_count > 0) {
                cc_codegen_statement(context, statement->children[0]);
            }
            free(label_name);
            break;
        }
        case CC_AST_RETURN_STATEMENT:
            if (statement->child_count > 0) {
                char *value;

                value = cc_codegen_expression(context, statement->children[0]);
                cc_emit_line(context, "  ret %s", value);
                free(value);
            } else {
                cc_emit_line(context, "  ret");
            }
            break;
        case CC_AST_BREAK_STATEMENT:
            if (cc_current_break_label(context) == NULL) {
                cc_add_diagnostic(context, statement->span, "'break' used outside a loop during code generation");
            } else {
                cc_emit_line(context, "  jump %s", cc_current_break_label(context));
            }
            break;
        case CC_AST_CONTINUE_STATEMENT:
            if (cc_current_continue_label(context) == NULL) {
                cc_add_diagnostic(context, statement->span, "'continue' used outside a loop during code generation");
            } else {
                cc_emit_line(context, "  jump %s", cc_current_continue_label(context));
            }
            break;
        case CC_AST_EXPRESSION_STATEMENT:
            if (statement->child_count > 0) {
                char *value;

                value = cc_codegen_expression(context, statement->children[0]);
                free(value);
            }
            break;
        case CC_AST_EMPTY_STATEMENT:
            break;
        default:
            cc_add_diagnostic(context, statement->span, "unsupported statement in code generation");
            break;
    }
}

static void cc_codegen_function(CCCodegenContext *context, const CCAstNode *function) {
    const CCAstNode *specifiers;
    const CCAstNode *declarator;
    const CCAstNode *body;
    const CCAstNode *parameter_list;
    char *return_type;
    CCStringBuilder signature;
    const char *saved_function_name;
    size_t index;

    if (function->child_count < 3) {
        return;
    }

    specifiers = function->children[0];
    declarator = function->children[1];
    body = function->children[2];
    parameter_list = cc_find_parameter_list(declarator);
    return_type = cc_render_declarator_type(context, specifiers, declarator, true);
    memset(&signature, 0, sizeof(signature));
    saved_function_name = context->current_function_name;
    context->current_function_name = function->text;

    cc_builder_append_cstring(&signature, function->text == NULL ? "<anonymous>" : function->text);
    cc_builder_append_char(&signature, '(');
    if (parameter_list != NULL) {
        for (index = 0; index < parameter_list->child_count; index++) {
            const CCAstNode *parameter;
            const CCAstNode *parameter_specifiers;
            const CCAstNode *parameter_declarator;
            char *parameter_type;
            size_t child_index;

            parameter = parameter_list->children[index];
            if (index > 0) {
                cc_builder_append_cstring(&signature, ", ");
            }

            if (parameter->text != NULL) {
                cc_builder_append_cstring(&signature, parameter->text);
                continue;
            }

            parameter_specifiers = NULL;
            parameter_declarator = NULL;
            for (child_index = 0; child_index < parameter->child_count; child_index++) {
                if (parameter->children[child_index]->kind == CC_AST_DECLARATION_SPECIFIERS) {
                    parameter_specifiers = parameter->children[child_index];
                } else if (parameter->children[child_index]->kind == CC_AST_DECLARATOR) {
                    parameter_declarator = parameter->children[child_index];
                }
            }

            parameter_type = cc_render_declarator_type(context, parameter_specifiers, parameter_declarator, true);
            if (parameter_declarator != NULL && parameter_declarator->text != NULL) {
                cc_builder_append_cstring(&signature, parameter_declarator->text);
                cc_builder_append_cstring(&signature, ": ");
            }
            cc_builder_append_cstring(&signature, parameter_type);
            free(parameter_type);
        }
    }
    cc_builder_append_char(&signature, ')');

    cc_emit_line(context, "func %s -> %s", signature.data, return_type);
    cc_emit_line(context, "entry:");
    cc_push_name_scope(context);
    if (parameter_list != NULL) {
        for (index = 0; index < parameter_list->child_count; index++) {
            const CCAstNode *parameter;
            const CCAstNode *parameter_declarator;
            size_t child_index;
            char *bound_name;

            parameter = parameter_list->children[index];
            if (parameter->text != NULL) {
                continue;
            }

            parameter_declarator = NULL;
            for (child_index = 0; child_index < parameter->child_count; child_index++) {
                if (parameter->children[child_index]->kind == CC_AST_DECLARATOR) {
                    parameter_declarator = parameter->children[child_index];
                    break;
                }
            }

            if (parameter_declarator == NULL || parameter_declarator->text == NULL) {
                continue;
            }

            bound_name = cc_bind_local_name(context, parameter_declarator->text);
            free(bound_name);
        }
    }
    if (body != NULL && body->kind == CC_AST_COMPOUND_STATEMENT) {
        cc_codegen_compound_statement(context, body, false);
    } else {
        cc_codegen_statement(context, body);
    }
    cc_pop_name_scope(context);
    cc_emit_line(context, "endfunc");
    cc_emit_line(context, "");

    context->current_function_name = saved_function_name;
    free(return_type);
    free(signature.data);
}

void cc_codegen_translation_unit(const CCParseResult *parse_result, CCCodegenResult *result) {
    CCCodegenContext context;
    size_t index;

    memset(&context, 0, sizeof(context));
    memset(result, 0, sizeof(*result));
    context.parse_result = parse_result;
    cc_push_name_scope(&context);

    if (parse_result->translation_unit != NULL) {
        for (index = 0; index < parse_result->translation_unit->child_count; index++) {
            const CCAstNode *child;

            child = parse_result->translation_unit->children[index];
            switch (child->kind) {
                case CC_AST_PREPROCESSOR_LINE:
                    break;
                case CC_AST_DECLARATION:
                    cc_codegen_declaration(&context, child, true);
                    break;
                case CC_AST_FUNCTION_DEFINITION:
                    cc_codegen_function(&context, child);
                    break;
                default:
                    cc_add_diagnostic(&context, child->span, "unsupported top-level declaration in code generation");
                    break;
            }
        }
    }

    result->text = cc_builder_take_string(&context.output);
    result->diagnostics = context.diagnostics;

    free(context.control_stack);
    while (context.name_scope_count > 0) {
        cc_pop_name_scope(&context);
    }
    free(context.name_scopes);
    cc_string_index_free(&context.declared_globals);
}

void cc_codegen_result_free(CCCodegenResult *result) {
    size_t index;

    for (index = 0; index < result->diagnostics.count; index++) {
        free(result->diagnostics.items[index].path);
        free(result->diagnostics.items[index].message);
    }

    free(result->diagnostics.items);
    result->diagnostics.items = NULL;
    result->diagnostics.count = 0;
    result->diagnostics.capacity = 0;

    free(result->text);
    result->text = NULL;
}

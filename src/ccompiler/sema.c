#include "ccompiler/sema.h"
#include "ccompiler/string_index.h"
#include "ccompiler/util.h"

#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CC_ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

/* The x86-64 backend passes every argument in a register, six for integers and
 * pointers and eight for floating point, and does not stage stack arguments. A
 * definition or a call that needs more is rejected here, with a location,
 * rather than truncated or spilled into a register the callee never gets. */
#define CC_MAX_INTEGER_ARGUMENTS 6
#define CC_MAX_FLOAT_ARGUMENTS 8

/* Mirror of the backend's array limit. A type with more dimensions is refused
 * there, so sizeof only needs enough room to describe what can be lowered. */
#define CC_SEMA_MAX_ARRAY_DIMENSIONS 4

typedef enum {
    CC_SEMA_TYPE_INVALID,
    CC_SEMA_TYPE_VOID,
    CC_SEMA_TYPE_BOOL,
    CC_SEMA_TYPE_CHAR,
    CC_SEMA_TYPE_INT,
    CC_SEMA_TYPE_LONG,
    CC_SEMA_TYPE_FLOAT,
    CC_SEMA_TYPE_DOUBLE,
    CC_SEMA_TYPE_POINTER,
    CC_SEMA_TYPE_FUNCTION,
    CC_SEMA_TYPE_RECORD
} CCSemaTypeKind;

typedef struct CCSemaType CCSemaType;
typedef struct CCSemaRecordField CCSemaRecordField;

struct CCSemaRecordField {
    char *name;
    const CCSemaType *type;
    size_t offset;
    CCSpan span;
};

struct CCSemaType {
    CCSemaTypeKind kind;
    const CCSemaType *base;
    const CCSemaType **parameters;
    size_t parameter_count;
    CCSemaRecordField *fields;
    size_t field_count;
    CCStringIndex field_index;
    char *tag_name;
    size_t size;
    size_t alignment;
    bool variadic;
    bool is_union;
    bool complete;
};

typedef enum {
    CC_SYMBOL_OBJECT,
    CC_SYMBOL_FUNCTION,
    CC_SYMBOL_TYPEDEF
} CCSymbolKind;

/* The byte size of an array object, kept beside its decayed pointer type. An
 * array declaration becomes a pointer in this type model, so the whole object's
 * size lives with the symbol instead of in the type. */
typedef struct {
    bool is_array;
    bool bytes_known;
    bool element_is_record;
    size_t bytes;
    size_t element_size;
    size_t dims[CC_SEMA_MAX_ARRAY_DIMENSIONS];
    size_t dim_count;
} CCSemaObjectSize;

typedef struct {
    char *name;
    CCSymbolKind kind;
    const CCSemaType *type;
    CCSpan span;
    bool defined;
    CCSemaObjectSize object_size;
} CCSymbol;

typedef struct {
    char *name;
    const CCSemaType *type;
    CCSpan span;
} CCTagSymbol;

/* Owns a scope's elements and the index over their names, so an element
 * cannot be added without being findable. Zeroed storage is empty. */
typedef struct {
    CCSymbol *items;
    size_t count;
    size_t capacity;
    CCStringIndex index;
} CCSymbolTable;

typedef struct {
    CCTagSymbol *items;
    size_t count;
    size_t capacity;
    CCStringIndex index;
} CCTagTable;

typedef struct {
    CCSymbolTable symbols;
    CCTagTable tags;
} CCScope;

typedef struct {
    const CCSemaType *type;
    bool is_lvalue;
    bool ok;
    CCSemaObjectSize object_size;
} CCSemaExpr;

typedef struct {
    char *name;
    CCSpan span;
} CCLabelRecord;

typedef struct {
    long long *case_values;
    CCSpan *case_spans;
    size_t case_count;
    size_t case_capacity;
    bool has_default;
    CCSpan default_span;
} CCSwitchRecord;

typedef struct {
    const void *key;
    size_t position;
} CCPointerIndexEntry;

typedef struct {
    CCPointerIndexEntry *entries;
    size_t capacity;
    size_t count;
} CCPointerIndex;

typedef struct {
    uint64_t hash;
    size_t position;
} CCSignatureIndexEntry;

typedef struct {
    CCSignatureIndexEntry *entries;
    size_t capacity;
    size_t count;
} CCSignatureIndex;

typedef struct {
    const CCParseResult *parse_result;
    CCDiagnosticBuffer diagnostics;
    CCScope *scopes;
    size_t scope_count;
    size_t scope_capacity;
    CCSemaType **owned_types;
    size_t owned_type_count;
    size_t owned_type_capacity;
    CCPointerIndex pointer_index;
    CCSignatureIndex signature_index;
    CCStringIndex defined_label_index;
    size_t function_count;
    size_t global_count;
    size_t typedef_count;
    size_t break_depth;
    size_t loop_depth;
    size_t switch_depth;
    const CCSemaType *current_return_type;
    const char *current_function_name;
    CCLabelRecord *defined_labels;
    size_t defined_label_count;
    size_t defined_label_capacity;
    CCLabelRecord *goto_references;
    size_t goto_reference_count;
    size_t goto_reference_capacity;
    CCSwitchRecord *switch_records;
    size_t switch_record_count;
    size_t switch_record_capacity;
} CCSemaContext;

static const CCSemaType cc_invalid_type = { .kind = CC_SEMA_TYPE_INVALID };

static const CCSemaType cc_void_type = { .kind = CC_SEMA_TYPE_VOID };

static const CCSemaType cc_bool_type = { .kind = CC_SEMA_TYPE_BOOL };

static const CCSemaType cc_char_type = { .kind = CC_SEMA_TYPE_CHAR };

static const CCSemaType cc_int_type = { .kind = CC_SEMA_TYPE_INT };

static const CCSemaType cc_long_type = { .kind = CC_SEMA_TYPE_LONG };

static const CCSemaType cc_float_type = { .kind = CC_SEMA_TYPE_FLOAT };

static const CCSemaType cc_double_type = { .kind = CC_SEMA_TYPE_DOUBLE };

static bool cc_type_equal(const CCSemaType *left, const CCSemaType *right);

static size_t cc_pointer_index_hash(const void *key) {
    uint64_t value;

    value = (uint64_t)(uintptr_t)key;
    value ^= value >> 33;
    value *= UINT64_C(0xff51afd7ed558ccd);
    value ^= value >> 33;
    return (size_t)value;
}

static void cc_pointer_index_free(CCPointerIndex *index) {
    free(index->entries);
    memset(index, 0, sizeof(*index));
}

static size_t cc_pointer_index_find(const CCPointerIndex *index, const void *key) {
    size_t slot;

    if (index->capacity == 0) {
        return CC_STRING_INDEX_NONE;
    }

    slot = cc_pointer_index_hash(key) & (index->capacity - 1);
    while (index->entries[slot].key != NULL) {
        if (index->entries[slot].key == key) {
            return index->entries[slot].position;
        }
        slot = (slot + 1) & (index->capacity - 1);
    }

    return CC_STRING_INDEX_NONE;
}

static void cc_pointer_index_rehash(CCPointerIndex *index, size_t new_capacity) {
    CCPointerIndexEntry *old_entries;
    size_t old_capacity;
    size_t slot;

    old_entries = index->entries;
    old_capacity = index->capacity;

    index->entries = cc_reallocate_or_die(NULL, new_capacity * sizeof(*index->entries));
    memset(index->entries, 0, new_capacity * sizeof(*index->entries));
    index->capacity = new_capacity;

    for (slot = 0; slot < old_capacity; slot++) {
        size_t target;

        if (old_entries[slot].key == NULL) {
            continue;
        }

        target = cc_pointer_index_hash(old_entries[slot].key) & (new_capacity - 1);
        while (index->entries[target].key != NULL) {
            target = (target + 1) & (new_capacity - 1);
        }
        index->entries[target] = old_entries[slot];
    }

    free(old_entries);
}

static void cc_pointer_index_insert(CCPointerIndex *index, const void *key, size_t position) {
    size_t slot;

    if (index->capacity != 0) {
        slot = cc_pointer_index_hash(key) & (index->capacity - 1);
        while (index->entries[slot].key != NULL) {
            if (index->entries[slot].key == key) {
                index->entries[slot].position = position;
                return;
            }
            slot = (slot + 1) & (index->capacity - 1);
        }
    }

    if ((index->count + 1) * 2 > index->capacity) {
        cc_pointer_index_rehash(index, index->capacity == 0 ? 64 : index->capacity * 2);
    }

    slot = cc_pointer_index_hash(key) & (index->capacity - 1);
    while (index->entries[slot].key != NULL) {
        slot = (slot + 1) & (index->capacity - 1);
    }
    index->entries[slot].key = key;
    index->entries[slot].position = position;
    index->count++;
}

static uint64_t cc_signature_hash(
    const CCSemaType *return_type,
    const CCSemaType *const *parameters,
    size_t parameter_count,
    bool variadic
) {
    uint64_t hash;
    size_t index;

    hash = UINT64_C(14695981039346656037);
    hash ^= (uint64_t)(uintptr_t)return_type;
    hash *= UINT64_C(1099511628211);
    hash ^= (uint64_t)variadic;
    hash *= UINT64_C(1099511628211);
    hash ^= (uint64_t)parameter_count;
    hash *= UINT64_C(1099511628211);
    for (index = 0; index < parameter_count; index++) {
        hash ^= (uint64_t)(uintptr_t)parameters[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void cc_signature_index_free(CCSignatureIndex *index) {
    free(index->entries);
    memset(index, 0, sizeof(*index));
}

static size_t cc_signature_index_find(
    const CCSignatureIndex *index,
    CCSemaType *const *owned_types,
    const CCSemaType *return_type,
    const CCSemaType *const *parameters,
    size_t parameter_count,
    bool variadic,
    uint64_t hash
) {
    size_t slot;

    if (index->capacity == 0) {
        return CC_STRING_INDEX_NONE;
    }

    slot = (size_t)hash & (index->capacity - 1);
    while (index->entries[slot].position != CC_STRING_INDEX_NONE) {
        if (index->entries[slot].hash == hash) {
            const CCSemaType *candidate;
            size_t parameter_index;
            bool same;

            candidate = owned_types[index->entries[slot].position];
            same = candidate->kind == CC_SEMA_TYPE_FUNCTION
                && cc_type_equal(candidate->base, return_type)
                && candidate->variadic == variadic
                && candidate->parameter_count == parameter_count;
            for (parameter_index = 0; same && parameter_index < parameter_count; parameter_index++) {
                if (!cc_type_equal(candidate->parameters[parameter_index], parameters[parameter_index])) {
                    same = false;
                }
            }
            if (same) {
                return index->entries[slot].position;
            }
        }
        slot = (slot + 1) & (index->capacity - 1);
    }

    return CC_STRING_INDEX_NONE;
}

static void cc_signature_index_rehash(CCSignatureIndex *index, size_t new_capacity) {
    CCSignatureIndexEntry *old_entries;
    size_t old_capacity;
    size_t slot;

    old_entries = index->entries;
    old_capacity = index->capacity;

    index->entries = cc_reallocate_or_die(NULL, new_capacity * sizeof(*index->entries));
    memset(index->entries, 0xFF, new_capacity * sizeof(*index->entries));
    index->capacity = new_capacity;

    for (slot = 0; slot < old_capacity; slot++) {
        size_t target;

        if (old_entries[slot].position == CC_STRING_INDEX_NONE) {
            continue;
        }

        target = (size_t)old_entries[slot].hash & (new_capacity - 1);
        while (index->entries[target].position != CC_STRING_INDEX_NONE) {
            target = (target + 1) & (new_capacity - 1);
        }
        index->entries[target] = old_entries[slot];
    }

    free(old_entries);
}

static void cc_signature_index_insert(CCSignatureIndex *index, uint64_t hash, size_t position) {
    size_t slot;

    if ((index->count + 1) * 2 > index->capacity) {
        cc_signature_index_rehash(index, index->capacity == 0 ? 64 : index->capacity * 2);
    }

    slot = (size_t)hash & (index->capacity - 1);
    while (index->entries[slot].position != CC_STRING_INDEX_NONE) {
        slot = (slot + 1) & (index->capacity - 1);
    }
    index->entries[slot].hash = hash;
    index->entries[slot].position = position;
    index->count++;
}

static void cc_add_diagnostic(CCSemaContext *context, CCSpan span, const char *format, ...) {
    va_list args;

    va_start(args, format);
    cc_diagnostic_buffer_vadd(&context->diagnostics, span, context->parse_result->source.length, NULL, format, args);
    va_end(args);
}

static void cc_add_defined_label(CCSemaContext *context, const char *name, CCSpan span) {
    size_t position;

    if (name == NULL || name[0] == '\0') {
        return;
    }

    position = cc_string_index_find(&context->defined_label_index, name);
    if (position != CC_STRING_INDEX_NONE) {
        const CCLabelRecord *existing;

        existing = &context->defined_labels[position];
        cc_add_diagnostic(
            context,
            span,
            "redefinition of label '%s' (previous definition on line %zu)",
            name,
            existing->span.line
        );
        return;
    }

    CC_GROW(context->defined_labels, context->defined_label_count, context->defined_label_capacity, 8);

    context->defined_labels[context->defined_label_count].name = cc_duplicate_string(name);
    context->defined_labels[context->defined_label_count].span = span;
    cc_string_index_insert(
        &context->defined_label_index,
        context->defined_labels[context->defined_label_count].name,
        context->defined_label_count
    );
    context->defined_label_count++;
}

static void cc_add_goto_reference(CCSemaContext *context, const char *name, CCSpan span) {
    if (name == NULL || name[0] == '\0') {
        return;
    }

    CC_GROW(context->goto_references, context->goto_reference_count, context->goto_reference_capacity, 8);

    context->goto_references[context->goto_reference_count].name = cc_duplicate_string(name);
    context->goto_references[context->goto_reference_count].span = span;
    context->goto_reference_count++;
}

static void cc_clear_label_records(CCLabelRecord **items, size_t *count, size_t *capacity) {
    size_t index;

    for (index = 0; index < *count; index++) {
        free((*items)[index].name);
    }

    free(*items);
    *items = NULL;
    *count = 0;
    *capacity = 0;
}

static void cc_clear_defined_labels(CCSemaContext *context) {
    cc_clear_label_records(&context->defined_labels, &context->defined_label_count, &context->defined_label_capacity);
    cc_string_index_free(&context->defined_label_index);
}

static void cc_push_switch_record(CCSemaContext *context) {
    CC_GROW(context->switch_records, context->switch_record_count, context->switch_record_capacity, 4);

    memset(&context->switch_records[context->switch_record_count], 0, sizeof(context->switch_records[0]));
    context->switch_record_count++;
}

static CCSwitchRecord *cc_current_switch_record(CCSemaContext *context) {
    if (context->switch_record_count == 0) {
        return NULL;
    }

    return &context->switch_records[context->switch_record_count - 1];
}

static void cc_record_switch_case(CCSemaContext *context, long long value, CCSpan span) {
    CCSwitchRecord *record;
    size_t index;

    record = cc_current_switch_record(context);
    if (record == NULL) {
        return;
    }

    for (index = 0; index < record->case_count; index++) {
        if (record->case_values[index] == value) {
            cc_add_diagnostic(
                context,
                span,
                "duplicate case value %lld (previous case on line %zu)",
                value,
                record->case_spans[index].line
            );
            return;
        }
    }

    if (record->case_count == record->case_capacity) {
        record->case_capacity = cc_next_capacity(record->case_capacity, 4);
        record->case_values = cc_reallocate_or_die(record->case_values, record->case_capacity * sizeof(*record->case_values));
        record->case_spans = cc_reallocate_or_die(record->case_spans, record->case_capacity * sizeof(*record->case_spans));
    }

    record->case_values[record->case_count] = value;
    record->case_spans[record->case_count] = span;
    record->case_count++;
}

static void cc_record_switch_default(CCSemaContext *context, CCSpan span) {
    CCSwitchRecord *record;

    record = cc_current_switch_record(context);
    if (record == NULL) {
        return;
    }

    if (record->has_default) {
        cc_add_diagnostic(
            context,
            span,
            "duplicate default label (previous default on line %zu)",
            record->default_span.line
        );
        return;
    }

    record->has_default = true;
    record->default_span = span;
}

static void cc_pop_switch_record(CCSemaContext *context) {
    CCSwitchRecord *record;

    if (context->switch_record_count == 0) {
        return;
    }

    context->switch_record_count--;
    record = &context->switch_records[context->switch_record_count];
    free(record->case_values);
    free(record->case_spans);
    memset(record, 0, sizeof(*record));
}

static void cc_clear_switch_records(CCSemaContext *context) {
    while (context->switch_record_count > 0) {
        cc_pop_switch_record(context);
    }

    free(context->switch_records);
    context->switch_records = NULL;
    context->switch_record_capacity = 0;
}

static void cc_push_scope(CCSemaContext *context) {
    CC_GROW(context->scopes, context->scope_count, context->scope_capacity, 4);

    memset(&context->scopes[context->scope_count], 0, sizeof(context->scopes[context->scope_count]));
    context->scope_count++;
}

/* Returns the slot the next symbol occupies, growing the array when it is
 * full. */
static CCSymbol *cc_symbol_table_slot(CCSymbolTable *table) {
    CC_GROW(table->items, table->count, table->capacity, 8);

    return table->items + table->count;
}

static CCSymbol *cc_symbol_table_add(CCSymbolTable *table, const char *name) {
    CCSymbol *symbol;

    symbol = cc_symbol_table_slot(table);
    symbol->name = cc_duplicate_string(name);
    cc_string_index_insert(&table->index, symbol->name, table->count);
    table->count++;
    return symbol;
}

static const CCSymbol *cc_symbol_table_find_const(const CCSymbolTable *table, const char *name) {
    size_t position;

    position = cc_string_index_find(&table->index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &table->items[position];
}

static void cc_symbol_table_free(CCSymbolTable *table) {
    size_t index;

    for (index = 0; index < table->count; index++) {
        free(table->items[index].name);
    }

    cc_string_index_free(&table->index);
    free(table->items);
    memset(table, 0, sizeof(*table));
}

/* Returns the slot the next tag occupies, growing the array when it is full. */
static CCTagSymbol *cc_tag_table_slot(CCTagTable *table) {
    CC_GROW(table->items, table->count, table->capacity, 4);

    return table->items + table->count;
}

static CCTagSymbol *cc_tag_table_add(CCTagTable *table, const char *name) {
    CCTagSymbol *tag;

    tag = cc_tag_table_slot(table);
    tag->name = cc_duplicate_string(name);
    cc_string_index_insert(&table->index, tag->name, table->count);
    table->count++;
    return tag;
}

static const CCTagSymbol *cc_tag_table_find_const(const CCTagTable *table, const char *name) {
    size_t position;

    position = cc_string_index_find(&table->index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &table->items[position];
}

static void cc_tag_table_free(CCTagTable *table) {
    size_t index;

    for (index = 0; index < table->count; index++) {
        free(table->items[index].name);
    }

    cc_string_index_free(&table->index);
    free(table->items);
    memset(table, 0, sizeof(*table));
}

static void cc_free_scope(CCScope *scope) {
    cc_symbol_table_free(&scope->symbols);
    cc_tag_table_free(&scope->tags);
}

static void cc_pop_scope(CCSemaContext *context) {
    if (context->scope_count == 0) {
        return;
    }

    context->scope_count--;
    cc_free_scope(&context->scopes[context->scope_count]);
}

static CCScope *cc_current_scope(CCSemaContext *context) {
    if (context->scope_count == 0) {
        return NULL;
    }

    return &context->scopes[context->scope_count - 1];
}

static const CCSymbol *cc_lookup_symbol(const CCSemaContext *context, const char *name) {
    size_t scope_index;

    for (scope_index = context->scope_count; scope_index > 0; scope_index--) {
        const CCSymbol *symbol;

        symbol = cc_symbol_table_find_const(&context->scopes[scope_index - 1].symbols, name);
        if (symbol != NULL) {
            return symbol;
        }
    }

    return NULL;
}

static const CCTagSymbol *cc_lookup_tag(const CCSemaContext *context, const char *name) {
    size_t scope_index;

    for (scope_index = context->scope_count; scope_index > 0; scope_index--) {
        const CCTagSymbol *tag;

        tag = cc_tag_table_find_const(&context->scopes[scope_index - 1].tags, name);
        if (tag != NULL) {
            return tag;
        }
    }

    return NULL;
}

static CCTagSymbol *cc_add_tag_to_current_scope(
    CCSemaContext *context,
    const char *name,
    const CCSemaType *type,
    CCSpan span
) {
    CCScope *scope;
    CCTagSymbol *existing;
    CCTagSymbol *tag;

    scope = cc_current_scope(context);
    if (scope == NULL || name == NULL || name[0] == '\0') {
        return NULL;
    }

    existing = (CCTagSymbol *)cc_tag_table_find_const(&scope->tags, name);
    if (existing != NULL) {
        existing->type = type;
        existing->span = span;
        return existing;
    }

    tag = cc_tag_table_add(&scope->tags, name);
    tag->type = type;
    tag->span = span;
    return tag;
}

static const CCSemaType *cc_take_owned_type(CCSemaContext *context, CCSemaType *type) {
    CC_GROW(context->owned_types, context->owned_type_count, context->owned_type_capacity, 8);

    context->owned_types[context->owned_type_count++] = type;
    return type;
}

static const CCSemaType *cc_find_pointer_type(const CCSemaContext *context, const CCSemaType *base) {
    size_t position;

    position = cc_pointer_index_find(&context->pointer_index, base);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return context->owned_types[position];
}

static const CCSemaType *cc_find_function_type(
    const CCSemaContext *context,
    const CCSemaType *return_type,
    const CCSemaType *const *parameters,
    size_t parameter_count,
    bool variadic
) {
    uint64_t hash;
    size_t position;

    hash = cc_signature_hash(return_type, parameters, parameter_count, variadic);
    position = cc_signature_index_find(
        &context->signature_index,
        context->owned_types,
        return_type,
        parameters,
        parameter_count,
        variadic,
        hash
    );
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return context->owned_types[position];
}

static size_t cc_align_up(size_t value, size_t alignment) {
    size_t remainder;

    if (alignment <= 1) {
        return value;
    }

    remainder = value % alignment;
    if (remainder == 0) {
        return value;
    }

    return value + (alignment - remainder);
}

static bool cc_type_size_and_alignment(const CCSemaType *type, size_t *size, size_t *alignment) {
    if (type == NULL) {
        return false;
    }

    switch (type->kind) {
        case CC_SEMA_TYPE_BOOL:
        case CC_SEMA_TYPE_CHAR:
            *size = 1;
            *alignment = 1;
            return true;
        case CC_SEMA_TYPE_INT:
        case CC_SEMA_TYPE_FLOAT:
            *size = 4;
            *alignment = 4;
            return true;
        case CC_SEMA_TYPE_LONG:
        case CC_SEMA_TYPE_DOUBLE:
        case CC_SEMA_TYPE_POINTER:
            *size = 8;
            *alignment = 8;
            return true;
        case CC_SEMA_TYPE_RECORD:
            if (!type->complete) {
                return false;
            }
            *size = type->size;
            *alignment = type->alignment == 0 ? 1 : type->alignment;
            return true;
        case CC_SEMA_TYPE_INVALID:
        case CC_SEMA_TYPE_VOID:
        case CC_SEMA_TYPE_FUNCTION:
        default:
            return false;
    }
}

static bool cc_type_is_complete_object(const CCSemaType *type) {
    size_t size;
    size_t alignment;

    if (type == NULL || type->kind == CC_SEMA_TYPE_VOID || type->kind == CC_SEMA_TYPE_FUNCTION) {
        return false;
    }

    return cc_type_size_and_alignment(type, &size, &alignment);
}

static CCSemaType *cc_new_record_type(CCSemaContext *context, bool is_union, const char *tag_name, bool complete) {
    CCSemaType *type;

    type = cc_reallocate_or_die(NULL, sizeof(*type));
    memset(type, 0, sizeof(*type));
    type->kind = CC_SEMA_TYPE_RECORD;
    type->tag_name = tag_name == NULL ? NULL : cc_duplicate_string(tag_name);
    type->size = 0;
    type->alignment = 1;
    type->is_union = is_union;
    type->complete = complete;
    return (CCSemaType *)cc_take_owned_type(context, type);
}

static const CCSemaRecordField *cc_find_record_field(const CCSemaType *record_type, const char *name) {
    size_t position;

    if (record_type == NULL
        || record_type->kind != CC_SEMA_TYPE_RECORD
        || !record_type->complete
        || name == NULL) {
        return NULL;
    }

    position = cc_string_index_find(&record_type->field_index, name);
    if (position == CC_STRING_INDEX_NONE) {
        return NULL;
    }

    return &record_type->fields[position];
}

static const CCSemaType *cc_new_pointer_type(CCSemaContext *context, const CCSemaType *base) {
    CCSemaType *type;
    const CCSemaType *existing;

    existing = cc_find_pointer_type(context, base);
    if (existing != NULL) {
        return existing;
    }

    type = cc_reallocate_or_die(NULL, sizeof(*type));
    type->kind = CC_SEMA_TYPE_POINTER;
    type->base = base;
    type->parameters = NULL;
    type->parameter_count = 0;
    type->fields = NULL;
    type->field_count = 0;
    type->field_index = (CCStringIndex){0};
    type->tag_name = NULL;
    type->size = 0;
    type->alignment = 0;
    type->variadic = false;
    type->is_union = false;
    type->complete = true;
    {
        const CCSemaType *owned;

        owned = cc_take_owned_type(context, type);
        cc_pointer_index_insert(&context->pointer_index, base, context->owned_type_count - 1);
        return owned;
    }
}

static const CCSemaType *cc_new_function_type(
    CCSemaContext *context,
    const CCSemaType *return_type,
    const CCSemaType **parameters,
    size_t parameter_count,
    bool variadic
) {
    CCSemaType *type;
    const CCSemaType **owned_parameters;
    const CCSemaType *existing;

    existing = cc_find_function_type(context, return_type, parameters, parameter_count, variadic);
    if (existing != NULL) {
        return existing;
    }

    type = cc_reallocate_or_die(NULL, sizeof(*type));
    type->kind = CC_SEMA_TYPE_FUNCTION;
    type->base = return_type;

    if (parameter_count > 0) {
        owned_parameters = cc_reallocate_or_die(NULL, parameter_count * sizeof(*owned_parameters));
        memcpy((void *)owned_parameters, parameters, parameter_count * sizeof(*owned_parameters));
    } else {
        owned_parameters = NULL;
    }

    type->parameters = owned_parameters;
    type->parameter_count = parameter_count;
    type->fields = NULL;
    type->field_count = 0;
    type->field_index = (CCStringIndex){0};
    type->tag_name = NULL;
    type->size = 0;
    type->alignment = 0;
    type->variadic = variadic;
    type->is_union = false;
    type->complete = true;
    {
        const CCSemaType *owned;
        uint64_t hash;

        owned = cc_take_owned_type(context, type);
        hash = cc_signature_hash(return_type, parameters, parameter_count, variadic);
        cc_signature_index_insert(&context->signature_index, hash, context->owned_type_count - 1);
        return owned;
    }
}

static const CCSemaType *cc_pointer_to_char(CCSemaContext *context) {
    return cc_new_pointer_type(context, &cc_char_type);
}

static const char *cc_type_name(const CCSemaType *type) {
    switch (type->kind) {
        case CC_SEMA_TYPE_VOID:
            return "void";
        case CC_SEMA_TYPE_BOOL:
            return "_Bool";
        case CC_SEMA_TYPE_CHAR:
            return "char";
        case CC_SEMA_TYPE_INT:
            return "int";
        case CC_SEMA_TYPE_LONG:
            return "long";
        case CC_SEMA_TYPE_FLOAT:
            return "float";
        case CC_SEMA_TYPE_DOUBLE:
            return "double";
        case CC_SEMA_TYPE_POINTER:
            return "pointer";
        case CC_SEMA_TYPE_FUNCTION:
            return "function";
        case CC_SEMA_TYPE_RECORD:
            return type->is_union ? "union" : "struct";
        case CC_SEMA_TYPE_INVALID:
        default:
            return "<invalid>";
    }
}

static bool cc_type_equal(const CCSemaType *left, const CCSemaType *right) {
    size_t index;

    if (left == right) {
        return true;
    }

    if (left == NULL || right == NULL || left->kind != right->kind) {
        return false;
    }

    switch (left->kind) {
        case CC_SEMA_TYPE_POINTER:
            return cc_type_equal(left->base, right->base);
        case CC_SEMA_TYPE_FUNCTION:
            if (!cc_type_equal(left->base, right->base)
                || left->parameter_count != right->parameter_count
                || left->variadic != right->variadic) {
                return false;
            }

            for (index = 0; index < left->parameter_count; index++) {
                if (!cc_type_equal(left->parameters[index], right->parameters[index])) {
                    return false;
                }
            }
            return true;
        case CC_SEMA_TYPE_RECORD:
            return false;
        default:
            return true;
    }
}

static bool cc_type_is_integer(const CCSemaType *type) {
    return type == &cc_bool_type
        || type == &cc_char_type
        || type == &cc_int_type
        || type == &cc_long_type;
}

static bool cc_type_is_floating(const CCSemaType *type) {
    return type == &cc_float_type || type == &cc_double_type;
}

static bool cc_type_is_numeric(const CCSemaType *type) {
    return cc_type_is_integer(type) || cc_type_is_floating(type);
}

static bool cc_type_is_pointer(const CCSemaType *type) {
    return type != NULL && type->kind == CC_SEMA_TYPE_POINTER;
}

static bool cc_type_is_void(const CCSemaType *type) {
    return type == &cc_void_type;
}

static bool cc_type_is_scalar(const CCSemaType *type) {
    return cc_type_is_numeric(type) || cc_type_is_pointer(type);
}

static const CCSemaType *cc_arithmetic_result_type(const CCSemaType *left, const CCSemaType *right) {
    if (left == &cc_double_type || right == &cc_double_type) {
        return &cc_double_type;
    }

    if (left == &cc_float_type || right == &cc_float_type) {
        return &cc_float_type;
    }

    if (left == &cc_long_type || right == &cc_long_type) {
        return &cc_long_type;
    }

    return &cc_int_type;
}

static void cc_count_argument_registers(const CCSemaType *const *types, size_t count, size_t *integer_count, size_t *float_count) {
    size_t index;

    *integer_count = 0;
    *float_count = 0;
    for (index = 0; index < count; index++) {
        if (types[index] != NULL && cc_type_is_floating(types[index])) {
            (*float_count)++;
        } else {
            (*integer_count)++;
        }
    }
}

static bool cc_types_assignable(const CCSemaType *target, const CCSemaType *value) {
    const CCSemaType *target_base;
    const CCSemaType *value_base;

    if (target == NULL || value == NULL || target == &cc_invalid_type || value == &cc_invalid_type) {
        return true;
    }

    if (cc_type_equal(target, value)) {
        return true;
    }

    if (cc_type_is_numeric(target) && cc_type_is_numeric(value)) {
        return true;
    }

    if (cc_type_is_pointer(target) && cc_type_is_pointer(value)) {
        target_base = target->base;
        value_base = value->base;
        if (target_base == NULL || value_base == NULL) {
            return false;
        }

        if (target_base->kind == CC_SEMA_TYPE_FUNCTION || value_base->kind == CC_SEMA_TYPE_FUNCTION) {
            return cc_type_equal(target_base, value_base);
        }

        return cc_type_equal(target_base, value_base)
            || cc_type_is_void(target_base)
            || cc_type_is_void(value_base);
    }

    return false;
}

static bool cc_types_castable(const CCSemaType *target, const CCSemaType *value) {
    if (target == NULL || value == NULL || target == &cc_invalid_type || value == &cc_invalid_type) {
        return true;
    }

    if (cc_type_equal(target, value)) {
        return true;
    }

    if (cc_type_is_void(target)) {
        return true;
    }

    // Restrict struct pointer casts (except when involving void*)
    if (cc_type_is_pointer(target) && cc_type_is_pointer(value)) {
        const CCSemaType *base_t = target->base;
        const CCSemaType *base_v = value->base;
        // Allow void* <-> T* casts
        if (cc_type_is_void(base_t) || cc_type_is_void(base_v)) {
            return true;
        }
        // Disallow casts between distinct struct/union pointer types
        if (base_t && base_v && base_t->kind == CC_SEMA_TYPE_RECORD && base_v->kind == CC_SEMA_TYPE_RECORD && base_t != base_v) {
            return false;
        }
    }
    if (cc_type_is_scalar(target) && cc_type_is_scalar(value)) {
        return true;
    }

    return false;
}

static const CCAstNode *cc_find_parameter_list(const CCAstNode *declarator) {
    return cc_ast_find_child(declarator, CC_AST_PARAMETER_LIST);
}

static const CCAstNode *cc_find_specifier_list(const CCAstNode *node) {
    return cc_ast_find_child(node, CC_AST_DECLARATION_SPECIFIERS);
}


static const CCSemaType *cc_type_from_specifiers(CCSemaContext *context, const CCAstNode *specifiers);
static const CCSemaType *cc_apply_declarator_type(
    CCSemaContext *context,
    const CCAstNode *declarator,
    const CCSemaType *base_type
);
static const CCAstNode *cc_declaration_specifiers(const CCAstNode *declaration);
static const CCAstNode *cc_init_declarator_declarator(const CCAstNode *init_declarator);
static const CCAstNode *cc_init_declarator_initializer(const CCAstNode *init_declarator);

static const CCAstNode *cc_record_specifier_tag(const CCAstNode *specifier) {
    if (specifier != NULL
        && specifier->child_count > 0
        && specifier->children[0]->kind == CC_AST_IDENTIFIER) {
        return specifier->children[0];
    }

    return NULL;
}

static size_t cc_record_specifier_field_start(const CCAstNode *specifier) {
    return cc_record_specifier_tag(specifier) != NULL ? 1 : 0;
}

static bool cc_record_has_definition(const CCAstNode *specifier) {
    return specifier != NULL && specifier->child_count > cc_record_specifier_field_start(specifier);
}

static const CCSemaType *cc_resolve_record_specifier(CCSemaContext *context, const CCAstNode *specifier) {
    const CCAstNode *tag_node;
    const char *tag_name;
    bool is_union;
    bool has_definition;
    CCScope *scope;
    const CCTagSymbol *current_tag;
    const CCTagSymbol *existing_tag;
    const CCSemaType *record_type;
    CCSemaType *mutable_record_type;
    CCSemaRecordField *fields;
    size_t field_count;
    size_t field_capacity;
    size_t layout_size;
    size_t layout_alignment;
    size_t field_index;

    if (specifier == NULL || specifier->kind != CC_AST_RECORD_SPECIFIER) {
        return &cc_invalid_type;
    }

    is_union = specifier->text != NULL && strcmp(specifier->text, "union") == 0;
    tag_node = cc_record_specifier_tag(specifier);
    tag_name = tag_node != NULL ? tag_node->text : NULL;
    has_definition = cc_record_has_definition(specifier);
    scope = cc_current_scope(context);
    current_tag = scope != NULL ? cc_tag_table_find_const(&scope->tags, tag_name) : NULL;
    existing_tag = current_tag == NULL && tag_name != NULL ? cc_lookup_tag(context, tag_name) : NULL;

    record_type = NULL;
    if (current_tag != NULL) {
        record_type = current_tag->type;
    } else if (!has_definition && existing_tag != NULL) {
        record_type = existing_tag->type;
    }

    if (record_type != NULL && (record_type->kind != CC_SEMA_TYPE_RECORD || record_type->is_union != is_union)) {
        cc_add_diagnostic(
            context,
            specifier->span,
            "tag '%s' was previously declared as a different kind of record",
            tag_name == NULL ? "<anonymous>" : tag_name
        );
        return &cc_invalid_type;
    }

    if (record_type == NULL) {
        record_type = cc_new_record_type(context, is_union, tag_name, false);
        if (tag_name != NULL) {
            cc_add_tag_to_current_scope(context, tag_name, record_type, specifier->span);
        }
    }

    if (!has_definition) {
        return record_type;
    }

    mutable_record_type = (CCSemaType *)record_type;
    if (mutable_record_type->complete) {
        cc_add_diagnostic(
            context,
            specifier->span,
            "redefinition of %s '%s'",
            is_union ? "union" : "struct",
            tag_name == NULL ? "<anonymous>" : tag_name
        );
        return record_type;
    }

    fields = NULL;
    field_count = 0;
    field_capacity = 0;
    layout_size = 0;
    layout_alignment = 1;

    for (field_index = cc_record_specifier_field_start(specifier); field_index < specifier->child_count; field_index++) {
        const CCAstNode *field_declaration;
        const CCAstNode *field_specifiers;
        const CCSemaType *field_base_type;
        size_t declarator_index;

        field_declaration = specifier->children[field_index];
        if (field_declaration->kind != CC_AST_DECLARATION) {
            continue;
        }

        field_specifiers = cc_declaration_specifiers(field_declaration);
        field_base_type = cc_type_from_specifiers(context, field_specifiers);

        for (declarator_index = 1; declarator_index < field_declaration->child_count; declarator_index++) {
            const CCAstNode *init_declarator;
            const CCAstNode *declarator;
            const CCAstNode *initializer;
            const CCSemaType *field_type;
            const char *field_name;
            size_t field_size;
            size_t field_alignment;
            bool duplicate;
            size_t field_offset;

            init_declarator = field_declaration->children[declarator_index];
            if (init_declarator->kind != CC_AST_INIT_DECLARATOR) {
                continue;
            }

            declarator = cc_init_declarator_declarator(init_declarator);
            initializer = cc_init_declarator_initializer(init_declarator);
            if (declarator == NULL) {
                continue;
            }

            if (initializer != NULL) {
                cc_add_diagnostic(context, initializer->span, "struct/union fields cannot have initializers");
            }

            field_type = cc_apply_declarator_type(context, declarator, field_base_type);
            field_name = declarator->text;
            if (field_name == NULL || field_name[0] == '\0') {
                cc_add_diagnostic(context, declarator->span, "struct/union fields must be named");
                continue;
            }

            if (field_type->kind == CC_SEMA_TYPE_FUNCTION) {
                cc_add_diagnostic(context, declarator->span, "field '%s' cannot have function type", field_name);
                continue;
            }

            if (!cc_type_is_complete_object(field_type)) {
                cc_add_diagnostic(context, declarator->span, "field '%s' has incomplete type", field_name);
                continue;
            }

            if (!cc_type_size_and_alignment(field_type, &field_size, &field_alignment)) {
                cc_add_diagnostic(context, declarator->span, "unable to determine layout for field '%s'", field_name);
                continue;
            }

            duplicate = cc_string_index_find(&mutable_record_type->field_index, field_name) != CC_STRING_INDEX_NONE;
            if (duplicate) {
                cc_add_diagnostic(context, declarator->span, "duplicate field '%s' in %s", field_name, cc_type_name(record_type));
                continue;
            }

            CC_GROW(fields, field_count, field_capacity, 4);

            field_offset = is_union ? 0 : cc_align_up(layout_size, field_alignment);
            if (is_union) {
                if (field_size > layout_size) {
                    layout_size = field_size;
                }
            } else {
                layout_size = field_offset + field_size;
            }
            if (field_alignment > layout_alignment) {
                layout_alignment = field_alignment;
            }

            fields[field_count].name = cc_duplicate_string(field_name);
            fields[field_count].type = field_type;
            fields[field_count].offset = field_offset;
            fields[field_count].span = declarator->span;
            cc_string_index_insert(&mutable_record_type->field_index, fields[field_count].name, field_count);
            field_count++;
        }
    }

    if (field_count == 0) {
        cc_add_diagnostic(context, specifier->span, "%s definitions must declare at least one field", cc_type_name(record_type));
    }

    mutable_record_type->fields = fields;
    mutable_record_type->field_count = field_count;
    mutable_record_type->alignment = layout_alignment;
    mutable_record_type->size = cc_align_up(layout_size, layout_alignment);
    mutable_record_type->complete = true;
    return record_type;
}

static const CCSemaType *cc_type_from_specifiers(CCSemaContext *context, const CCAstNode *specifiers) {
    bool saw_void;
    bool saw_bool;
    bool saw_char;
    bool saw_int;
    bool saw_long;
    bool saw_float;
    bool saw_double;
    const CCSemaType *record_type;
    const CCSemaType *typedef_type;
    size_t index;

    saw_void = false;
    saw_bool = false;
    saw_char = false;
    saw_int = false;
    saw_long = false;
    saw_float = false;
    saw_double = false;
    record_type = NULL;
    typedef_type = NULL;

    if (specifiers == NULL) {
        return &cc_invalid_type;
    }

    for (index = 0; index < specifiers->child_count; index++) {
        const CCAstNode *child;
        const CCSymbol *symbol;

        child = specifiers->children[index];
        if (child->kind == CC_AST_RECORD_SPECIFIER) {
            record_type = cc_resolve_record_specifier(context, child);
            continue;
        }
        if (child->text == NULL) {
            continue;
        }

        if (strcmp(child->text, "void") == 0) {
            saw_void = true;
            continue;
        }
        if (strcmp(child->text, "_Bool") == 0 || strcmp(child->text, "bool") == 0) {
            saw_bool = true;
            continue;
        }
        if (strcmp(child->text, "char") == 0) {
            saw_char = true;
            continue;
        }
        if (strcmp(child->text, "int") == 0 || strcmp(child->text, "short") == 0) {
            saw_int = true;
            continue;
        }
        if (strcmp(child->text, "long") == 0) {
            saw_long = true;
            continue;
        }
        if (strcmp(child->text, "float") == 0) {
            saw_float = true;
            continue;
        }
        if (strcmp(child->text, "double") == 0) {
            saw_double = true;
            continue;
        }

        symbol = cc_lookup_symbol(context, child->text);
        if (symbol != NULL && symbol->kind == CC_SYMBOL_TYPEDEF) {
            typedef_type = symbol->type;
        }
    }

    if (record_type != NULL) {
        if (typedef_type != NULL || saw_void || saw_bool || saw_char || saw_int || saw_long || saw_float || saw_double) {
            cc_add_diagnostic(context, specifiers->span, "conflicting type specifiers");
            return &cc_invalid_type;
        }
        return record_type;
    }

    if (typedef_type != NULL) {
        return typedef_type;
    }
    if (saw_void) {
        return &cc_void_type;
    }
    if (saw_bool) {
        return &cc_bool_type;
    }
    if (saw_char) {
        return &cc_char_type;
    }
    if (saw_double) {
        return &cc_double_type;
    }
    if (saw_float) {
        return &cc_float_type;
    }
    if (saw_long) {
        return &cc_long_type;
    }
    if (saw_int) {
        return &cc_int_type;
    }

    cc_add_diagnostic(context, specifiers->span, "unable to resolve declaration type");
    return &cc_invalid_type;
}

static const CCSemaType *cc_type_from_parameter(CCSemaContext *context, const CCAstNode *parameter);

static const CCSemaType *cc_apply_declarator_type(
    CCSemaContext *context,
    const CCAstNode *declarator,
    const CCSemaType *base_type
) {
    const CCSemaType *type;
    const CCAstNode *parameter_list;
    size_t index;

    if (declarator == NULL) {
        return base_type;
    }

    type = base_type;

    for (index = 0; index < declarator->child_count; index++) {
        const CCAstNode *child;

        child = declarator->children[index];
        if (child->kind == CC_AST_POINTER || child->kind == CC_AST_ARRAY_DECLARATOR) {
            type = cc_new_pointer_type(context, type);
        }
    }

    parameter_list = cc_find_parameter_list(declarator);
    if (parameter_list != NULL) {
        const CCSemaType **parameters;
        size_t parameter_count;
        size_t parameter_capacity;
        bool variadic;

        parameters = NULL;
        parameter_count = 0;
        parameter_capacity = 0;
        variadic = false;

        if (parameter_list->child_count == 1
            && parameter_list->children[0]->kind == CC_AST_PARAMETER
            && parameter_list->children[0]->text == NULL
            && cc_ast_specifiers_contain_text(cc_find_specifier_list(parameter_list->children[0]), "void")) {
            parameter_count = 0;
        } else {
            for (index = 0; index < parameter_list->child_count; index++) {
                const CCAstNode *child;

                child = parameter_list->children[index];
                if (child->kind != CC_AST_PARAMETER) {
                    continue;
                }

                if (child->text != NULL && strcmp(child->text, "...") == 0) {
                    variadic = true;
                    break;
                }

                CC_GROW(parameters, parameter_count, parameter_capacity, 4);

                parameters[parameter_count++] = cc_type_from_parameter(context, child);
            }
        }

        type = cc_new_function_type(context, type, parameters, parameter_count, variadic);
        free(parameters);
    }

    for (index = 0; index < declarator->child_count; index++) {
        const CCAstNode *child;

        child = declarator->children[index];
        if (child->kind == CC_AST_DECLARATOR) {
            type = cc_apply_declarator_type(context, child, type);
        }
    }

    return type;
}

static const CCSemaType *cc_type_from_parameter(CCSemaContext *context, const CCAstNode *parameter) {
    const CCAstNode *specifiers;
    const CCAstNode *declarator;
    const CCSemaType *base_type;

    specifiers = cc_ast_find_child(parameter, CC_AST_DECLARATION_SPECIFIERS);
    declarator = cc_ast_find_child(parameter, CC_AST_DECLARATOR);

    base_type = cc_type_from_specifiers(context, specifiers);
    base_type = cc_apply_declarator_type(context, declarator, base_type);
    if (base_type->kind == CC_SEMA_TYPE_FUNCTION) {
        return cc_new_pointer_type(context, base_type);
    }

    return base_type;
}

static const CCAstNode *cc_declaration_specifiers(const CCAstNode *declaration) {
    if (declaration != NULL
        && declaration->child_count > 0
        && declaration->children[0]->kind == CC_AST_DECLARATION_SPECIFIERS) {
        return declaration->children[0];
    }

    return NULL;
}

static const CCAstNode *cc_init_declarator_declarator(const CCAstNode *init_declarator) {
    if (init_declarator != NULL
        && init_declarator->child_count > 0
        && init_declarator->children[0]->kind == CC_AST_DECLARATOR) {
        return init_declarator->children[0];
    }

    return NULL;
}

static const CCAstNode *cc_init_declarator_initializer(const CCAstNode *init_declarator) {
    if (init_declarator != NULL && init_declarator->child_count > 1) {
        return init_declarator->children[1];
    }

    return NULL;
}

static CCSymbol *cc_add_symbol_to_current_scope(
    CCSemaContext *context,
    const char *name,
    CCSymbolKind kind,
    const CCSemaType *type,
    CCSpan span,
    bool defined,
    bool *was_added
) {
    CCScope *scope;
    CCSymbol *existing;
    CCSymbol *symbol;

    *was_added = false;
    scope = cc_current_scope(context);
    if (scope == NULL || name == NULL || name[0] == '\0') {
        return NULL;
    }

    existing = (CCSymbol *)cc_symbol_table_find_const(&scope->symbols, name);
    if (existing != NULL) {
        if (existing->kind != kind) {
            cc_add_diagnostic(
                context,
                span,
                "conflicting declaration of '%s' (previous declaration on line %zu)",
                name,
                existing->span.line
            );
            return existing;
        }

        if (kind == CC_SYMBOL_FUNCTION) {
            if (!cc_type_equal(existing->type, type)) {
                cc_add_diagnostic(
                    context,
                    span,
                    "conflicting function declaration for '%s' (previous declaration on line %zu)",
                    name,
                    existing->span.line
                );
                return existing;
            }

            if (defined && existing->defined) {
                cc_add_diagnostic(
                    context,
                    span,
                    "redefinition of function '%s' (previous definition on line %zu)",
                    name,
                    existing->span.line
                );
                return existing;
            }

            if (defined) {
                existing->defined = true;
                existing->span = span;
            }
            return existing;
        }

        /* A file-scope object may be declared more than once. A declaration
         * without an initializer is tentative, and `extern int x; int x = 5;`
         * defines the same object, so a repeat that agrees on the type names
         * one object as long as at most one declaration defines it. Inside a
         * block every repeat is still an error. */
        if (kind == CC_SYMBOL_OBJECT
            && context->scope_count == 1
            && cc_type_equal(existing->type, type)) {
            if (defined && existing->defined) {
                cc_add_diagnostic(
                    context,
                    span,
                    "redefinition of '%s' (previous definition on line %zu)",
                    name,
                    existing->span.line
                );
                return existing;
            }

            if (defined) {
                existing->defined = true;
                existing->span = span;
            }
            return existing;
        }

        cc_add_diagnostic(
            context,
            span,
            "redeclaration of '%s' in the same scope (previous declaration on line %zu)",
            name,
            existing->span.line
        );
        return existing;
    }

    symbol = cc_symbol_table_add(&scope->symbols, name);
    symbol->kind = kind;
    symbol->type = type;
    symbol->span = span;
    symbol->defined = defined;
    memset(&symbol->object_size, 0, sizeof(symbol->object_size));
    *was_added = true;
    return symbol;
}

static CCSemaExpr cc_invalid_expr(void) {
    CCSemaExpr expr;

    expr.type = &cc_invalid_type;
    expr.is_lvalue = false;
    expr.ok = false;
    memset(&expr.object_size, 0, sizeof(expr.object_size));
    return expr;
}

static CCSemaExpr cc_make_expr(const CCSemaType *type, bool is_lvalue) {
    CCSemaExpr expr;

    expr.type = type;
    expr.is_lvalue = is_lvalue;
    expr.ok = true;
    memset(&expr.object_size, 0, sizeof(expr.object_size));
    return expr;
}

/* True when text is one of the operator spellings in items. */
static bool cc_text_in_list(const char *text, const char *const *items, size_t count) {
    size_t index;

    if (text == NULL) {
        return false;
    }

    for (index = 0; index < count; index++) {
        if (strcmp(text, items[index]) == 0) {
            return true;
        }
    }

    return false;
}

static bool cc_is_assignment_operator(const char *text) {
    static const char *const operators[] = {
        "=",
        "+=",
        "-=",
        "*=",
        "/=",
        "%=",
        "<<=",
        ">>=",
        "&=",
        "^=",
        "|=",
    };

    return cc_text_in_list(text, operators, CC_ARRAY_COUNT(operators));
}

static bool cc_is_comparison_operator(const char *text) {
    static const char *const operators[] = {
        "<",
        "<=",
        ">",
        ">=",
        "==",
        "!=",
    };

    return cc_text_in_list(text, operators, CC_ARRAY_COUNT(operators));
}

static bool cc_is_bitwise_operator(const char *text) {
    static const char *const operators[] = {
        "&",
        "|",
        "^",
        "<<",
        ">>",
        "%",
    };

    return cc_text_in_list(text, operators, CC_ARRAY_COUNT(operators));
}

static bool cc_is_arithmetic_operator(const char *text) {
    static const char *const operators[] = {
        "+",
        "-",
        "*",
        "/",
    };

    return cc_text_in_list(text, operators, CC_ARRAY_COUNT(operators));
}

static const CCSemaType *cc_literal_type(CCSemaContext *context, const char *text) {
    size_t length;

    if (text == NULL || text[0] == '\0') {
        return &cc_invalid_type;
    }

    length = strlen(text);

    if (strchr(text, '"') != NULL) {
        return cc_pointer_to_char(context);
    }

    if (text[0] == '\'') {
        return &cc_char_type;
    }

    if (strpbrk(text, ".eEpP") != NULL) {
        return &cc_double_type;
    }

    if (length > 0 && (text[length - 1] == 'l' || text[length - 1] == 'L')) {
        return &cc_long_type;
    }

    return &cc_int_type;
}

static CCSemaExpr cc_analyze_expression(CCSemaContext *context, const CCAstNode *node);

static CCSemaExpr cc_analyze_identifier(CCSemaContext *context, const CCAstNode *node) {
    const CCSymbol *symbol;
    CCSemaExpr expr;

    if (node->text == NULL) {
        return cc_invalid_expr();
    }

    symbol = cc_lookup_symbol(context, node->text);
    if (symbol == NULL) {
        cc_add_diagnostic(context, node->span, "use of undeclared identifier '%s'", node->text);
        return cc_invalid_expr();
    }

    if (symbol->kind == CC_SYMBOL_TYPEDEF) {
        cc_add_diagnostic(context, node->span, "'%s' names a type, not a value", node->text);
        return cc_invalid_expr();
    }

    expr = cc_make_expr(symbol->type, symbol->kind == CC_SYMBOL_OBJECT);
    if (symbol->kind == CC_SYMBOL_OBJECT) {
        expr.object_size = symbol->object_size;
    }
    return expr;
}

/* A declarator's array dimensions as semantic analysis sees them. The type
 * model decays an array to a pointer, so the dimensions and the object's byte
 * count are kept here and attached to the symbol instead. */
typedef struct {
    size_t dims[CC_SEMA_MAX_ARRAY_DIMENSIONS];
    size_t dim_count;
    size_t pointer_count;
    bool is_array;
    bool dimensions_known;
    bool too_many_dims;
} CCSemaDeclaratorShape;

static void cc_collect_declarator_shape(const CCAstNode *declarator, CCSemaDeclaratorShape *shape) {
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
            CCConstValue folded;

            shape->is_array = true;
            size = child->child_count > 0 ? child->children[0] : NULL;
            folded = cc_eval_const_integer_expr(size);
            if (!folded.ok || folded.value <= 0) {
                shape->dimensions_known = false;
                continue;
            }
            if (shape->dim_count >= CC_SEMA_MAX_ARRAY_DIMENSIONS) {
                shape->too_many_dims = true;
                continue;
            }
            shape->dims[shape->dim_count] = (size_t)folded.value;
            shape->dim_count++;
        } else if (child->kind == CC_AST_DECLARATOR) {
            cc_collect_declarator_shape(child, shape);
        }
    }
}

static bool cc_array_byte_count(const CCSemaDeclaratorShape *shape, size_t element_size, size_t *bytes) {
    size_t total;
    size_t index;

    total = element_size;
    for (index = 0; index < shape->dim_count; index++) {
        size_t dimension;

        dimension = shape->dims[index];
        if (dimension != 0 && total > SIZE_MAX / dimension) {
            return false;
        }
        total *= dimension;
    }

    *bytes = total;
    return true;
}

static CCSemaObjectSize cc_object_size(const CCSemaType *element_type, const CCAstNode *declarator) {
    CCSemaObjectSize result;
    CCSemaDeclaratorShape shape;
    size_t element_size;
    size_t alignment;
    size_t bytes;

    memset(&result, 0, sizeof(result));
    memset(&shape, 0, sizeof(shape));
    shape.dimensions_known = true;
    cc_collect_declarator_shape(declarator, &shape);
    if (!shape.is_array) {
        return result;
    }

    result.is_array = true;
    result.element_is_record = element_type != NULL && element_type->kind == CC_SEMA_TYPE_RECORD;
    if (shape.dim_count == 0 || !shape.dimensions_known || shape.too_many_dims || shape.pointer_count > 0) {
        return result;
    }
    if (!cc_type_size_and_alignment(element_type, &element_size, &alignment)) {
        return result;
    }

    result.element_size = element_size;
    result.dim_count = shape.dim_count;
    memcpy(result.dims, shape.dims, shape.dim_count * sizeof(result.dims[0]));

    /* A record element makes the object an array of a type this compiler does
     * not yet allow in sizeof, but the shape is still needed to shift a
     * subscript one dimension. */
    if (result.element_is_record) {
        return result;
    }
    if (!cc_array_byte_count(&shape, element_size, &bytes)) {
        return result;
    }

    result.bytes = bytes;
    result.bytes_known = true;
    return result;
}

/* One subscript or dereference consumes the outermost dimension of an array
 * value. A one-dimensional array yields its element, which the caller takes
 * from the decayed pointer type. */
static CCSemaObjectSize cc_subarray_object_size(const CCSemaObjectSize *base) {
    CCSemaObjectSize result;
    CCSemaDeclaratorShape shape;
    size_t bytes;
    size_t index;

    memset(&result, 0, sizeof(result));
    if (!base->is_array || base->dim_count <= 1) {
        return result;
    }

    result.is_array = true;
    result.element_is_record = base->element_is_record;
    result.element_size = base->element_size;
    result.dim_count = base->dim_count - 1;
    for (index = 0; index < result.dim_count; index++) {
        result.dims[index] = base->dims[index + 1];
    }

    if (!base->bytes_known) {
        return result;
    }

    memset(&shape, 0, sizeof(shape));
    shape.dimensions_known = true;
    shape.dim_count = result.dim_count;
    memcpy(shape.dims, result.dims, result.dim_count * sizeof(shape.dims[0]));
    if (cc_array_byte_count(&shape, result.element_size, &bytes)) {
        result.bytes = bytes;
        result.bytes_known = true;
    }
    return result;
}

static bool cc_sizeof_type_name(CCSemaContext *context, CCSpan span, const CCAstNode *type_name, size_t *value) {
    const CCAstNode *specifiers;
    const CCAstNode *declarator;
    const CCSemaType *element_type;
    const CCSemaType *type;
    CCSemaDeclaratorShape shape;
    size_t size;
    size_t alignment;

    memset(&shape, 0, sizeof(shape));
    shape.dimensions_known = true;
    declarator = cc_ast_find_child(type_name, CC_AST_DECLARATOR);
    cc_collect_declarator_shape(declarator, &shape);

    if (!shape.is_array) {
        type = cc_type_from_parameter(context, type_name);
        if (!cc_type_size_and_alignment(type, &size, &alignment)) {
            cc_add_diagnostic(context, span, "sizeof requires a complete object type");
            return false;
        }
        if (type->kind == CC_SEMA_TYPE_RECORD) {
            cc_add_diagnostic(context, span, "sizeof of a struct or union type is not supported yet");
            return false;
        }
        *value = size;
        return true;
    }

    specifiers = cc_ast_find_child(type_name, CC_AST_DECLARATION_SPECIFIERS);
    element_type = cc_type_from_specifiers(context, specifiers);

    if (shape.pointer_count > 0) {
        cc_add_diagnostic(context, span, "declarators that mix pointers and arrays are not supported yet");
        return false;
    }
    if (shape.dim_count == 0 || !shape.dimensions_known || shape.too_many_dims) {
        cc_add_diagnostic(context, span, "sizeof requires a complete object type");
        return false;
    }
    if (element_type->kind == CC_SEMA_TYPE_RECORD) {
        if (!cc_type_size_and_alignment(element_type, &size, &alignment)) {
            cc_add_diagnostic(context, span, "sizeof requires a complete object type");
            return false;
        }
        cc_add_diagnostic(context, span, "sizeof of a struct or union type is not supported yet");
        return false;
    }
    if (!cc_type_size_and_alignment(element_type, &size, &alignment)) {
        cc_add_diagnostic(context, span, "sizeof requires a complete object type");
        return false;
    }
    if (!cc_array_byte_count(&shape, size, value)) {
        cc_add_diagnostic(context, span, "array type is too large");
        return false;
    }

    return true;
}

static bool cc_expression_uses_member(const CCAstNode *node) {
    size_t index;

    if (node == NULL) {
        return false;
    }
    if (node->kind == CC_AST_MEMBER_EXPRESSION) {
        return true;
    }

    for (index = 0; index < node->child_count; index++) {
        if (cc_expression_uses_member(node->children[index])) {
            return true;
        }
    }

    return false;
}

static CCSemaExpr cc_analyze_sizeof_expression(CCSemaContext *context, const CCAstNode *node, const char *operator_text) {
    CCSemaExpr operand;
    const CCAstNode *operand_node;
    size_t size;

    if (strcmp(operator_text, "kw__Alignof") == 0) {
        cc_add_diagnostic(context, node->span, "alignof is not supported yet");
        return cc_invalid_expr();
    }

    operand_node = node->children[0];
    if (operand_node->kind == CC_AST_TYPE_NAME) {
        if (!cc_sizeof_type_name(context, node->span, operand_node, &size)) {
            return cc_invalid_expr();
        }
    } else {
        size_t alignment;

        operand = cc_analyze_expression(context, operand_node);
        if (!operand.ok) {
            return cc_invalid_expr();
        }

        /* A member's type is spelled through a struct the backend refuses to
         * access, so folding its size would let the construct through. */
        if (cc_expression_uses_member(operand_node)) {
            cc_add_diagnostic(context, node->span, "sizeof of a struct or union type is not supported yet");
            return cc_invalid_expr();
        }

        /* A string literal is an array in C, but this front end carries it as
         * a char pointer with no length, so there is no size to fold here. */
        if (operand_node->kind == CC_AST_LITERAL
            && operand_node->text != NULL
            && strchr(operand_node->text, '"') != NULL) {
            cc_add_diagnostic(context, node->span, "sizeof of a string literal is not supported yet");
            return cc_invalid_expr();
        }

        if (operand.object_size.is_array) {
            if (operand.object_size.element_is_record) {
                cc_add_diagnostic(context, node->span, "sizeof of a struct or union type is not supported yet");
                return cc_invalid_expr();
            }
            if (!operand.object_size.bytes_known) {
                cc_add_diagnostic(context, node->span, "sizeof requires a complete object type");
                return cc_invalid_expr();
            }
            size = operand.object_size.bytes;
        } else {
            if (!cc_type_size_and_alignment(operand.type, &size, &alignment)) {
                cc_add_diagnostic(context, node->span, "sizeof requires a complete object type");
                return cc_invalid_expr();
            }
            if (operand.type->kind == CC_SEMA_TYPE_RECORD) {
                cc_add_diagnostic(context, node->span, "sizeof of a struct or union type is not supported yet");
                return cc_invalid_expr();
            }
        }
    }

    if (size > (size_t)LLONG_MAX) {
        cc_add_diagnostic(context, node->span, "sizeof value does not fit in a 64-bit signed constant");
        return cc_invalid_expr();
    }

    /* The parse tree is the working product of the front end, and code
     * generation reads this cache after a successful check, so the sizeof
     * never lowers to an operator the backend would have to run. */
    cc_ast_set_sizeof_value((CCAstNode *)node, size);
    return cc_make_expr(&cc_long_type, false);
}

static CCSemaExpr cc_analyze_unary_expression(CCSemaContext *context, const CCAstNode *node) {
    CCSemaExpr operand;
    const char *operator_text;

    if (node->child_count == 0) {
        return cc_invalid_expr();
    }

    operator_text = node->text;
    if (operator_text != NULL
        && (strcmp(operator_text, "kw_sizeof") == 0 || strcmp(operator_text, "kw__Alignof") == 0)) {
        return cc_analyze_sizeof_expression(context, node, operator_text);
    }

    operand = cc_analyze_expression(context, node->children[0]);
    if (!operand.ok) {
        return operand;
    }

    if (operator_text == NULL) {
        return operand;
    }

    if (strcmp(operator_text, "ampersand") == 0) {
        if (!operand.is_lvalue) {
            cc_add_diagnostic(context, node->span, "cannot take the address of a non-lvalue expression");
            return cc_invalid_expr();
        }
        return cc_make_expr(cc_new_pointer_type(context, operand.type), false);
    }

    if (strcmp(operator_text, "star") == 0) {
        CCSemaExpr result;

        if (!cc_type_is_pointer(operand.type)) {
            cc_add_diagnostic(context, node->span, "cannot dereference operand of type %s", cc_type_name(operand.type));
            return cc_invalid_expr();
        }
        result = cc_make_expr(operand.type->base, true);
        result.object_size = cc_subarray_object_size(&operand.object_size);
        return result;
    }

    if (strcmp(operator_text, "bang") == 0) {
        if (!cc_type_is_scalar(operand.type)) {
            cc_add_diagnostic(context, node->span, "logical negation requires a scalar operand");
        }
        return cc_make_expr(&cc_bool_type, false);
    }

    if (strcmp(operator_text, "tilde") == 0) {
        if (!cc_type_is_integer(operand.type)) {
            cc_add_diagnostic(context, node->span, "bitwise negation requires an integer operand");
            return cc_invalid_expr();
        }
        return cc_make_expr(operand.type, false);
    }

    if (strcmp(operator_text, "plus") == 0 || strcmp(operator_text, "minus") == 0) {
        if (!cc_type_is_numeric(operand.type)) {
            cc_add_diagnostic(context, node->span, "unary arithmetic requires a numeric operand");
            return cc_invalid_expr();
        }
        return cc_make_expr(operand.type, false);
    }

    if (strcmp(operator_text, "increment") == 0
        || strcmp(operator_text, "decrement") == 0
        || strcmp(operator_text, "post++") == 0
        || strcmp(operator_text, "post--") == 0) {
        if (!operand.is_lvalue || !cc_type_is_scalar(operand.type)) {
            cc_add_diagnostic(context, node->span, "increment and decrement require a scalar lvalue");
            return cc_invalid_expr();
        }
        return cc_make_expr(operand.type, false);
    }

    return cc_make_expr(operand.type, false);
}

static CCSemaExpr cc_analyze_call_expression(CCSemaContext *context, const CCAstNode *node) {
    CCSemaExpr callee;
    const CCSemaType *function_type;
    size_t argument_count;
    size_t index;

    if (node->child_count == 0) {
        return cc_invalid_expr();
    }

    callee = cc_analyze_expression(context, node->children[0]);
    if (!callee.ok) {
        return callee;
    }

    function_type = callee.type;
    if (function_type->kind == CC_SEMA_TYPE_POINTER && function_type->base != NULL && function_type->base->kind == CC_SEMA_TYPE_FUNCTION) {
        function_type = function_type->base;
    }

    if (function_type->kind != CC_SEMA_TYPE_FUNCTION) {
        cc_add_diagnostic(context, node->span, "called object is not a function");
        return cc_invalid_expr();
    }

    argument_count = 0;
    if (node->child_count > 1 && node->children[1]->kind == CC_AST_ARGUMENT_LIST) {
        const CCSemaType **argument_types;

        argument_count = node->children[1]->child_count;
        argument_types = cc_reallocate_or_die(NULL, argument_count * sizeof(*argument_types));
        for (index = 0; index < argument_count; index++) {
            CCSemaExpr argument;

            argument = cc_analyze_expression(context, node->children[1]->children[index]);
            argument_types[index] = argument.ok ? argument.type : NULL;
            if (index < function_type->parameter_count
                && argument.ok
                && !cc_types_assignable(function_type->parameters[index], argument.type)) {
                cc_add_diagnostic(
                    context,
                    node->children[1]->children[index]->span,
                    "argument %zu has incompatible type: expected %s, but got %s",
                    index + 1,
                    cc_type_name(function_type->parameters[index]),
                    cc_type_name(argument.type)
                );
            }
            /* The backend picks the register class from the parameter type
             * when it has one, and from the argument otherwise. */
            if (index < function_type->parameter_count) {
                argument_types[index] = function_type->parameters[index];
            }
        }

        {
            size_t integer_count;
            size_t float_count;

            cc_count_argument_registers(argument_types, argument_count, &integer_count, &float_count);
            if (integer_count > CC_MAX_INTEGER_ARGUMENTS) {
                cc_add_diagnostic(
                    context,
                    node->span,
                    "call to '%s' passes %zu integer arguments; the x86-64 backend passes at most %d in registers",
                    node->children[0]->text == NULL ? "<callee>" : node->children[0]->text,
                    integer_count,
                    CC_MAX_INTEGER_ARGUMENTS
                );
            } else if (float_count > CC_MAX_FLOAT_ARGUMENTS) {
                cc_add_diagnostic(
                    context,
                    node->span,
                    "call to '%s' passes %zu floating point arguments; the x86-64 backend passes at most %d in registers",
                    node->children[0]->text == NULL ? "<callee>" : node->children[0]->text,
                    float_count,
                    CC_MAX_FLOAT_ARGUMENTS
                );
            }
        }
        free((void *)argument_types);
    }

    if (!function_type->variadic && argument_count != function_type->parameter_count) {
        cc_add_diagnostic(
            context,
            node->span,
            "function call expected %zu argument%s but received %zu",
            function_type->parameter_count,
            function_type->parameter_count == 1 ? "" : "s",
            argument_count
        );
    } else if (function_type->variadic && argument_count < function_type->parameter_count) {
        cc_add_diagnostic(
            context,
            node->span,
            "function call expected at least %zu argument%s but received %zu",
            function_type->parameter_count,
            function_type->parameter_count == 1 ? "" : "s",
            argument_count
        );
    }

    return cc_make_expr(function_type->base, false);
}

static CCSemaExpr cc_analyze_binary_expression(CCSemaContext *context, const CCAstNode *node) {
    CCSemaExpr left;
    CCSemaExpr right;
    const char *operator_text;

    if (node->child_count < 2) {
        return cc_invalid_expr();
    }

    left = cc_analyze_expression(context, node->children[0]);
    right = cc_analyze_expression(context, node->children[1]);
    operator_text = node->text;

    if (!left.ok || !right.ok) {
        return cc_invalid_expr();
    }

    if (cc_is_assignment_operator(operator_text)) {
        if (!left.is_lvalue) {
            cc_add_diagnostic(context, node->children[0]->span, "left-hand side of assignment must be a modifiable lvalue");
            return cc_invalid_expr();
        }

        if (!cc_types_assignable(left.type, right.type)) {
            cc_add_diagnostic(
                context,
                node->children[1]->span,
                "cannot assign value of type %s to %s",
                cc_type_name(right.type),
                cc_type_name(left.type)
            );
            return cc_invalid_expr();
        }

        return cc_make_expr(left.type, false);
    }

    if (strcmp(operator_text, "&&") == 0 || strcmp(operator_text, "||") == 0) {
        if (!cc_type_is_scalar(left.type) || !cc_type_is_scalar(right.type)) {
            cc_add_diagnostic(context, node->span, "logical operators require scalar operands");
        }
        return cc_make_expr(&cc_bool_type, false);
    }

    if (cc_is_comparison_operator(operator_text)) {
        if (!cc_type_is_scalar(left.type) || !cc_type_is_scalar(right.type)) {
            cc_add_diagnostic(context, node->span, "comparison requires scalar operands");
        }
        return cc_make_expr(&cc_bool_type, false);
    }

    if (strcmp(operator_text, ",") == 0) {
        return cc_make_expr(right.type, false);
    }

    if (strcmp(operator_text, "+") == 0 || strcmp(operator_text, "-") == 0) {
        if (cc_type_is_pointer(left.type) && cc_type_is_integer(right.type)) {
            return cc_make_expr(left.type, false);
        }
        if (cc_type_is_integer(left.type) && cc_type_is_pointer(right.type) && strcmp(operator_text, "+") == 0) {
            return cc_make_expr(right.type, false);
        }
        if (cc_type_is_numeric(left.type) && cc_type_is_numeric(right.type)) {
            return cc_make_expr(cc_arithmetic_result_type(left.type, right.type), false);
        }

        cc_add_diagnostic(context, node->span, "operator '%s' requires numeric operands or pointer arithmetic", operator_text);
        return cc_invalid_expr();
    }

    if (cc_is_arithmetic_operator(operator_text) || cc_is_bitwise_operator(operator_text)) {
        if (!cc_type_is_numeric(left.type) || !cc_type_is_numeric(right.type)) {
            cc_add_diagnostic(context, node->span, "operator '%s' requires numeric operands", operator_text);
            return cc_invalid_expr();
        }

        if (cc_is_bitwise_operator(operator_text) && (!cc_type_is_integer(left.type) || !cc_type_is_integer(right.type))) {
            cc_add_diagnostic(context, node->span, "operator '%s' requires integer operands", operator_text);
            return cc_invalid_expr();
        }

        return cc_make_expr(cc_arithmetic_result_type(left.type, right.type), false);
    }

    return cc_make_expr(cc_arithmetic_result_type(left.type, right.type), false);
}

static CCSemaExpr cc_analyze_expression(CCSemaContext *context, const CCAstNode *node) {
    const CCSemaType *cast_type;

    if (node == NULL) {
        return cc_invalid_expr();
    }

    switch (node->kind) {
        case CC_AST_IDENTIFIER:
            return cc_analyze_identifier(context, node);
        case CC_AST_LITERAL:
            return cc_make_expr(cc_literal_type(context, node->text), false);
        case CC_AST_UNARY_EXPRESSION:
            return cc_analyze_unary_expression(context, node);
        case CC_AST_BINARY_EXPRESSION:
            return cc_analyze_binary_expression(context, node);
        case CC_AST_CONDITIONAL_EXPRESSION: {
            CCSemaExpr condition;
            CCSemaExpr then_expr;
            CCSemaExpr else_expr;

            if (node->child_count < 3) {
                return cc_invalid_expr();
            }

            condition = cc_analyze_expression(context, node->children[0]);
            then_expr = cc_analyze_expression(context, node->children[1]);
            else_expr = cc_analyze_expression(context, node->children[2]);

            if (!cc_type_is_scalar(condition.type)) {
                cc_add_diagnostic(context, node->children[0]->span, "conditional test must be a scalar expression");
            }

            if (cc_type_is_numeric(then_expr.type) && cc_type_is_numeric(else_expr.type)) {
                return cc_make_expr(cc_arithmetic_result_type(then_expr.type, else_expr.type), false);
            }
            if (cc_types_assignable(then_expr.type, else_expr.type)) {
                return cc_make_expr(then_expr.type, false);
            }
            if (cc_types_assignable(else_expr.type, then_expr.type)) {
                return cc_make_expr(else_expr.type, false);
            }

            cc_add_diagnostic(context, node->span, "conditional expression branches have incompatible types");
            return cc_invalid_expr();
        }
        case CC_AST_CALL_EXPRESSION:
            return cc_analyze_call_expression(context, node);
        case CC_AST_SUBSCRIPT_EXPRESSION: {
            CCSemaExpr base;
            CCSemaExpr index;
            CCSemaExpr result;

            if (node->child_count < 2) {
                return cc_invalid_expr();
            }

            base = cc_analyze_expression(context, node->children[0]);
            index = cc_analyze_expression(context, node->children[1]);
            if (!cc_type_is_pointer(base.type) || !cc_type_is_integer(index.type)) {
                cc_add_diagnostic(context, node->span, "subscript expression requires a pointer base and integer index");
                return cc_invalid_expr();
            }

            result = cc_make_expr(base.type->base, true);
            result.object_size = cc_subarray_object_size(&base.object_size);
            return result;
        }
        case CC_AST_MEMBER_EXPRESSION:
            if (node->child_count < 2) {
                return cc_invalid_expr();
            }
            {
                CCSemaExpr base;
                const CCSemaType *record_type;
                const CCAstNode *member_name_node;
                const CCSemaRecordField *field;
                bool result_is_lvalue;
                bool use_arrow;

                base = cc_analyze_expression(context, node->children[0]);
                if (!base.ok) {
                    return cc_invalid_expr();
                }

                use_arrow = node->text != NULL && strcmp(node->text, "->") == 0;
                if (use_arrow) {
                    if (!cc_type_is_pointer(base.type)
                        || base.type->base == NULL
                        || base.type->base->kind != CC_SEMA_TYPE_RECORD) {
                        cc_add_diagnostic(context, node->span, "operator '->' requires a pointer to struct or union");
                        return cc_invalid_expr();
                    }
                    record_type = base.type->base;
                    result_is_lvalue = true;
                } else {
                    if (base.type == NULL || base.type->kind != CC_SEMA_TYPE_RECORD) {
                        cc_add_diagnostic(context, node->span, "operator '.' requires a struct or union operand");
                        return cc_invalid_expr();
                    }
                    record_type = base.type;
                    result_is_lvalue = base.is_lvalue;
                }

                if (!record_type->complete) {
                    cc_add_diagnostic(context, node->span, "member access into incomplete %s type", cc_type_name(record_type));
                    return cc_invalid_expr();
                }

                member_name_node = node->children[1];
                field = cc_find_record_field(record_type, member_name_node->text);
                if (field == NULL) {
                    cc_add_diagnostic(
                        context,
                        member_name_node->span,
                        "%s has no member named '%s'",
                        cc_type_name(record_type),
                        member_name_node->text == NULL ? "<unnamed>" : member_name_node->text
                    );
                    return cc_invalid_expr();
                }

                return cc_make_expr(field->type, result_is_lvalue);
            }
        case CC_AST_CAST_EXPRESSION:
            if (node->child_count < 2) {
                return cc_invalid_expr();
            }

            cast_type = cc_type_from_parameter(context, node->children[0]);
            {
                CCSemaExpr value;

                value = cc_analyze_expression(context, node->children[1]);
                if (!value.ok) {
                    return cc_invalid_expr();
                }

                if (!cc_types_castable(cast_type, value.type)) {
                    cc_add_diagnostic(
                        context,
                        node->span,
                        "invalid cast from %s to %s",
                        cc_type_name(value.type),
                        cc_type_name(cast_type)
                    );
                    return cc_invalid_expr();
                }
            }
            return cc_make_expr(cast_type, false);
        case CC_AST_ARGUMENT_LIST:
            return cc_invalid_expr();
        default:
            return cc_invalid_expr();
    }
}

static void cc_visit_declaration(CCSemaContext *context, const CCAstNode *declaration, bool file_scope);
static bool cc_visit_statement(CCSemaContext *context, const CCAstNode *statement);
static bool cc_visit_compound_statement_with_scope(CCSemaContext *context, const CCAstNode *statement, bool push_scope);

static void cc_register_parameter_symbols(CCSemaContext *context, const CCAstNode *parameter_list) {
    size_t index;

    if (parameter_list == NULL) {
        return;
    }

    for (index = 0; index < parameter_list->child_count; index++) {
        const CCAstNode *parameter;
        const CCAstNode *declarator;
        const CCSemaType *type;
        bool was_added;

        parameter = parameter_list->children[index];
        if (parameter->kind != CC_AST_PARAMETER || parameter->text != NULL) {
            continue;
        }

        declarator = cc_ast_find_child(parameter, CC_AST_DECLARATOR);

        if (declarator == NULL || declarator->text == NULL || declarator->text[0] == '\0') {
            continue;
        }

        type = cc_type_from_parameter(context, parameter);
        cc_add_symbol_to_current_scope(
            context,
            declarator->text,
            CC_SYMBOL_OBJECT,
            type,
            declarator->span,
            true,
            &was_added
        );
    }
}

static bool cc_visit_compound_statement_with_scope(CCSemaContext *context, const CCAstNode *statement, bool push_scope) {
    size_t index;
    bool returns;

    if (push_scope) {
        cc_push_scope(context);
    }
    returns = false;

    for (index = 0; index < statement->child_count; index++) {
        const CCAstNode *child;
        bool child_returns;

        child = statement->children[index];
        child_returns = cc_visit_statement(context, child);
        if (index + 1 == statement->child_count) {
            returns = child_returns;
        }
    }

    if (push_scope) {
        cc_pop_scope(context);
    }
    return returns;
}

static bool cc_visit_statement(CCSemaContext *context, const CCAstNode *statement) {
    if (statement == NULL) {
        return false;
    }

    switch (statement->kind) {
        case CC_AST_COMPOUND_STATEMENT:
            return cc_visit_compound_statement_with_scope(context, statement, true);
        case CC_AST_DECLARATION:
            cc_visit_declaration(context, statement, false);
            return false;
        case CC_AST_IF_STATEMENT: {
            bool then_returns;
            bool else_returns;

            if (statement->child_count > 0) {
                CCSemaExpr condition;

                condition = cc_analyze_expression(context, statement->children[0]);
                if (!cc_type_is_scalar(condition.type)) {
                    cc_add_diagnostic(context, statement->children[0]->span, "if condition must be scalar");
                }
            }

            then_returns = statement->child_count > 1 ? cc_visit_statement(context, statement->children[1]) : false;
            else_returns = statement->child_count > 2 ? cc_visit_statement(context, statement->children[2]) : false;
            return statement->child_count > 2 && then_returns && else_returns;
        }
        case CC_AST_FOR_STATEMENT: {
            size_t index;

            cc_push_scope(context);
            context->break_depth++;
            context->loop_depth++;
            for (index = 0; index < statement->child_count; index++) {
                const CCAstNode *child;

                child = statement->children[index];
                if (index + 1 == statement->child_count) {
                    (void)cc_visit_statement(context, child);
                } else if (child->kind == CC_AST_DECLARATION) {
                    cc_visit_declaration(context, child, false);
                } else if (child->kind != CC_AST_EMPTY_STATEMENT) {
                    (void)cc_analyze_expression(context, child->kind == CC_AST_EXPRESSION_STATEMENT && child->child_count > 0
                        ? child->children[0]
                        : child);
                }
            }
            context->loop_depth--;
            context->break_depth--;
            cc_pop_scope(context);
            return false;
        }
        case CC_AST_WHILE_STATEMENT:
            if (statement->child_count > 0) {
                CCSemaExpr condition;

                condition = cc_analyze_expression(context, statement->children[0]);
                if (!cc_type_is_scalar(condition.type)) {
                    cc_add_diagnostic(context, statement->children[0]->span, "while condition must be scalar");
                }
            }
            context->break_depth++;
            context->loop_depth++;
            if (statement->child_count > 1) {
                (void)cc_visit_statement(context, statement->children[1]);
            }
            context->loop_depth--;
            context->break_depth--;
            return false;
        case CC_AST_DO_WHILE_STATEMENT:
            context->break_depth++;
            context->loop_depth++;
            if (statement->child_count > 0) {
                (void)cc_visit_statement(context, statement->children[0]);
            }
            if (statement->child_count > 1) {
                CCSemaExpr condition;

                condition = cc_analyze_expression(context, statement->children[1]);
                if (!cc_type_is_scalar(condition.type)) {
                    cc_add_diagnostic(context, statement->children[1]->span, "do-while condition must be scalar");
                }
            }
            context->loop_depth--;
            context->break_depth--;
            return false;
        case CC_AST_SWITCH_STATEMENT:
            if (statement->child_count > 0) {
                CCSemaExpr condition;

                condition = cc_analyze_expression(context, statement->children[0]);
                if (!cc_type_is_integer(condition.type)) {
                    cc_add_diagnostic(context, statement->children[0]->span, "switch condition must have integer type");
                }
            }
            context->break_depth++;
            context->switch_depth++;
            cc_push_switch_record(context);
            if (statement->child_count > 1) {
                (void)cc_visit_statement(context, statement->children[1]);
            }
            cc_pop_switch_record(context);
            context->switch_depth--;
            context->break_depth--;
            return false;
        case CC_AST_CASE_STATEMENT:
            if (context->switch_depth == 0) {
                cc_add_diagnostic(context, statement->span, "'case' is only valid inside a switch");
            }
            if (statement->child_count > 0) {
                CCConstValue folded;
                CCSemaExpr value_expr;

                value_expr = cc_analyze_expression(context, statement->children[0]);
                if (!cc_type_is_integer(value_expr.type)) {
                    cc_add_diagnostic(context, statement->children[0]->span, "case label must have integer type");
                }
                folded = cc_eval_const_integer_expr(statement->children[0]);
                if (!folded.ok) {
                    cc_add_diagnostic(context, statement->children[0]->span, "case label must be an integer constant expression");
                } else {
                    cc_record_switch_case(context, folded.value, statement->children[0]->span);
                }
            }
            if (statement->child_count > 1) {
                return cc_visit_statement(context, statement->children[1]);
            }
            return false;
        case CC_AST_DEFAULT_STATEMENT:
            if (context->switch_depth == 0) {
                cc_add_diagnostic(context, statement->span, "'default' is only valid inside a switch");
            } else {
                cc_record_switch_default(context, statement->span);
            }
            if (statement->child_count > 0) {
                return cc_visit_statement(context, statement->children[0]);
            }
            return false;
        case CC_AST_GOTO_STATEMENT:
            cc_add_goto_reference(context, statement->text, statement->span);
            return false;
        case CC_AST_LABEL_STATEMENT:
            cc_add_defined_label(context, statement->text, statement->span);
            if (statement->child_count > 0) {
                return cc_visit_statement(context, statement->children[0]);
            }
            return false;
        case CC_AST_RETURN_STATEMENT:
            if (statement->child_count == 0) {
                if (context->current_return_type != &cc_void_type) {
                    cc_add_diagnostic(
                        context,
                        statement->span,
                        "non-void function '%s' must return a value",
                        context->current_function_name == NULL ? "<anonymous>" : context->current_function_name
                    );
                }
            } else {
                CCSemaExpr value;

                value = cc_analyze_expression(context, statement->children[0]);
                if (context->current_return_type == &cc_void_type) {
                    cc_add_diagnostic(context, statement->children[0]->span, "void function should not return a value");
                } else if (!cc_types_assignable(context->current_return_type, value.type)) {
                    cc_add_diagnostic(
                        context,
                        statement->children[0]->span,
                        "return value type mismatch: expected %s, but got %s",
                        cc_type_name(value.type),
                        cc_type_name(context->current_return_type)
                    );
                }
            }
            return true;
        case CC_AST_BREAK_STATEMENT:
            if (context->break_depth == 0) {
                cc_add_diagnostic(context, statement->span, "'break' is only valid inside a loop or switch");
            }
            return false;
        case CC_AST_CONTINUE_STATEMENT:
            if (context->loop_depth == 0) {
                cc_add_diagnostic(context, statement->span, "'continue' is only valid inside a loop");
            }
            return false;
        case CC_AST_EXPRESSION_STATEMENT:
            if (statement->child_count > 0) {
                (void)cc_analyze_expression(context, statement->children[0]);
            }
            return false;
        case CC_AST_EMPTY_STATEMENT:
            return false;
        default:
            if (statement->kind >= CC_AST_IDENTIFIER && statement->kind <= CC_AST_ARGUMENT_LIST) {
                (void)cc_analyze_expression(context, statement);
            }
            return false;
    }
}

static void cc_visit_declaration(CCSemaContext *context, const CCAstNode *declaration, bool file_scope) {
    const CCAstNode *specifiers;
    const CCSemaType *base_type;
    bool is_typedef;
    size_t index;

    specifiers = cc_declaration_specifiers(declaration);
    base_type = cc_type_from_specifiers(context, specifiers);
    is_typedef = cc_ast_specifiers_contain_text(specifiers, "typedef");

    for (index = 1; index < declaration->child_count; index++) {
        const CCAstNode *init_declarator;
        const CCAstNode *declarator;
        const CCAstNode *initializer;
        const CCSemaType *declared_type;
        CCSemaObjectSize object_size;
        CCSymbol *symbol;
        const char *name;
        CCSymbolKind symbol_kind;
        bool was_added;

        init_declarator = declaration->children[index];
        if (init_declarator->kind != CC_AST_INIT_DECLARATOR) {
            continue;
        }

        declarator = cc_init_declarator_declarator(init_declarator);
        initializer = cc_init_declarator_initializer(init_declarator);
        if (declarator == NULL) {
            continue;
        }

        declared_type = cc_apply_declarator_type(context, declarator, base_type);
        object_size = cc_object_size(base_type, declarator);
        name = declarator->text;

        if (is_typedef) {
            if (name != NULL) {
                cc_add_symbol_to_current_scope(
                    context,
                    name,
                    CC_SYMBOL_TYPEDEF,
                    declared_type,
                    declarator->span,
                    true,
                    &was_added
                );
                if (was_added) {
                    context->typedef_count++;
                }
            }
            continue;
        }

        symbol_kind = file_scope && declared_type->kind == CC_SEMA_TYPE_FUNCTION
            ? CC_SYMBOL_FUNCTION
            : CC_SYMBOL_OBJECT;

        if (symbol_kind == CC_SYMBOL_OBJECT && !cc_type_is_complete_object(declared_type)) {
            cc_add_diagnostic(
                context,
                declarator->span,
                "variable '%s' has incomplete type %s",
                name == NULL ? "<unnamed>" : name,
                cc_type_name(declared_type)
            );
        }

        symbol = cc_add_symbol_to_current_scope(
            context,
            name,
            symbol_kind,
            declared_type,
            declarator->span,
            initializer != NULL,
            &was_added
        );

        /* A repeat declaration may merge into an earlier symbol. An array
         * whose byte count is known upgrades an earlier incomplete one, and a
         * later incomplete repeat never erases a known count. */
        if (symbol != NULL && object_size.is_array
            && (!symbol->object_size.is_array
                || object_size.bytes_known
                || !symbol->object_size.bytes_known)) {
            symbol->object_size = object_size;
        }

        if (was_added && file_scope && symbol_kind == CC_SYMBOL_OBJECT) {
            context->global_count++;
        }
        if (was_added && file_scope && symbol_kind == CC_SYMBOL_FUNCTION) {
            context->function_count++;
        }

        if (initializer != NULL) {
            CCSemaExpr expr;

            if (symbol_kind == CC_SYMBOL_FUNCTION) {
                cc_add_diagnostic(context, initializer->span, "function declarations cannot have initializers");
                continue;
            }

            expr = cc_analyze_expression(context, initializer);
            if (!cc_types_assignable(declared_type, expr.type)) {
                cc_add_diagnostic(
                    context,
                    initializer->span,
                    "initializer for '%s': expected %s, but got %s",
                    name == NULL ? "<unnamed>" : name,
                    cc_type_name(expr.type),
                    cc_type_name(declared_type)
                );
            }
        }
    }
}

static void cc_visit_function_definition(CCSemaContext *context, const CCAstNode *function) {
    const CCAstNode *specifiers;
    const CCAstNode *declarator;
    const CCAstNode *body;
    const CCAstNode *parameter_list;
    const CCSemaType *function_type;
    const CCSemaType *saved_return_type;
    const char *saved_function_name;
    bool body_returns;
    bool was_added;

    if (function->child_count < 3) {
        return;
    }

    specifiers = function->children[0];
    declarator = function->children[1];
    body = function->children[2];
    function_type = cc_apply_declarator_type(context, declarator, cc_type_from_specifiers(context, specifiers));
    if (function_type->kind != CC_SEMA_TYPE_FUNCTION) {
        cc_add_diagnostic(context, function->span, "function definition for '%s' has a non-function declarator", function->text);
        return;
    }

    {
        size_t integer_count;
        size_t float_count;

        cc_count_argument_registers(
            function_type->parameters,
            function_type->parameter_count,
            &integer_count,
            &float_count
        );
        if (integer_count > CC_MAX_INTEGER_ARGUMENTS) {
            cc_add_diagnostic(
                context,
                declarator != NULL ? declarator->span : function->span,
                "function '%s' has %zu integer parameters; the x86-64 backend passes at most %d in registers",
                function->text == NULL ? "<anonymous>" : function->text,
                integer_count,
                CC_MAX_INTEGER_ARGUMENTS
            );
        } else if (float_count > CC_MAX_FLOAT_ARGUMENTS) {
            cc_add_diagnostic(
                context,
                declarator != NULL ? declarator->span : function->span,
                "function '%s' has %zu floating point parameters; the x86-64 backend passes at most %d in registers",
                function->text == NULL ? "<anonymous>" : function->text,
                float_count,
                CC_MAX_FLOAT_ARGUMENTS
            );
        }
    }

    cc_add_symbol_to_current_scope(
        context,
        function->text,
        CC_SYMBOL_FUNCTION,
        function_type,
        function->span,
        true,
        &was_added
    );
    if (was_added) {
        context->function_count++;
    }

    saved_return_type = context->current_return_type;
    saved_function_name = context->current_function_name;
    context->current_return_type = function_type->base;
    context->current_function_name = function->text;
    cc_clear_defined_labels(context);
    cc_clear_label_records(&context->goto_references, &context->goto_reference_count, &context->goto_reference_capacity);
    cc_clear_switch_records(context);

    cc_push_scope(context);
    parameter_list = cc_find_parameter_list(declarator);
    cc_register_parameter_symbols(context, parameter_list);
    body_returns = body != NULL && body->kind == CC_AST_COMPOUND_STATEMENT
        ? cc_visit_compound_statement_with_scope(context, body, false)
        : cc_visit_statement(context, body);

    for (size_t goto_index = 0; goto_index < context->goto_reference_count; goto_index++) {
        size_t position;

        position = cc_string_index_find(&context->defined_label_index, context->goto_references[goto_index].name);
        if (position == CC_STRING_INDEX_NONE) {
            cc_add_diagnostic(
                context,
                context->goto_references[goto_index].span,
                "goto references undefined label '%s'",
                context->goto_references[goto_index].name
            );
        }
    }

    cc_pop_scope(context);

    if (context->current_return_type != &cc_void_type && !body_returns) {
        cc_add_diagnostic(
            context,
            function->span,
            "non-void function '%s' may exit without returning a value",
            function->text == NULL ? "<anonymous>" : function->text
        );
    }

    cc_clear_defined_labels(context);
    cc_clear_label_records(&context->goto_references, &context->goto_reference_count, &context->goto_reference_capacity);
    cc_clear_switch_records(context);
    context->current_return_type = saved_return_type;
    context->current_function_name = saved_function_name;
}

void cc_sema_check_translation_unit(const CCParseResult *parse_result, CCSemaResult *result) {
    CCSemaContext context;
    size_t index;

    memset(&context, 0, sizeof(context));
    memset(result, 0, sizeof(*result));
    context.parse_result = parse_result;
    context.current_return_type = &cc_void_type;
    cc_push_scope(&context);

    if (parse_result->translation_unit != NULL) {
        for (index = 0; index < parse_result->translation_unit->child_count; index++) {
            const CCAstNode *child;

            child = parse_result->translation_unit->children[index];
            switch (child->kind) {
                case CC_AST_PREPROCESSOR_LINE:
                    break;
                case CC_AST_DECLARATION:
                    cc_visit_declaration(&context, child, true);
                    break;
                case CC_AST_FUNCTION_DEFINITION:
                    cc_visit_function_definition(&context, child);
                    break;
                default:
                    break;
            }
        }
    }

    while (context.scope_count > 0) {
        cc_pop_scope(&context);
    }
    free(context.scopes);
    cc_clear_defined_labels(&context);
    cc_clear_label_records(&context.goto_references, &context.goto_reference_count, &context.goto_reference_capacity);
    cc_clear_switch_records(&context);
    cc_pointer_index_free(&context.pointer_index);
    cc_signature_index_free(&context.signature_index);

    for (index = 0; index < context.owned_type_count; index++) {
        size_t field_index;

        for (field_index = 0; field_index < context.owned_types[index]->field_count; field_index++) {
            free(context.owned_types[index]->fields[field_index].name);
        }
        cc_string_index_free(&context.owned_types[index]->field_index);
        free(context.owned_types[index]->fields);
        free((void *)context.owned_types[index]->parameters);
        free(context.owned_types[index]->tag_name);
        free(context.owned_types[index]);
    }
    free(context.owned_types);

    result->diagnostics = context.diagnostics;
    result->function_count = context.function_count;
    result->global_count = context.global_count;
    result->typedef_count = context.typedef_count;
}

void cc_sema_result_free(CCSemaResult *result) {
    cc_diagnostic_buffer_free(&result->diagnostics);
    result->function_count = 0;
    result->global_count = 0;
    result->typedef_count = 0;
}

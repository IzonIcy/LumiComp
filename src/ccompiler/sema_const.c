#include "ccompiler/sema.h"
#include "ccompiler/util.h"

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Splits a literal's spelling into a magnitude and a signedness. A `u` suffix
 * and a magnitude too large for long long both make the literal unsigned, which
 * is what decides how a folded division, shift, or comparison behaves. */
static bool cc_parse_integer_literal(const char *text, long long *value, bool *is_unsigned) {
    char *copy;
    char *end;
    size_t length;
    size_t index;
    bool unsigned_suffix;
    unsigned long long parsed;

    if (text == NULL || text[0] == '\0') {
        return false;
    }

    length = strlen(text);
    unsigned_suffix = false;
    while (length > 0) {
        char suffix;

        suffix = text[length - 1];
        if (suffix == 'u' || suffix == 'U') {
            unsigned_suffix = true;
            length--;
            continue;
        }
        if (suffix == 'l' || suffix == 'L') {
            length--;
            continue;
        }
        break;
    }

    copy = cc_reallocate_or_die(NULL, length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';

    if (length > 2 && copy[0] == '0' && (copy[1] == 'b' || copy[1] == 'B')) {
        parsed = 0;
        for (index = 2; index < length; index++) {
            if (copy[index] != '0' && copy[index] != '1') {
                free(copy);
                return false;
            }
            /* Accumulate unsigned: shifting a signed value up into the sign bit
             * is undefined, and a 64-bit literal does exactly that. A bit past
             * the 64th would be dropped, so a literal no integer type can hold
             * is refused instead of wrapping. */
            if (parsed > (ULLONG_MAX >> 1)) {
                free(copy);
                return false;
            }
            parsed = (parsed << 1) | (unsigned long long)(copy[index] - '0');
        }
    } else {
        /* strtoull reports a value wider than 64 bits as ERANGE and returns
         * ULLONG_MAX, so the range error is what has to be refused. Accepting
         * it folds one past ULLONG_MAX onto ULLONG_MAX itself. */
        errno = 0;
        parsed = strtoull(copy, &end, 0);
        if (errno == ERANGE || end == NULL || *end != '\0') {
            free(copy);
            return false;
        }
    }

    free(copy);

    *value = (long long)parsed;
    *is_unsigned = unsigned_suffix || parsed > (unsigned long long)LLONG_MAX;
    return true;
}

static bool cc_parse_char_literal(const char *text, long long *value) {
    const char *quote;
    unsigned char ch;

    if (text == NULL) {
        return false;
    }

    quote = strchr(text, '\'');
    if (quote == NULL || quote[1] == '\0') {
        return false;
    }

    quote++;
    if (*quote == '\\') {
        quote++;
        if (*quote == '0') {
            *value = 0;
            return true;
        }
        if (*quote == 'n') {
            *value = '\n';
            return true;
        }
        if (*quote == 'r') {
            *value = '\r';
            return true;
        }
        if (*quote == 't') {
            *value = '\t';
            return true;
        }
        if (*quote == '\\') {
            *value = '\\';
            return true;
        }
        if (*quote == '\'') {
            *value = '\'';
            return true;
        }
        if (*quote == '"') {
            *value = '"';
            return true;
        }
        if (*quote == 'x') {
            char *end;

            *value = strtoll(quote + 1, &end, 16);
            return end != quote + 1;
        }
        if (*quote >= '0' && *quote <= '7') {
            char buffer[8];
            size_t index;

            index = 0;
            while (index < sizeof(buffer) - 1 && quote[index] >= '0' && quote[index] <= '7') {
                buffer[index] = quote[index];
                index++;
            }
            buffer[index] = '\0';
            *value = strtoll(buffer, NULL, 8);
            return true;
        }
        *value = (unsigned char)*quote;
        return true;
    }

    ch = (unsigned char)*quote;
    *value = ch;
    return true;
}

static CCConstValue cc_invalid_const_value(void) {
    CCConstValue value;

    value.ok = false;
    value.is_unsigned = false;
    value.value = 0;
    return value;
}

static CCConstValue cc_make_const_value(long long value, bool is_unsigned) {
    CCConstValue result;

    result.ok = true;
    result.is_unsigned = is_unsigned;
    result.value = value;
    return result;
}

/* Checked-arithmetic helpers for constant folding. Written with unsigned
 * arithmetic so the compiler has no license to trap on overflow. */

static bool cc_add_overflows(long long a, long long b) {
    return (b > 0) ? (a > LLONG_MAX - b) : (a < LLONG_MIN - b);
}

static bool cc_sub_overflows(long long a, long long b) {
    return (b < 0) ? (a > LLONG_MAX + b) : (a < LLONG_MIN + b);
}

static bool cc_mul_overflows(long long a, long long b) {
    if (a == 0 || b == 0) {
        return false;
    }
    if (a == -1) {
        return b == LLONG_MIN;
    }
    if (b == -1) {
        return a == LLONG_MIN;
    }
    return (a > LLONG_MAX / b) || (a < LLONG_MIN / b)
           || ((a % b != 0) && (a / b < 0));
}

static bool cc_pos_overflow_shift_left(long long value, long long shift) {
    return value > (LLONG_MAX >> shift);
}

static bool cc_neg_overflow_shift_left(long long value, long long shift) {
    return value < (LLONG_MIN >> shift);
}

/* Narrowing a folded value to the width a cast names, then extending it back to
 * the 64-bit fold, is what the backend's cvttsd2siq plus movsbq/movzbq pair
 * does at run time. Widths here are whole bytes: 1, 2, 4, or 8. */
static long long cc_truncate_to_width(long long value, size_t width, bool is_unsigned) {
    unsigned long long mask;
    unsigned long long bits;

    if (width >= sizeof(long long)) {
        return value;
    }

    mask = (1ULL << (width * 8)) - 1;
    bits = (unsigned long long)value & mask;
    if (!is_unsigned && (bits & (1ULL << (width * 8 - 1))) != 0) {
        bits |= ~mask;
    }

    return (long long)bits;
}

static bool cc_specifiers_name(const CCAstNode *specifiers, const char *text) {
    return cc_ast_specifiers_contain_text(specifiers, text);
}

/* The width, signedness, and _Bool-ness a cast's type name imposes. False when
 * folding cannot represent the name: a pointer, an array, a floating type, or a
 * typedef whose declaration is not visible here. */
static bool cc_integer_cast_shape(const CCAstNode *type_name, size_t *width, bool *is_unsigned, bool *is_bool) {
    const CCAstNode *specifiers;
    size_t index;
    bool saw_base;

    *width = 4;
    *is_unsigned = false;
    *is_bool = false;

    specifiers = NULL;
    for (index = 0; type_name != NULL && index < type_name->child_count; index++) {
        const CCAstNode *child;

        child = type_name->children[index];
        if (child->kind == CC_AST_DECLARATION_SPECIFIERS) {
            specifiers = child;
        } else if (child->kind != CC_AST_DECLARATOR) {
            return false;
        } else {
            return false;
        }
    }
    if (specifiers == NULL) {
        return false;
    }

    if (cc_specifiers_name(specifiers, "_Bool") || cc_specifiers_name(specifiers, "bool")) {
        *width = 1;
        *is_unsigned = true;
        *is_bool = true;
        return true;
    }
    if (cc_specifiers_name(specifiers, "void")
        || cc_specifiers_name(specifiers, "float")
        || cc_specifiers_name(specifiers, "double")) {
        return false;
    }
    if (cc_specifiers_name(specifiers, "unsigned")) {
        *is_unsigned = true;
    }

    saw_base = true;
    if (cc_specifiers_name(specifiers, "char")) {
        *width = 1;
    } else if (cc_specifiers_name(specifiers, "short")) {
        *width = 2;
    } else if (cc_specifiers_name(specifiers, "int")) {
        *width = 4;
    } else if (cc_specifiers_name(specifiers, "long")) {
        *width = 8;
    } else {
        saw_base = false;
    }

    if (!saw_base) {
        for (index = 0; index < specifiers->child_count; index++) {
            const char *text;

            text = specifiers->children[index]->text;
            if (text == NULL
                || (strcmp(text, "const") != 0
                    && strcmp(text, "volatile") != 0
                    && strcmp(text, "signed") != 0
                    && strcmp(text, "unsigned") != 0)) {
                return false;
            }
        }
    }

    return true;
}

static CCConstValue cc_try_fold_binary_constant(const CCAstNode *node) {
    CCConstValue left;
    CCConstValue right;
    bool is_unsigned;

    if (node->child_count < 2) {
        return cc_invalid_const_value();
    }

    left = cc_eval_const_integer_expr(node->children[0]);
    right = cc_eval_const_integer_expr(node->children[1]);
    if (!left.ok || !right.ok || node->text == NULL) {
        return cc_invalid_const_value();
    }

    /* The model is one 64-bit integer width, so the usual arithmetic
     * conversions collapse to "unsigned if either operand is unsigned". */
    is_unsigned = left.is_unsigned || right.is_unsigned;

    /* Signed overflow, division corner cases, and shift exponents are
     * undefined behavior in C, so folding bails out instead of tripping UBSan
     * (or wrapping silently in release builds). Unsigned results wrap by
     * definition and need none of that. */
    if (strcmp(node->text, "+") == 0) {
        if (!is_unsigned && cc_add_overflows(left.value, right.value)) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value(
            (long long)((unsigned long long)left.value + (unsigned long long)right.value),
            is_unsigned
        );
    }
    if (strcmp(node->text, "-") == 0) {
        if (!is_unsigned && cc_sub_overflows(left.value, right.value)) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value(
            (long long)((unsigned long long)left.value - (unsigned long long)right.value),
            is_unsigned
        );
    }
    if (strcmp(node->text, "*") == 0) {
        if (!is_unsigned && cc_mul_overflows(left.value, right.value)) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value(
            (long long)((unsigned long long)left.value * (unsigned long long)right.value),
            is_unsigned
        );
    }
    if (strcmp(node->text, "/") == 0 && right.value != 0) {
        if (is_unsigned) {
            return cc_make_const_value((long long)((unsigned long long)left.value / (unsigned long long)right.value), true);
        }
        if (left.value == LLONG_MIN && right.value == -1) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value(left.value / right.value, false);
    }
    if (strcmp(node->text, "%") == 0 && right.value != 0) {
        if (is_unsigned) {
            return cc_make_const_value((long long)((unsigned long long)left.value % (unsigned long long)right.value), true);
        }
        if (left.value == LLONG_MIN && right.value == -1) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value(left.value % right.value, false);
    }
    if (strcmp(node->text, "<<") == 0) {
        if (right.value < 0 || right.value >= 64) {
            return cc_invalid_const_value();
        }
        if (left.is_unsigned) {
            return cc_make_const_value(
                (long long)((unsigned long long)left.value << right.value),
                true
            );
        }
        if (left.value < 0
            ? cc_neg_overflow_shift_left(left.value, right.value)
            : cc_pos_overflow_shift_left(left.value, right.value)) {
            return cc_invalid_const_value();
        }
        return cc_make_const_value((long long)((unsigned long long)left.value << right.value), is_unsigned);
    }
    if (strcmp(node->text, ">>") == 0) {
        if (right.value < 0 || right.value >= 64) {
            return cc_invalid_const_value();
        }
        if (left.is_unsigned) {
            return cc_make_const_value(
                (long long)((unsigned long long)left.value >> right.value),
                true
            );
        }
        return cc_make_const_value(left.value >> right.value, is_unsigned);
    }
    if (strcmp(node->text, "&") == 0) {
        return cc_make_const_value(left.value & right.value, is_unsigned);
    }
    if (strcmp(node->text, "|") == 0) {
        return cc_make_const_value(left.value | right.value, is_unsigned);
    }
    if (strcmp(node->text, "^") == 0) {
        return cc_make_const_value(left.value ^ right.value, is_unsigned);
    }
    if (strcmp(node->text, "&&") == 0) {
        return cc_make_const_value((left.value != 0) && (right.value != 0), false);
    }
    if (strcmp(node->text, "||") == 0) {
        return cc_make_const_value((left.value != 0) || (right.value != 0), false);
    }
    if (strcmp(node->text, "==") == 0) {
        return cc_make_const_value(left.value == right.value, false);
    }
    if (strcmp(node->text, "!=") == 0) {
        return cc_make_const_value(left.value != right.value, false);
    }
    if (is_unsigned
        && (strcmp(node->text, "<") == 0 || strcmp(node->text, "<=") == 0
            || strcmp(node->text, ">") == 0 || strcmp(node->text, ">=") == 0)) {
        unsigned long long a;
        unsigned long long b;

        a = (unsigned long long)left.value;
        b = (unsigned long long)right.value;
        if (strcmp(node->text, "<") == 0) {
            return cc_make_const_value(a < b, false);
        }
        if (strcmp(node->text, "<=") == 0) {
            return cc_make_const_value(a <= b, false);
        }
        if (strcmp(node->text, ">") == 0) {
            return cc_make_const_value(a > b, false);
        }
        return cc_make_const_value(a >= b, false);
    }
    if (strcmp(node->text, "<") == 0) {
        return cc_make_const_value(left.value < right.value, false);
    }
    if (strcmp(node->text, "<=") == 0) {
        return cc_make_const_value(left.value <= right.value, false);
    }
    if (strcmp(node->text, ">") == 0) {
        return cc_make_const_value(left.value > right.value, false);
    }
    if (strcmp(node->text, ">=") == 0) {
        return cc_make_const_value(left.value >= right.value, false);
    }
    if (strcmp(node->text, ",") == 0) {
        return right;
    }

    return cc_invalid_const_value();
}

CCConstValue cc_eval_const_integer_expr(const CCAstNode *node) {
    long long value;
    bool is_unsigned;

    if (node == NULL) {
        return cc_invalid_const_value();
    }

    /* Sema records the byte count a sizeof expression folds to; the size is a
     * long constant, so every consumer of the integer fold sees it. */
    if (node->sizeof_value_known) {
        return cc_make_const_value((long long)node->sizeof_value, false);
    }

    switch (node->kind) {
        case CC_AST_LITERAL:
            if (node->text == NULL) {
                return cc_invalid_const_value();
            }
            if (cc_parse_integer_literal(node->text, &value, &is_unsigned)) {
                return cc_make_const_value(value, is_unsigned);
            }
            if (cc_parse_char_literal(node->text, &value)) {
                return cc_make_const_value(value, false);
            }
            return cc_invalid_const_value();
        case CC_AST_UNARY_EXPRESSION: {
            CCConstValue operand;

            if (node->child_count == 0 || node->text == NULL) {
                return cc_invalid_const_value();
            }

            operand = cc_eval_const_integer_expr(node->children[0]);
            if (!operand.ok) {
                return operand;
            }

            if (strcmp(node->text, "plus") == 0) {
                return cc_make_const_value(operand.value, operand.is_unsigned);
            }
            if (strcmp(node->text, "minus") == 0) {
                return cc_make_const_value(
                    (long long)(0ULL - (unsigned long long)operand.value),
                    operand.is_unsigned
                );
            }
            if (strcmp(node->text, "bang") == 0) {
                return cc_make_const_value(!operand.value, false);
            }
            if (strcmp(node->text, "tilde") == 0) {
                return cc_make_const_value(~operand.value, operand.is_unsigned);
            }
            return cc_invalid_const_value();
        }
        case CC_AST_BINARY_EXPRESSION:
            return cc_try_fold_binary_constant(node);
        case CC_AST_CONDITIONAL_EXPRESSION: {
            CCConstValue condition;

            if (node->child_count < 3) {
                return cc_invalid_const_value();
            }

            condition = cc_eval_const_integer_expr(node->children[0]);
            if (!condition.ok) {
                return condition;
            }

            return condition.value != 0
                ? cc_eval_const_integer_expr(node->children[1])
                : cc_eval_const_integer_expr(node->children[2]);
        }
        case CC_AST_CAST_EXPRESSION: {
            CCConstValue operand;
            size_t width;
            bool cast_is_unsigned;
            bool cast_is_bool;

            if (node->child_count < 2) {
                return cc_invalid_const_value();
            }

            operand = cc_eval_const_integer_expr(node->children[1]);
            if (!operand.ok) {
                return operand;
            }

            if (!cc_integer_cast_shape(node->children[0], &width, &cast_is_unsigned, &cast_is_bool)) {
                return cc_invalid_const_value();
            }

            if (cast_is_bool) {
                return cc_make_const_value(operand.value != 0, true);
            }

            return cc_make_const_value(
                cc_truncate_to_width(operand.value, width, cast_is_unsigned),
                cast_is_unsigned
            );
        }
        default:
            return cc_invalid_const_value();
    }
}

#include "ccompiler/parser.h"
#include "ccompiler/util.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

const CCAstNode *cc_ast_find_child(const CCAstNode *node, CCAstKind kind) {
    size_t index;

    if (node == NULL) {
        return NULL;
    }

    for (index = 0; index < node->child_count; index++) {
        if (node->children[index]->kind == kind) {
            return node->children[index];
        }
    }

    return NULL;
}

bool cc_ast_specifiers_contain_text(const CCAstNode *specifiers, const char *text) {
    size_t index;

    if (specifiers == NULL) {
        return false;
    }

    for (index = 0; index < specifiers->child_count; index++) {
        const CCAstNode *child;

        child = specifiers->children[index];
        if (child->text != NULL && strcmp(child->text, text) == 0) {
            return true;
        }
    }

    return false;
}

/* Joins the specifier words of a declaration, dropping storage-class words,
 * which the IR and the backend both spell from the parsed type instead. */
char *cc_ast_join_specifiers(const CCAstNode *specifiers) {
    CCStringBuilder builder;
    size_t index;
    bool first;

    memset(&builder, 0, sizeof(builder));
    first = true;

    if (specifiers != NULL) {
        for (index = 0; index < specifiers->child_count; index++) {
            const CCAstNode *child;

            child = specifiers->children[index];
            if (child->text == NULL) {
                continue;
            }

            if (strcmp(child->text, "typedef") == 0
                || strcmp(child->text, "static") == 0
                || strcmp(child->text, "extern") == 0
                || strcmp(child->text, "register") == 0
                || strcmp(child->text, "auto") == 0
                || strcmp(child->text, "inline") == 0) {
                continue;
            }

            if (!first) {
                cc_builder_append_char(&builder, ' ');
            }
            cc_builder_append_cstring(&builder, child->text);
            first = false;
        }
    }

    if (builder.data == NULL) {
        return cc_duplicate_string("int");
    }

    return cc_builder_take_string(&builder);
}

static void cc_print_indent(FILE *out, unsigned indent) {
    while (indent-- > 0) {
        fputc(' ', out);
    }
}

void cc_ast_print(FILE *out, const CCAstNode *node, unsigned indent) {
    size_t index;

    if (node == NULL) {
        return;
    }

    cc_print_indent(out, indent);
    fprintf(out, "%s", cc_ast_kind_name(node->kind));
    if (node->text != NULL) {
        fprintf(out, ": %s", node->text);
    }
    fputc('\n', out);

    for (index = 0; index < node->child_count; index++) {
        cc_ast_print(out, node->children[index], indent + 2);
    }
}

void cc_ast_set_sizeof_value(CCAstNode *node, size_t value) {
    if (node == NULL) {
        return;
    }

    node->sizeof_value_known = true;
    node->sizeof_value = value;
}

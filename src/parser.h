#ifndef PARSER_H
#define PARSER_H

#include <stdbool.h>
#include <stddef.h>

#include "lexer.h"

enum ast_node_type
{
    AST_PROGRAM,
    AST_BLOCK,
    AST_DECL,
    AST_IF,
    AST_WHILE,
    AST_FOR,
    AST_RETURN,
    AST_INPUT,
    AST_OUTPUT,
    AST_EXPR_STMT,

    AST_ASSIGN,
    AST_BINARY,
    AST_UNARY,
    AST_POSTFIX,
    AST_IDENTIFIER,
    AST_INT_LITERAL,
    AST_FLOAT_LITERAL,
    AST_CHAR_LITERAL,
    AST_STRING_LITERAL,
    AST_BOOL_LITERAL,
    AST_ARRAY_LITERAL,

    AST_FUNC_DECL,
    AST_CALL,
    AST_INDEX,
};

struct ast_node
{
    enum ast_node_type type;
    int line_number;

    struct ast_node **stmts;
    int stmt_count;

    bool is_const;
    enum token_type decl_type;

    char *name;

    struct ast_node *cond;
    struct ast_node *then_branch;
    struct ast_node *else_branch;
    struct ast_node *init;
    struct ast_node *post;
    struct ast_node *body;

    struct ast_node *expr;

    enum token_type op;
    struct ast_node *left;
    struct ast_node *right;
    struct ast_node *operand;

    long int_value;
    double float_value;
    char char_value;
    char *string_value;
    bool bool_value;

    struct ast_node **elements;
    int element_count;

    enum token_type *param_types;
    char **param_names;
    int param_count;
};

struct syntax_error
{
    int line_number;
    char *message;
};

void parse_program(struct token *tokens, size_t token_count, struct ast_node **program,
                    struct syntax_error **errors, size_t *error_count);

void free_ast(struct ast_node *node);

const char *type_keyword_name(enum token_type t);

void print_ast(const struct ast_node *node, int indent);

#endif

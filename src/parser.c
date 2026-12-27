#include "parser.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


struct parser
{
    struct token *tokens;
    size_t count;
    size_t pos;
    struct syntax_error *errors;
    size_t error_count;
    size_t error_capacity;
};

static struct ast_node *parse_statement(struct parser *p);
static struct ast_node *parse_expression(struct parser *p);

static struct token *peek(struct parser *p)
{
    return &p->tokens[p->pos];
}

static struct token *peek_at(struct parser *p, size_t offset)
{
    size_t idx = p->pos + offset;
    if (idx >= p->count)
    {
        idx = p->count - 1;
    }
    return &p->tokens[idx];
}

static bool check(struct parser *p, enum token_type type)
{
    return peek(p)->type == type;
}

static struct token *advance(struct parser *p)
{
    struct token *current = peek(p);
    if (current->type != TOKEN_EOF)
    {
        p->pos++;
    }
    return current;
}

static bool match(struct parser *p, enum token_type type)
{
    if (check(p, type))
    {
        advance(p);
        return true;
    }
    return false;
}

static char *dup_str(const char *s)
{
    size_t len = strlen(s);
    char *out = malloc(len + 1);
    memcpy(out, s, len + 1);
    return out;
}

static char *decode_string_escapes(const char *raw, size_t len)
{
    char *out = malloc(len + 1);
    size_t o = 0;
    for (size_t i = 0; i < len; i++)
    {
        if (raw[i] == '\\' && i + 1 < len)
        {
            i++;
            switch (raw[i])
            {
                case 'n': out[o++] = '\n'; break;
                case '"': out[o++] = '"'; break;
                default: out[o++] = raw[i]; break;
            }
        }
        else
        {
            out[o++] = raw[i];
        }
    }
    out[o] = '\0';
    return out;
}

static void error_at(struct parser *p, int line, const char *message)
{
    if (p->error_count == p->error_capacity)
    {
        p->error_capacity = p->error_capacity == 0 ? 8 : p->error_capacity * 2;
        p->errors = realloc(p->errors, sizeof(struct syntax_error) * p->error_capacity);
    }
    p->errors[p->error_count].line_number = line;
    p->errors[p->error_count].message = dup_str(message);
    p->error_count++;
}

static void synchronize(struct parser *p)
{
    while (!check(p, TOKEN_EOF))
    {
        if (check(p, delimiter))
        {
            advance(p);
            return;
        }
        if (check(p, right_brace))
        {
            return;
        }
        advance(p);
    }
}

static bool expect(struct parser *p, enum token_type type, const char *message)
{
    if (check(p, type))
    {
        advance(p);
        return true;
    }
    error_at(p, peek(p)->line_number, message);
    synchronize(p);
    return false;
}

static bool expect_semicolon(struct parser *p)
{
    if (check(p, delimiter))
    {
        advance(p);
        return true;
    }
    error_at(p, peek(p)->line_number, "expected ';'");
    return false;
}

static struct ast_node *new_node(enum ast_node_type type, int line)
{
    struct ast_node *node = calloc(1, sizeof(struct ast_node));
    node->type = type;
    node->line_number = line;
    return node;
}

static struct ast_node *make_binary(enum token_type op, struct ast_node *left, struct ast_node *right)
{
    struct ast_node *node = new_node(AST_BINARY, left->line_number);
    node->op = op;
    node->left = left;
    node->right = right;
    return node;
}

static void push_node(struct ast_node ***list, int *count, int *capacity, struct ast_node *item)
{
    if (*count == *capacity)
    {
        *capacity = *capacity == 0 ? 8 : *capacity * 2;
        *list = realloc(*list, sizeof(struct ast_node *) * (*capacity));
    }
    (*list)[*count] = item;
    (*count)++;
}

static bool is_type_keyword(enum token_type t)
{
    return t == KW_INT || t == KW_FLOAT || t == KW_CHAR || t == KW_BOOL
        || t == KW_STRING || t == KW_ARRAY;
}


static struct ast_node *parse_primary(struct parser *p)
{
    struct token *t = peek(p);

    switch (t->type)
    {
        case int_literal:
        {
            advance(p);
            struct ast_node *n = new_node(AST_INT_LITERAL, t->line_number);
            errno = 0;
            n->int_value = strtol(t->lexeme, NULL, 10);
            if (errno == ERANGE)
            {
                error_at(p, t->line_number, "integer literal is too large");
            }
            return n;
        }
        case float_literal:
        {
            advance(p);
            struct ast_node *n = new_node(AST_FLOAT_LITERAL, t->line_number);
            n->float_value = strtod(t->lexeme, NULL);
            return n;
        }
        case char_literal:
        {
            advance(p);
            struct ast_node *n = new_node(AST_CHAR_LITERAL, t->line_number);
            if (t->lexeme[1] == '\\')
            {
                switch (t->lexeme[2])
                {
                    case 'n': n->char_value = '\n'; break;
                    default: n->char_value = t->lexeme[2]; break;
                }
            }
            else
            {
                n->char_value = t->lexeme[1];
            }
            return n;
        }
        case string_literal:
        {
            advance(p);
            struct ast_node *n = new_node(AST_STRING_LITERAL, t->line_number);
            n->string_value = decode_string_escapes(t->lexeme + 1, strlen(t->lexeme) - 2);
            return n;
        }
        case KW_TRUE:
        case KW_FALSE:
        {
            advance(p);
            struct ast_node *n = new_node(AST_BOOL_LITERAL, t->line_number);
            n->bool_value = (t->type == KW_TRUE);
            return n;
        }
        case identifier:
        {
            advance(p);
            if (check(p, left_parenthesis))
            {
                advance(p);
                struct ast_node *n = new_node(AST_CALL, t->line_number);
                n->name = dup_str(t->lexeme);
                int capacity = 0;
                if (!check(p, right_parenthesis))
                {
                    do
                    {
                        push_node(&n->elements, &n->element_count, &capacity, parse_expression(p));
                    } while (match(p, comma));
                }
                expect(p, right_parenthesis, "expected ')' after call arguments");
                return n;
            }
            struct ast_node *n = new_node(AST_IDENTIFIER, t->line_number);
            n->name = dup_str(t->lexeme);
            return n;
        }
        case left_parenthesis:
        {
            advance(p);
            struct ast_node *inner = parse_expression(p);
            expect(p, right_parenthesis, "expected ')' after expression");
            return inner;
        }
        case left_bracket:
        {
            advance(p);
            struct ast_node *n = new_node(AST_ARRAY_LITERAL, t->line_number);
            int capacity = 0;
            if (!check(p, right_bracket))
            {
                do
                {
                    push_node(&n->elements, &n->element_count, &capacity, parse_expression(p));
                } while (match(p, comma));
            }
            expect(p, right_bracket, "expected ']' after array elements");
            return n;
        }
        default:
            error_at(p, t->line_number, "expected an expression");
            advance(p);
            return new_node(AST_INT_LITERAL, t->line_number);
    }
}

static struct ast_node *parse_postfix(struct parser *p)
{
    struct ast_node *node = parse_primary(p);

    while (check(p, left_bracket))
    {
        int line = peek(p)->line_number;
        advance(p);
        struct ast_node *idx = parse_expression(p);
        expect(p, right_bracket, "expected ']' after array index");
        struct ast_node *wrap = new_node(AST_INDEX, line);
        wrap->left = node;
        wrap->right = idx;
        node = wrap;
    }

    if (check(p, INCREMENT) || check(p, DECREMENT))
    {
        struct token *op_tok = advance(p);
        struct ast_node *wrap = new_node(AST_POSTFIX, op_tok->line_number);
        wrap->op = op_tok->type;
        wrap->operand = node;
        node = wrap;
    }
    return node;
}

static struct ast_node *parse_unary(struct parser *p)
{
    if (check(p, NOT) || check(p, SUBTRACT))
    {
        struct token *op_tok = advance(p);
        struct ast_node *node = new_node(AST_UNARY, op_tok->line_number);
        node->op = op_tok->type;
        node->operand = parse_unary(p);
        return node;
    }
    return parse_postfix(p);
}

static struct ast_node *parse_power(struct parser *p)
{
    struct ast_node *left = parse_unary(p);
    if (check(p, POWER))
    {
        enum token_type op = advance(p)->type;
        struct ast_node *right = parse_power(p);
        return make_binary(op, left, right);
    }
    return left;
}

static struct ast_node *parse_multiplicative(struct parser *p)
{
    struct ast_node *left = parse_power(p);
    while (check(p, MULTIPLY) || check(p, DIVIDE) || check(p, MOD))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_power(p));
    }
    return left;
}

static struct ast_node *parse_additive(struct parser *p)
{
    struct ast_node *left = parse_multiplicative(p);
    while (check(p, ADD) || check(p, SUBTRACT))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_multiplicative(p));
    }
    return left;
}

static struct ast_node *parse_relational(struct parser *p)
{
    struct ast_node *left = parse_additive(p);
    while (check(p, LESS_THAN) || check(p, LESS_THAN_EQUAL_TO)
        || check(p, GREATER_THAN) || check(p, GREATER_THAN_EQUAL_TO))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_additive(p));
    }
    return left;
}

static struct ast_node *parse_equality(struct parser *p)
{
    struct ast_node *left = parse_relational(p);
    while (check(p, EQUAL_TO) || check(p, NOT_EQUAL))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_relational(p));
    }
    return left;
}

static struct ast_node *parse_logic_and(struct parser *p)
{
    struct ast_node *left = parse_equality(p);
    while (check(p, AND))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_equality(p));
    }
    return left;
}

static struct ast_node *parse_logic_or(struct parser *p)
{
    struct ast_node *left = parse_logic_and(p);
    while (check(p, OR))
    {
        enum token_type op = advance(p)->type;
        left = make_binary(op, left, parse_logic_and(p));
    }
    return left;
}

static struct ast_node *parse_assignment(struct parser *p)
{
    struct ast_node *left = parse_logic_or(p);

    if (check(p, ASSIGN))
    {
        int line = peek(p)->line_number;
        advance(p);

        struct ast_node *value = parse_assignment(p);
        struct ast_node *node = new_node(AST_ASSIGN, line);
        node->expr = value;

        if (left->type == AST_IDENTIFIER)
        {
            node->name = dup_str(left->name);
        }
        else if (left->type == AST_INDEX && left->left->type == AST_IDENTIFIER)
        {
            node->name = dup_str(left->left->name);
            node->right = left->right;
            left->right = NULL;
        }
        else
        {
            error_at(p, left->line_number, "left-hand side of '=' must be a variable or array element");
            node->name = dup_str("<error>");
        }

        free_ast(left);
        return node;
    }

    return left;
}

static struct ast_node *parse_expression(struct parser *p)
{
    return parse_assignment(p);
}


static struct ast_node *parse_decl_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    bool is_const = match(p, KW_CONST);

    if (!is_type_keyword(peek(p)->type))
    {
        error_at(p, peek(p)->line_number, "expected a type keyword");
        synchronize(p);
        return NULL;
    }
    enum token_type decl_type = advance(p)->type;

    if (!check(p, identifier))
    {
        error_at(p, peek(p)->line_number, "expected an identifier after type");
        synchronize(p);
        return NULL;
    }
    char *name = dup_str(advance(p)->lexeme);

    struct ast_node *node = new_node(AST_DECL, line);
    node->is_const = is_const;
    node->decl_type = decl_type;
    node->name = name;

    if (match(p, ASSIGN))
    {
        node->expr = parse_expression(p);
    }

    expect_semicolon(p);
    return node;
}

static struct ast_node *parse_if_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    if (!expect(p, left_parenthesis, "expected '(' after 'if'"))
    {
        return NULL;
    }
    struct ast_node *cond = parse_expression(p);
    expect(p, right_parenthesis, "expected ')' after if condition");

    struct ast_node *node = new_node(AST_IF, line);
    node->cond = cond;
    node->then_branch = parse_statement(p);

    if (match(p, KW_ELSE))
    {
        node->else_branch = parse_statement(p);
    }

    return node;
}

static struct ast_node *parse_while_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    if (!expect(p, left_parenthesis, "expected '(' after 'while'"))
    {
        return NULL;
    }
    struct ast_node *cond = parse_expression(p);
    expect(p, right_parenthesis, "expected ')' after while condition");

    struct ast_node *node = new_node(AST_WHILE, line);
    node->cond = cond;
    node->body = parse_statement(p);
    return node;
}

static struct ast_node *parse_for_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    if (!expect(p, left_parenthesis, "expected '(' after 'for'"))
    {
        return NULL;
    }

    struct ast_node *init = check(p, delimiter) ? NULL : parse_expression(p);
    expect(p, delimiter, "expected ';' after for-loop initializer");

    struct ast_node *cond = check(p, delimiter) ? NULL : parse_expression(p);
    expect(p, delimiter, "expected ';' after for-loop condition");

    struct ast_node *post = check(p, right_parenthesis) ? NULL : parse_expression(p);
    expect(p, right_parenthesis, "expected ')' after for-loop clauses");

    struct ast_node *node = new_node(AST_FOR, line);
    node->init = init;
    node->cond = cond;
    node->post = post;
    node->body = parse_statement(p);
    return node;
}

static struct ast_node *parse_return_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    struct ast_node *node = new_node(AST_RETURN, line);
    if (!check(p, delimiter))
    {
        node->expr = parse_expression(p);
    }
    expect_semicolon(p);
    return node;
}

static struct ast_node *parse_input_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    if (!check(p, identifier))
    {
        error_at(p, peek(p)->line_number, "expected an identifier after 'input'");
        synchronize(p);
        return NULL;
    }
    char *name = dup_str(advance(p)->lexeme);
    expect_semicolon(p);

    struct ast_node *node = new_node(AST_INPUT, line);
    node->name = name;
    return node;
}

static struct ast_node *parse_output_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    struct ast_node *node = new_node(AST_OUTPUT, line);
    node->expr = parse_expression(p);
    expect_semicolon(p);
    return node;
}

static struct ast_node *parse_block(struct parser *p)
{
    int line = peek(p)->line_number;
    advance(p);

    struct ast_node **stmts = NULL;
    int count = 0, capacity = 0;

    while (!check(p, right_brace) && !check(p, TOKEN_EOF))
    {
        struct ast_node *stmt = parse_statement(p);
        if (stmt != NULL)
        {
            push_node(&stmts, &count, &capacity, stmt);
        }
    }

    expect(p, right_brace, "expected '}' to close block");

    struct ast_node *node = new_node(AST_BLOCK, line);
    node->stmts = stmts;
    node->stmt_count = count;
    return node;
}

static struct ast_node *parse_expr_stmt(struct parser *p)
{
    int line = peek(p)->line_number;
    struct ast_node *node = new_node(AST_EXPR_STMT, line);
    node->expr = parse_expression(p);
    expect_semicolon(p);
    return node;
}

static struct ast_node *parse_function_decl(struct parser *p)
{
    int line = peek(p)->line_number;
    enum token_type return_type = advance(p)->type;
    char *name = dup_str(advance(p)->lexeme);

    struct ast_node *node = new_node(AST_FUNC_DECL, line);
    node->decl_type = return_type;
    node->name = name;

    if (!expect(p, left_parenthesis, "expected '(' after function name"))
    {
        return node;
    }

    char **param_names = NULL;
    enum token_type *param_types = NULL;
    int param_count = 0, param_capacity = 0;

    if (!check(p, right_parenthesis))
    {
        do
        {
            if (!is_type_keyword(peek(p)->type))
            {
                error_at(p, peek(p)->line_number, "expected a parameter type");
                break;
            }
            enum token_type ptype = advance(p)->type;

            if (!check(p, identifier))
            {
                error_at(p, peek(p)->line_number, "expected a parameter name");
                break;
            }
            char *pname = dup_str(advance(p)->lexeme);

            if (param_count == param_capacity)
            {
                param_capacity = param_capacity == 0 ? 4 : param_capacity * 2;
                param_names = realloc(param_names, sizeof(char *) * param_capacity);
                param_types = realloc(param_types, sizeof(enum token_type) * param_capacity);
            }
            param_names[param_count] = pname;
            param_types[param_count] = ptype;
            param_count++;
        } while (match(p, comma));
    }

    node->param_names = param_names;
    node->param_types = param_types;
    node->param_count = param_count;

    expect(p, right_parenthesis, "expected ')' after parameters");

    if (!check(p, left_brace))
    {
        error_at(p, peek(p)->line_number, "expected '{' to begin function body");
        synchronize(p);
        return node;
    }
    node->body = parse_block(p);
    return node;
}

static struct ast_node *parse_top_level_stmt(struct parser *p)
{
    if (is_type_keyword(peek(p)->type)
        && peek_at(p, 1)->type == identifier
        && peek_at(p, 2)->type == left_parenthesis)
    {
        return parse_function_decl(p);
    }
    return parse_statement(p);
}

static struct ast_node *parse_statement(struct parser *p)
{
    enum token_type t = peek(p)->type;

    if (t == KW_CONST || is_type_keyword(t)) return parse_decl_stmt(p);
    if (t == KW_IF) return parse_if_stmt(p);
    if (t == KW_WHILE) return parse_while_stmt(p);
    if (t == KW_FOR) return parse_for_stmt(p);
    if (t == KW_RETURN) return parse_return_stmt(p);
    if (t == KW_INPUT) return parse_input_stmt(p);
    if (t == KW_OUTPUT) return parse_output_stmt(p);
    if (t == left_brace) return parse_block(p);

    if (t == TOKEN_EOF)
    {
        error_at(p, peek(p)->line_number, "unexpected end of file");
        return NULL;
    }

    return parse_expr_stmt(p);
}

void parse_program(struct token *tokens, size_t token_count, struct ast_node **program,
                    struct syntax_error **errors, size_t *error_count)
{
    struct parser p = {
        .tokens = tokens, .count = token_count, .pos = 0,
        .errors = NULL, .error_count = 0, .error_capacity = 0,
    };

    struct ast_node **stmts = NULL;
    int count = 0, capacity = 0;

    while (!check(&p, TOKEN_EOF))
    {
        struct ast_node *stmt = parse_top_level_stmt(&p);
        if (stmt != NULL)
        {
            push_node(&stmts, &count, &capacity, stmt);
        }
    }

    struct ast_node *node = new_node(AST_PROGRAM, token_count > 0 ? tokens[0].line_number : 0);
    node->stmts = stmts;
    node->stmt_count = count;

    *program = node;
    *errors = p.errors;
    *error_count = p.error_count;
}

void free_ast(struct ast_node *node)
{
    if (node == NULL)
    {
        return;
    }

    switch (node->type)
    {
        case AST_PROGRAM:
        case AST_BLOCK:
            for (int i = 0; i < node->stmt_count; i++)
            {
                free_ast(node->stmts[i]);
            }
            free(node->stmts);
            break;
        case AST_DECL:
            free(node->name);
            free_ast(node->expr);
            break;
        case AST_IF:
            free_ast(node->cond);
            free_ast(node->then_branch);
            free_ast(node->else_branch);
            break;
        case AST_WHILE:
            free_ast(node->cond);
            free_ast(node->body);
            break;
        case AST_FOR:
            free_ast(node->init);
            free_ast(node->cond);
            free_ast(node->post);
            free_ast(node->body);
            break;
        case AST_RETURN:
        case AST_OUTPUT:
        case AST_EXPR_STMT:
            free_ast(node->expr);
            break;
        case AST_INPUT:
            free(node->name);
            break;
        case AST_ASSIGN:
            free(node->name);
            free_ast(node->expr);
            free_ast(node->right);
            break;
        case AST_BINARY:
        case AST_INDEX:
            free_ast(node->left);
            free_ast(node->right);
            break;
        case AST_UNARY:
        case AST_POSTFIX:
            free_ast(node->operand);
            break;
        case AST_IDENTIFIER:
            free(node->name);
            break;
        case AST_STRING_LITERAL:
            free(node->string_value);
            break;
        case AST_ARRAY_LITERAL:
        case AST_CALL:
            for (int i = 0; i < node->element_count; i++)
            {
                free_ast(node->elements[i]);
            }
            free(node->elements);
            free(node->name);
            break;
        case AST_FUNC_DECL:
            free(node->name);
            for (int i = 0; i < node->param_count; i++)
            {
                free(node->param_names[i]);
            }
            free(node->param_names);
            free(node->param_types);
            free_ast(node->body);
            break;
        case AST_INT_LITERAL:
        case AST_FLOAT_LITERAL:
        case AST_CHAR_LITERAL:
        case AST_BOOL_LITERAL:
            break;
    }

    free(node);
}


static void print_indent(int indent)
{
    for (int i = 0; i < indent; i++)
    {
        printf("  ");
    }
}

static const char *op_symbol(enum token_type t)
{
    switch (t)
    {
        case NOT: return "!";
        case NOT_EQUAL: return "!=";
        case MOD: return "%";
        case AND: return "&&";
        case MULTIPLY: return "*";
        case ADD: return "+";
        case INCREMENT: return "++";
        case SUBTRACT: return "-";
        case DECREMENT: return "--";
        case DIVIDE: return "/";
        case LESS_THAN: return "<";
        case LESS_THAN_EQUAL_TO: return "<=";
        case ASSIGN: return "=";
        case EQUAL_TO: return "==";
        case GREATER_THAN: return ">";
        case GREATER_THAN_EQUAL_TO: return ">=";
        case POWER: return "^";
        case OR: return "||";
        default: return "?";
    }
}

const char *type_keyword_name(enum token_type t)
{
    switch (t)
    {
        case KW_INT: return "int";
        case KW_FLOAT: return "float";
        case KW_CHAR: return "char";
        case KW_BOOL: return "bool";
        case KW_STRING: return "string";
        case KW_ARRAY: return "array";
        default: return "?";
    }
}

void print_ast(const struct ast_node *node, int indent)
{
    if (node == NULL)
    {
        print_indent(indent);
        printf("(null)\n");
        return;
    }

    print_indent(indent);

    switch (node->type)
    {
        case AST_PROGRAM:
            printf("Program\n");
            for (int i = 0; i < node->stmt_count; i++) print_ast(node->stmts[i], indent + 1);
            break;
        case AST_BLOCK:
            printf("Block\n");
            for (int i = 0; i < node->stmt_count; i++) print_ast(node->stmts[i], indent + 1);
            break;
        case AST_DECL:
            printf("Decl %s%s %s\n", node->is_const ? "const " : "", type_keyword_name(node->decl_type), node->name);
            if (node->expr != NULL) print_ast(node->expr, indent + 1);
            break;
        case AST_IF:
            printf("If\n");
            print_indent(indent + 1); printf("cond:\n"); print_ast(node->cond, indent + 2);
            print_indent(indent + 1); printf("then:\n"); print_ast(node->then_branch, indent + 2);
            if (node->else_branch != NULL)
            {
                print_indent(indent + 1); printf("else:\n"); print_ast(node->else_branch, indent + 2);
            }
            break;
        case AST_WHILE:
            printf("While\n");
            print_indent(indent + 1); printf("cond:\n"); print_ast(node->cond, indent + 2);
            print_indent(indent + 1); printf("body:\n"); print_ast(node->body, indent + 2);
            break;
        case AST_FOR:
            printf("For\n");
            if (node->init != NULL) { print_indent(indent + 1); printf("init:\n"); print_ast(node->init, indent + 2); }
            if (node->cond != NULL) { print_indent(indent + 1); printf("cond:\n"); print_ast(node->cond, indent + 2); }
            if (node->post != NULL) { print_indent(indent + 1); printf("post:\n"); print_ast(node->post, indent + 2); }
            print_indent(indent + 1); printf("body:\n"); print_ast(node->body, indent + 2);
            break;
        case AST_RETURN:
            printf("Return\n");
            if (node->expr != NULL) print_ast(node->expr, indent + 1);
            break;
        case AST_INPUT:
            printf("Input %s\n", node->name);
            break;
        case AST_OUTPUT:
            printf("Output\n");
            print_ast(node->expr, indent + 1);
            break;
        case AST_EXPR_STMT:
            printf("ExprStmt\n");
            print_ast(node->expr, indent + 1);
            break;
        case AST_ASSIGN:
            printf("Assign %s%s =\n", node->name, node->right != NULL ? "[]" : "");
            if (node->right != NULL)
            {
                print_indent(indent + 1); printf("index:\n"); print_ast(node->right, indent + 2);
            }
            print_ast(node->expr, indent + 1);
            break;
        case AST_BINARY:
            printf("Binary %s\n", op_symbol(node->op));
            print_ast(node->left, indent + 1);
            print_ast(node->right, indent + 1);
            break;
        case AST_UNARY:
            printf("Unary %s\n", op_symbol(node->op));
            print_ast(node->operand, indent + 1);
            break;
        case AST_POSTFIX:
            printf("Postfix %s\n", op_symbol(node->op));
            print_ast(node->operand, indent + 1);
            break;
        case AST_IDENTIFIER:
            printf("Identifier %s\n", node->name);
            break;
        case AST_INT_LITERAL:
            printf("IntLiteral %ld\n", node->int_value);
            break;
        case AST_FLOAT_LITERAL:
            printf("FloatLiteral %g\n", node->float_value);
            break;
        case AST_CHAR_LITERAL:
            printf("CharLiteral '%c'\n", node->char_value);
            break;
        case AST_STRING_LITERAL:
            printf("StringLiteral \"%s\"\n", node->string_value);
            break;
        case AST_BOOL_LITERAL:
            printf("BoolLiteral %s\n", node->bool_value ? "true" : "false");
            break;
        case AST_ARRAY_LITERAL:
            printf("ArrayLiteral\n");
            for (int i = 0; i < node->element_count; i++) print_ast(node->elements[i], indent + 1);
            break;
        case AST_FUNC_DECL:
            printf("FuncDecl %s %s(", type_keyword_name(node->decl_type), node->name);
            for (int i = 0; i < node->param_count; i++)
            {
                printf("%s%s %s", i > 0 ? ", " : "", type_keyword_name(node->param_types[i]), node->param_names[i]);
            }
            printf(")\n");
            print_ast(node->body, indent + 1);
            break;
        case AST_CALL:
            printf("Call %s\n", node->name);
            for (int i = 0; i < node->element_count; i++) print_ast(node->elements[i], indent + 1);
            break;
        case AST_INDEX:
            printf("Index\n");
            print_ast(node->left, indent + 1);
            print_ast(node->right, indent + 1);
            break;
    }
}

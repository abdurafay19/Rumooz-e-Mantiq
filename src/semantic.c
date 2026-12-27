#include "semantic.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum value_type
{
    TYPE_INT, TYPE_FLOAT, TYPE_CHAR, TYPE_BOOL, TYPE_STRING, TYPE_ARRAY,
    TYPE_ANY, TYPE_ERROR,
};

struct symbol
{
    char *name;
    int depth;
    bool is_const;
    bool is_function;
    enum value_type type;
    enum value_type array_element_type;
    enum value_type *param_types;
    int param_count;
};

struct analyzer
{
    struct symbol *symbols;
    int symbol_count;
    int symbol_capacity;
    int depth;

    struct semantic_error *errors;
    size_t error_count;
    size_t error_capacity;

    bool in_function;
    enum value_type current_function_return;
    enum value_type last_array_elem;
};

static enum value_type check_expr(struct analyzer *a, struct ast_node *node);
static void check_stmt(struct analyzer *a, struct ast_node *node);

static char *dup_str(const char *s)
{
    size_t len = strlen(s);
    char *out = malloc(len + 1);
    memcpy(out, s, len + 1);
    return out;
}

static const char *type_name(enum value_type t)
{
    switch (t)
    {
        case TYPE_INT: return "int";
        case TYPE_FLOAT: return "float";
        case TYPE_CHAR: return "char";
        case TYPE_BOOL: return "bool";
        case TYPE_STRING: return "string";
        case TYPE_ARRAY: return "array";
        case TYPE_ANY: return "any";
        case TYPE_ERROR: return "<error>";
        default: return "?";
    }
}

static enum value_type value_type_from_token(enum token_type t)
{
    switch (t)
    {
        case KW_INT: return TYPE_INT;
        case KW_FLOAT: return TYPE_FLOAT;
        case KW_CHAR: return TYPE_CHAR;
        case KW_BOOL: return TYPE_BOOL;
        case KW_STRING: return TYPE_STRING;
        case KW_ARRAY: return TYPE_ARRAY;
        default: return TYPE_ERROR;
    }
}

static bool type_compatible(enum value_type expected, enum value_type actual)
{
    if (expected == TYPE_ERROR || actual == TYPE_ERROR) return true;
    if (expected == TYPE_ANY || actual == TYPE_ANY) return true;
    if (expected == actual) return true;
    if (expected == TYPE_FLOAT && actual == TYPE_INT) return true;
    return false;
}

static bool is_numeric(enum value_type t)
{
    return t == TYPE_INT || t == TYPE_FLOAT;
}

static void error_at(struct analyzer *a, int line, const char *fmt, ...)
{
    if (a->error_count == a->error_capacity)
    {
        a->error_capacity = a->error_capacity == 0 ? 8 : a->error_capacity * 2;
        a->errors = realloc(a->errors, sizeof(struct semantic_error) * a->error_capacity);
    }

    char buffer[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    a->errors[a->error_count].line_number = line;
    a->errors[a->error_count].message = dup_str(buffer);
    a->error_count++;
}

static void enter_scope(struct analyzer *a)
{
    a->depth++;
}

static void exit_scope(struct analyzer *a)
{
    while (a->symbol_count > 0 && a->symbols[a->symbol_count - 1].depth == a->depth)
    {
        a->symbol_count--;
        free(a->symbols[a->symbol_count].name);
        free(a->symbols[a->symbol_count].param_types);
    }
    a->depth--;
}

static struct symbol *find_symbol(struct analyzer *a, const char *name)
{
    for (int i = a->symbol_count - 1; i >= 0; i--)
    {
        if (strcmp(a->symbols[i].name, name) == 0)
        {
            return &a->symbols[i];
        }
    }
    return NULL;
}

static struct symbol *find_symbol_current_scope(struct analyzer *a, const char *name)
{
    for (int i = a->symbol_count - 1; i >= 0 && a->symbols[i].depth == a->depth; i--)
    {
        if (strcmp(a->symbols[i].name, name) == 0)
        {
            return &a->symbols[i];
        }
    }
    return NULL;
}

static struct symbol *declare_symbol(struct analyzer *a, const char *name, bool is_const,
                                      bool is_function, enum value_type type)
{
    if (a->symbol_count == a->symbol_capacity)
    {
        a->symbol_capacity = a->symbol_capacity == 0 ? 16 : a->symbol_capacity * 2;
        a->symbols = realloc(a->symbols, sizeof(struct symbol) * a->symbol_capacity);
    }
    struct symbol *sym = &a->symbols[a->symbol_count++];
    sym->name = dup_str(name);
    sym->depth = a->depth;
    sym->is_const = is_const;
    sym->is_function = is_function;
    sym->type = type;
    sym->array_element_type = TYPE_ERROR;
    sym->param_types = NULL;
    sym->param_count = 0;
    return sym;
}

static enum value_type check_append_call(struct analyzer *a, struct ast_node *node)
{
    if (node->element_count != 2)
    {
        error_at(a, node->line_number, "append expects 2 arguments (array, value), got %d", node->element_count);
        for (int i = 0; i < node->element_count; i++) check_expr(a, node->elements[i]);
        return TYPE_ERROR;
    }
    if (node->elements[0]->type != AST_IDENTIFIER)
    {
        error_at(a, node->line_number, "append's first argument must be an array variable");
        check_expr(a, node->elements[0]);
        check_expr(a, node->elements[1]);
        return TYPE_ERROR;
    }

    struct symbol *sym = find_symbol(a, node->elements[0]->name);
    enum value_type valtype = check_expr(a, node->elements[1]);

    if (sym == NULL)
    {
        error_at(a, node->line_number, "use of undeclared identifier '%s'", node->elements[0]->name);
        return TYPE_ERROR;
    }
    if (sym->type != TYPE_ARRAY)
    {
        error_at(a, node->line_number, "'%s' is not an array", node->elements[0]->name);
        return TYPE_ERROR;
    }
    if (sym->is_const)
    {
        error_at(a, node->line_number, "cannot append to const array '%s'", node->elements[0]->name);
        return TYPE_ARRAY;
    }
    if (!type_compatible(sym->array_element_type, valtype))
    {
        error_at(a, node->line_number, "cannot append a value of type %s to an array of %s",
                  type_name(valtype), type_name(sym->array_element_type));
    }
    a->last_array_elem = sym->array_element_type;
    return TYPE_ARRAY;
}

static enum value_type check_remove_call(struct analyzer *a, struct ast_node *node)
{
    if (node->element_count != 2)
    {
        error_at(a, node->line_number, "remove expects 2 arguments (array, index), got %d", node->element_count);
        for (int i = 0; i < node->element_count; i++) check_expr(a, node->elements[i]);
        return TYPE_ERROR;
    }
    if (node->elements[0]->type != AST_IDENTIFIER)
    {
        error_at(a, node->line_number, "remove's first argument must be an array variable");
        check_expr(a, node->elements[0]);
        check_expr(a, node->elements[1]);
        return TYPE_ERROR;
    }

    struct symbol *sym = find_symbol(a, node->elements[0]->name);
    enum value_type idx_type = check_expr(a, node->elements[1]);

    if (sym == NULL)
    {
        error_at(a, node->line_number, "use of undeclared identifier '%s'", node->elements[0]->name);
        return TYPE_ERROR;
    }
    if (sym->type != TYPE_ARRAY)
    {
        error_at(a, node->line_number, "'%s' is not an array", node->elements[0]->name);
        return TYPE_ERROR;
    }
    if (sym->is_const)
    {
        error_at(a, node->line_number, "cannot remove from const array '%s'", node->elements[0]->name);
        return sym->array_element_type;
    }
    if (idx_type != TYPE_INT && idx_type != TYPE_ERROR)
    {
        error_at(a, node->line_number, "remove's index must be an int, got %s", type_name(idx_type));
    }
    if (sym->array_element_type == TYPE_ARRAY) a->last_array_elem = TYPE_ANY;
    return sym->array_element_type;
}

static enum value_type check_expr(struct analyzer *a, struct ast_node *node)
{
    switch (node->type)
    {
        case AST_INT_LITERAL: return TYPE_INT;
        case AST_FLOAT_LITERAL: return TYPE_FLOAT;
        case AST_CHAR_LITERAL: return TYPE_CHAR;
        case AST_STRING_LITERAL: return TYPE_STRING;
        case AST_BOOL_LITERAL: return TYPE_BOOL;

        case AST_ARRAY_LITERAL:
        {
            enum value_type elem_type = TYPE_ANY;
            bool has_float = false;
            for (int i = 0; i < node->element_count; i++)
            {
                enum value_type t = check_expr(a, node->elements[i]);
                if (i == 0)
                {
                    elem_type = t;
                }
                else if (t != TYPE_ERROR && elem_type != TYPE_ERROR
                    && !(t == elem_type || (is_numeric(t) && is_numeric(elem_type))))
                {
                    error_at(a, node->line_number, "array elements must all be the same type, got %s and %s",
                              type_name(elem_type), type_name(t));
                }
                if (t == TYPE_FLOAT) has_float = true;
            }
            if (has_float) elem_type = TYPE_FLOAT;
            a->last_array_elem = elem_type;
            return TYPE_ARRAY;
        }

        case AST_IDENTIFIER:
        {
            struct symbol *sym = find_symbol(a, node->name);
            if (sym == NULL)
            {
                error_at(a, node->line_number, "use of undeclared identifier '%s'", node->name);
                return TYPE_ERROR;
            }
            if (sym->is_function)
            {
                error_at(a, node->line_number, "'%s' is a function; call it with '()'", node->name);
                return TYPE_ERROR;
            }
            if (sym->type == TYPE_ARRAY) a->last_array_elem = sym->array_element_type;
            return sym->type;
        }

        case AST_INDEX:
        {
            enum value_type base_type = check_expr(a, node->left);
            enum value_type base_elem = a->last_array_elem;
            enum value_type idx_type = check_expr(a, node->right);

            if (base_type != TYPE_ARRAY && base_type != TYPE_ERROR)
            {
                error_at(a, node->line_number, "cannot index a value of type %s", type_name(base_type));
                return TYPE_ERROR;
            }
            if (idx_type != TYPE_INT && idx_type != TYPE_ERROR)
            {
                error_at(a, node->line_number, "array index must be an int, got %s", type_name(idx_type));
            }
            if (base_type == TYPE_ERROR) return TYPE_ERROR;

            if (base_elem == TYPE_ARRAY) a->last_array_elem = TYPE_ANY;
            return base_elem;
        }

        case AST_ASSIGN:
        {
            enum value_type valtype = check_expr(a, node->expr);
            enum value_type val_elem = a->last_array_elem;
            struct symbol *sym = find_symbol(a, node->name);

            if (sym == NULL)
            {
                error_at(a, node->line_number, "assignment to undeclared identifier '%s'", node->name);
                if (node->right != NULL) check_expr(a, node->right);
                return TYPE_ERROR;
            }
            if (sym->is_function)
            {
                error_at(a, node->line_number, "'%s' is a function and cannot be assigned to", node->name);
                if (node->right != NULL) check_expr(a, node->right);
                return TYPE_ERROR;
            }

            if (node->right != NULL)
            {
                enum value_type idx_type = check_expr(a, node->right);
                if (sym->type != TYPE_ARRAY)
                {
                    error_at(a, node->line_number, "cannot index a value of type %s", type_name(sym->type));
                    return TYPE_ERROR;
                }
                if (sym->is_const)
                {
                    error_at(a, node->line_number, "cannot modify element of const array '%s'", node->name);
                    return sym->array_element_type;
                }
                if (idx_type != TYPE_INT && idx_type != TYPE_ERROR)
                {
                    error_at(a, node->line_number, "array index must be an int, got %s", type_name(idx_type));
                }
                if (!type_compatible(sym->array_element_type, valtype))
                {
                    error_at(a, node->line_number, "cannot assign a value of type %s to an array element of type %s",
                              type_name(valtype), type_name(sym->array_element_type));
                }
                return sym->array_element_type;
            }

            if (sym->is_const)
            {
                error_at(a, node->line_number, "cannot assign to const '%s'", node->name);
                return sym->type;
            }
            if (!type_compatible(sym->type, valtype))
            {
                error_at(a, node->line_number, "cannot assign a value of type %s to '%s' of type %s",
                          type_name(valtype), node->name, type_name(sym->type));
            }
            else if (valtype == TYPE_ARRAY && !type_compatible(sym->array_element_type, val_elem))
            {
                error_at(a, node->line_number, "cannot assign an array of %s to '%s' (array of %s)",
                          type_name(val_elem), node->name, type_name(sym->array_element_type));
            }
            if (sym->type == TYPE_ARRAY) a->last_array_elem = sym->array_element_type;
            return sym->type;
        }

        case AST_BINARY:
        {
            enum value_type lt = check_expr(a, node->left);
            enum value_type rt = check_expr(a, node->right);
            bool suppressed = (lt == TYPE_ERROR || rt == TYPE_ERROR);

            switch (node->op)
            {
                case ADD: case SUBTRACT: case MULTIPLY: case DIVIDE: case MOD: case POWER:
                {
                    bool numeric = is_numeric(lt) && is_numeric(rt);
                    if (!numeric)
                    {
                        if (!suppressed)
                        {
                            error_at(a, node->line_number, "arithmetic operator requires numeric operands, got %s and %s",
                                      type_name(lt), type_name(rt));
                        }
                        return TYPE_ERROR;
                    }
                    return (lt == TYPE_FLOAT || rt == TYPE_FLOAT) ? TYPE_FLOAT : TYPE_INT;
                }
                case LESS_THAN: case LESS_THAN_EQUAL_TO: case GREATER_THAN: case GREATER_THAN_EQUAL_TO:
                {
                    if (!(is_numeric(lt) && is_numeric(rt)) && !suppressed)
                    {
                        error_at(a, node->line_number, "relational operator requires numeric operands, got %s and %s",
                                  type_name(lt), type_name(rt));
                    }
                    return TYPE_BOOL;
                }
                case EQUAL_TO: case NOT_EQUAL:
                {
                    bool comparable = (is_numeric(lt) && is_numeric(rt)) || (lt == rt && lt != TYPE_ARRAY);
                    if (!comparable && !suppressed)
                    {
                        error_at(a, node->line_number, "cannot compare %s with %s", type_name(lt), type_name(rt));
                    }
                    return TYPE_BOOL;
                }
                case AND: case OR:
                {
                    if (lt != TYPE_BOOL && lt != TYPE_ERROR)
                    {
                        error_at(a, node->line_number, "logical operator requires bool operands, got %s", type_name(lt));
                    }
                    if (rt != TYPE_BOOL && rt != TYPE_ERROR)
                    {
                        error_at(a, node->line_number, "logical operator requires bool operands, got %s", type_name(rt));
                    }
                    return TYPE_BOOL;
                }
                default:
                    return TYPE_ERROR;
            }
        }

        case AST_UNARY:
        {
            enum value_type ot = check_expr(a, node->operand);
            if (node->op == NOT)
            {
                if (ot != TYPE_BOOL && ot != TYPE_ERROR)
                {
                    error_at(a, node->line_number, "operator '!' requires a bool operand, got %s", type_name(ot));
                    return TYPE_ERROR;
                }
                return TYPE_BOOL;
            }
            if (!is_numeric(ot) && ot != TYPE_ERROR)
            {
                error_at(a, node->line_number, "unary '-' requires a numeric operand, got %s", type_name(ot));
                return TYPE_ERROR;
            }
            return ot;
        }

        case AST_POSTFIX:
        {
            if (node->operand->type != AST_IDENTIFIER)
            {
                error_at(a, node->line_number, "'++'/'--' requires a variable operand");
                check_expr(a, node->operand);
                return TYPE_ERROR;
            }
            struct symbol *sym = find_symbol(a, node->operand->name);
            if (sym == NULL)
            {
                error_at(a, node->line_number, "use of undeclared identifier '%s'", node->operand->name);
                return TYPE_ERROR;
            }
            if (sym->is_function)
            {
                error_at(a, node->line_number, "'%s' is a function, not a variable", node->operand->name);
                return TYPE_ERROR;
            }
            if (sym->is_const)
            {
                error_at(a, node->line_number, "cannot modify const '%s'", node->operand->name);
                return TYPE_ERROR;
            }
            if (!is_numeric(sym->type))
            {
                error_at(a, node->line_number, "'++'/'--' requires a numeric variable, got %s", type_name(sym->type));
                return TYPE_ERROR;
            }
            return sym->type;
        }

        case AST_CALL:
        {
            if (strcmp(node->name, "append") == 0) return check_append_call(a, node);
            if (strcmp(node->name, "remove") == 0) return check_remove_call(a, node);

            enum value_type *argtypes = NULL;
            if (node->element_count > 0)
            {
                argtypes = malloc(sizeof(enum value_type) * node->element_count);
            }
            for (int i = 0; i < node->element_count; i++)
            {
                argtypes[i] = check_expr(a, node->elements[i]);
            }

            struct symbol *sym = find_symbol(a, node->name);
            enum value_type result = TYPE_ERROR;

            if (sym == NULL)
            {
                error_at(a, node->line_number, "call to undeclared function '%s'", node->name);
            }
            else if (!sym->is_function)
            {
                error_at(a, node->line_number, "'%s' is not a function", node->name);
            }
            else
            {
                result = sym->type;
                if (result == TYPE_ARRAY) a->last_array_elem = TYPE_ANY;
                if (node->element_count != sym->param_count)
                {
                    error_at(a, node->line_number, "function '%s' expects %d argument(s) but got %d",
                              node->name, sym->param_count, node->element_count);
                }
                int n = node->element_count < sym->param_count ? node->element_count : sym->param_count;
                for (int i = 0; i < n; i++)
                {
                    if (!type_compatible(sym->param_types[i], argtypes[i]))
                    {
                        error_at(a, node->line_number, "argument %d to '%s' has type %s, expected %s",
                                  i + 1, node->name, type_name(argtypes[i]), type_name(sym->param_types[i]));
                    }
                }
            }

            free(argtypes);
            return result;
        }

        default:
            return TYPE_ERROR;
    }
}

static bool all_paths_return(const struct ast_node *node)
{
    if (node == NULL) return false;

    switch (node->type)
    {
        case AST_RETURN:
            return true;
        case AST_BLOCK:
            for (int i = 0; i < node->stmt_count; i++)
            {
                if (all_paths_return(node->stmts[i])) return true;
            }
            return false;
        case AST_IF:
            return node->else_branch != NULL
                && all_paths_return(node->then_branch)
                && all_paths_return(node->else_branch);
        default:
            return false;
    }
}

static void check_body(struct analyzer *a, struct ast_node *node)
{
    enter_scope(a);
    check_stmt(a, node);
    exit_scope(a);
}

static void check_stmt(struct analyzer *a, struct ast_node *node)
{
    if (node == NULL) return;

    switch (node->type)
    {
        case AST_BLOCK:
            enter_scope(a);
            for (int i = 0; i < node->stmt_count; i++)
            {
                check_stmt(a, node->stmts[i]);
            }
            exit_scope(a);
            break;

        case AST_DECL:
        {
            if (node->decl_type == KW_ARRAY)
            {
                enum value_type elem_type = TYPE_ERROR;

                if (node->expr == NULL)
                {
                    error_at(a, node->line_number, "array '%s' must be initialized", node->name);
                }
                else
                {
                    enum value_type exprtype = check_expr(a, node->expr);
                    if (exprtype == TYPE_ARRAY)
                    {
                        elem_type = a->last_array_elem;
                    }
                    else if (exprtype != TYPE_ERROR)
                    {
                        error_at(a, node->line_number, "cannot initialize array '%s' with a value of type %s",
                                  node->name, type_name(exprtype));
                    }
                }

                if (find_symbol_current_scope(a, node->name) != NULL)
                {
                    error_at(a, node->line_number, "redeclaration of '%s' in this scope", node->name);
                }
                else
                {
                    struct symbol *sym = declare_symbol(a, node->name, node->is_const, false, TYPE_ARRAY);
                    sym->array_element_type = elem_type;
                }
                break;
            }

            enum value_type decl_vtype = value_type_from_token(node->decl_type);

            if (node->is_const && node->expr == NULL)
            {
                error_at(a, node->line_number, "const '%s' requires an initializer", node->name);
            }
            if (node->expr != NULL)
            {
                enum value_type exprtype = check_expr(a, node->expr);
                if (!type_compatible(decl_vtype, exprtype))
                {
                    error_at(a, node->line_number, "cannot initialize '%s' of type %s with a value of type %s",
                              node->name, type_name(decl_vtype), type_name(exprtype));
                }
            }

            if (find_symbol_current_scope(a, node->name) != NULL)
            {
                error_at(a, node->line_number, "redeclaration of '%s' in this scope", node->name);
            }
            else
            {
                declare_symbol(a, node->name, node->is_const, false, decl_vtype);
            }
            break;
        }

        case AST_IF:
        {
            enum value_type ct = check_expr(a, node->cond);
            if (ct != TYPE_BOOL && ct != TYPE_ERROR)
            {
                error_at(a, node->line_number, "if condition must be bool, got %s", type_name(ct));
            }
            check_body(a, node->then_branch);
            check_body(a, node->else_branch);
            break;
        }

        case AST_WHILE:
        {
            enum value_type ct = check_expr(a, node->cond);
            if (ct != TYPE_BOOL && ct != TYPE_ERROR)
            {
                error_at(a, node->line_number, "while condition must be bool, got %s", type_name(ct));
            }
            check_body(a, node->body);
            break;
        }

        case AST_FOR:
        {
            if (node->init != NULL) check_expr(a, node->init);
            if (node->cond != NULL)
            {
                enum value_type ct = check_expr(a, node->cond);
                if (ct != TYPE_BOOL && ct != TYPE_ERROR)
                {
                    error_at(a, node->line_number, "for condition must be bool, got %s", type_name(ct));
                }
            }
            if (node->post != NULL) check_expr(a, node->post);
            check_body(a, node->body);
            break;
        }

        case AST_RETURN:
        {
            if (!a->in_function)
            {
                error_at(a, node->line_number, "'return' is only valid inside a function");
            }
            if (node->expr == NULL)
            {
                if (a->in_function)
                {
                    error_at(a, node->line_number, "function must return a value (there are no void functions)");
                }
            }
            else
            {
                enum value_type et = check_expr(a, node->expr);
                if (a->in_function && !type_compatible(a->current_function_return, et))
                {
                    error_at(a, node->line_number, "returned type %s does not match the function's declared return type %s",
                              type_name(et), type_name(a->current_function_return));
                }
            }
            break;
        }

        case AST_INPUT:
        {
            struct symbol *sym = find_symbol(a, node->name);
            if (sym == NULL)
            {
                error_at(a, node->line_number, "input into undeclared identifier '%s'", node->name);
            }
            else if (sym->is_function)
            {
                error_at(a, node->line_number, "'%s' is a function and cannot be used with 'input'", node->name);
            }
            else if (sym->is_const)
            {
                error_at(a, node->line_number, "cannot input into const '%s'", node->name);
            }
            else if (sym->type == TYPE_ARRAY)
            {
                error_at(a, node->line_number, "cannot input into array '%s'", node->name);
            }
            break;
        }

        case AST_OUTPUT:
            check_expr(a, node->expr);
            break;

        case AST_EXPR_STMT:
            check_expr(a, node->expr);
            break;

        default:
            break;
    }
}

static void check_function_decl(struct analyzer *a, struct ast_node *node)
{
    if (strcmp(node->name, "append") == 0 || strcmp(node->name, "remove") == 0)
    {
        error_at(a, node->line_number, "'%s' is a reserved built-in function name", node->name);
        return;
    }

    enum value_type return_type = value_type_from_token(node->decl_type);

    if (find_symbol_current_scope(a, node->name) != NULL)
    {
        error_at(a, node->line_number, "redeclaration of '%s'", node->name);
        return;
    }

    enum value_type *param_vtypes = NULL;
    if (node->param_count > 0)
    {
        param_vtypes = malloc(sizeof(enum value_type) * node->param_count);
        for (int i = 0; i < node->param_count; i++)
        {
            param_vtypes[i] = value_type_from_token(node->param_types[i]);
        }
    }

    struct symbol *sym = declare_symbol(a, node->name, false, true, return_type);
    sym->param_types = param_vtypes;
    sym->param_count = node->param_count;

    enter_scope(a);
    for (int i = 0; i < node->param_count; i++)
    {
        if (find_symbol_current_scope(a, node->param_names[i]) != NULL)
        {
            error_at(a, node->line_number, "duplicate parameter name '%s' in function '%s'",
                      node->param_names[i], node->name);
            continue;
        }
        struct symbol *psym = declare_symbol(a, node->param_names[i], false, false, param_vtypes[i]);
        if (param_vtypes[i] == TYPE_ARRAY) psym->array_element_type = TYPE_ANY;
    }

    bool prev_in_function = a->in_function;
    enum value_type prev_return = a->current_function_return;
    a->in_function = true;
    a->current_function_return = return_type;

    check_stmt(a, node->body);

    if (!all_paths_return(node->body))
    {
        error_at(a, node->line_number, "function '%s' does not return a value on every path", node->name);
    }

    a->in_function = prev_in_function;
    a->current_function_return = prev_return;

    exit_scope(a);
}

void analyze_program(struct ast_node *program, struct semantic_error **errors, size_t *error_count)
{
    struct analyzer a = {0};

    for (int i = 0; i < program->stmt_count; i++)
    {
        struct ast_node *stmt = program->stmts[i];
        if (stmt->type == AST_FUNC_DECL)
        {
            check_function_decl(&a, stmt);
        }
        else
        {
            check_stmt(&a, stmt);
        }
    }

    for (int i = 0; i < a.symbol_count; i++)
    {
        free(a.symbols[i].name);
        free(a.symbols[i].param_types);
    }
    free(a.symbols);

    *errors = a.errors;
    *error_count = a.error_count;
}

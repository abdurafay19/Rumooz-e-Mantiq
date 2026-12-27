#include "interpreter.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#define MAX_CALL_DEPTH 1000
#define MAX_STACK_BYTES (8UL * 1024 * 1024)

struct value
{
    enum token_type type;
    long int_val;
    double float_val;
    char char_val;
    bool bool_val;
    char *string_val;
    struct value *items;
    int item_count;
    enum token_type array_elem_type;
};

struct var
{
    char *name;
    struct value value;
};

struct env
{
    struct var *vars;
    int count;
    int capacity;
    struct env *parent;
};

struct func_entry
{
    const char *name;
    struct ast_node *decl;
};

struct interp
{
    struct env *global;
    struct env *current;

    struct func_entry *funcs;
    int func_count;
    int func_capacity;

    bool returning;
    struct value return_value;

    int call_depth;
    char *stack_base;
    size_t stack_limit;
};

static struct value eval_expr(struct interp *in, struct ast_node *node);
static void exec_stmt(struct interp *in, struct ast_node *node);
static struct value call_function(struct interp *in, struct ast_node *decl, struct value *args, int arg_count, int line);

static char *dup_str(const char *s)
{
    size_t len = strlen(s);
    char *out = malloc(len + 1);
    memcpy(out, s, len + 1);
    return out;
}


static struct value value_copy(const struct value *v)
{
    struct value out = *v;
    if (v->type == KW_STRING && v->string_val != NULL)
    {
        out.string_val = dup_str(v->string_val);
    }
    else if (v->type == KW_ARRAY && v->item_count > 0)
    {
        out.items = malloc(sizeof(struct value) * v->item_count);
        for (int i = 0; i < v->item_count; i++)
        {
            out.items[i] = value_copy(&v->items[i]);
        }
    }
    return out;
}

static void value_free(struct value *v)
{
    if (v->type == KW_STRING)
    {
        free(v->string_val);
        v->string_val = NULL;
    }
    else if (v->type == KW_ARRAY)
    {
        for (int i = 0; i < v->item_count; i++)
        {
            value_free(&v->items[i]);
        }
        free(v->items);
        v->items = NULL;
        v->item_count = 0;
    }
}

static struct value default_value(enum token_type type)
{
    struct value v = {0};
    v.type = type;
    if (type == KW_STRING)
    {
        v.string_val = dup_str("");
    }
    return v;
}

static struct value coerce_value(struct value v, enum token_type target)
{
    if (v.type == KW_INT && target == KW_FLOAT)
    {
        struct value out = {0};
        out.type = KW_FLOAT;
        out.float_val = (double)v.int_val;
        return out;
    }
    return v;
}

static struct value convert_value(struct value v, enum token_type target, int line)
{
    v = coerce_value(v, target);
    if (v.type != target)
    {
        fprintf(stderr, "runtime error (line %d): expected a value of type %s, got %s\n",
                 line, type_keyword_name(target), type_keyword_name(v.type));
        exit(1);
    }
    return v;
}

static void convert_int_array_to_float(struct value *array)
{
    for (int i = 0; i < array->item_count; i++)
    {
        array->items[i] = coerce_value(array->items[i], KW_FLOAT);
    }
    array->array_elem_type = KW_FLOAT;
}

static void print_value(const struct value *v)
{
    switch (v->type)
    {
        case KW_INT: printf("%ld", v->int_val); break;
        case KW_FLOAT: printf("%g", v->float_val); break;
        case KW_CHAR: printf("%c", v->char_val); break;
        case KW_BOOL: printf("%s", v->bool_val ? "true" : "false"); break;
        case KW_STRING: printf("%s", v->string_val); break;
        case KW_ARRAY:
            printf("[");
            for (int i = 0; i < v->item_count; i++)
            {
                if (i > 0) printf(", ");
                print_value(&v->items[i]);
            }
            printf("]");
            break;
        default: break;
    }
}


static struct env *push_env(struct env *parent)
{
    struct env *e = calloc(1, sizeof(struct env));
    e->parent = parent;
    return e;
}

static void pop_env(struct env *e)
{
    for (int i = 0; i < e->count; i++)
    {
        free(e->vars[i].name);
        value_free(&e->vars[i].value);
    }
    free(e->vars);
    free(e);
}

static void declare_var(struct env *e, const char *name, struct value value)
{
    if (e->count == e->capacity)
    {
        e->capacity = e->capacity == 0 ? 8 : e->capacity * 2;
        e->vars = realloc(e->vars, sizeof(struct var) * e->capacity);
    }
    e->vars[e->count].name = dup_str(name);
    e->vars[e->count].value = value;
    e->count++;
}

static struct var *find_var(struct env *e, const char *name)
{
    for (; e != NULL; e = e->parent)
    {
        for (int i = 0; i < e->count; i++)
        {
            if (strcmp(e->vars[i].name, name) == 0)
            {
                return &e->vars[i];
            }
        }
    }
    return NULL;
}


static void register_func(struct interp *in, struct ast_node *decl)
{
    if (in->func_count == in->func_capacity)
    {
        in->func_capacity = in->func_capacity == 0 ? 8 : in->func_capacity * 2;
        in->funcs = realloc(in->funcs, sizeof(struct func_entry) * in->func_capacity);
    }
    in->funcs[in->func_count].name = decl->name;
    in->funcs[in->func_count].decl = decl;
    in->func_count++;
}

static struct ast_node *find_func(struct interp *in, const char *name)
{
    for (int i = 0; i < in->func_count; i++)
    {
        if (strcmp(in->funcs[i].name, name) == 0)
        {
            return in->funcs[i].decl;
        }
    }
    return NULL;
}

static struct value call_function(struct interp *in, struct ast_node *decl, struct value *args, int arg_count, int line)
{
    size_t stack_used = (size_t)labs(in->stack_base - (char *)__builtin_frame_address(0));
    if (in->call_depth >= MAX_CALL_DEPTH || stack_used > in->stack_limit)
    {
        fprintf(stderr, "runtime error (line %d): maximum recursion depth exceeded\n", line);
        exit(1);
    }
    in->call_depth++;

    struct env *frame = push_env(in->global);
    for (int i = 0; i < arg_count; i++)
    {
        declare_var(frame, decl->param_names[i], convert_value(args[i], decl->param_types[i], line));
    }

    struct env *saved_current = in->current;
    bool saved_returning = in->returning;
    struct value saved_return_value = in->return_value;
    in->current = frame;
    in->returning = false;

    exec_stmt(in, decl->body);

    struct value result = convert_value(in->return_value, decl->decl_type, line);

    in->current = saved_current;
    in->returning = saved_returning;
    in->return_value = saved_return_value;
    in->call_depth--;

    pop_env(frame);
    return result;
}


static bool is_numeric(const struct value *v)
{
    return v->type == KW_INT || v->type == KW_FLOAT;
}

static double to_double(const struct value *v)
{
    return v->type == KW_FLOAT ? v->float_val : (double)v->int_val;
}

static long wrapping_subtract(long left, long right)
{
    return (long)((unsigned long)left - (unsigned long)right);
}

static long wrapping_multiply(long left, long right)
{
    return (long)((unsigned long)left * (unsigned long)right);
}

static long int_power(long base, long exponent)
{
    if (exponent < 0)
    {
        if (base == 1) return 1;
        if (base == -1) return exponent % 2 == 0 ? 1 : -1;
        return 0;
    }

    long result = 1;
    for (; exponent > 0; exponent /= 2)
    {
        if (exponent % 2 == 1) result = wrapping_multiply(result, base);
        base = wrapping_multiply(base, base);
    }
    return result;
}

static void check_divisor(enum token_type op, bool is_zero, int line)
{
    if (is_zero && (op == DIVIDE || op == MOD))
    {
        fprintf(stderr, "runtime error (line %d): %s by zero\n", line, op == DIVIDE ? "division" : "modulo");
        exit(1);
    }
}

static long int_arithmetic(enum token_type op, long left, long right, int line)
{
    check_divisor(op, right == 0, line);
    if (op == POWER && left == 0 && right < 0)
    {
        check_divisor(DIVIDE, true, line);
    }
    switch (op)
    {
        case ADD: return (long)((unsigned long)left + (unsigned long)right);
        case SUBTRACT: return wrapping_subtract(left, right);
        case MULTIPLY: return wrapping_multiply(left, right);
        case DIVIDE: return right == -1 ? wrapping_subtract(0, left) : left / right;
        case MOD: return right == -1 ? 0 : left % right;
        case POWER: return int_power(left, right);
        default: return 0;
    }
}

static double float_arithmetic(enum token_type op, double left, double right, int line)
{
    check_divisor(op, right == 0.0, line);
    switch (op)
    {
        case ADD: return left + right;
        case SUBTRACT: return left - right;
        case MULTIPLY: return left * right;
        case DIVIDE: return left / right;
        case MOD: return fmod(left, right);
        case POWER: return pow(left, right);
        default: return 0;
    }
}

static void check_operands(const struct ast_node *node, const struct value *left, const struct value *right)
{
    bool valid = is_numeric(left) && is_numeric(right);
    if (node->op == EQUAL_TO || node->op == NOT_EQUAL)
    {
        valid = valid || (left->type == right->type && left->type != KW_ARRAY);
    }
    else if (node->op == AND || node->op == OR)
    {
        valid = left->type == KW_BOOL && right->type == KW_BOOL;
    }

    if (!valid)
    {
        fprintf(stderr, "runtime error (line %d): invalid operand types %s and %s\n",
                 node->line_number, type_keyword_name(left->type), type_keyword_name(right->type));
        exit(1);
    }
}

static struct value eval_binary(struct interp *in, struct ast_node *node)
{
    struct value l = eval_expr(in, node->left);
    struct value r = eval_expr(in, node->right);
    struct value result = {0};
    check_operands(node, &l, &r);

    switch (node->op)
    {
        case ADD: case SUBTRACT: case MULTIPLY: case DIVIDE: case MOD: case POWER:
        {
            if (l.type == KW_INT && r.type == KW_INT)
            {
                result.type = KW_INT;
                result.int_val = int_arithmetic(node->op, l.int_val, r.int_val, node->line_number);
            }
            else
            {
                result.type = KW_FLOAT;
                result.float_val = float_arithmetic(node->op, to_double(&l), to_double(&r), node->line_number);
            }
            break;
        }
        case LESS_THAN: case LESS_THAN_EQUAL_TO: case GREATER_THAN: case GREATER_THAN_EQUAL_TO:
        {
            bool both_int = (l.type == KW_INT && r.type == KW_INT);
            double lv = to_double(&l);
            double rv = to_double(&r);
            bool less = both_int ? l.int_val < r.int_val : lv < rv;
            bool greater = both_int ? l.int_val > r.int_val : lv > rv;
            bool equal = both_int ? l.int_val == r.int_val : lv == rv;
            result.type = KW_BOOL;
            result.bool_val = (node->op == LESS_THAN && less)
                || (node->op == LESS_THAN_EQUAL_TO && (less || equal))
                || (node->op == GREATER_THAN && greater)
                || (node->op == GREATER_THAN_EQUAL_TO && (greater || equal));
            break;
        }
        case EQUAL_TO: case NOT_EQUAL:
        {
            bool eq;
            if (l.type == KW_INT && r.type == KW_INT) eq = (l.int_val == r.int_val);
            else if (is_numeric(&l) && is_numeric(&r)) eq = (to_double(&l) == to_double(&r));
            else if (l.type == KW_CHAR) eq = (l.char_val == r.char_val);
            else if (l.type == KW_BOOL) eq = (l.bool_val == r.bool_val);
            else eq = (strcmp(l.string_val, r.string_val) == 0);
            result.type = KW_BOOL;
            result.bool_val = (node->op == EQUAL_TO) ? eq : !eq;
            break;
        }
        case AND:
            result.type = KW_BOOL;
            result.bool_val = l.bool_val && r.bool_val;
            break;
        case OR:
            result.type = KW_BOOL;
            result.bool_val = l.bool_val || r.bool_val;
            break;
        default:
            break;
    }

    value_free(&l);
    value_free(&r);
    return result;
}

static struct value eval_expr(struct interp *in, struct ast_node *node)
{
    switch (node->type)
    {
        case AST_INT_LITERAL:
        {
            struct value v = {0};
            v.type = KW_INT;
            v.int_val = node->int_value;
            return v;
        }
        case AST_FLOAT_LITERAL:
        {
            struct value v = {0};
            v.type = KW_FLOAT;
            v.float_val = node->float_value;
            return v;
        }
        case AST_CHAR_LITERAL:
        {
            struct value v = {0};
            v.type = KW_CHAR;
            v.char_val = node->char_value;
            return v;
        }
        case AST_BOOL_LITERAL:
        {
            struct value v = {0};
            v.type = KW_BOOL;
            v.bool_val = node->bool_value;
            return v;
        }
        case AST_STRING_LITERAL:
        {
            struct value v = {0};
            v.type = KW_STRING;
            v.string_val = dup_str(node->string_value);
            return v;
        }

        case AST_ARRAY_LITERAL:
        {
            struct value v = {0};
            v.type = KW_ARRAY;
            v.item_count = node->element_count;
            v.array_elem_type = KW_INT;
            if (v.item_count > 0)
            {
                v.items = malloc(sizeof(struct value) * v.item_count);
                bool has_float = false;
                for (int i = 0; i < v.item_count; i++)
                {
                    v.items[i] = eval_expr(in, node->elements[i]);
                    if (v.items[i].type == KW_FLOAT) has_float = true;
                }
                v.array_elem_type = has_float ? KW_FLOAT : v.items[0].type;
                if (has_float)
                {
                    for (int i = 0; i < v.item_count; i++)
                    {
                        v.items[i] = coerce_value(v.items[i], KW_FLOAT);
                    }
                }
            }
            return v;
        }

        case AST_IDENTIFIER:
            return value_copy(&find_var(in->current, node->name)->value);

        case AST_INDEX:
        {
            struct value base = eval_expr(in, node->left);
            struct value idx = eval_expr(in, node->right);
            long i = idx.int_val;
            if (i < 0 || i >= base.item_count)
            {
                fprintf(stderr, "runtime error (line %d): array index %ld out of bounds (length %d)\n",
                         node->line_number, i, base.item_count);
                exit(1);
            }
            struct value result = value_copy(&base.items[i]);
            value_free(&base);
            return result;
        }

        case AST_ASSIGN:
        {
            struct value v = eval_expr(in, node->expr);
            struct var *var = find_var(in->current, node->name);

            if (node->right != NULL)
            {
                struct value idx = eval_expr(in, node->right);
                long i = idx.int_val;
                if (i < 0 || i >= var->value.item_count)
                {
                    fprintf(stderr, "runtime error (line %d): array index %ld out of bounds (length %d)\n",
                             node->line_number, i, var->value.item_count);
                    exit(1);
                }
                value_free(&var->value.items[i]);
                var->value.items[i] = coerce_value(v, var->value.array_elem_type);
                return value_copy(&var->value.items[i]);
            }

            v = convert_value(v, var->value.type, node->line_number);
            if (v.type == KW_ARRAY && var->value.array_elem_type == KW_FLOAT && v.array_elem_type == KW_INT)
            {
                convert_int_array_to_float(&v);
            }
            value_free(&var->value);
            var->value = v;
            return value_copy(&var->value);
        }

        case AST_BINARY:
            return eval_binary(in, node);

        case AST_UNARY:
        {
            struct value operand = eval_expr(in, node->operand);
            struct value result = {0};
            if (node->op == NOT)
            {
                result.type = KW_BOOL;
                result.bool_val = !operand.bool_val;
            }
            else
            {
                result.type = operand.type;
                if (operand.type == KW_FLOAT) result.float_val = -operand.float_val;
                else result.int_val = wrapping_subtract(0, operand.int_val);
            }
            value_free(&operand);
            return result;
        }

        case AST_POSTFIX:
        {
            struct var *var = find_var(in->current, node->operand->name);
            struct value old = value_copy(&var->value);
            if (var->value.type == KW_FLOAT)
            {
                var->value.float_val += (node->op == INCREMENT) ? 1.0 : -1.0;
            }
            else
            {
                var->value.int_val = wrapping_subtract(var->value.int_val, (node->op == INCREMENT) ? -1 : 1);
            }
            return old;
        }

        case AST_CALL:
        {
            if (strcmp(node->name, "append") == 0)
            {
                struct var *var = find_var(in->current, node->elements[0]->name);
                struct value v = eval_expr(in, node->elements[1]);
                v = coerce_value(v, var->value.array_elem_type);
                var->value.items = realloc(var->value.items, sizeof(struct value) * (var->value.item_count + 1));
                var->value.items[var->value.item_count] = v;
                var->value.item_count++;
                return value_copy(&var->value);
            }
            if (strcmp(node->name, "remove") == 0)
            {
                struct var *var = find_var(in->current, node->elements[0]->name);
                struct value idx = eval_expr(in, node->elements[1]);
                long i = idx.int_val;
                if (i < 0 || i >= var->value.item_count)
                {
                    fprintf(stderr, "runtime error (line %d): array index %ld out of bounds (length %d)\n",
                             node->line_number, i, var->value.item_count);
                    exit(1);
                }
                struct value removed = var->value.items[i];
                for (long j = i; j < var->value.item_count - 1; j++)
                {
                    var->value.items[j] = var->value.items[j + 1];
                }
                var->value.item_count--;
                if (var->value.item_count == 0)
                {
                    free(var->value.items);
                    var->value.items = NULL;
                }
                else
                {
                    var->value.items = realloc(var->value.items, sizeof(struct value) * var->value.item_count);
                }
                return removed;
            }

            int n = node->element_count;
            struct value *args = n > 0 ? malloc(sizeof(struct value) * n) : NULL;
            for (int i = 0; i < n; i++)
            {
                args[i] = eval_expr(in, node->elements[i]);
            }
            struct value result = call_function(in, find_func(in, node->name), args, n, node->line_number);
            free(args);
            return result;
        }

        default:
        {
            struct value v = {0};
            return v;
        }
    }
}


static void exec_input(struct interp *in, struct ast_node *node)
{
    struct var *var = find_var(in->current, node->name);
    switch (var->value.type)
    {
        case KW_INT:
        {
            long v;
            if (scanf(" %ld", &v) == 1) var->value.int_val = v;
            break;
        }
        case KW_FLOAT:
        {
            double v;
            if (scanf(" %lf", &v) == 1) var->value.float_val = v;
            break;
        }
        case KW_CHAR:
        {
            char v;
            if (scanf(" %c", &v) == 1) var->value.char_val = v;
            break;
        }
        case KW_BOOL:
        {
            char buf[16];
            if (scanf(" %15s", buf) == 1) var->value.bool_val = (strcmp(buf, "true") == 0 || strcmp(buf, "raast") == 0);
            break;
        }
        case KW_STRING:
        {
            char buf[256];
            if (scanf(" %255[^\n]", buf) == 1)
            {
                free(var->value.string_val);
                var->value.string_val = dup_str(buf);
            }
            break;
        }
        default:
            break;
    }
}

static void exec_body(struct interp *in, struct ast_node *node)
{
    if (node == NULL || node->type != AST_DECL)
    {
        exec_stmt(in, node);
        return;
    }
    in->current = push_env(in->current);
    exec_stmt(in, node);
    struct env *body_env = in->current;
    in->current = body_env->parent;
    pop_env(body_env);
}

static void exec_stmt(struct interp *in, struct ast_node *node)
{
    if (node == NULL || in->returning) return;

    switch (node->type)
    {
        case AST_BLOCK:
        {
            struct env *block_env = push_env(in->current);
            struct env *saved = in->current;
            in->current = block_env;
            for (int i = 0; i < node->stmt_count && !in->returning; i++)
            {
                exec_stmt(in, node->stmts[i]);
            }
            in->current = saved;
            pop_env(block_env);
            break;
        }

        case AST_DECL:
        {
            struct value v = node->expr != NULL ? eval_expr(in, node->expr) : default_value(node->decl_type);
            declare_var(in->current, node->name, convert_value(v, node->decl_type, node->line_number));
            break;
        }

        case AST_IF:
        {
            struct value c = eval_expr(in, node->cond);
            if (c.bool_val) exec_body(in, node->then_branch);
            else exec_body(in, node->else_branch);
            break;
        }

        case AST_WHILE:
            while (true)
            {
                struct value c = eval_expr(in, node->cond);
                if (!c.bool_val) break;
                exec_body(in, node->body);
                if (in->returning) break;
            }
            break;

        case AST_FOR:
        {
            if (node->init != NULL)
            {
                struct value v = eval_expr(in, node->init);
                value_free(&v);
            }
            while (true)
            {
                if (node->cond != NULL)
                {
                    struct value c = eval_expr(in, node->cond);
                    if (!c.bool_val) break;
                }
                exec_body(in, node->body);
                if (in->returning) break;
                if (node->post != NULL)
                {
                    struct value v = eval_expr(in, node->post);
                    value_free(&v);
                }
            }
            break;
        }

        case AST_RETURN:
            in->return_value = eval_expr(in, node->expr);
            in->returning = true;
            break;

        case AST_INPUT:
            exec_input(in, node);
            break;

        case AST_OUTPUT:
        {
            struct value v = eval_expr(in, node->expr);
            print_value(&v);
            printf("\n");
            value_free(&v);
            break;
        }

        case AST_EXPR_STMT:
        {
            struct value v = eval_expr(in, node->expr);
            value_free(&v);
            break;
        }

        default:
            break;
    }
}

static size_t usable_stack_size(void)
{
    struct rlimit limit;
    size_t size = MAX_STACK_BYTES;
    if (getrlimit(RLIMIT_STACK, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < size)
    {
        size = limit.rlim_cur;
    }
    return size / 4 * 3;
}

void interpret(struct ast_node *program)
{
    struct interp in = {0};
    in.global = push_env(NULL);
    in.current = in.global;
    in.stack_base = __builtin_frame_address(0);
    in.stack_limit = usable_stack_size();

    for (int i = 0; i < program->stmt_count; i++)
    {
        struct ast_node *stmt = program->stmts[i];
        if (stmt->type == AST_FUNC_DECL)
        {
            register_func(&in, stmt);
        }
        else
        {
            exec_stmt(&in, stmt);
        }
    }

    free(in.funcs);
    pop_env(in.global);
}

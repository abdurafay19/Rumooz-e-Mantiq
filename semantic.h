#ifndef SEMANTIC_H
#define SEMANTIC_H

#include <stddef.h>

#include "parser.h"

struct semantic_error
{
    int line_number;
    char *message;
};

void analyze_program(struct ast_node *program, struct semantic_error **errors, size_t *error_count);

#endif

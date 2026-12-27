#ifndef LEXER_H
#define LEXER_H

#include <stdbool.h>
#include <stddef.h>

enum token_type
{
    identifier, int_literal, float_literal, char_literal, string_literal,
    NOT, NOT_EQUAL, MOD, AND, left_parenthesis, right_parenthesis,
    MULTIPLY, ADD, INCREMENT, comma, SUBTRACT, DECREMENT, DIVIDE,
    delimiter, LESS_THAN, LESS_THAN_EQUAL_TO, ASSIGN, EQUAL_TO,
    GREATER_THAN, GREATER_THAN_EQUAL_TO, POWER, left_brace, OR, right_brace,
    left_bracket, right_bracket,
    KW_INT, KW_FLOAT, KW_CHAR, KW_BOOL, KW_CONST, KW_IF, KW_ELSE, KW_FOR,
    KW_WHILE, KW_RETURN, KW_STRING, KW_TRUE, KW_FALSE, KW_ARRAY,
    KW_INPUT, KW_OUTPUT,
    TOKEN_EOF,
};

struct token
{
    enum token_type type;
    char *lexeme;
    int line_number;
};

struct lex_error
{
    int line_number;
    char character;
};

bool load_dfa(const char *file);

bool tokenize_file(const char *path, struct token **tokens, size_t *token_count,
                    struct lex_error **errors, size_t *error_count);

#endif

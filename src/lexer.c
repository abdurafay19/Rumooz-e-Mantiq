#include "lexer.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/types.h>

#define STATES 40
#define INPUTS 37

#define REJECT 0xFF
#define NOT_ACCEPTING 0xFF

static uint8_t transitions[STATES][INPUTS];
static uint8_t accept[STATES];

struct keyword
{
    const char *word;
    enum token_type type;
};

static const struct keyword keywords[] = {
    {"int", KW_INT}, {"float", KW_FLOAT}, {"char", KW_CHAR},
    {"bool", KW_BOOL}, {"const", KW_CONST}, {"if", KW_IF},
    {"else", KW_ELSE}, {"for", KW_FOR}, {"while", KW_WHILE},
    {"return", KW_RETURN}, {"string", KW_STRING}, {"true", KW_TRUE},
    {"false", KW_FALSE}, {"array", KW_ARRAY},
    {"input", KW_INPUT}, {"output", KW_OUTPUT},

    {"adad", KW_INT}, {"kasr", KW_FLOAT}, {"harf", KW_CHAR},
    {"mantiq", KW_BOOL}, {"sabit", KW_CONST}, {"agar", KW_IF},
    {"warna", KW_ELSE}, {"baraye", KW_FOR}, {"jabtak", KW_WHILE},
    {"bargard", KW_RETURN}, {"matn", KW_STRING}, {"raast", KW_TRUE},
    {"drogh", KW_FALSE}, {"silsila", KW_ARRAY},
    {"indiraj", KW_INPUT}, {"dikhao", KW_OUTPUT},
};

#define NUM_KEYWORDS (sizeof(keywords) / sizeof(keywords[0]))

static enum token_type classify_identifier(const char *lexeme)
{
    for (size_t k = 0; k < NUM_KEYWORDS; k++)
    {
        if (strcmp(lexeme, keywords[k].word) == 0)
        {
            return keywords[k].type;
        }
    }
    return identifier;
}

static bool tables_are_valid(void)
{
    for (int state = 0; state < STATES; state++)
    {
        if (accept[state] != NOT_ACCEPTING && accept[state] >= TOKEN_EOF)
        {
            return false;
        }
        for (int input = 0; input < INPUTS; input++)
        {
            if (transitions[state][input] != REJECT && transitions[state][input] >= STATES)
            {
                return false;
            }
        }
    }
    return true;
}

bool load_dfa(const char *file)
{
    FILE *dfa_file = fopen(file, "rb");
    if (dfa_file == NULL)
    {
        printf("Error opening DFA file '%s'.\n", file);
        return false;
    }

    char magic[5];
    bool complete = fread(magic, 1, sizeof(magic), dfa_file) == sizeof(magic);
    if (complete && memcmp(magic, "SMRTL", sizeof(magic)) != 0)
    {
        printf("Invalid DFA file format in '%s'.\n", file);
        fclose(dfa_file);
        return false;
    }

    complete = complete
        && fread(transitions, 1, sizeof(transitions), dfa_file) == sizeof(transitions)
        && fread(accept, 1, sizeof(accept), dfa_file) == sizeof(accept);
    fclose(dfa_file);

    if (!complete)
    {
        printf("DFA file '%s' is truncated.\n", file);
        return false;
    }
    if (!tables_are_valid())
    {
        printf("DFA file '%s' is corrupt.\n", file);
        return false;
    }
    return true;
}

static uint8_t char_to_symbol(char c)
{
    switch (c)
    {
        case ' ' ... '"':
            return c - ' ';
        case '#' ... '$':
            return 3;
        case '%' ... '0':
            return c - '%' + 4;
        case '1' ... '9':
            return 16;
        case ':' ... '>':
            return c - ':' + 17;
        case '?' ... '@':
            return 22;
        case 'A' ... 'Z':
            return 23;
        case '[' ... '`':
            return c - '[' + 24;
        case 'a' ... 'm':
            return 30;
        case 'n':
            return 31;
        case 'o' ... 'z':
            return 32;
        case '{' ... '~':
            return c - '{' + 33;
        default:
            return REJECT;
    }
}

static bool simulate_dfa(const char *line, size_t len, int line_number, struct token **tokens, int *token_count,
                          bool *had_error, char *error_char)
{
    struct token *result = malloc(sizeof(struct token) * (len + 1));
    if (result == NULL)
    {
        return false;
    }

    size_t count = 0;
    size_t i = 0;
    *had_error = false;

    while (i < len)
    {
        if (isspace((unsigned char)line[i]))
        {
            i++;
            continue;
        }

        size_t start = i;
        uint8_t current_state = 0;
        size_t accept_len = 0;
        uint8_t accept_token = NOT_ACCEPTING;

        while (i < len)
        {
            uint8_t symbol = char_to_symbol(line[i]);
            if (symbol == REJECT)
            {
                break;
            }

            uint8_t next_state = transitions[current_state][symbol];
            if (next_state == REJECT)
            {
                break;
            }

            current_state = next_state;
            i++;

            if (accept[current_state] != NOT_ACCEPTING)
            {
                accept_len = i - start;
                accept_token = accept[current_state];
            }
        }

        if (accept_token == NOT_ACCEPTING)
        {
            *had_error = true;
            *error_char = line[start];
            break;
        }

        char *lexeme = malloc(accept_len + 1);
        if (lexeme == NULL)
        {
            free(result);
            return false;
        }
        memcpy(lexeme, line + start, accept_len);
        lexeme[accept_len] = '\0';

        enum token_type type = (enum token_type)accept_token;
        if (type == identifier)
        {
            type = classify_identifier(lexeme);
        }

        result[count].type = type;
        result[count].lexeme = lexeme;
        result[count].line_number = line_number;
        count++;

        i = start + accept_len;
    }

    *tokens = result;
    *token_count = (int)count;
    return true;
}

bool tokenize_file(const char *path, struct token **tokens, size_t *token_count,
                    struct lex_error **errors, size_t *error_count)
{
    FILE *source_file = fopen(path, "r");
    if (source_file == NULL)
    {
        return false;
    }

    struct token *all_tokens = NULL;
    size_t count = 0, capacity = 0;

    struct lex_error *all_errors = NULL;
    size_t err_count = 0, err_capacity = 0;

    char *line = NULL;
    size_t line_capacity = 0;
    ssize_t line_length;
    int line_number = 0;
    while ((line_length = getline(&line, &line_capacity, source_file)) != -1)
    {
        line_number++;

        struct token *line_tokens = NULL;
        int line_token_count = 0;
        bool had_error = false;
        char error_char = '\0';

        if (!simulate_dfa(line, (size_t)line_length, line_number, &line_tokens, &line_token_count, &had_error, &error_char))
        {
            for (size_t i = 0; i < count; i++)
            {
                free(all_tokens[i].lexeme);
            }
            free(all_tokens);
            free(all_errors);
            free(line);
            fclose(source_file);
            return false;
        }

        if (had_error)
        {
            if (err_count == err_capacity)
            {
                err_capacity = err_capacity == 0 ? 8 : err_capacity * 2;
                all_errors = realloc(all_errors, sizeof(struct lex_error) * err_capacity);
            }
            all_errors[err_count].line_number = line_number;
            all_errors[err_count].character = error_char;
            err_count++;
        }

        for (int i = 0; i < line_token_count; i++)
        {
            if (count == capacity)
            {
                capacity = capacity == 0 ? 64 : capacity * 2;
                all_tokens = realloc(all_tokens, sizeof(struct token) * capacity);
            }
            all_tokens[count++] = line_tokens[i];
        }
        free(line_tokens);
    }

    bool read_failed = ferror(source_file);
    free(line);
    fclose(source_file);
    if (read_failed)
    {
        for (size_t i = 0; i < count; i++)
        {
            free(all_tokens[i].lexeme);
        }
        free(all_tokens);
        free(all_errors);
        return false;
    }

    if (count == capacity)
    {
        capacity += 1;
        all_tokens = realloc(all_tokens, sizeof(struct token) * capacity);
    }
    all_tokens[count].type = TOKEN_EOF;
    all_tokens[count].lexeme = NULL;
    all_tokens[count].line_number = line_number;
    count++;

    *tokens = all_tokens;
    *token_count = count;
    *errors = all_errors;
    *error_count = err_count;
    return true;
}

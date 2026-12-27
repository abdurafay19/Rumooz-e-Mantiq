#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include "interpreter.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[])
{
    if (!load_dfa("dfa.bin"))
    {
        return 1;
    }

    const char *source_path = argc > 1 ? argv[1] : "source.txt";

    struct token *tokens = NULL;
    size_t token_count = 0;
    struct lex_error *lex_errors = NULL;
    size_t lex_error_count = 0;

    if (!tokenize_file(source_path, &tokens, &token_count, &lex_errors, &lex_error_count))
    {
        printf("Error opening file '%s'.\n", source_path);
        return 1;
    }

    if (lex_error_count > 0)
    {
        printf("Lexical analysis failed: %zu error(s) found.\n", lex_error_count);
        for (size_t i = 0; i < lex_error_count; i++)
        {
            printf("  line %d: unexpected character '%c'\n", lex_errors[i].line_number, lex_errors[i].character);
        }

        for (size_t i = 0; i < token_count; i++)
        {
            free(tokens[i].lexeme);
        }
        free(tokens);
        free(lex_errors);
        return 1;
    }

    printf("Lexical analysis passed: %zu token(s).\n", token_count - 1);
    for (size_t i = 0; i + 1 < token_count; i++)
    {
        printf("  line %d: type=%d lexeme=\"%s\"\n", tokens[i].line_number, tokens[i].type, tokens[i].lexeme);
    }

    struct ast_node *program = NULL;
    struct syntax_error *parse_errors = NULL;
    size_t parse_error_count = 0;

    parse_program(tokens, token_count, &program, &parse_errors, &parse_error_count);

    int exit_code = 0;
    if (parse_error_count > 0)
    {
        printf("\nSyntax analysis failed: %zu error(s) found.\n", parse_error_count);
        for (size_t i = 0; i < parse_error_count; i++)
        {
            printf("  line %d: %s\n", parse_errors[i].line_number, parse_errors[i].message);
            free(parse_errors[i].message);
        }
        exit_code = 1;
    }
    else
    {
        printf("\nSyntax analysis passed. Parse tree:\n");
        print_ast(program, 0);

        struct semantic_error *sem_errors = NULL;
        size_t sem_error_count = 0;
        analyze_program(program, &sem_errors, &sem_error_count);

        if (sem_error_count > 0)
        {
            printf("\nSemantic analysis failed: %zu error(s) found.\n", sem_error_count);
            for (size_t i = 0; i < sem_error_count; i++)
            {
                printf("  line %d: %s\n", sem_errors[i].line_number, sem_errors[i].message);
                free(sem_errors[i].message);
            }
            exit_code = 1;
        }
        else
        {
            printf("\nSemantic analysis passed.\n");
            printf("\n--- program output ---\n");
            interpret(program);
        }
        free(sem_errors);
    }

    free(parse_errors);
    free_ast(program);

    for (size_t i = 0; i < token_count; i++)
    {
        free(tokens[i].lexeme);
    }
    free(tokens);
    free(lex_errors);

    return exit_code;
}

#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include "interpreter.h"

#include <ctype.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_PATH_LENGTH 4096

struct options
{
    bool show_tokens;
    bool show_ast;
    bool quiet;
    const char *source_path;
};

static void path_beside_executable(const char *program, char *path)
{
    ssize_t length = readlink("/proc/self/exe", path, MAX_PATH_LENGTH - 1);
    if (length < 0)
    {
        length = snprintf(path, MAX_PATH_LENGTH, "%s", program);
        length = length < MAX_PATH_LENGTH ? length : MAX_PATH_LENGTH - 1;
    }
    path[length] = '\0';

    char *slash = strrchr(path, '/');
    size_t directory_length = slash != NULL ? (size_t)(slash - path) + 1 : 0;
    snprintf(path + directory_length, MAX_PATH_LENGTH - directory_length, "dfa.bin");
}

static bool load_dfa_from_search_path(const char *program)
{
    char beside_executable[MAX_PATH_LENGTH];
    path_beside_executable(program, beside_executable);

    const char *override = getenv("RUMOOZ_DFA");
    const char *candidates[] = {override, beside_executable, "dfa.bin"};
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++)
    {
        if (candidates[i] != NULL && access(candidates[i], R_OK) == 0)
        {
            return load_dfa(candidates[i]);
        }
    }
    return load_dfa(override != NULL ? override : beside_executable);
}

static void print_usage(FILE *stream, const char *program)
{
    fprintf(stream,
            "Usage: %s [options] [file.rmz]\n"
            "\n"
            "Checks and runs a Rumooz-e-Mantiq program (default file: source.txt).\n"
            "\n"
            "Options:\n"
            "      --tokens  print every token after lexical analysis\n"
            "      --ast     print the syntax tree after parsing\n"
            "  -q, --quiet   print only program output and errors\n"
            "  -h, --help    show this help\n"
            "\n"
            "dfa.bin is searched for in $RUMOOZ_DFA, next to the executable,\n"
            "then in the current directory.\n",
            program);
}

static struct options parse_options(int argc, char *argv[])
{
    static const struct option long_options[] = {
        {"tokens", no_argument, NULL, 't'},
        {"ast", no_argument, NULL, 'a'},
        {"quiet", no_argument, NULL, 'q'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };

    struct options options = {.source_path = "source.txt"};
    int option;
    while ((option = getopt_long(argc, argv, "qh", long_options, NULL)) != -1)
    {
        switch (option)
        {
            case 't': options.show_tokens = true; break;
            case 'a': options.show_ast = true; break;
            case 'q': options.quiet = true; break;
            case 'h':
                print_usage(stdout, argv[0]);
                exit(0);
            default:
                print_usage(stderr, argv[0]);
                exit(2);
        }
    }

    if (argc - optind > 1)
    {
        print_usage(stderr, argv[0]);
        exit(2);
    }
    if (optind < argc)
    {
        options.source_path = argv[optind];
    }
    return options;
}

static void print_lex_errors(const struct lex_error *errors, size_t count)
{
    printf("Lexical analysis failed: %zu error(s) found.\n", count);
    for (size_t i = 0; i < count; i++)
    {
        unsigned char character = (unsigned char)errors[i].character;
        printf(isprint(character) ? "  line %d: unexpected character '%c'\n" : "  line %d: unexpected character '\\x%02X'\n",
               errors[i].line_number, character);
    }
}

static void print_tokens(const struct token *tokens, size_t count)
{
    for (size_t i = 0; i < count; i++)
    {
        printf("  line %d: type=%d lexeme=\"%s\"\n", tokens[i].line_number, tokens[i].type, tokens[i].lexeme);
    }
}

static bool check_syntax(struct token *tokens, size_t token_count, const struct options *options,
                         struct ast_node **program)
{
    struct syntax_error *errors = NULL;
    size_t error_count = 0;
    parse_program(tokens, token_count, program, &errors, &error_count);

    if (error_count > 0)
    {
        printf("Syntax analysis failed: %zu error(s) found.\n", error_count);
    }
    for (size_t i = 0; i < error_count; i++)
    {
        printf("  line %d: %s\n", errors[i].line_number, errors[i].message);
        free(errors[i].message);
    }
    free(errors);

    if (error_count == 0 && !options->quiet)
    {
        printf("Syntax analysis passed.\n");
    }
    if (error_count == 0 && options->show_ast)
    {
        print_ast(*program, 0);
    }
    return error_count == 0;
}

static bool check_semantics(struct ast_node *program, const struct options *options)
{
    struct semantic_error *errors = NULL;
    size_t error_count = 0;
    analyze_program(program, &errors, &error_count);

    if (error_count > 0)
    {
        printf("Semantic analysis failed: %zu error(s) found.\n", error_count);
    }
    for (size_t i = 0; i < error_count; i++)
    {
        printf("  line %d: %s\n", errors[i].line_number, errors[i].message);
        free(errors[i].message);
    }
    free(errors);

    if (error_count == 0 && !options->quiet)
    {
        printf("Semantic analysis passed.\n");
    }
    return error_count == 0;
}

static bool run_tokens(struct token *tokens, size_t token_count, const struct options *options)
{
    if (!options->quiet)
    {
        printf("Lexical analysis passed: %zu token(s).\n", token_count - 1);
    }
    if (options->show_tokens)
    {
        print_tokens(tokens, token_count - 1);
    }

    struct ast_node *program = NULL;
    bool passed = check_syntax(tokens, token_count, options, &program) && check_semantics(program, options);
    if (passed)
    {
        if (!options->quiet)
        {
            printf("\n--- program output ---\n");
        }
        interpret(program);
    }
    free_ast(program);
    return passed;
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, BUFSIZ);
    struct options options = parse_options(argc, argv);

    if (!load_dfa_from_search_path(argv[0]))
    {
        return 1;
    }

    struct token *tokens = NULL;
    size_t token_count = 0;
    struct lex_error *lex_errors = NULL;
    size_t lex_error_count = 0;

    if (!tokenize_file(options.source_path, &tokens, &token_count, &lex_errors, &lex_error_count))
    {
        printf("Error opening file '%s'.\n", options.source_path);
        return 1;
    }

    bool passed = false;
    if (lex_error_count > 0)
    {
        print_lex_errors(lex_errors, lex_error_count);
    }
    else
    {
        passed = run_tokens(tokens, token_count, &options);
    }

    for (size_t i = 0; i < token_count; i++)
    {
        free(tokens[i].lexeme);
    }
    free(tokens);
    free(lex_errors);

    return passed ? 0 : 1;
}

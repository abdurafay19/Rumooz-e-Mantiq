# Rumooz-e-Mantiq

A small programming language with its own compiler and interpreter, written from scratch in C — a DFA-based lexer, a recursive-descent parser, a semantic analyzer, and a tree-walking interpreter, with no parser-generator or external runtime.

## Features

- Types: `int`, `float`, `char`, `bool`, `string`, `array`
- Functions with parameters, return values, and direct recursion (no forward declarations, no void functions — every function must return a value)
- Arrays: literals, indexing (`a[i]`, `a[i] = x`), `append(arr, value)`, `remove(arr, index)`
- `input`/`output` statements
- Bilingual keywords: every keyword has an English form and a Romanized Urdu/Hindi form (Rumooz-e-Mantiq), usable interchangeably, even in the same statement
- One error-reporting policy across every stage: a stage reports either every error it found, or a clean pass plus its result — never a mix

## Example

```
adad factorial(adad n) {
    if (n <= 1) {
        return 1;
    } warna {
        bargard n * factorial(n - 1);
    }
}

silsila nums = [1, 2, 3];
append(nums, factorial(4));
khaarij nums;
```

Output: `[1, 2, 3, 24]`

## Keywords

| English | Rumooz-e-Mantiq |
|---|---|
| int | adad |
| float | kasr |
| char | harf |
| bool | mantiq |
| const | sabit |
| if | agar |
| else | warna |
| for | baraye |
| while | jabtak |
| return | bargard |
| string | matn |
| true | raast |
| false | drogh |
| array | silsila |
| input | dakhil |
| output | khaarij |

## Build

```
gcc -std=gnu11 -Wall -Wextra -o compiler lexer.c parser.c semantic.c interpreter.c main.c -lm
```

## Run

```
./compiler path/to/source.txt
```

Defaults to `source.txt` in the current directory if no path is given. The lexer's DFA is loaded from `dfa.bin`, so run the compiler from this directory (or copy `dfa.bin` alongside it).

## Project structure

- `lexer.c` / `lexer.h` — DFA-based tokenizer
- `parser.c` / `parser.h` — recursive-descent parser, builds the AST
- `semantic.c` / `semantic.h` — type checking, scoping, symbol table
- `interpreter.c` / `interpreter.h` — tree-walking interpreter, executes the AST
- `main.c` — driver wiring the four stages together
- `Transition Table.csv` / `csv_to_dfa.py` / `dfa.bin` — the lexer's DFA, authored as a CSV and compiled to a binary transition table
- `test_pass.txt` — fixture exercising every language construct, expected to pass all four stages
- `test_error_*.txt` — fixtures with deliberate lexical errors

## Known limitations

- No recursion-depth guard: very deep recursion (a few thousand calls) or very deep expression nesting can crash the process instead of failing cleanly.
- `LONG_MIN % -1` traps (SIGFPE) rather than producing a language-level error.
- Prefix `--`/`++` on a non-identifier (e.g. `--1`) doesn't parse.

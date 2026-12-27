# Rumooz-e-Mantiq

**A small bilingual (English and Romanized Urdu) programming language, written from scratch in C.**

[![CI](https://github.com/abdurafay19/Rumooz-e-Mantiq/actions/workflows/ci.yml/badge.svg)](https://github.com/abdurafay19/Rumooz-e-Mantiq/actions/workflows/ci.yml)
![Language: C](https://img.shields.io/badge/language-C-blue)

*Rumooz-e-Mantiq* means roughly "the symbols of logic". Every keyword has an English form and a Romanized Urdu form, and you can mix them freely, even in one statement. The lexer, parser, semantic analyzer and interpreter are all hand-written, with no parser generator or external runtime.

## Quick start

You need a C compiler (gcc or clang) and make, on Linux.

```sh
make
./build/rumooz examples/factorial.rmz
```

```text
Lexical analysis passed: 55 token(s).
Syntax analysis passed.
Semantic analysis passed.

--- program output ---
1
2
6
24
120
720
5040
40320
362880
3628800
```

| Option | Effect |
|---|---|
| `--tokens` | Print every token after lexical analysis |
| `--ast` | Print the syntax tree after parsing |
| `-q`, `--quiet` | Print only program output and errors |
| `-h`, `--help` | Show usage |

The lexer loads its table from `dfa.bin`. It looks at the `RUMOOZ_DFA` environment variable first, then next to the executable, then in the current directory.

## How it works

```mermaid
flowchart LR
    source["source (.rmz)"] --> lexer["DFA lexer"]
    lexer -->|tokens| parser["recursive-descent parser"]
    parser --> ast["AST"]
    ast --> semantic["semantic analysis"]
    semantic -->|checked AST| interpreter["tree-walking interpreter"]
    interpreter --> output["program output"]
    csv["transition_table.csv"] -->|csv_to_dfa.py| dfa["dfa.bin"]
    dfa -.->|loaded at startup| lexer
```

**DFA lexer.** The automaton is written by hand as a spreadsheet, `src/transition_table.csv`: one row per state (40), one column per input symbol class (37), and a final column naming the token each state accepts. `tools/csv_to_dfa.py` checks the table, takes the token numbers from the enum in `lexer.h`, and packs everything into the 1,525-byte `dfa.bin`. At run time the lexer walks that table, always taking the longest match, then checks each identifier against the keyword list.

**Recursive-descent parser.** Each precedence level has its own function, from assignment down to literals. When a statement is malformed, the parser records the error and carries on, so one run can report several mistakes.

**AST.** The parser builds a tree of nodes for declarations, statements and expressions. Use `--ast` to see it.

**Semantic analysis.** A walk over the tree checks types, scopes, `const`, function arguments and that every function returns a value on every path. Names live in one flat symbol table, where each entry records its scope depth.

**Tree-walking interpreter.** The checked tree is executed directly. Problems that only show up while running, such as division by zero, stop the program with a line number.

## Language tour

### Types

`int`, `float`, `char`, `bool`, `string` and `array`. An `int` is a 64-bit integer that wraps around on overflow. An `int` converts to a `float` automatically, but not the other way round.

```text
const int limit = 10;
float ratio = 2.5;
char grade = 'A';
bool ready = true;
string name = "Rumooz";
output limit * ratio;
```

```text
25
```

Strings support the escapes `\n`, `\"` and `\\`.

### Functions

Functions take typed parameters and can call themselves. There are no forward declarations and no void functions: every function must return a value. This example mixes both keyword sets:

```text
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

```text
[1, 2, 3, 24]
```

### Arrays

Arrays have literals, indexing, `append(array, value)` and `remove(array, index)`, which returns the removed element.

```text
array values = [10, 20];
append(values, 30);
values[0] = 5;
output values;
output remove(values, 1);
output values[1];
```

```text
[5, 20, 30]
20
30
```

### Input and output

`output` prints one value and a newline. `input` reads into a variable that is already declared.

```text
output "Your name?";
string name;
input name;
output name;
```

With `Rafay` typed as input:

```text
Your name?
Rafay
```

### Operators

| Kind | Operators |
|---|---|
| Arithmetic | `+` `-` `*` `/` `%` `^` (power) |
| Comparison | `<` `<=` `>` `>=` `==` `!=` |
| Logical | `&&` `\|\|` `!` |
| Assignment | `=` and postfix `++` `--` |

### Keywords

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

There are more programs in [`examples/`](examples), including the fully bilingual [`bilingual.rmz`](examples/bilingual.rmz).

## Error policy

Every checking stage follows one rule: it reports either every error it found, or a clean pass, never a mix. A stage only runs if the one before it passed, so a program with errors never starts executing.

```text
int total = "five";
output missing;
bool ready = 1 && true;
```

```text
Lexical analysis passed: 15 token(s).
Syntax analysis passed.
Semantic analysis failed: 3 error(s) found.
  line 1: cannot initialize 'total' of type int with a value of type string
  line 2: use of undeclared identifier 'missing'
  line 3: logical operator requires bool operands, got int
```

A runtime error stops at the first problem and goes to stderr. The exit code is 0 on success, 1 for any error in the program and 2 for a bad command line.

## Known limitations

- A `for` initializer can't declare a variable. `for (int i = 0; ...)` fails, so declare `i` before the loop.
- Syntax errors are reported at the next token's line, so a missing `;` is usually reported on the following line.
- The lexer reports only the first bad character on each line.
- Recursion stops with a clean error at 1,000 nested calls, or sooner for functions with very deep nesting.
- Extremely deep expression nesting, such as many thousands of parentheses, can still crash the parser.
- `&&` and `||` always evaluate both sides, so `i < n && a[i] > 0` can still go out of bounds.
- Unary minus binds tighter than `^`, so `-2 ^ 2` is `4`.
- Prefix `++` and `--` don't exist, so `--1` doesn't parse.
- Elements of an array parameter, or of an array created as `[]`, have no static type. Copy one into a typed variable before doing arithmetic: `int value = values[i];`.
- There is no comment syntax, and source files are ASCII only.

## Project structure

```text
src/        lexer, parser, semantic analyzer, interpreter, driver, and the DFA table
tools/      csv_to_dfa.py, which compiles transition_table.csv into dfa.bin
examples/   short programs to try
tests/      .rmz fixtures with their expected output, and run_tests.sh
```

## Testing

```sh
make test      # run every fixture in tests/
make examples  # run every example program
make dfa       # regenerate src/dfa.bin from the CSV
```

Each fixture's stdout, stderr and exit code are compared with its `.expected` file. A `.in` file supplies stdin and an `.args` file supplies command-line options. After an intended change in output, run `./tests/run_tests.sh --update` and review the diff. CI builds with `-Werror` and runs the suite on every push and pull request.

## Roadmap

- RV32I code generation backend, to compile Rumooz-e-Mantiq to RISC-V and run it on [the RV32IM core I'm building](https://github.com/abdurafay19/rv32im-pcpi-spec)
- Declarations in `for` initializers
- Short-circuit `&&` and `||`
- Comments

## Author

**Abdul Rafay**, CS student at ITU and Computer Architecture TA.
[LinkedIn](https://www.linkedin.com/in/abdurafay19/) · [GitHub](https://github.com/abdurafay19)

Rumooz-e-Mantiq began as a group compiler course project with Zain, Hassan and Hasnain.

## License

All rights reserved. The code is published for viewing and educational reference only, and may not be submitted for academic credit by anyone else. See [LICENSE](LICENSE).

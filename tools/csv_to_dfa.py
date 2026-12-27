#!/usr/bin/env python3
"""Compile the DFA transition-table CSV into the compact binary format
the lexer loads at startup.

Binary layout:
    magic        5 bytes   b"SMRTL"
    transition   num_states * num_symbols bytes, row-major, 0xFF = reject
    accept       num_states bytes, 0xFF = not accepting, else token_type value

No version, no num_states, no num_symbols in the file — those are fixed/
known on the C side instead (#define STATES/INPUTS). Just magic, then the
transition grid, then one accept byte per state.

Column order (which CSV column is "symbol N") is NOT stored in the binary.
It's implicit: whatever order the CSV's input columns are in is the order
the lexer's char-to-symbol table must agree with. Re-run with --summary
after editing the CSV to double check that order before wiring it in.

Token values aren't hardcoded here: they're parsed straight out of the
`enum token_type { ... }` block in src/lexer.h, in declaration order, so the
accept column's token names (e.g. "NOT_EQUAL") always resolve to whatever
value that enum constant currently has. Add a token to the enum and the
CSV can reference it immediately; typo it and this script tells you.

Usage:
    python3 tools/csv_to_dfa.py src/transition_table.csv -o src/dfa.bin
    python3 tools/csv_to_dfa.py src/transition_table.csv --no-write --summary
"""

import argparse
import csv
import re
import sys
from pathlib import Path

SRC_DIR = Path(__file__).resolve().parent.parent / "src"

MAGIC = b"SMRTL"
REJECT = 0xFF
NOT_ACCEPTING = 0xFF


def parse_token_enum(lexer_path):
    text = open(lexer_path, encoding="utf-8").read()
    m = re.search(r"enum\s+token_type\s*\{(.*?)\}", text, re.S)
    if not m:
        raise CsvFormatError(f"couldn't find 'enum token_type {{ ... }}' in {lexer_path}")
    body = re.sub(r"//.*", "", m.group(1))
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    names = [n.strip() for n in body.split(",") if n.strip()]
    if not names:
        raise CsvFormatError(f"enum token_type in {lexer_path} appears to be empty")
    return {name: value for value, name in enumerate(names)}


class CsvFormatError(Exception):
    pass


def load_table(csv_path, num_states, num_symbols):
    with open(csv_path, newline="", encoding="utf-8") as f:
        rows = list(csv.reader(f))

    expected_cols = 1 + num_symbols + 1  # State, N symbol columns, Accepts
    expected_rows = 1 + num_states       # header + one row per state

    if not rows:
        raise CsvFormatError("CSV file is empty")

    header = rows[0]
    if len(header) != expected_cols:
        raise CsvFormatError(
            f"header has {len(header)} columns, expected {expected_cols} "
            f"(1 state column + {num_symbols} symbol columns + 1 accept column)"
        )
    if header[0].strip().lower() != "state" or header[-1].strip().lower() != "accepts":
        raise CsvFormatError(
            f"header must start with 'State' and end with 'Accepts', got "
            f"{header[0]!r} ... {header[-1]!r}"
        )

    symbol_labels = header[1:-1]

    data_rows = rows[1:]
    if len(data_rows) != num_states:
        raise CsvFormatError(
            f"found {len(data_rows)} state rows, expected {num_states}"
        )

    return symbol_labels, data_rows, expected_cols


def compile_dfa(csv_path, lexer_path, num_states, num_symbols):
    token_values = parse_token_enum(lexer_path)
    symbol_labels, data_rows, expected_cols = load_table(csv_path, num_states, num_symbols)

    transition = bytearray(num_states * num_symbols)
    accept = bytearray(num_states)

    for row_idx, row in enumerate(data_rows):
        csv_line_no = row_idx + 2  # +1 for header, +1 for 1-indexing
        if len(row) != expected_cols:
            raise CsvFormatError(
                f"line {csv_line_no}: row has {len(row)} columns, expected {expected_cols} "
                f"(check for a dropped trailing comma)"
            )

        state_field = row[0].strip()
        try:
            state_id = int(state_field)
        except ValueError:
            raise CsvFormatError(
                f"line {csv_line_no}: state column is {state_field!r}, expected an integer"
            )
        if state_id != row_idx:
            raise CsvFormatError(
                f"line {csv_line_no}: state column says {state_id}, "
                f"but this is row {row_idx} of the table (rows must be in order, 0..{num_states - 1})"
            )

        for col_idx in range(num_symbols):
            cell = row[1 + col_idx].strip()
            if cell == "":
                transition[state_id * num_symbols + col_idx] = REJECT
                continue
            try:
                target = int(cell)
            except ValueError:
                raise CsvFormatError(
                    f"line {csv_line_no}, column {symbol_labels[col_idx]!r}: "
                    f"{cell!r} is not an integer state number"
                )
            if not (0 <= target < num_states):
                raise CsvFormatError(
                    f"line {csv_line_no}, column {symbol_labels[col_idx]!r}: "
                    f"target state {target} is out of range 0..{num_states - 1}"
                )
            transition[state_id * num_symbols + col_idx] = target

        accept_name = row[-1].strip()
        if accept_name == "":
            accept[state_id] = NOT_ACCEPTING
        elif accept_name in token_values:
            accept[state_id] = token_values[accept_name]
        else:
            raise CsvFormatError(
                f"line {csv_line_no}: accept column names {accept_name!r}, "
                f"which is not a token_type in {lexer_path}. "
                f"Known tokens: {', '.join(token_values)}"
            )

    return symbol_labels, token_values, bytes(transition), bytes(accept)


def write_binary(out_path, transition, accept):
    with open(out_path, "wb") as f:
        f.write(MAGIC)
        f.write(transition)
        f.write(accept)


def print_summary(symbol_labels, token_values, num_states, num_symbols, transition, accept):
    print(f"symbol columns ({num_symbols}), in the order the lexer's char-to-symbol")
    print("table must match:")
    for i, label in enumerate(symbol_labels):
        print(f"  {i:2d}: {label}")
    print()
    value_to_name = {v: k for k, v in token_values.items()}
    print(f"states ({num_states}) and their accept token, if any:")
    for s in range(num_states):
        a = accept[s]
        tag = value_to_name[a] if a != NOT_ACCEPTING else "-"
        out_edges = sum(1 for c in range(num_symbols) if transition[s * num_symbols + c] != REJECT)
        print(f"  state {s:2d}: accept={tag:<22} outgoing_edges={out_edges}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("csv_path", help="path to the transition table CSV")
    ap.add_argument("-o", "--output", default=str(SRC_DIR / "dfa.bin"), help="output binary path (default: src/dfa.bin)")
    ap.add_argument("--lexer", default=str(SRC_DIR / "lexer.h"), help="path to lexer.h, used to resolve token names (default: src/lexer.h)")
    ap.add_argument("--states", type=int, default=40, help="expected number of states (default: 40)")
    ap.add_argument("--symbols", type=int, default=37, help="expected number of input-symbol columns (default: 37)")
    ap.add_argument("--summary", action="store_true", help="print a human-readable summary after compiling")
    ap.add_argument("--no-write", action="store_true", help="validate only, don't write the binary file")
    args = ap.parse_args()

    try:
        symbol_labels, token_values, transition, accept = compile_dfa(
            args.csv_path, args.lexer, args.states, args.symbols
        )
    except CsvFormatError as e:
        print(f"error: {e}", file=sys.stderr)
        sys.exit(1)

    if not args.no_write:
        write_binary(args.output, transition, accept)
        size = len(MAGIC) + len(transition) + len(accept)
        print(
            f"wrote {args.output} ({size} bytes: {len(MAGIC)} magic + "
            f"{len(transition)} transition + {len(accept)} accept)"
        )

    if args.summary:
        print_summary(symbol_labels, token_values, args.states, args.symbols, transition, accept)


if __name__ == "__main__":
    main()

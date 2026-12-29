<p align="center">
  <img src="assets/logo.svg" width="96" alt="LR Compiler logo">
</p>

<h1 align="center">LR Compiler</h1>

Write the rules of a small language, and this program builds a compiler for it: it works out the LR parsing table, turns strings into code, runs them, and shows every step.

![The visualizer partway through 2 * (3 + 1.5) ^ 2 - 8: the tree so far, the timeline of steps, the parsing table with the cell in use circled, and the code made so far](assets/screenshot.png)

## Try it

**In a browser:** open [`LR Compiler/visualizer/index.html`](LR%20Compiler/visualizer/index.html). It is one file, needs no internet, and runs the same C++ code as the command line program.

Type a string, or press **Edit** to change the rules. Press Play to watch, or use the arrow keys to step.

**On the command line:** `run.cmd` builds the program and starts it.

```
LR_Compiler                              choose from the languages in grammars/
LR_Compiler <grammar.txt>                print the rules and table
LR_Compiler <grammar.txt> "<string>"     compile a string, showing each step
LR_Compiler <grammar.txt> "<string>" -q  leave out the steps
LR_Compiler <grammar.txt> "<string>" -r  only run it, printing the output
```

Use `-f <file>` in place of the string to compile a file.

```
> LR_Compiler grammars\2-calculator.txt "2 * (3 + 1)" -r
8
> LR_Compiler grammars\3-statements.txt -f examples\primes.txt -r
2
3
5
...
```

```
> LR_Compiler grammars\1-language-1.txt "i + * i" -q

  i + * i
      ^
"*" cannot come here. Expected: (, i
Your string was rejected
```

## Write a language

Each language is a text file in `LR Compiler/grammars`:

```
# name: Language 1
# try: i+i*(i-i)
E -> E + T | E - T | T
T -> T * F | T / F | F
F -> ( E ) | i
```

- Names left of an arrow are rules. Everything else is a symbol to read.
- `num` matches any number, `id` any word, and `empty` nothing at all.
- Put quotes around a symbol that is part of the notation, such as `'|'`.

### Say what it does

After `=>`, a rule can say which instructions it becomes. They run on a machine with one stack of numbers:

```
Sum       -> Sum + Product         => $1 $3 add
Atom      -> num                   => push $1
Statement -> while Test { Program } => top: $2 jumpzero done $4 jump top done:
```

- `$1` is the code of the rule's first part, `$2` the second, and so on. A rule with no `=>` uses the code of its parts in order.
- `push $1`, `load $1` and `store $1` use the text that was read: a number, or a variable's name.
- `add`, `subtract`, `multiply`, `divide`, `power`, `less` and `equal` replace the top two values with one. `negate` changes the top value and `print` takes it off and shows it.
- `name:` marks a place. `jump name` goes there, and `jumpzero name` goes there if the top value is 0.
- If a value is left at the end, it is printed. That is how the calculator gives its answer.

## How it works

1. **Items.** Starting from the first rule, it finds every state the parser can be in: which rules could be in progress, and how far through each one is.
2. **Lookaheads.** For each finished rule it works out which symbols may come next, so it knows when to reduce. States that differ only in lookaheads are merged, which makes this an LALR(1) table.
3. **Parsing.** It reads the string left to right with a stack. *Shift* moves a symbol onto the stack; *reduce* replaces the right side of a rule with its left side, which adds a node to the tree.
4. **Code.** Walking the finished tree, it writes out each rule's instructions, and then runs them.

If a cell of the table could hold two actions, that is reported as a conflict. A shift is chosen over a reduction, and an earlier rule over a later one. The "Ambiguous if" language shows a famous example.

## Build and test

`run.cmd` uses `g++` if it is installed, or else the compiler from `pip install ziglang`. From the `LR Compiler` folder:

```
python -m ziglang c++ -std=c++17 -o tests.exe tests/tests.cpp lr.cpp
tests.exe
python visualizer/build.py
```

The tests check, among other things, that the table generated for Language 1 is identical to the one typed in by hand in the first version of this program.

## Credits

Original program designed by Everette & Abraham. The visualizer uses the [Spline Sans](https://github.com/SorkinType/SplineSans) typefaces.

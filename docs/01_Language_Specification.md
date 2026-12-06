# Phase 1: SigmaLang Language Specification and Grammar Design

**Language name:** SigmaLang  **File extension:** `.sg`  **Course:** CS4031 Compiler Construction

SigmaLang is a small, statically typed, block-structured language. Its structure is similar to C, so it is easy to read, but it has its own English keywords so programs read almost like sentences (`when ... otherwise`, `repeat`, `aslongas`, `show`, `take`, `give`).

---

## 1. A first program

```
@@ SigmaLang sample: eligibility check
program Sigma {

    func flag isAdult(num age) {
        give age >= 18;
    }

    main {
        num age = 20;
        text name = "Ali";

        when (isAdult(age)) {
            show("Eligible: ", name);
        } otherwise {
            show("Not eligible");
        }
    }
}
```

Every program is `program <Name> { <functions> main { ... } }`. Functions are written before `main`.

---

## 2. Lexical elements

### 2.1 Keywords (reserved words)

| Keyword | Meaning | C equivalent |
|---|---|---|
| `program` | start of a program | none |
| `main` | entry block | `main()` |
| `func` | function definition | none |
| `give` | return a value | `return` |
| `num` | integer type | `int` |
| `decimal` | floating-point type | `float` |
| `letter` | character type | `char` |
| `text` | string type | `char*` / `string` |
| `flag` | boolean type | `bool` |
| `none` | no value (function return type) | `void` |
| `true`, `false` | boolean literals | `true`, `false` |
| `when` | conditional | `if` |
| `otherwise` | else branch | `else` |
| `choose` | switch | `switch` |
| `option` | case label | `case` |
| `fallback` | default label | `default` |
| `stop` | leave a loop or `choose` | `break` |
| `skip` | next loop iteration | `continue` |
| `repeat` | counted loop | `for` |
| `aslongas` | condition loop | `while` |
| `do` | body-first loop (`do ... aslongas`) | `do ... while` |
| `show` | output | `printf` |
| `take` | input | `scanf` |
| `and`, `or`, `not` | logical operators | `&&`, `\|\|`, `!` |

Reserved words cannot be used as identifiers. For example the scanner always returns `SHOW` for the lexeme `show`, never `ID`.

### 2.2 Identifiers and naming rules

- Start with a letter or underscore, then letters, digits or underscores: `[A-Za-z_][A-Za-z0-9_]*`
- Case-sensitive (`age` and `Age` are different).
- At most 31 characters; longer names are a lexical error.
- Convention: camelCase for variables and functions (`totalMarks`, `isAdult`).

### 2.3 Literals

| Literal | Regular expression | Examples |
|---|---|---|
| integer (`num`) | `[0-9]+` | `0`, `42`, `2026` |
| decimal (`decimal`) | `[0-9]+\.[0-9]+` | `3.14`, `0.5` |
| character (`letter`) | `'([^'\\\n]\|\\.)'` | `'a'`, `'\n'` |
| string (`text`) | `"([^"\\\n]\|\\.)*"` | `"Hello"`, `"Line\n"` |
| boolean (`flag`) | `true\|false` | `true` |

### 2.4 Operators

| Class | Operators |
|---|---|
| Arithmetic | `+` `-` `*` `/` `%` and unary `-` |
| Relational | `>` `<` `>=` `<=` `==` `!=` |
| Logical | `and` `or` `not` |
| Assignment | `=` `+=` `-=` `*=` `/=` `%=` |

### 2.5 Delimiters and punctuation

`;` ends a statement, `,` separates items, `( )` group expressions and parameters, `{ }` delimit blocks and array initialisers, `[ ]` index arrays, `:` follows an `option` / `fallback` label.

### 2.6 Comments and white space

- Single-line comment: `@@ text until end of line`
- Multi-line comment: `@* any text, over several lines *@`
- Spaces, tabs and newlines only separate tokens and are otherwise ignored.

---

## 3. Data types and semantics

| Type | Size (target machine) | Default value | Example |
|---|---|---|---|
| `num` | 4 bytes, signed | `0` | `num age = 20;` |
| `decimal` | 4 bytes, floating | `0.0` | `decimal pi = 3.14;` |
| `letter` | 1 byte | `'\0'` | `letter grade = 'A';` |
| `text` | pointer to string | `""` | `text name = "Ali";` |
| `flag` | 1 byte (0 / 1) | `false` | `flag ok = true;` |

**Typing rules (checked in Phase 4):**
1. Every variable must be declared before use, and cannot be declared twice in the same scope.
2. Arithmetic `+ - * /` needs numeric operands (`num`, `decimal`, `letter`). If one operand is `decimal`, the other is converted to `decimal` (implicit widening); the result is `decimal`, otherwise `num`.
3. `%` needs two `num` operands.
4. `+` on two `text` values means concatenation (operator overloading): `"Hi " + name`.
5. Relational operators need two numeric operands (or two `text` for `==` / `!=`); the result is `flag`.
6. `and`, `or`, `not` need `flag` operands; the result is `flag`.
7. Conditions of `when`, `repeat`, `aslongas` must be `flag`.
8. Assignment: the value type must equal the variable type, except `num → decimal` (widening) which is converted automatically. `decimal → num` is an error (no silent narrowing).
9. Array index must be `num`. Array size must be a positive integer literal.
10. A call must match a function's number and types of arguments. Functions may be **overloaded** (same name, different parameter types); the compiler picks the version whose parameter types match.
11. `give expr;` must match the function's return type; a `none` function uses `give;`.
12. `stop` is only allowed inside a loop or `choose`; `skip` only inside a loop.

**Scope rules:** Block-structured, static (lexical) scoping. Each `{ }` block opens a new scope; an inner declaration may hide an outer one. Function names live in the global scope.

---

## 4. Statements and constructs

| Construct | SigmaLang syntax |
|---|---|
| Declaration | `num x;` `num x = 5;` |
| Assignment | `x = x + 1;` `x += 2;` |
| If | `when (cond) { ... }` |
| If-else | `when (cond) { ... } otherwise { ... }` |
| Else-if / nested if | `when (a) { ... } otherwise when (b) { ... } otherwise { ... }` |
| Switch-case | `choose (x) { option 1: ... stop; option 2: ... stop; fallback: ... }` |
| For loop | `repeat (num i = 0; i < 5; i += 1) { ... }` |
| While loop | `aslongas (cond) { ... }` |
| Do-while loop | `do { ... } aslongas (cond);` |
| Function definition | `func num add(num a, num b) { give a + b; }` |
| Function call | `add(2, 3)` |
| Array declaration | `num marks[3];` |
| Array initialisation | `num marks[3] = {70, 85, 90};` |
| Array access | `marks[i] = 50;` `show(marks[0]);` |
| Output | `show("Total: ", total);` (any number of arguments, printed then newline) |
| Input | `take(age);` `take(marks[i]);` |
| Break / continue | `stop;` `skip;` |

Blocks `{ }` are **mandatory** after `when`, `otherwise`, `repeat`, `aslongas` and `do`. This is a deliberate design choice that removes the dangling-else ambiguity (Section 7).

---

## 5. Formal grammar (BNF)

Terminals are in `UPPER_CASE` (token names) or quoted; non-terminals are in `<angle brackets>`. `ε` is the empty string.

```bnf
<program>       ::= PROGRAM ID "{" <func_list> <main_block> "}"

<func_list>     ::= <func_list> <func_def> | ε
<func_def>      ::= FUNC <type> ID "(" <param_opt> ")" <block>
<param_opt>     ::= <param_list> | ε
<param_list>    ::= <param_list> "," <param> | <param>
<param>         ::= <type> ID | <type> ID "[" "]"
<main_block>    ::= MAIN <block>

<type>          ::= NUM | DECIMAL | LETTER | TEXT | FLAG | NONE

<block>         ::= "{" <stmt_list> "}"
<stmt_list>     ::= <stmt_list> <stmt> | ε

<stmt>          ::= <decl> ";"
                  | <assign> ";"
                  | <call> ";"
                  | <if_stmt>
                  | <switch_stmt>
                  | <for_stmt>
                  | <while_stmt>
                  | <do_while_stmt> ";"
                  | SHOW "(" <arg_list> ")" ";"
                  | TAKE "(" <lvalue> ")" ";"
                  | GIVE <expr> ";" | GIVE ";"
                  | STOP ";" | SKIP ";"
                  | <block>

<decl>          ::= <type> ID
                  | <type> ID "=" <expr>
                  | <type> ID "[" INT_LIT "]"
                  | <type> ID "[" INT_LIT "]" "=" "{" <arg_list> "}"

<assign>        ::= <lvalue> <assign_op> <expr>
<assign_op>     ::= "=" | "+=" | "-=" | "*=" | "/=" | "%="
<lvalue>        ::= ID | ID "[" <expr> "]"

<if_stmt>       ::= WHEN "(" <expr> ")" <block>
                  | WHEN "(" <expr> ")" <block> OTHERWISE <block>
                  | WHEN "(" <expr> ")" <block> OTHERWISE <if_stmt>

<switch_stmt>   ::= CHOOSE "(" <expr> ")" "{" <case_list> <default_opt> "}"
<case_list>     ::= <case_list> <case> | <case>
<case>          ::= OPTION <case_label> ":" <stmt_list>
<case_label>    ::= INT_LIT | "-" INT_LIT | CHAR_LIT
<default_opt>   ::= FALLBACK ":" <stmt_list> | ε

<for_stmt>      ::= REPEAT "(" <for_init> ";" <expr> ";" <assign> ")" <block>
<for_init>      ::= <decl> | <assign>
<while_stmt>    ::= ASLONGAS "(" <expr> ")" <block>
<do_while_stmt> ::= DO <block> ASLONGAS "(" <expr> ")"

<call>          ::= ID "(" <arg_opt> ")"
<arg_opt>       ::= <arg_list> | ε
<arg_list>      ::= <arg_list> "," <expr> | <expr>

<expr>          ::= <expr> OR <expr>
                  | <expr> AND <expr>
                  | NOT <expr>
                  | <expr> <relop> <expr>
                  | <expr> "+" <expr> | <expr> "-" <expr>
                  | <expr> "*" <expr> | <expr> "/" <expr> | <expr> "%" <expr>
                  | "-" <expr>
                  | "(" <expr> ")"
                  | <primary>
<relop>         ::= "<" | ">" | "<=" | ">=" | "==" | "!="
<primary>       ::= INT_LIT | FLOAT_LIT | CHAR_LIT | STRING_LIT | TRUE | FALSE
                  | ID | ID "[" <expr> "]" | <call>
```

The `<expr>` rule above is intentionally written in the short, **ambiguous** form. Section 6 gives the precedence and associativity that make it unambiguous; Section 7.2 shows the equivalent unambiguous (layered) grammar.

---

## 6. Operator precedence and associativity

From **lowest** to **highest** precedence:

| Level | Operators | Associativity |
|---|---|---|
| 1 | `or` | left |
| 2 | `and` | left |
| 3 | `not` | right (unary) |
| 4 | `==` `!=` | non-associative |
| 5 | `<` `>` `<=` `>=` | non-associative |
| 6 | `+` `-` | left |
| 7 | `*` `/` `%` | left |
| 8 | unary `-` | right |
| 9 | `( )`, function call, `[ ]` | (highest) |

Examples:
- `a + b * c` means `a + (b * c)` (level 7 binds tighter than level 6).
- `a - b - c` means `(a - b) - c` (left associative).
- `not a and b` means `(not a) and b`.
- `a < b < c` is a **syntax error** (relational operators are non-associative), which prevents a common logic bug.

In the Bison parser these rules are written as `%left`, `%right` and `%nonassoc` declarations.

---

## 7. Ambiguities and how they are resolved

### 7.1 Expression ambiguity

With `<expr> ::= <expr> "+" <expr> | <expr> "*" <expr> | ...`, the string `id + id * id` has two parse trees:

```
     +                     *
    / \                   / \
  id   *                 +   id
      / \               / \
    id   id           id   id
 (correct)         (wrong: (id+id)*id)
```

**Resolution:** the precedence and associativity table in Section 6. An LALR parser generator uses it to choose *shift* or *reduce* in each conflict, which always picks the left tree.

### 7.2 The same grammar without ambiguity (layered form)

The precedence table is equivalent to this unambiguous grammar, one non-terminal per level:

```bnf
<expr>    ::= <expr> OR <and_e> | <and_e>
<and_e>   ::= <and_e> AND <not_e> | <not_e>
<not_e>   ::= NOT <not_e> | <eq_e>
<eq_e>    ::= <rel_e> ("==" | "!=") <rel_e> | <rel_e>
<rel_e>   ::= <add_e> ("<" | ">" | "<=" | ">=") <add_e> | <add_e>
<add_e>   ::= <add_e> ("+" | "-") <mul_e> | <mul_e>
<mul_e>   ::= <mul_e> ("*" | "/" | "%") <unary> | <unary>
<unary>   ::= "-" <unary> | <primary>
<primary> ::= literal | ID | ID "[" <expr> "]" | <call> | "(" <expr> ")"
```

This layered form is used in the report for the hand-built FIRST/FOLLOW, LL(1) and LR tables (after left recursion is removed for the LL(1) version).

### 7.3 Dangling else

In C, `if (a) if (b) s1; else s2;` is ambiguous: the `else` could belong to either `if` (two parse trees, see Lecture 5, slide 9).

**Resolution in SigmaLang:** braces are mandatory, so the same idea must be written either as

```
when (a) { when (b) { s1; } otherwise { s2; } }     @@ else belongs to inner when
```
or
```
when (a) { when (b) { s1; } } otherwise { s2; }     @@ else belongs to outer when
```

Every `otherwise` is followed by a `{` or by another `when`, and each `when` closes its block before `otherwise`, so there is only one parse tree. (Languages such as Go, Rust and Swift use the same solution.) The report also shows the classic grammar-level fix (`matchedStmt` / `openStmt`) for comparison.

### 7.4 Statements starting with an identifier

`x = 5;` (assignment) and `f(5);` (call) both start with `ID`. This is not an ambiguity: the token after `ID` (`=`/`[` versus `(`) decides, which an LALR(1) parser does with its one-token lookahead.

---

## 8. Chomsky classification (with justification)

| Part of the language | Chomsky type | Justification |
|---|---|---|
| Tokens (identifiers, numbers, strings, operators) | **Type 3, regular** | Each token is described by a regular expression (Section 2) and recognised by a finite automaton. No counting or nesting is needed. |
| Program structure (blocks, expressions, statements) | **Type 2, context-free** | Every production has exactly one non-terminal on the left (`A → α`). The language needs balanced nesting (`{ { } }`, `( ( ) )`), which is like `aⁿbⁿ`; by the pumping lemma this is **not regular**, so the grammar must be at least Type 2. |
| Typing and declaration rules (declare before use, matching argument types) | **Type 1, context-sensitive** in principle | Whether `x = 5;` is valid depends on a declaration elsewhere (context). CFGs cannot express this, so these rules are checked by the semantic analyser (Phase 4) using a symbol table instead of the grammar. |

So: **the SigmaLang grammar is a context-free grammar (Type 2)**, its lexical structure is regular (Type 3), and the context-sensitive rules are enforced in semantic analysis.

The grammar is also **LALR(1)**: Bison builds the parser from it with no unresolved conflicts (the expression conflicts are resolved by the precedence declarations).

---

## 9. Compiler architecture

```
 source.sg
    │
    ▼
┌──────────────────────────┐  tokens   ┌──────────────────────────┐
│ Phase 2: Lexical analyzer│ ────────► │ Phase 3: Syntax analyzer │
│  lexer.l (Flex)          │ ◄──────── │  parser.y (Bison, LALR1) │
│  regex → DFA, buffering  │ yylex()   │  builds the AST          │
└──────────────────────────┘           └────────────┬─────────────┘
           ▲                                        │ AST
           │                                        ▼
           │                         ┌───────────────────────────────┐
           │                         │ Phase 4: Semantic analysis    │
           └───── Symbol table ◄───► │  scopes, type checking, SDT   │
              (symtab.c, shared)     │  → annotated (decorated) AST  │
                                     └───────────────┬───────────────┘
                                                     ▼
                                     ┌───────────────────────────────┐
                                     │ Phase 5: Intermediate code    │
                                     │  three-address code (TAC)     │
                                     └───────────────┬───────────────┘
                                                     ▼
                                     ┌───────────────────────────────┐
                                     │ Phase 6: Optimizer            │
                                     │  basic blocks, CFG, DAG,      │
                                     │  folding, CSE, DCE, loops     │
                                     └───────────────┬───────────────┘
                                                     ▼
                                     ┌───────────────────────────────┐
                                     │ Phase 7: Target code gen      │
                                     │  Sigma register machine (SRM) │
                                     │  instruction selection, cost, │
                                     │  register allocation          │
                                     └───────────────┬───────────────┘
                                                     ▼
                                   target.asm  ──►  SRM simulator (live run)
```

| Component | File(s) | Job |
|---|---|---|
| Lexer | `src/lexer.l` | Regular expressions → tokens; skips comments/white space; reports lexical errors with line numbers. |
| Parser | `src/parser.y` | LALR(1) grammar with precedence rules; builds the AST; reports syntax errors. |
| AST | `src/ast.c/.h` | Tree node definitions, construction and printing. |
| Symbol table | `src/symtab.c/.h` | Scoped table (stack of scopes) for variables and functions. |
| Semantic analyser | `src/semantic.c` | Declarations, scopes, type checking, conversions, overloading, function checks. |
| TAC generator | `src/tac.c` | Translates the annotated AST into three-address code (quadruples). |
| Optimizer | `src/optimize.c` | Basic blocks, CFG, DAG and the optimisation passes; prints before/after. |
| Code generator | `src/codegen.c` | TAC → Sigma register machine instructions with register allocation. |
| Simulator | `src/vm.c` | Executes the generated target code for the live demo. |
| Driver | `src/main.c` | Command-line options to show the output of each phase. |

Error handling: each phase reports errors as `file:line: phase error: message`, keeps going where it safely can (to report several errors at once), and stops before code generation if any error was found.

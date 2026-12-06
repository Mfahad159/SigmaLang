# SigmaLang compiler (`sigmac`)

CS4031 Compiler Construction semester project. SigmaLang is our own language (files end in `.sg`); `sigmac` compiles it through all seven phases.

## Folder layout

| Path | What it is |
|---|---|
| `docs/01_Language_Specification.md` | Phase 1: keywords, types, BNF grammar, precedence, ambiguities, Chomsky class, architecture |
| `src/lexer.l` | Phase 2: Flex lexical analyzer |
| `src/parser.y` | Phase 3: Bison LALR(1) parser that builds the AST |
| `src/ast.h`, `src/ast.c` | Syntax tree nodes and tree printer |
| `src/symtab.c/.h` | Phase 4: scoped symbol table (stack of scopes) |
| `src/semantic.c/.h` | Phase 4: type checking, conversions, overloading, function and scope checks |
| `src/tac.c/.h` | Phase 5: three-address code generator (quadruples, triples) |
| `src/optimize.c/.h` | Phase 6: basic blocks, CFG, DAG, local/global/loop optimizations |
| `src/main.c` | The `sigmac` driver (command-line options per phase) |
| `examples/*.sg` | Sample programs (`err_*.sg` contain deliberate errors) |
| `build/` | Generated files: `lex.yy.c`, `parser.tab.c/.h`, `parser.output` (all LALR states) |
| `Reference slides/`, `Slides_Markdown/` | Course lectures and their Markdown versions |

## Build and run (inside WSL Ubuntu)

```bash
cd /mnt/c/Users/FAHAD/Desktop/CC/SigmaLang     # or wherever the folder is
make                                            # runs bison + flex + gcc
./sigmac examples/02_all_features.sg            # check a program
./sigmac --tokens examples/01_hello.sg          # Phase 2: token stream
./sigmac --ast examples/02_all_features.sg      # Phases 3-4: syntax tree with types
./sigmac --symtab examples/02_all_features.sg   # Phase 4: symbol table, all scopes
./sigmac --tac examples/03_tac_demo.sg          # Phase 5: three-address code
./sigmac --quads examples/03_tac_demo.sg        # Phase 5: quadruple table
./sigmac --triples examples/03_tac_demo.sg      # Phase 5: triple table
./sigmac --cfg examples/03_tac_demo.sg          # Phase 6: basic blocks + flow graph
./sigmac --dag examples/03_tac_demo.sg          # Phase 6: DAG of every block
./sigmac --opt examples/03_tac_demo.sg          # Phase 6: before/after optimization report
./sigmac examples/err_lexical.sg                # lexical error demo
./sigmac examples/err_syntax.sg                 # syntax error demo
./sigmac examples/err_semantic.sg               # semantic error demo
make test                                       # run every example
```

`build/parser.output` lists every LALR(1) state and its actions, which is useful for the parsing-table part of the report and the viva.

## Progress

- [x] Phase 1: language specification and grammar
- [x] Phase 2: lexical analysis (Flex)
- [x] Phase 3: syntax analysis (Bison) and AST
- [x] Phase 4: semantic analysis, symbol table, type checking
- [x] Phase 5: three-address code
- [x] Phase 6: optimization
- [ ] Phase 7: target code and simulator

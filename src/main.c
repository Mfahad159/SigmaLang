/* main.c - sigmac, the SigmaLang compiler driver
 *
 * Usage: sigmac [options] program.sg
 *   --tokens   Phase 2: print every token (line, token, lexeme)
 *   --ast      Phases 3-4: print the syntax tree (with types after Phase 4)
 *   --symtab   Phase 4: print the symbol table (all scopes)
 *   --tac      Phase 5: print the three-address code
 *   --quads    Phase 5: print the TAC as a quadruple table
 *   --triples  Phase 5: print the TAC as a triple table
 *   --cfg      Phase 6: print basic blocks and the control-flow graph
 *   --dag      Phase 6: print the DAG of every basic block
 *   --opt      Phase 6: optimize and show every transformation + summary
 *   --asm      Phase 7: print the Sigma Register Machine code, costs, registers
 *   --run      Phase 7: run the program on the SRM simulator
 *   --noopt    skip Phase 6 (to compare the cost with and without optimization)
 * With no option it checks the program and reports errors.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"
#include "symtab.h"
#include "semantic.h"
#include "tac.h"
#include "optimize.h"
#include "codegen.h"

extern FILE *yyin;
extern int   yylineno;
extern int   yyparse(void);
extern int   yylex(void);
extern void  yyrestart(FILE *);
extern int   print_tokens, lex_errors, syn_errors;
extern Node *ast_root;

const char *src_file = "<stdin>";

static void usage(void) {
    fprintf(stderr,
        "SigmaLang compiler\n"
        "usage: sigmac [options] program.sg\n"
        "  --tokens   show the token stream          (Phase 2: lexical analysis)\n"
        "  --ast      show the annotated syntax tree (Phases 3-4)\n"
        "  --symtab   show the symbol table          (Phase 4: semantic analysis)\n"
        "  --tac      show three-address code        (Phase 5: intermediate code)\n"
        "  --quads    show TAC as quadruples         (Phase 5)\n"
        "  --triples  show TAC as triples            (Phase 5)\n"
        "  --cfg      show basic blocks + flow graph (Phase 6)\n"
        "  --dag      show the DAG of each block     (Phase 6)\n"
        "  --opt      show the optimization report   (Phase 6: code optimization)\n"
        "  --asm      show the target machine code   (Phase 7: code generation)\n"
        "  --run      run the program on the SRM simulator (Phase 7)\n"
        "  --noopt    skip the optimizer (compare costs with and without Phase 6)\n");
}

int main(int argc, char **argv) {
    int show_tokens = 0, show_ast = 0, show_symtab = 0;
    int show_tac = 0, show_quads = 0, show_triples = 0;
    int show_cfg = 0, show_dag = 0, show_opt = 0;
    int show_asm = 0, run = 0, noopt = 0;
    const char *file = NULL;

    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "--tokens")) show_tokens = 1;
        else if (!strcmp(argv[i], "--ast"))    show_ast = 1;
        else if (!strcmp(argv[i], "--symtab")) show_symtab = 1;
        else if (!strcmp(argv[i], "--tac"))    show_tac = 1;
        else if (!strcmp(argv[i], "--quads"))  show_quads = 1;
        else if (!strcmp(argv[i], "--triples")) show_triples = 1;
        else if (!strcmp(argv[i], "--cfg"))    show_cfg = 1;
        else if (!strcmp(argv[i], "--dag"))    show_dag = 1;
        else if (!strcmp(argv[i], "--opt"))    show_opt = 1;
        else if (!strcmp(argv[i], "--asm"))    show_asm = 1;
        else if (!strcmp(argv[i], "--run"))    run = 1;
        else if (!strcmp(argv[i], "--noopt"))  noopt = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else if (argv[i][0] == '-') { fprintf(stderr, "unknown option %s\n", argv[i]); usage(); return 1; }
        else file = argv[i];
    }
    if (!file) { usage(); return 1; }

    yyin = fopen(file, "r");
    if (!yyin) { perror(file); return 1; }
    src_file = file;

    /* Phase 2 on its own: run only the scanner and list the tokens */
    if (show_tokens) {
        print_tokens = 1;
        printf("=== Phase 2: token stream for %s ===\n", file);
        printf("%-5s %-12s %s\n", "LINE", "TOKEN", "LEXEME");
        while (yylex() != 0) { }
        printf("=== %d lexical error(s) ===\n", lex_errors);
        if (!show_ast && !show_symtab && !show_tac && !show_quads && !show_triples && !show_cfg && !show_dag && !show_opt && !show_asm && !run) return lex_errors ? 1 : 0;
        /* re-open the file so the parser starts from the beginning */
        print_tokens = 0;
        fclose(yyin);
        yyin = fopen(file, "r");
        yyrestart(yyin);
        yylineno = 1;
        lex_errors = 0;
    }

    /* Phase 3: parse and build the AST */
    yyparse();
    if (lex_errors || syn_errors) {
        fprintf(stderr, "%d lexical error(s), %d syntax error(s). Compilation stopped.\n",
                lex_errors, syn_errors);
        return 1;
    }

    /* Phase 4: semantic analysis */
    int sem_errors = analyze(ast_root);

    if (show_ast) {
        printf("=== Phases 3-4: annotated syntax tree for %s ===\n", file);
        print_ast(ast_root, stdout);
    }
    if (show_symtab) {
        printf("=== Phase 4: symbol table for %s ===\n", file);
        st_print(stdout);
    }
    if (sem_errors) {
        fprintf(stderr, "%d semantic error(s). Compilation stopped.\n", sem_errors);
        return 1;
    }

    /* Phase 5: three-address code */
    tac_generate(ast_root);
    if (show_tac) {
        printf("=== Phase 5: three-address code for %s (%d instructions) ===\n", file, ncode);
        tac_print(stdout, code, ncode);
    }
    if (show_quads) {
        printf("=== Phase 5: quadruples for %s ===\n", file);
        tac_print_quads(stdout, code, ncode);
    }
    if (show_triples) {
        printf("=== Phase 5: triples for %s ===\n", file);
        tac_print_triples(stdout, code, ncode);
    }

    /* Phase 6: optimization */
    if (show_cfg) {
        printf("=== Phase 6: basic blocks and control-flow graph for %s ===\n", file);
        print_cfg(stdout);
    }
    if (show_opt) {
        printf("=== Phase 6: original three-address code for %s ===\n", file);
        tac_print(stdout, code, ncode);
    }
    if (!noopt) optimize(stdout, show_opt, show_dag);

    /* Phase 7: target code generation and simulation */
    if (show_asm || run) {
        codegen(stdout, show_asm);
        if (show_asm) ershov_report(stdout, ast_root);
        if (run) {
            if (show_asm) printf("\n=== Phase 7: running %s on the Sigma Register Machine ===\n", file);
            fflush(stdout);
            return vm_run(1);
        }
    }

    if (!show_ast && !show_symtab && !show_tac && !show_quads && !show_triples && !show_cfg && !show_dag && !show_opt && !show_asm && !run)
        printf("%s: no lexical, syntax or semantic errors.\n", file);
    return 0;
}

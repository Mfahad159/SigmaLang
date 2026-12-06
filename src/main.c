/* main.c - sigmac, the SigmaLang compiler driver
 *
 * Usage: sigmac [options] program.sg
 *   --tokens   Phase 2: print every token (line, token, lexeme)
 *   --ast      Phase 3: print the abstract syntax tree
 * With no option it checks the program and reports errors.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"

extern FILE *yyin;
extern int   yyparse(void);
extern int   yylex(void);
extern int   print_tokens, lex_errors, syn_errors;
extern Node *ast_root;

const char *src_file = "<stdin>";

static void usage(void) {
    fprintf(stderr,
        "SigmaLang compiler\n"
        "usage: sigmac [options] program.sg\n"
        "  --tokens   show the token stream      (Phase 2: lexical analysis)\n"
        "  --ast      show the syntax tree       (Phase 3: syntax analysis)\n");
}

int main(int argc, char **argv) {
    int show_tokens = 0, show_ast = 0;
    const char *file = NULL;

    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "--tokens")) show_tokens = 1;
        else if (!strcmp(argv[i], "--ast"))    show_ast = 1;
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
        if (!show_ast) return lex_errors ? 1 : 0;
        /* re-open the file so the parser starts from the beginning */
        print_tokens = 0;
        extern int yylineno;
        extern void yyrestart(FILE *);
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

    if (show_ast) {
        printf("=== Phase 3: abstract syntax tree for %s ===\n", file);
        print_ast(ast_root, stdout);
    } else {
        printf("%s: no lexical or syntax errors.\n", file);
    }
    return 0;
}

/* symtab.h - scoped symbol table for SigmaLang
 *
 * The table is a STACK OF SCOPES. Opening a block pushes a new scope,
 * closing it pops the scope. lookup() searches from the innermost scope
 * outwards, which gives static (lexical) scoping and lets an inner
 * declaration hide an outer one.
 */
#ifndef SYMTAB_H
#define SYMTAB_H

#include "ast.h"

#define MAX_PARAMS 16

typedef enum { S_VAR, S_PARAM, S_FUNC } SymKind;

typedef struct Symbol {
    char    *name;          /* name as written in the program            */
    char    *uname;         /* unique name used in TAC / target code     */
    SymKind  kind;
    Type     type;          /* variable type, or function return type   */
    int      is_array;
    int      arr_size;
    int      line;          /* line of the declaration                   */
    int      scope_id;      /* which scope it belongs to                 */
    int      level;         /* nesting depth (0 = global)                */
    /* functions only */
    int      nparams;
    Type     ptypes[MAX_PARAMS];
    int      parray[MAX_PARAMS];
    Node    *decl;          /* the N_FUNC node                            */
    struct Symbol *next;    /* next symbol in the same scope              */
} Symbol;

void    st_init(void);
void    st_open_scope(const char *owner);     /* owner: "global", "main", "func add(num,num)" ... */
void    st_close_scope(void);
int     st_level(void);
Symbol *st_insert(const char *name, SymKind kind, Type type, int line);
Symbol *st_lookup(const char *name);          /* innermost visible symbol */
Symbol *st_lookup_current(const char *name);  /* only in the current scope */
Symbol *st_functions(const char *name, Symbol **out, int max, int *count); /* all overloads */
void    st_print(FILE *out);                  /* print every scope and symbol */

#endif

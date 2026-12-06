/* symtab.c - scoped symbol table (stack of scopes, each a linked list) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "symtab.h"

#define MAX_SCOPES 512

typedef struct Scope {
    int     id;
    int     level;
    char    owner[96];
    Symbol *head;       /* symbols of this scope, in declaration order */
    Symbol *tail;
} Scope;

static Scope  scopes[MAX_SCOPES];   /* every scope ever opened (kept for printing) */
static int    nscopes = 0;
static int    stack[MAX_SCOPES];    /* indexes of the currently open scopes        */
static int    top = -1;

/* counts how many symbols share a name, to build unique names (x, x_2, ...) */
typedef struct NameCount { char *name; int count; struct NameCount *next; } NameCount;
static NameCount *names = NULL;

static int next_count(const char *name) {
    for (NameCount *p = names; p; p = p->next)
        if (!strcmp(p->name, name)) return ++p->count;
    NameCount *n = calloc(1, sizeof *n);
    n->name = strdup(name); n->count = 1; n->next = names; names = n;
    return 1;
}

void st_init(void) { nscopes = 0; top = -1; }

void st_open_scope(const char *owner) {
    if (nscopes >= MAX_SCOPES) { fprintf(stderr, "too many scopes\n"); exit(1); }
    Scope *s = &scopes[nscopes];
    s->id = nscopes;
    s->level = top + 1;
    snprintf(s->owner, sizeof s->owner, "%s", owner);
    s->head = s->tail = NULL;
    stack[++top] = nscopes++;
}

void st_close_scope(void) { if (top >= 0) top--; }

int st_level(void) { return top; }

Symbol *st_insert(const char *name, SymKind kind, Type type, int line) {
    Scope *s = &scopes[stack[top]];
    Symbol *sym = calloc(1, sizeof *sym);
    sym->name = strdup(name);
    sym->kind = kind;
    sym->type = type;
    sym->line = line;
    sym->scope_id = s->id;
    sym->level = s->level;
    if (kind == S_FUNC) {
        sym->uname = strdup(name);          /* may be renamed later for overloads */
    } else {
        int k = next_count(name);
        char buf[128];
        if (k == 1) snprintf(buf, sizeof buf, "%s", name);
        else        snprintf(buf, sizeof buf, "%s_%d", name, k);
        sym->uname = strdup(buf);
    }
    if (s->tail) s->tail->next = sym; else s->head = sym;
    s->tail = sym;
    return sym;
}

Symbol *st_lookup_current(const char *name) {
    for (Symbol *p = scopes[stack[top]].head; p; p = p->next)
        if (!strcmp(p->name, name)) return p;
    return NULL;
}

Symbol *st_lookup(const char *name) {
    for (int i = top; i >= 0; i--)
        for (Symbol *p = scopes[stack[i]].head; p; p = p->next)
            if (!strcmp(p->name, name)) return p;
    return NULL;
}

/* functions are always in the global scope (scope 0) */
Symbol *st_functions(const char *name, Symbol **out, int max, int *count) {
    *count = 0;
    for (Symbol *p = scopes[0].head; p; p = p->next)
        if (p->kind == S_FUNC && !strcmp(p->name, name) && *count < max)
            out[(*count)++] = p;
    return *count ? out[0] : NULL;
}

static const char *kind_name(SymKind k) {
    return k == S_VAR ? "variable" : k == S_PARAM ? "parameter" : "function";
}

void st_print(FILE *out) {
    fprintf(out, "%-6s %-5s %-26s %-14s %-10s %-16s %-6s %s\n",
            "SCOPE", "LEVEL", "OWNER", "NAME", "KIND", "TYPE", "LINE", "UNIQUE NAME");
    fprintf(out, "------------------------------------------------------------------------------------------------\n");
    int empty = 0;
    for (int i = 0; i < nscopes; i++) {
        Scope *s = &scopes[i];
        if (!s->head) { empty++; continue; }
        for (Symbol *p = s->head; p; p = p->next) {
            char type[64];
            if (p->kind == S_FUNC) {
                int n = snprintf(type, sizeof type, "%s(", type_name(p->type));
                for (int j = 0; j < p->nparams && n < (int)sizeof type; j++)
                    n += snprintf(type + n, sizeof type - n, "%s%s%s", j ? "," : "",
                                  type_name(p->ptypes[j]), p->parray[j] ? "[]" : "");
                snprintf(type + n, sizeof type - n, ")");
            } else if (p->is_array && p->arr_size)
                snprintf(type, sizeof type, "%s[%d]", type_name(p->type), p->arr_size);
            else if (p->is_array)
                snprintf(type, sizeof type, "%s[]", type_name(p->type));
            else
                snprintf(type, sizeof type, "%s", type_name(p->type));
            fprintf(out, "%-6d %-5d %-26s %-14s %-10s %-16s %-6d %s\n",
                    s->id, s->level, s->owner, p->name, kind_name(p->kind), type, p->line, p->uname);
        }
    }
    fprintf(out, "(%d scopes in total; %d block scopes declare no names and are not listed)\n",
            nscopes, empty);
}

/* ast.c - building and printing the SigmaLang syntax tree */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"

Node *new_node(NodeKind k, int line) {
    Node *n = calloc(1, sizeof(Node));
    if (!n) { fprintf(stderr, "out of memory\n"); exit(1); }
    n->kind = k;
    n->line = line;
    n->etype = T_ERROR;
    return n;
}

Node *append(Node *list, Node *item) {
    if (!list) return item;
    Node *p = list;
    while (p->next) p = p->next;
    p->next = item;
    return list;
}

const char *type_name(Type t) {
    switch (t) {
        case T_NUM:     return "num";
        case T_DECIMAL: return "decimal";
        case T_LETTER:  return "letter";
        case T_TEXT:    return "text";
        case T_FLAG:    return "flag";
        case T_NONE:    return "none";
        default:        return "error";
    }
}

const char *op_name(Op o) {
    static const char *names[] = {
        "+", "-", "*", "/", "%",
        "<", ">", "<=", ">=", "==", "!=",
        "and", "or", "not", "neg",
        "=", "+=", "-=", "*=", "/=", "%=",
        "num->decimal"
    };
    return names[o];
}

/* ------------------------------------------------------------------ */
/* Tree printer: draws the AST with ├── and └── connectors.            */
/* ------------------------------------------------------------------ */

static void print_node(Node *n, FILE *out, const char *prefix, int last, const char *label);

/* print every node of a list as children of the current node */
static void print_list(Node *list, FILE *out, const char *prefix, int last, const char *label) {
    char buf[1024];
    fprintf(out, "%s%s%s\n", prefix, last ? "└── " : "├── ", label);
    snprintf(buf, sizeof buf, "%s%s", prefix, last ? "    " : "│   ");
    if (!list) { fprintf(out, "%s└── (empty)\n", buf); return; }
    for (Node *p = list; p; p = p->next)
        print_node(p, out, buf, p->next == NULL, NULL);
}

static void describe(Node *n, char *s, size_t sz) {
    switch (n->kind) {
    case N_PROGRAM: snprintf(s, sz, "Program %s", n->name); break;
    case N_FUNC:    snprintf(s, sz, "Function %s : %s (line %d)", n->name, type_name(n->dtype), n->line); break;
    case N_PARAM:   snprintf(s, sz, "Param %s %s%s", type_name(n->dtype), n->name, n->is_array ? "[]" : ""); break;
    case N_BLOCK:   snprintf(s, sz, "Block"); break;
    case N_DECL:    snprintf(s, sz, "Declare %s %s", type_name(n->dtype), n->name); break;
    case N_ARRDECL: snprintf(s, sz, "Declare array %s %s[%d]", type_name(n->dtype), n->name, n->arr_size); break;
    case N_ASSIGN:  snprintf(s, sz, "Assign %s", op_name(n->op)); break;
    case N_IF:      snprintf(s, sz, "When (if)"); break;
    case N_SWITCH:  snprintf(s, sz, "Choose (switch)"); break;
    case N_CASE:    snprintf(s, sz, "Option %ld", n->ival); break;
    case N_FOR:     snprintf(s, sz, "Repeat (for)"); break;
    case N_WHILE:   snprintf(s, sz, "Aslongas (while)"); break;
    case N_DOWHILE: snprintf(s, sz, "Do-aslongas (do-while)"); break;
    case N_SHOW:    snprintf(s, sz, "Show"); break;
    case N_TAKE:    snprintf(s, sz, "Take"); break;
    case N_GIVE:    snprintf(s, sz, "Give (return)"); break;
    case N_STOP:    snprintf(s, sz, "Stop (break)"); break;
    case N_SKIP:    snprintf(s, sz, "Skip (continue)"); break;
    case N_CALLSTMT:snprintf(s, sz, "Call statement"); break;
    case N_CALL:    snprintf(s, sz, "Call %s()", n->name); break;
    case N_BINOP:   snprintf(s, sz, "%s", op_name(n->op)); break;
    case N_UNOP:    snprintf(s, sz, "%s", op_name(n->op)); break;
    case N_INT:     snprintf(s, sz, "%ld", n->ival); break;
    case N_FLOAT:   snprintf(s, sz, "%g", n->fval); break;
    case N_CHAR:    snprintf(s, sz, "'%c'", (int)n->ival); break;
    case N_STR:     snprintf(s, sz, "\"%s\"", n->sval); break;
    case N_BOOL:    snprintf(s, sz, "%s", n->ival ? "true" : "false"); break;
    case N_ID:      snprintf(s, sz, "%s", n->name); break;
    case N_INDEX:   snprintf(s, sz, "%s[ ]", n->name); break;
    }
    /* after semantic analysis, show the type of each expression */
    if (n->etype != T_ERROR &&
        (n->kind == N_BINOP || n->kind == N_UNOP || n->kind == N_CALL ||
         n->kind == N_ID || n->kind == N_INDEX)) {
        size_t len = strlen(s);
        snprintf(s + len, sz - len, "  : %s", type_name(n->etype));
    }
}

static void print_node(Node *n, FILE *out, const char *prefix, int last, const char *label) {
    char text[512], buf[1024];
    describe(n, text, sizeof text);
    if (label) fprintf(out, "%s%s%s: %s\n", prefix, last ? "└── " : "├── ", label, text);
    else       fprintf(out, "%s%s%s\n",     prefix, last ? "└── " : "├── ", text);
    snprintf(buf, sizeof buf, "%s%s", prefix, last ? "    " : "│   ");

    switch (n->kind) {
    case N_PROGRAM:
        print_list(n->a, out, buf, 0, "Functions");
        print_node(n->b, out, buf, 1, "main");
        break;
    case N_FUNC:
        print_list(n->a, out, buf, 0, "Parameters");
        print_node(n->b, out, buf, 1, "Body");
        break;
    case N_BLOCK:
        if (!n->a) fprintf(out, "%s└── (empty)\n", buf);
        for (Node *p = n->a; p; p = p->next) print_node(p, out, buf, p->next == NULL, NULL);
        break;
    case N_DECL:
        if (n->a) print_node(n->a, out, buf, 1, "init");
        break;
    case N_ARRDECL:
        if (n->a) print_list(n->a, out, buf, 1, "Initialiser");
        break;
    case N_ASSIGN:
        print_node(n->a, out, buf, 0, "target");
        print_node(n->b, out, buf, 1, "value");
        break;
    case N_IF:
        print_node(n->a, out, buf, 0, "condition");
        print_node(n->b, out, buf, n->c == NULL, "then");
        if (n->c) print_node(n->c, out, buf, 1, "otherwise");
        break;
    case N_SWITCH:
        print_node(n->a, out, buf, 0, "expression");
        for (Node *p = n->b; p; p = p->next) print_node(p, out, buf, p->next == NULL && !n->c, NULL);
        if (n->c) print_list(n->c, out, buf, 1, "Fallback (default)");
        break;
    case N_CASE:
        if (!n->a) fprintf(out, "%s└── (empty)\n", buf);
        for (Node *p = n->a; p; p = p->next) print_node(p, out, buf, p->next == NULL, NULL);
        break;
    case N_FOR:
        print_node(n->a, out, buf, 0, "init");
        print_node(n->b, out, buf, 0, "condition");
        print_node(n->c, out, buf, 0, "update");
        print_node(n->d, out, buf, 1, "body");
        break;
    case N_WHILE:
        print_node(n->a, out, buf, 0, "condition");
        print_node(n->b, out, buf, 1, "body");
        break;
    case N_DOWHILE:
        print_node(n->a, out, buf, 0, "body");
        print_node(n->b, out, buf, 1, "condition");
        break;
    case N_SHOW:
        for (Node *p = n->a; p; p = p->next) print_node(p, out, buf, p->next == NULL, NULL);
        break;
    case N_TAKE: case N_CALLSTMT:
        print_node(n->a, out, buf, 1, NULL);
        break;
    case N_GIVE:
        if (n->a) print_node(n->a, out, buf, 1, NULL);
        break;
    case N_CALL:
        for (Node *p = n->a; p; p = p->next) print_node(p, out, buf, p->next == NULL, "arg");
        break;
    case N_BINOP:
        print_node(n->a, out, buf, 0, NULL);
        print_node(n->b, out, buf, 1, NULL);
        break;
    case N_UNOP:
        print_node(n->a, out, buf, 1, NULL);
        break;
    case N_INDEX:
        print_node(n->a, out, buf, 1, "index");
        break;
    default:
        break;
    }
}

void print_ast(Node *n, FILE *out) {
    char text[512];
    if (!n) return;
    describe(n, text, sizeof text);
    fprintf(out, "%s\n", text);
    print_list(n->a, out, "", 0, "Functions");
    print_node(n->b, out, "", 1, "main");
}

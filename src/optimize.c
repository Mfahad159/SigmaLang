/* ===================================================================
 * optimize.c  -  Phase 6: Code Optimization for SigmaLang
 *
 * Works on the three-address code of one function at a time.
 * Following Lecture 13 the optimizer has three steps:
 *   1. control-flow analysis : basic blocks (leaders) + flow graph
 *   2. data-flow analysis    : constants, copies, DAGs, liveness
 *   3. transformation        : the passes below
 *
 * LOCAL passes (inside one basic block)
 *   - constant folding        t = 2 * 3          ->  t = 6
 *   - constant propagation    x = 4; t = x + 1   ->  t = 4 + 1  -> t = 5
 *   - algebraic simplification x + 0 -> x,  x * 1 -> x,  x * 0 -> 0
 *   - strength reduction      x * 2 -> x + x
 *   - DAG-based common sub-expression elimination
 *   - copy propagation        y = x; t = y + 1   ->  t = x + 1
 * GLOBAL passes (whole function, using the flow graph)
 *   - global constant propagation (variables assigned once with a constant)
 *   - dead code elimination using live-variable analysis
 *   - unreachable code elimination, branch folding, jump cleanup
 * LOOP pass
 *   - loop-invariant code motion (move computations out of loops)
 *
 * The passes repeat until nothing changes. Machine-dependent
 * (peephole) optimization is done in Phase 7 on target code.
 * =================================================================== */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "tac.h"
#include "optimize.h"

/* ------------------------------------------------------------------ */
/* small utilities                                                     */
/* ------------------------------------------------------------------ */

typedef struct { Quad *q; int n, cap; } Vec;

static void vpush(Vec *v, Quad q) {
    if (v->n == v->cap) { v->cap = v->cap ? 2 * v->cap : 64; v->q = realloc(v->q, v->cap * sizeof(Quad)); }
    v->q[v->n++] = q;
}

static void compact(Vec *v) {
    int j = 0;
    for (int i = 0; i < v->n; i++) if (v->q[i].op != Q_NOP) v->q[j++] = v->q[i];
    v->n = j;
}

static int is_name(const Addr *a)  { return a->kind == A_VAR || a->kind == A_TEMP; }
static int is_const(const Addr *a) { return a->kind == A_INT || a->kind == A_FLOAT || a->kind == A_STR; }
static int same_name(const Addr *a, const char *n) { return is_name(a) && !strcmp(a->name, n); }

static int same_addr(const Addr *a, const Addr *b) {
    if (a->kind != b->kind) return 0;
    switch (a->kind) {
        case A_NONE:  return 1;
        case A_INT:   return a->ival == b->ival;
        case A_FLOAT: return a->fval == b->fval;
        case A_STR:   return !strcmp(a->sval, b->sval);
        default:      return !strcmp(a->name, b->name);
    }
}

static const char *quad_str(Quad *q) {
    static char bufs[4][320];
    static int k = 0;
    char *b = bufs[k = (k + 1) % 4];
    FILE *f = fmemopen(b, sizeof bufs[0], "w");
    tac_print_one(f, q);
    fclose(f);
    return b;
}

/* ---- transformation log (shown with --opt) ---- */

enum { T_FOLD, T_CPROP, T_ALG, T_STRENGTH, T_BRANCH, T_GCPROP, T_CSE, T_COPY,
       T_LICM, T_DCE, T_UNREACH, T_JUMP, NTECH };
static const char *tech_name[NTECH] = {
    "Constant folding", "Constant propagation (local)", "Algebraic simplification",
    "Strength reduction", "Branch folding", "Global constant propagation",
    "Common sub-expression elimination (DAG)", "Copy propagation",
    "Loop-invariant code motion", "Dead code elimination (liveness)",
    "Unreachable code elimination", "Jump / label cleanup"
};
static int   tech_count[NTECH];
static char **logs[NTECH];
static int   nlogs[NTECH];
static const char *cur_func = "";

static void note(int tech, const char *fmt, ...) {
    char buf[512], line[640];
    va_list ap;
    va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    snprintf(line, sizeof line, "[%s] %s", cur_func, buf);
    tech_count[tech]++;
    logs[tech] = realloc(logs[tech], (nlogs[tech] + 1) * sizeof(char *));
    logs[tech][nlogs[tech]++] = strdup(line);
}

/* ---- which operands does an instruction READ? ---- */
/* returns pointers to the operand fields holding used VALUES */
static int value_uses(Quad *q, Addr **out) {
    int n = 0;
    switch (q->op) {
    case Q_ASSIGN: case Q_NOT: case Q_NEG: case Q_I2F:
    case Q_IFFALSE: case Q_IFTRUE: case Q_PARAM: case Q_RETURN: case Q_WRITE:
        if (q->a1.kind != A_NONE) out[n++] = &q->a1;
        break;
    case Q_LOADIDX:                    /* a1 = array (not a value), a2 = offset */
        out[n++] = &q->a2;
        break;
    case Q_STOREIDX:                   /* res = array, a1 = offset, a2 = value */
        out[n++] = &q->a1; out[n++] = &q->a2;
        break;
    default:
        if (q_is_binary(q->op)) { out[n++] = &q->a1; out[n++] = &q->a2; }
        break;
    }
    return n;
}

/* name written by the instruction, or NULL */
static const char *def_name(Quad *q) {
    if ((q_defines(q) || q->op == Q_FPARAM) && is_name(&q->res)) return q->res.name;
    return NULL;
}

/* instructions with no side effect can be deleted when their result is dead */
static int removable(Quad *q) {
    return q->op == Q_ASSIGN || q_is_binary(q->op) || q->op == Q_NOT || q->op == Q_NEG ||
           q->op == Q_I2F || q->op == Q_LOADIDX;
}

static int is_jump(QOp op) { return op == Q_GOTO || op == Q_IFFALSE || op == Q_IFTRUE; }

/* ------------------------------------------------------------------ */
/* 1. control-flow analysis: basic blocks and flow graph               */
/* ------------------------------------------------------------------ */

typedef struct {
    int start, end;         /* instruction range, inclusive */
    int succ[2], nsucc;
    int reachable;
} Block;

static Block *blocks = NULL;
static int    nblocks = 0;

static int find_label(Vec *f, const char *name) {
    for (int i = 0; i < f->n; i++)
        if (f->q[i].op == Q_LABEL && !strcmp(f->q[i].res.name, name)) return i;
    return -1;
}

static int block_of(int instr) {
    for (int b = 0; b < nblocks; b++)
        if (instr >= blocks[b].start && instr <= blocks[b].end) return b;
    return -1;
}

/* Leaders (Lecture 13): the first instruction, every jump target
 * (label) and every instruction right after a jump/return.        */
static void build_blocks(Vec *f) {
    char *leader = calloc(f->n + 1, 1);
    leader[0] = 1;
    for (int i = 0; i < f->n; i++) {
        Quad *q = &f->q[i];
        if (q->op == Q_LABEL || q->op == Q_ENDFUNC) leader[i] = 1;
        if (is_jump(q->op) || q->op == Q_RETURN || q->op == Q_HALT) leader[i + 1] = 1;
    }
    free(blocks);
    blocks = calloc(f->n + 1, sizeof(Block));
    nblocks = 0;
    for (int i = 0; i < f->n; i++) {
        if (leader[i]) { blocks[nblocks].start = i; nblocks++; }
        blocks[nblocks - 1].end = i;
    }
    free(leader);

    for (int b = 0; b < nblocks; b++) {
        Quad *last = &f->q[blocks[b].end];
        Block *B = &blocks[b];
        B->nsucc = 0;
        if (last->op == Q_GOTO || last->op == Q_IFFALSE || last->op == Q_IFTRUE) {
            int t = find_label(f, last->res.name);
            if (t >= 0) B->succ[B->nsucc++] = block_of(t);
        }
        int falls = !(last->op == Q_GOTO || last->op == Q_RETURN || last->op == Q_HALT || last->op == Q_ENDFUNC);
        if (falls && b + 1 < nblocks) B->succ[B->nsucc++] = b + 1;
    }

    /* reachability from the entry block */
    int *stack = malloc(sizeof(int) * (nblocks + 1)), sp = 0;
    for (int b = 0; b < nblocks; b++) blocks[b].reachable = 0;
    if (nblocks) { blocks[0].reachable = 1; stack[sp++] = 0; }
    while (sp) {
        int b = stack[--sp];
        for (int s = 0; s < blocks[b].nsucc; s++) {
            int t = blocks[b].succ[s];
            if (!blocks[t].reachable) { blocks[t].reachable = 1; stack[sp++] = t; }
        }
    }
    /* the ENDFUNC block always stays */
    blocks[nblocks - 1].reachable = 1;
    free(stack);
}

static void print_blocks(FILE *out, Vec *f) {
    build_blocks(f);
    fprintf(out, "\n-- %s: %d basic blocks --\n", f->q[0].res.name, nblocks);
    for (int b = 0; b < nblocks; b++) {
        fprintf(out, "B%d  (leader: %d)", b + 1, blocks[b].start);
        if (blocks[b].nsucc) {
            fprintf(out, "   ->");
            for (int s = 0; s < blocks[b].nsucc; s++) fprintf(out, " B%d", blocks[b].succ[s] + 1);
        }
        fprintf(out, "\n");
        for (int i = blocks[b].start; i <= blocks[b].end; i++)
            fprintf(out, "    %3d  %s\n", i, quad_str(&f->q[i]));
    }
    fprintf(out, "Flow graph edges:");
    for (int b = 0; b < nblocks; b++)
        for (int s = 0; s < blocks[b].nsucc; s++)
            fprintf(out, "  B%d->B%d", b + 1, blocks[b].succ[s] + 1);
    fprintf(out, "\n");
}

/* ------------------------------------------------------------------ */
/* 2a. constant folding, local constant propagation, algebraic rules   */
/* ------------------------------------------------------------------ */

static double num_of(const Addr *a) { return a->kind == A_FLOAT ? a->fval : (double)a->ival; }

/* try to compute 'x op y' at compile time */
static int fold(Quad *q, Addr *out) {
    Addr *x = &q->a1, *y = &q->a2;
    if (q->op == Q_CONCAT) {
        if (x->kind != A_STR || y->kind != A_STR) return 0;
        char *s = malloc(strlen(x->sval) + strlen(y->sval) + 1);
        strcpy(s, x->sval); strcat(s, y->sval);
        memset(out, 0, sizeof *out); out->kind = A_STR; out->sval = s; out->type = T_TEXT;
        return 1;
    }
    if (q->op == Q_NOT) {
        if (x->kind != A_INT) return 0;
        *out = addr_int(!x->ival, T_FLAG); return 1;
    }
    if (q->op == Q_NEG) {
        if (x->kind == A_INT)   { *out = addr_int(-x->ival, q->res.type); return 1; }
        if (x->kind == A_FLOAT) { *out = addr_float(-x->fval); return 1; }
        return 0;
    }
    if (q->op == Q_I2F) {
        if (x->kind != A_INT) return 0;
        *out = addr_float((double)x->ival); return 1;
    }
    if (!q_is_binary(q->op)) return 0;
    if (x->kind == A_STR && y->kind == A_STR && (q->op == Q_EQ || q->op == Q_NE)) {
        int eq = !strcmp(x->sval, y->sval);
        *out = addr_int(q->op == Q_EQ ? eq : !eq, T_FLAG); return 1;
    }
    if (!((x->kind == A_INT || x->kind == A_FLOAT) && (y->kind == A_INT || y->kind == A_FLOAT))) return 0;

    if (q->type == T_DECIMAL) {
        double a = num_of(x), b = num_of(y);
        switch (q->op) {
            case Q_ADD: *out = addr_float(a + b); return 1;
            case Q_SUB: *out = addr_float(a - b); return 1;
            case Q_MUL: *out = addr_float(a * b); return 1;
            case Q_DIV: if (b == 0) return 0; *out = addr_float(a / b); return 1;
            case Q_LT: *out = addr_int(a <  b, T_FLAG); return 1;
            case Q_GT: *out = addr_int(a >  b, T_FLAG); return 1;
            case Q_LE: *out = addr_int(a <= b, T_FLAG); return 1;
            case Q_GE: *out = addr_int(a >= b, T_FLAG); return 1;
            case Q_EQ: *out = addr_int(a == b, T_FLAG); return 1;
            case Q_NE: *out = addr_int(a != b, T_FLAG); return 1;
            default: return 0;
        }
    }
    long a = x->ival, b = y->ival;
    Type rt = (q->res.type == T_LETTER) ? T_NUM : q->res.type;
    switch (q->op) {
        case Q_ADD: *out = addr_int(a + b, rt); return 1;
        case Q_SUB: *out = addr_int(a - b, rt); return 1;
        case Q_MUL: *out = addr_int(a * b, rt); return 1;
        case Q_DIV: if (b == 0) return 0; *out = addr_int(a / b, rt); return 1;
        case Q_MOD: if (b == 0) return 0; *out = addr_int(a % b, rt); return 1;
        case Q_LT:  *out = addr_int(a <  b, T_FLAG); return 1;
        case Q_GT:  *out = addr_int(a >  b, T_FLAG); return 1;
        case Q_LE:  *out = addr_int(a <= b, T_FLAG); return 1;
        case Q_GE:  *out = addr_int(a >= b, T_FLAG); return 1;
        case Q_EQ:  *out = addr_int(a == b, T_FLAG); return 1;
        case Q_NE:  *out = addr_int(a != b, T_FLAG); return 1;
        case Q_AND: *out = addr_int(a && b, T_FLAG); return 1;
        case Q_OR:  *out = addr_int(a || b, T_FLAG); return 1;
        default: return 0;
    }
}

static int is_int_val(const Addr *a, long v)   { return a->kind == A_INT && a->ival == v; }
static int is_num_val(const Addr *a, double v) { return (a->kind == A_INT && a->ival == v) || (a->kind == A_FLOAT && a->fval == v); }

/* turn q into  res = src */
static void make_copy(Quad *q, Addr src) {
    q->op = Q_ASSIGN; q->a1 = src; memset(&q->a2, 0, sizeof q->a2);
}

/* algebraic identities and strength reduction; returns 1 if q changed */
static int simplify(Quad *q) {
    char before[320];
    snprintf(before, sizeof before, "%s", quad_str(q));
    Addr *x = &q->a1, *y = &q->a2;
    int numeric = (q->type == T_NUM || q->type == T_DECIMAL || q->type == T_LETTER);
    if (!numeric) return 0;
    switch (q->op) {
    case Q_ADD:
        if (is_num_val(y, 0)) { make_copy(q, *x); goto changed; }
        if (is_num_val(x, 0)) { make_copy(q, *y); goto changed; }
        break;
    case Q_SUB:
        if (is_num_val(y, 0)) { make_copy(q, *x); goto changed; }
        if (q->type != T_DECIMAL && is_name(x) && same_addr(x, y)) { make_copy(q, addr_int(0, T_NUM)); goto changed; }
        break;
    case Q_MUL:
        if (is_num_val(y, 1)) { make_copy(q, *x); goto changed; }
        if (is_num_val(x, 1)) { make_copy(q, *y); goto changed; }
        if (q->type != T_DECIMAL && (is_int_val(x, 0) || is_int_val(y, 0))) { make_copy(q, addr_int(0, T_NUM)); goto changed; }
        /* strength reduction: x * 2  ->  x + x  (addition is cheaper) */
        if (q->type != T_DECIMAL && is_int_val(y, 2) && is_name(x)) {
            q->op = Q_ADD; *y = *x;
            note(T_STRENGTH, "%-28s =>  %s", before, quad_str(q));
            return 1;
        }
        if (q->type != T_DECIMAL && is_int_val(x, 2) && is_name(y)) {
            q->op = Q_ADD; *x = *y;
            note(T_STRENGTH, "%-28s =>  %s", before, quad_str(q));
            return 1;
        }
        break;
    case Q_DIV:
        if (is_num_val(y, 1)) { make_copy(q, *x); goto changed; }
        break;
    default:
        break;
    }
    return 0;
changed:
    note(T_ALG, "%-28s =>  %s", before, quad_str(q));
    return 1;
}

typedef struct { char *name; Addr val; } Binding;

static int local_constants(Vec *f) {
    int changed = 0;
    build_blocks(f);
    Binding *map = malloc(sizeof(Binding) * (f->n + 1));
    for (int b = 0; b < nblocks; b++) {
        int nmap = 0;
        for (int i = blocks[b].start; i <= blocks[b].end; i++) {
            Quad *q = &f->q[i];
            char before[320];
            snprintf(before, sizeof before, "%s", quad_str(q));

            /* constant propagation: replace uses by known constants */
            Addr *uses[3];
            int nu = value_uses(q, uses), replaced = 0;
            for (int u = 0; u < nu; u++)
                if (is_name(uses[u]))
                    for (int m = nmap - 1; m >= 0; m--)
                        if (!strcmp(map[m].name, uses[u]->name)) {
                            Type keep = uses[u]->type;
                            *uses[u] = map[m].val;
                            if (uses[u]->kind == A_INT) uses[u]->type = keep;
                            replaced = 1;
                            break;
                        }
            if (replaced) { note(T_CPROP, "%-28s =>  %s", before, quad_str(q)); changed++; snprintf(before, sizeof before, "%s", quad_str(q)); }

            /* constant folding */
            Addr val;
            if ((q_is_binary(q->op) || q->op == Q_NOT || q->op == Q_NEG || q->op == Q_I2F) && fold(q, &val)) {
                make_copy(q, val);
                note(T_FOLD, "%-28s =>  %s", before, quad_str(q));
                changed++;
            } else if (q_is_binary(q->op) && simplify(q)) {
                changed++;
            }

            /* branch folding: the condition is now a constant */
            if ((q->op == Q_IFFALSE || q->op == Q_IFTRUE) && q->a1.kind == A_INT) {
                int jump = (q->op == Q_IFFALSE) ? !q->a1.ival : q->a1.ival;
                snprintf(before, sizeof before, "%s", quad_str(q));
                if (jump) { q->op = Q_GOTO; memset(&q->a1, 0, sizeof q->a1); }
                else q->op = Q_NOP;
                note(T_BRANCH, "%-28s =>  %s", before, jump ? quad_str(q) : "(removed: never jumps)");
                changed++;
            }

            /* update the constant map */
            const char *d = def_name(q);
            if (d) {
                for (int m = 0; m < nmap; m++)
                    if (!strcmp(map[m].name, d)) { map[m] = map[--nmap]; m--; }
                if (q->op == Q_ASSIGN && is_const(&q->a1)) {
                    map[nmap].name = q->res.name; map[nmap].val = q->a1; nmap++;
                }
            }
        }
    }
    free(map);
    return changed;
}

/* ------------------------------------------------------------------ */
/* 2b. global constant propagation                                     */
/*  A variable assigned exactly once in the function, with a constant, */
/*  has that value everywhere it can be used (declare-before-use and   */
/*  unique names guarantee the definition comes first).                */
/* ------------------------------------------------------------------ */

static int global_constants(Vec *f) {
    int changed = 0;
    for (int i = 0; i < f->n; i++) {
        Quad *d = &f->q[i];
        if (d->op != Q_ASSIGN || d->res.kind != A_VAR || !is_const(&d->a1)) continue;
        const char *name = d->res.name;
        int defs = 0, array = 0;
        for (int j = 0; j < f->n; j++) {
            Quad *q = &f->q[j];
            const char *dn = def_name(q);
            if (dn && !strcmp(dn, name)) defs++;
            if ((q->op == Q_ARRAY || q->op == Q_STOREIDX) && same_name(&q->res, name)) array = 1;
            if (q->op == Q_LOADIDX && same_name(&q->a1, name)) array = 1;
        }
        if (defs != 1 || array) continue;
        for (int j = 0; j < f->n; j++) {
            if (j == i) continue;
            Quad *q = &f->q[j];
            Addr *uses[3];
            int nu = value_uses(q, uses);
            for (int u = 0; u < nu; u++)
                if (same_name(uses[u], name)) {
                    char before[320];
                    snprintf(before, sizeof before, "%s", quad_str(q));
                    Type keep = uses[u]->type;
                    *uses[u] = d->a1;
                    if (uses[u]->kind == A_INT) uses[u]->type = keep;
                    note(T_GCPROP, "%s is always %s: %-14s =>  %s", name, addr_str(&d->a1), before, quad_str(q));
                    changed++;
                }
        }
    }
    return changed;
}

/* ------------------------------------------------------------------ */
/* 2c. DAG construction for each basic block -> common sub-expressions */
/* ------------------------------------------------------------------ */

typedef struct {
    int   op;           /* -1 = leaf                                   */
    Type  type;
    Addr  leaf;         /* leaf: constant or initial value of a name  */
    int   l, r;         /* children                                    */
    char *arr;          /* LOADIDX: array name                         */
    int   ver;          /* LOADIDX: array version (changes on store)   */
} DagNode;

typedef struct { char *name; int node; } VarNode;
typedef struct { char *name; int ver; } ArrVer;

/* DAG of the block being processed */
static DagNode *nodes; static int nn;
static VarNode *vars;  static int nv;     /* which node holds each name now */
static ArrVer  *arrs;  static int na;     /* array versions (bumped by stores) */

static int commutative(int op) { return op == Q_ADD || op == Q_MUL || op == Q_EQ || op == Q_NE || op == Q_AND || op == Q_OR; }

static int node_of_name(const char *nm) {
    for (int k = 0; k < nv; k++) if (!strcmp(vars[k].name, nm)) return vars[k].node;
    return -1;
}

static void attach(const char *nm, int node) {
    for (int k = 0; k < nv; k++) if (!strcmp(vars[k].name, nm)) { vars[k].node = node; return; }
    vars[nv].name = (char *)nm; vars[nv].node = node; nv++;
}

/* node for an operand: the node a name currently points to, or a leaf */
static int leaf_of(Addr *a) {
    if (is_name(a)) {
        int r = node_of_name(a->name);
        if (r >= 0) return r;
        nodes[nn] = (DagNode){ .op = -1, .leaf = *a, .l = -1, .r = -1 };
        attach(a->name, nn);
        return nn++;
    }
    for (int k = 0; k < nn; k++)
        if (nodes[k].op == -1 && !is_name(&nodes[k].leaf) && same_addr(&nodes[k].leaf, a)) return k;
    nodes[nn] = (DagNode){ .op = -1, .leaf = *a, .l = -1, .r = -1 };
    return nn++;
}

static int arr_ver(const char *nm) {
    for (int k = 0; k < na; k++) if (!strcmp(arrs[k].name, nm)) return arrs[k].ver;
    return 0;
}

static void bump(const char *nm) {
    for (int k = 0; k < na; k++) if (!strcmp(arrs[k].name, nm)) { arrs[k].ver++; return; }
    arrs[na].name = (char *)nm; arrs[na].ver = 1; na++;
}

/* a name (other than 'except') that currently holds the node's value */
static const char *label_of(int node, const char *except) {
    for (int k = 0; k < nv; k++)
        if (vars[k].node == node && strcmp(vars[k].name, except)) return vars[k].name;
    return NULL;
}

/* node for a value the DAG cannot describe (call result, input) */
static int fresh_node(void) { nodes[nn] = (DagNode){ .op = -2, .l = -1, .r = -1 }; return nn++; }

static void print_dag(FILE *out, int b) {
    fprintf(out, "  DAG for block B%d (instructions %d-%d):\n", b + 1, blocks[b].start, blocks[b].end);
    for (int k = 0; k < nn; k++) {
        if (nodes[k].op == -2) continue;
        char labels[256] = "", desc[96];
        int len = 0;
        for (int v = 0; v < nv; v++)
            if (vars[v].node == k && len < (int)sizeof labels)
                len += snprintf(labels + len, sizeof labels - len, "%s%s", len ? ", " : "", vars[v].name);
        if (nodes[k].op == -1) {
            if (is_name(&nodes[k].leaf)) snprintf(desc, sizeof desc, "leaf %s0", nodes[k].leaf.name);
            else snprintf(desc, sizeof desc, "leaf %s", addr_str(&nodes[k].leaf));
        } else if (nodes[k].op == Q_LOADIDX)
            snprintf(desc, sizeof desc, "%s[n%d]", nodes[k].arr, nodes[k].l);
        else if (nodes[k].r < 0)
            snprintf(desc, sizeof desc, "%s n%d", qop_symbol(nodes[k].op), nodes[k].l);
        else
            snprintf(desc, sizeof desc, "%s (n%d, n%d)", qop_symbol(nodes[k].op), nodes[k].l, nodes[k].r);
        fprintf(out, "    n%-3d %-22s %s%s\n", k, desc, *labels ? "holds: " : "", labels);
    }
}

static int dag_cse(Vec *f, FILE *dagout) {
    int changed = 0;
    build_blocks(f);
    nodes = malloc(sizeof(DagNode) * (3 * f->n + 8));
    vars  = malloc(sizeof(VarNode) * (3 * f->n + 8));
    arrs  = malloc(sizeof(ArrVer)  * (f->n + 8));

    for (int b = 0; b < nblocks; b++) {
        int interior = 0;
        nn = nv = na = 0;
        for (int i = blocks[b].start; i <= blocks[b].end; i++) {
            Quad *q = &f->q[i];
            int unary = (q->op == Q_NOT || q->op == Q_NEG || q->op == Q_I2F);

            if ((q_is_binary(q->op) || unary || q->op == Q_LOADIDX) && is_name(&q->res)) {
                int l, r = -1, ver = 0;
                char *arr = NULL;
                if (q->op == Q_LOADIDX) { arr = q->a1.name; ver = arr_ver(arr); l = leaf_of(&q->a2); }
                else { l = leaf_of(&q->a1); if (!unary) r = leaf_of(&q->a2); }
                if (commutative(q->op) && r >= 0 && r < l) { int t = l; l = r; r = t; }

                /* is there already a node  op(l, r) ? */
                int found = -1;
                for (int k = 0; k < nn; k++)
                    if (nodes[k].op == (int)q->op && nodes[k].l == l && nodes[k].r == r && nodes[k].type == q->type &&
                        (!arr || (nodes[k].arr && !strcmp(nodes[k].arr, arr) && nodes[k].ver == ver))) { found = k; break; }
                const char *holder = found >= 0 ? label_of(found, q->res.name) : NULL;

                if (holder) {   /* common sub-expression: reuse the value */
                    char before[320];
                    snprintf(before, sizeof before, "%s", quad_str(q));
                    Addr src; memset(&src, 0, sizeof src);
                    src.kind = (holder[0] == 't' && holder[1] && strspn(holder + 1, "0123456789") == strlen(holder + 1))
                               ? A_TEMP : A_VAR;
                    src.name = (char *)holder; src.type = q->res.type;
                    make_copy(q, src);
                    note(T_CSE, "%-28s =>  %s   (value already computed)", before, quad_str(q));
                    changed++;
                } else if (found < 0) {
                    nodes[nn] = (DagNode){ .op = q->op, .type = q->type, .l = l, .r = r, .arr = arr, .ver = ver };
                    found = nn++;
                    interior++;
                }
                attach(q->res.name, found);
                continue;
            }
            if (q->op == Q_ASSIGN && is_name(&q->res)) { attach(q->res.name, leaf_of(&q->a1)); continue; }
            if (q->op == Q_STOREIDX) { bump(q->res.name); continue; }
            if (q->op == Q_CALL) {
                for (int k = 0; k < na; k++) arrs[k].ver++;           /* arrays are passed by reference */
                if (q->res.kind != A_NONE) attach(q->res.name, fresh_node());
                continue;
            }
            if (q->op == Q_READ && is_name(&q->res)) { attach(q->res.name, fresh_node()); continue; }
        }
        if (dagout && interior) print_dag(dagout, b);
    }
    free(nodes); free(vars); free(arrs);
    return changed;
}

/* ------------------------------------------------------------------ */
/* 2d. copy propagation (local)                                        */
/* ------------------------------------------------------------------ */

static int copy_propagation(Vec *f) {
    int changed = 0;
    build_blocks(f);
    Binding *map = malloc(sizeof(Binding) * (f->n + 1));
    for (int b = 0; b < nblocks; b++) {
        int nmap = 0;
        for (int i = blocks[b].start; i <= blocks[b].end; i++) {
            Quad *q = &f->q[i];
            Addr *uses[3];
            int nu = value_uses(q, uses);
            char before[320];
            snprintf(before, sizeof before, "%s", quad_str(q));
            int rep = 0;
            for (int u = 0; u < nu; u++)
                if (is_name(uses[u]))
                    for (int m = nmap - 1; m >= 0; m--)
                        if (!strcmp(map[m].name, uses[u]->name)) { *uses[u] = map[m].val; rep = 1; break; }
            if (rep) { note(T_COPY, "%-28s =>  %s", before, quad_str(q)); changed++; }

            const char *d = def_name(q);
            if (d) {
                for (int m = 0; m < nmap; m++)
                    if (!strcmp(map[m].name, d) || !strcmp(map[m].val.name, d)) { map[m] = map[--nmap]; m--; }
                if (q->op == Q_ASSIGN && is_name(&q->a1) && strcmp(q->a1.name, d) && q->a1.type == q->res.type) {
                    map[nmap].name = q->res.name; map[nmap].val = q->a1; nmap++;
                }
            }
        }
    }
    free(map);
    return changed;
}

/* ------------------------------------------------------------------ */
/* 3. loop-invariant code motion                                       */
/*  A loop is found from a backward jump (goto/if to an earlier label).*/
/*  A computation inside it whose operands are not changed in the loop */
/*  gives the same value every iteration, so it is moved in front of   */
/*  the loop header (the pre-header) and runs only once.               */
/* ------------------------------------------------------------------ */

static int defined_in(Vec *f, int from, int to, const char *name) {
    for (int k = from; k <= to; k++) {
        const char *d = def_name(&f->q[k]);
        if (d && !strcmp(d, name)) return 1;
    }
    return 0;
}

static int licm(Vec *f) {
    int changed = 0;
    for (int j = 0; j < f->n; j++) {
        Quad *jq = &f->q[j];
        if (!is_jump(jq->op)) continue;
        int h = find_label(f, jq->res.name);
        if (h < 0 || h >= j) continue;            /* not a backward jump */
        /* the loop body runs up to the LAST backward jump to this label */
        int last = j;
        for (int m = j + 1; m < f->n; m++)
            if (is_jump(f->q[m].op) && !strcmp(f->q[m].res.name, f->q[h].res.name)) last = m;
        if (last != j) continue;                  /* handle it at the last jump */

        for (int k = h + 1; k < j; k++) {
            Quad *q = &f->q[k];
            int unary = (q->op == Q_NEG || q->op == Q_NOT || q->op == Q_I2F);
            if (!(q_is_binary(q->op) || unary)) continue;
            if (q->op == Q_DIV || q->op == Q_MOD) continue;   /* could divide by zero */
            if (q->res.kind != A_TEMP) continue;
            /* the temp must be defined only here */
            int defs = 0;
            for (int m = 0; m < f->n; m++) { const char *d = def_name(&f->q[m]); if (d && !strcmp(d, q->res.name)) defs++; }
            if (defs != 1) continue;
            if (is_name(&q->a1) && defined_in(f, h, j, q->a1.name)) continue;
            if (!unary && is_name(&q->a2) && defined_in(f, h, j, q->a2.name)) continue;

            /* move instruction k to just before the loop label h */
            Quad moved = *q;
            note(T_LICM, "%-28s moved out of the loop starting at %s", quad_str(&moved), f->q[h].res.name);
            memmove(&f->q[h + 1], &f->q[h], (k - h) * sizeof(Quad));
            f->q[h] = moved;
            changed++;
            h++;                                   /* the label moved down by one */
        }
    }
    return changed;
}

/* ------------------------------------------------------------------ */
/* 4. global passes: liveness-based dead code, unreachable code, jumps */
/* ------------------------------------------------------------------ */

typedef struct { char **v; int n, cap; } Set;

static int set_has(Set *s, const char *x) { for (int i = 0; i < s->n; i++) if (!strcmp(s->v[i], x)) return 1; return 0; }
static int set_add(Set *s, const char *x) {
    if (set_has(s, x)) return 0;
    if (s->n == s->cap) { s->cap = s->cap ? 2 * s->cap : 16; s->v = realloc(s->v, s->cap * sizeof(char *)); }
    s->v[s->n++] = (char *)x;
    return 1;
}
static void set_del(Set *s, const char *x) { for (int i = 0; i < s->n; i++) if (!strcmp(s->v[i], x)) { s->v[i] = s->v[--s->n]; return; } }
static void set_copy(Set *d, Set *s) { d->n = 0; for (int i = 0; i < s->n; i++) set_add(d, s->v[i]); }

static void add_uses(Set *live, Quad *q) {
    Addr *uses[3];
    int nu = value_uses(q, uses);
    for (int u = 0; u < nu; u++) if (is_name(uses[u])) set_add(live, uses[u]->name);
    /* array names are used by loads, stores and calls (by reference) */
    if (q->op == Q_LOADIDX) set_add(live, q->a1.name);
    if (q->op == Q_STOREIDX) set_add(live, q->res.name);
}

static int dead_code(Vec *f) {
    int changed = 0;
    build_blocks(f);

    /* unreachable blocks */
    for (int b = 0; b < nblocks; b++) {
        if (blocks[b].reachable) continue;
        for (int i = blocks[b].start; i <= blocks[b].end; i++) {
            if (f->q[i].op == Q_ENDFUNC || f->q[i].op == Q_NOP) continue;
            note(T_UNREACH, "%-28s (can never run)", quad_str(&f->q[i]));
            f->q[i].op = Q_NOP;
            changed++;
        }
    }
    if (changed) { compact(f); build_blocks(f); }

    /* live-variable analysis: in[B] = use[B] U (out[B] - def[B]) */
    Set *in = calloc(nblocks, sizeof(Set)), *out = calloc(nblocks, sizeof(Set));
    int again = 1;
    while (again) {
        again = 0;
        for (int b = nblocks - 1; b >= 0; b--) {
            Set o = {0};
            for (int s = 0; s < blocks[b].nsucc; s++) {
                Set *si = &in[blocks[b].succ[s]];
                for (int k = 0; k < si->n; k++) set_add(&o, si->v[k]);
            }
            Set live = {0};
            set_copy(&live, &o);
            for (int i = blocks[b].end; i >= blocks[b].start; i--) {
                const char *d = def_name(&f->q[i]);
                if (d) set_del(&live, d);
                add_uses(&live, &f->q[i]);
            }
            if (live.n != in[b].n) again = 1;
            else for (int k = 0; k < live.n; k++) if (!set_has(&in[b], live.v[k])) { again = 1; break; }
            set_copy(&in[b], &live);
            set_copy(&out[b], &o);
            free(o.v); free(live.v);
        }
    }

    /* delete assignments whose result is never used afterwards */
    for (int b = 0; b < nblocks; b++) {
        Set live = {0};
        set_copy(&live, &out[b]);
        for (int i = blocks[b].end; i >= blocks[b].start; i--) {
            Quad *q = &f->q[i];
            const char *d = def_name(q);
            if (d && removable(q) && !set_has(&live, d)) {
                note(T_DCE, "%-28s (%s is never used afterwards)", quad_str(q), d);
                q->op = Q_NOP;
                changed++;
                continue;
            }
            if (d) set_del(&live, d);
            add_uses(&live, q);
        }
        free(live.v);
    }
    for (int b = 0; b < nblocks; b++) { free(in[b].v); free(out[b].v); }
    free(in); free(out);
    compact(f);

    /* jump to the very next instruction */
    for (int i = 0; i + 1 < f->n; i++) {
        Quad *q = &f->q[i];
        if (is_jump(q->op) && f->q[i + 1].op == Q_LABEL && !strcmp(f->q[i + 1].res.name, q->res.name)) {
            note(T_JUMP, "%-28s (jumps to the next instruction)", quad_str(q));
            q->op = Q_NOP; changed++;
        }
    }
    compact(f);

    /* labels that nobody jumps to */
    for (int i = 0; i < f->n; i++) {
        if (f->q[i].op != Q_LABEL) continue;
        int used = 0;
        for (int k = 0; k < f->n && !used; k++)
            if (is_jump(f->q[k].op) && !strcmp(f->q[k].res.name, f->q[i].res.name)) used = 1;
        if (!used) { note(T_JUMP, "%-28s (label is never used)", quad_str(&f->q[i])); f->q[i].op = Q_NOP; changed++; }
    }
    compact(f);
    return changed;
}

/* ------------------------------------------------------------------ */
/* driver                                                              */
/* ------------------------------------------------------------------ */

static void optimize_function(Vec *f, FILE *dagout) {
    cur_func = f->q[0].res.name;
    if (dagout) fprintf(dagout, "\n-- %s --\n", cur_func);
    int first = 1;
    for (int round = 0; round < 20; round++) {
        int c = 0;
        c += local_constants(f);  compact(f);
        c += global_constants(f);
        c += local_constants(f);  compact(f);
        c += dag_cse(f, first ? dagout : NULL); first = 0;
        c += copy_propagation(f);
        c += licm(f);
        c += dead_code(f);
        if (!c) break;
    }
}

void print_cfg(FILE *out) {
    Vec f = {0};
    for (int i = 0; i < ncode; i++) {
        vpush(&f, code[i]);
        if (code[i].op == Q_ENDFUNC) { print_blocks(out, &f); f.n = 0; }
    }
    free(f.q);
}

void optimize(FILE *out, int report, int dag) {
    memset(tech_count, 0, sizeof tech_count);
    for (int t = 0; t < NTECH; t++) { free(logs[t]); logs[t] = NULL; nlogs[t] = 0; }

    int before = 0, ntemp_before = 0;
    for (int i = 0; i < ncode; i++) {
        if (code[i].op != Q_FUNC && code[i].op != Q_ENDFUNC) before++;
        if (code[i].res.kind == A_TEMP && q_defines(&code[i])) ntemp_before++;
    }

    if (dag) fprintf(out, "=== Phase 6: DAGs of the basic blocks (before optimization) ===\n");

    Vec result = {0}, f = {0};
    for (int i = 0; i < ncode; i++) {
        vpush(&f, code[i]);
        if (code[i].op == Q_ENDFUNC) {
            optimize_function(&f, dag ? out : NULL);
            for (int k = 0; k < f.n; k++) vpush(&result, f.q[k]);
            f.n = 0;
        }
    }
    free(f.q);
    free(code);
    code = result.q;
    ncode = result.n;

    if (!report) return;
    int after = 0, ntemp_after = 0;
    for (int i = 0; i < ncode; i++) {
        if (code[i].op != Q_FUNC && code[i].op != Q_ENDFUNC) after++;
        if (code[i].res.kind == A_TEMP && q_defines(&code[i])) ntemp_after++;
    }

    fprintf(out, "\n=== Phase 6: transformations applied ===\n");
    for (int t = 0; t < NTECH; t++) {
        if (!nlogs[t]) continue;
        fprintf(out, "\n%s (%d):\n", tech_name[t], tech_count[t]);
        for (int k = 0; k < nlogs[t]; k++) fprintf(out, "   %s\n", logs[t][k]);
    }

    fprintf(out, "\n=== Phase 6: optimized three-address code ===\n");
    tac_print(out, code, ncode);

    fprintf(out, "\n=== Phase 6: summary ===\n");
    fprintf(out, "%-42s %6s\n", "Technique", "Count");
    for (int t = 0; t < NTECH; t++) fprintf(out, "%-42s %6d\n", tech_name[t], tech_count[t]);
    fprintf(out, "\nInstructions: %d before, %d after (%.0f%% fewer)\n", before, after,
            before ? 100.0 * (before - after) / before : 0.0);
    fprintf(out, "Temporaries:  %d before, %d after\n", ntemp_before, ntemp_after);
}

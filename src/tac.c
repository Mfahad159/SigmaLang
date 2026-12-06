/* ===================================================================
 * tac.c  -  Phase 5: Intermediate Code Generation for SigmaLang
 *
 * Translates the checked AST into THREE-ADDRESS CODE. Every
 * instruction has at most one operator and three addresses
 * (result, arg1, arg2), so it is stored as a QUADRUPLE.
 *
 * The translation is syntax-directed (Lectures 11 and 12):
 *   gen_expr(E)  returns E.place  (the variable/temp holding E's value)
 *                and emits E.code (the instructions computing it)
 *   newtemp()    creates t1, t2, ...
 *   newlabel()   creates L1, L2, ...
 *   Statements use labels for E.true / E.false / S.next exactly like
 *   the if / while translation schemes in the slides.
 * =================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tac.h"
#include "symtab.h"

Quad *code  = NULL;
int   ncode = 0;
static int cap = 0;

static int ntemps = 0, nlabels = 0;

/* label stacks for stop (break) and skip (continue) */
#define MAX_NEST 128
static char *break_lbl[MAX_NEST];
static char *cont_lbl[MAX_NEST];
static int   nbreak = 0, ncont = 0;

/* ---------------- operand constructors ---------------- */

static Addr none_addr(void) { Addr a; memset(&a, 0, sizeof a); return a; }

Addr addr_int(long v, Type t) { Addr a = none_addr(); a.kind = A_INT; a.ival = v; a.type = t; return a; }
Addr addr_float(double v)     { Addr a = none_addr(); a.kind = A_FLOAT; a.fval = v; a.type = T_DECIMAL; return a; }

static Addr addr_str_c(const char *s) { Addr a = none_addr(); a.kind = A_STR; a.sval = strdup(s); a.type = T_TEXT; return a; }
static Addr addr_var(const char *n, Type t) { Addr a = none_addr(); a.kind = A_VAR; a.name = strdup(n); a.type = t; return a; }

static Addr newtemp(Type t) {
    char buf[32];
    snprintf(buf, sizeof buf, "t%d", ++ntemps);
    Addr a = none_addr(); a.kind = A_TEMP; a.name = strdup(buf); a.type = t;
    return a;
}

static Addr newlabel(void) {
    char buf[32];
    snprintf(buf, sizeof buf, "L%d", ++nlabels);
    Addr a = none_addr(); a.kind = A_LABEL; a.name = strdup(buf);
    return a;
}

static Addr label_named(const char *n) { Addr a = none_addr(); a.kind = A_LABEL; a.name = strdup(n); return a; }

/* ---------------- emitting ---------------- */

static Quad *emit(QOp op, Type type, Addr res, Addr a1, Addr a2) {
    if (ncode == cap) {
        cap = cap ? cap * 2 : 256;
        code = realloc(code, cap * sizeof(Quad));
    }
    Quad *q = &code[ncode++];
    q->op = op; q->type = type; q->res = res; q->a1 = a1; q->a2 = a2;
    return q;
}

#define NONE none_addr()

static void emit_label(Addr l)  { emit(Q_LABEL, T_NONE, l, NONE, NONE); }
static void emit_goto(Addr l)   { emit(Q_GOTO,  T_NONE, l, NONE, NONE); }

/* ---------------- expressions ---------------- */

static Addr gen_expr(Node *e);

static Addr zero_of(Type t) {
    switch (t) {
        case T_DECIMAL: return addr_float(0.0);
        case T_TEXT:    return addr_str_c("");
        default:        return addr_int(0, t);
    }
}

/* byte offset of element 'index' :  t = index * 4 */
static Addr gen_offset(Node *index) {
    if (index->kind == N_INT)                       /* constant index: fold now */
        return addr_int(index->ival * ELEM_SIZE, T_NUM);
    Addr i = gen_expr(index);
    Addr t = newtemp(T_NUM);
    emit(Q_MUL, T_NUM, t, i, addr_int(ELEM_SIZE, T_NUM));
    return t;
}

static QOp binop_to_q(Op op, Type operand_type) {
    switch (op) {
        case OP_ADD: return operand_type == T_TEXT ? Q_CONCAT : Q_ADD;
        case OP_SUB: return Q_SUB;
        case OP_MUL: return Q_MUL;
        case OP_DIV: return Q_DIV;
        case OP_MOD: return Q_MOD;
        case OP_LT:  return Q_LT;
        case OP_GT:  return Q_GT;
        case OP_LE:  return Q_LE;
        case OP_GE:  return Q_GE;
        case OP_EQ:  return Q_EQ;
        case OP_NE:  return Q_NE;
        case OP_AND: return Q_AND;
        case OP_OR:  return Q_OR;
        default:     return Q_ADD;
    }
}

static Addr gen_call(Node *call) {
    Addr args[64];
    int n = 0;
    /* evaluate all arguments first, then pass them (Lecture 11: param ... call) */
    for (Node *a = call->a; a && n < 64; a = a->next) {
        if (a->kind == N_ID && a->sym && a->sym->is_array)
            args[n++] = addr_var(a->sym->uname, a->sym->type);   /* array by reference */
        else
            args[n++] = gen_expr(a);
    }
    for (int i = 0; i < n; i++) emit(Q_PARAM, args[i].type, NONE, args[i], NONE);
    Symbol *f = call->sym;
    Addr res = (f->type == T_NONE) ? NONE : newtemp(f->type);
    emit(Q_CALL, f->type, res, label_named(f->uname), addr_int(n, T_NUM));
    return res;
}

static Addr gen_expr(Node *e) {
    Addr l, r, t;
    switch (e->kind) {
    case N_INT:   return addr_int(e->ival, T_NUM);
    case N_CHAR:  return addr_int(e->ival, T_LETTER);
    case N_BOOL:  return addr_int(e->ival, T_FLAG);
    case N_FLOAT: return addr_float(e->fval);
    case N_STR:   return addr_str_c(e->sval);
    case N_ID:    return addr_var(e->sym->uname, e->sym->type);

    case N_INDEX: {
        Addr off = gen_offset(e->a);
        t = newtemp(e->etype);
        emit(Q_LOADIDX, e->etype, t, addr_var(e->sym->uname, e->sym->type), off);
        return t;
    }
    case N_CALL:
        return gen_call(e);

    case N_UNOP:
        l = gen_expr(e->a);
        t = newtemp(e->etype);
        if (e->op == OP_NOT)       emit(Q_NOT, T_FLAG, t, l, NONE);
        else if (e->op == OP_I2F)  emit(Q_I2F, T_DECIMAL, t, l, NONE);
        else                       emit(Q_NEG, e->etype, t, l, NONE);
        return t;

    case N_BINOP:
        l = gen_expr(e->a);
        r = gen_expr(e->b);
        t = newtemp(e->etype);
        /* the operation type is the type of the operands (num, decimal or text) */
        emit(binop_to_q(e->op, e->a->etype), e->a->etype, t, l, r);
        return t;

    default:
        return NONE;
    }
}

/* ---------------- statements ---------------- */

static void gen_stmt(Node *s);

static void gen_stmts(Node *list) { for (; list; list = list->next) gen_stmt(list); }

static QOp compound_q(Op op) {
    switch (op) {
        case OP_ADD_ASSIGN: return Q_ADD;
        case OP_SUB_ASSIGN: return Q_SUB;
        case OP_MUL_ASSIGN: return Q_MUL;
        case OP_DIV_ASSIGN: return Q_DIV;
        default:            return Q_MOD;
    }
}

static void gen_assign(Node *a) {
    Node *lv = a->a;
    Type  lt = lv->etype;

    if (lv->kind == N_ID) {
        Addr x = addr_var(lv->sym->uname, lt);
        Addr v = gen_expr(a->b);
        if (a->op == OP_ASSIGN)
            emit(Q_ASSIGN, lt, x, v, NONE);
        else if (lt == T_TEXT)                       /* text += text */
            emit(Q_CONCAT, T_TEXT, x, x, v);
        else
            emit(compound_q(a->op), lt, x, x, v);    /* x = x op v */
        return;
    }
    /* array element:  a[i] = v   or   a[i] op= v */
    Addr arr = addr_var(lv->sym->uname, lv->sym->type);
    Addr off = gen_offset(lv->a);
    Addr v   = gen_expr(a->b);
    if (a->op != OP_ASSIGN) {
        Addr old = newtemp(lt);
        emit(Q_LOADIDX, lt, old, arr, off);
        Addr t = newtemp(lt);
        emit(lt == T_TEXT ? Q_CONCAT : compound_q(a->op), lt, t, old, v);
        v = t;
    }
    emit(Q_STOREIDX, lt, arr, off, v);
}

static void gen_decl(Node *d) {
    Symbol *s = d->sym;
    if (d->kind == N_DECL) {
        Addr x = addr_var(s->uname, s->type);
        Addr v = d->a ? gen_expr(d->a) : zero_of(s->type);   /* default value */
        emit(Q_ASSIGN, s->type, x, v, NONE);
        return;
    }
    /* array: declare it, then store the initial values */
    Addr arr = addr_var(s->uname, s->type);
    emit(Q_ARRAY, s->type, arr, addr_int(s->arr_size, T_NUM), NONE);
    int k = 0;
    for (Node *v = d->a; v; v = v->next, k++) {
        Addr val = gen_expr(v);
        emit(Q_STOREIDX, s->type, arr, addr_int(k * ELEM_SIZE, T_NUM), val);
    }
}

static void gen_cond_false(Node *cond, Addr target) {
    Addr c = gen_expr(cond);
    emit(Q_IFFALSE, T_FLAG, target, c, NONE);
}

static void gen_stmt(Node *s) {
    if (!s) return;
    switch (s->kind) {
    case N_DECL: case N_ARRDECL:
        gen_decl(s);
        break;
    case N_ASSIGN:
        gen_assign(s);
        break;
    case N_CALLSTMT:
        gen_call(s->a);
        break;
    case N_BLOCK:
        gen_stmts(s->a);
        break;

    case N_IF: {
        /* ifFalse E goto Lelse ; S1 ; goto Lend ; Lelse: S2 ; Lend: */
        Addr lelse = newlabel();
        gen_cond_false(s->a, lelse);
        gen_stmt(s->b);
        if (s->c) {
            Addr lend = newlabel();
            emit_goto(lend);
            emit_label(lelse);
            gen_stmt(s->c);
            emit_label(lend);
        } else {
            emit_label(lelse);
        }
        break;
    }

    case N_WHILE: {
        /* Lbegin: ifFalse E goto Lend ; S ; goto Lbegin ; Lend: */
        Addr lbegin = newlabel(), lend = newlabel();
        emit_label(lbegin);
        gen_cond_false(s->a, lend);
        break_lbl[nbreak++] = lend.name; cont_lbl[ncont++] = lbegin.name;
        gen_stmt(s->b);
        nbreak--; ncont--;
        emit_goto(lbegin);
        emit_label(lend);
        break;
    }

    case N_DOWHILE: {
        /* Lbegin: S ; Lcont: if E goto Lbegin ; Lend: */
        Addr lbegin = newlabel(), lcont = newlabel(), lend = newlabel();
        emit_label(lbegin);
        break_lbl[nbreak++] = lend.name; cont_lbl[ncont++] = lcont.name;
        gen_stmt(s->a);
        nbreak--; ncont--;
        emit_label(lcont);
        Addr c = gen_expr(s->b);
        emit(Q_IFTRUE, T_FLAG, lbegin, c, NONE);
        emit_label(lend);
        break;
    }

    case N_FOR: {
        /* init ; Lcond: ifFalse E goto Lend ; S ; Lupd: update ; goto Lcond ; Lend: */
        Addr lcond = newlabel(), lupd = newlabel(), lend = newlabel();
        gen_stmt(s->a);
        emit_label(lcond);
        gen_cond_false(s->b, lend);
        break_lbl[nbreak++] = lend.name; cont_lbl[ncont++] = lupd.name;
        gen_stmt(s->d);
        nbreak--; ncont--;
        emit_label(lupd);
        gen_stmt(s->c);
        emit_goto(lcond);
        emit_label(lend);
        break;
    }

    case N_SWITCH: {
        /* t = E ; one test per option, jump to its body ; bodies in order
         * (falls through like C unless 'stop') ; Lend:                     */
        Addr val  = gen_expr(s->a);
        Addr lend = newlabel();
        int  n = 0;
        for (Node *c = s->b; c; c = c->next) n++;
        Addr *lcase = malloc(sizeof(Addr) * (n ? n : 1));
        int i = 0;
        for (Node *c = s->b; c; c = c->next, i++) {
            lcase[i] = newlabel();
            Addr t = newtemp(T_FLAG);
            emit(Q_EQ, s->a->etype, t, val, addr_int(c->ival, s->a->etype));
            emit(Q_IFTRUE, T_FLAG, lcase[i], t, NONE);
        }
        Addr ldef = s->c ? newlabel() : lend;
        emit_goto(ldef);
        break_lbl[nbreak++] = lend.name;
        i = 0;
        for (Node *c = s->b; c; c = c->next, i++) {
            emit_label(lcase[i]);
            gen_stmts(c->a);
        }
        if (s->c) {
            emit_label(ldef);
            if (!(s->c->kind == N_BLOCK && s->c->a == NULL)) gen_stmts(s->c);
        }
        nbreak--;
        emit_label(lend);
        free(lcase);
        break;
    }

    case N_SHOW:
        for (Node *a = s->a; a; a = a->next) {
            Addr v = gen_expr(a);
            emit(Q_WRITE, a->etype, NONE, v, NONE);
        }
        emit(Q_WRITELN, T_NONE, NONE, NONE, NONE);
        break;

    case N_TAKE: {
        Node *lv = s->a;
        if (lv->kind == N_ID) {
            emit(Q_READ, lv->etype, addr_var(lv->sym->uname, lv->etype), NONE, NONE);
        } else {
            Addr t = newtemp(lv->etype);
            emit(Q_READ, lv->etype, t, NONE, NONE);
            Addr off = gen_offset(lv->a);
            emit(Q_STOREIDX, lv->etype, addr_var(lv->sym->uname, lv->sym->type), off, t);
        }
        break;
    }

    case N_GIVE:
        if (s->a) {
            Addr v = gen_expr(s->a);
            emit(Q_RETURN, s->a->etype, NONE, v, NONE);
        } else {
            emit(Q_RETURN, T_NONE, NONE, NONE, NONE);
        }
        break;

    case N_STOP:
        if (nbreak) emit_goto(label_named(break_lbl[nbreak - 1]));
        break;
    case N_SKIP:
        if (ncont) emit_goto(label_named(cont_lbl[ncont - 1]));
        break;
    default:
        break;
    }
}

/* ---------------- functions and program ---------------- */

void tac_generate(Node *prog) {
    ncode = 0; ntemps = 0; nlabels = 0;

    for (Node *fn = prog->a; fn; fn = fn->next) {
        emit(Q_FUNC, fn->dtype, label_named(fn->sym->uname), NONE, NONE);
        for (Node *p = fn->a; p; p = p->next)
            emit(Q_FPARAM, p->dtype, addr_var(p->sym->uname, p->dtype),
                 p->is_array ? addr_int(1, T_NUM) : NONE, NONE);
        gen_stmt(fn->b);
        /* make sure every path ends with a return */
        if (ncode == 0 || code[ncode - 1].op != Q_RETURN)
            emit(Q_RETURN, T_NONE, NONE, NONE, NONE);
        emit(Q_ENDFUNC, T_NONE, NONE, NONE, NONE);
    }

    emit(Q_FUNC, T_NONE, label_named("main"), NONE, NONE);
    gen_stmt(prog->b);
    emit(Q_HALT, T_NONE, NONE, NONE, NONE);
    emit(Q_ENDFUNC, T_NONE, NONE, NONE, NONE);
}

/* ---------------- printing ---------------- */

const char *qop_symbol(QOp op) {
    switch (op) {
        case Q_ADD: return "+";   case Q_SUB: return "-";   case Q_MUL: return "*";
        case Q_DIV: return "/";   case Q_MOD: return "%";
        case Q_LT:  return "<";   case Q_GT:  return ">";   case Q_LE:  return "<=";
        case Q_GE:  return ">=";  case Q_EQ:  return "==";  case Q_NE:  return "!=";
        case Q_AND: return "and"; case Q_OR:  return "or";  case Q_NOT: return "not";
        case Q_NEG: return "minus"; case Q_I2F: return "itof"; case Q_CONCAT: return "concat";
        case Q_ASSIGN: return "=";  case Q_LOADIDX: return "=[]"; case Q_STOREIDX: return "[]=";
        case Q_ARRAY: return "array"; case Q_LABEL: return "label"; case Q_GOTO: return "goto";
        case Q_IFFALSE: return "ifFalse"; case Q_IFTRUE: return "if"; case Q_PARAM: return "param";
        case Q_CALL: return "call"; case Q_RETURN: return "return"; case Q_FUNC: return "func";
        case Q_FPARAM: return "formal"; case Q_ENDFUNC: return "endfunc"; case Q_WRITE: return "write";
        case Q_WRITELN: return "writeln"; case Q_READ: return "read"; case Q_HALT: return "halt";
        case Q_NOP: return "nop";
    }
    return "?";
}

int q_is_binary(QOp op) {
    return (op >= Q_ADD && op <= Q_OR) || op == Q_CONCAT;
}

int q_defines(Quad *q) {
    switch (q->op) {
        case Q_ASSIGN: case Q_NOT: case Q_NEG: case Q_I2F: case Q_LOADIDX: case Q_READ:
            return 1;
        case Q_CALL:
            return q->res.kind != A_NONE;
        default:
            return q_is_binary(q->op);
    }
}

const char *addr_str(Addr *a) {
    static char bufs[8][256];
    static int k = 0;
    char *b = bufs[k = (k + 1) % 8];
    switch (a->kind) {
    case A_NONE:  b[0] = '\0'; break;
    case A_VAR: case A_TEMP: case A_LABEL:
        snprintf(b, 256, "%s", a->name); break;
    case A_INT:
        if (a->type == T_LETTER && a->ival >= 32 && a->ival < 127) snprintf(b, 256, "'%c'", (int)a->ival);
        else if (a->type == T_FLAG) snprintf(b, 256, "%s", a->ival ? "true" : "false");
        else snprintf(b, 256, "%ld", a->ival);
        break;
    case A_FLOAT: snprintf(b, 256, "%g%s", a->fval, (a->fval == (long)a->fval) ? ".0" : ""); break;
    case A_STR: {
        int j = 0;
        b[j++] = '"';
        for (const char *s = a->sval; *s && j < 250; s++) {
            if (*s == '\n') { b[j++] = '\\'; b[j++] = 'n'; }
            else b[j++] = *s;
        }
        b[j++] = '"'; b[j] = '\0';
        break;
    }
    }
    return b;
}

void tac_print_one(FILE *out, Quad *q) {
    const char *r = addr_str(&q->res), *x = addr_str(&q->a1), *y = addr_str(&q->a2);
    switch (q->op) {
    case Q_ASSIGN:   fprintf(out, "%s = %s", r, x); break;
    case Q_NOT: case Q_NEG: case Q_I2F:
                     fprintf(out, "%s = %s %s", r, qop_symbol(q->op), x); break;
    case Q_LOADIDX:  fprintf(out, "%s = %s[%s]", r, x, y); break;
    case Q_STOREIDX: fprintf(out, "%s[%s] = %s", r, x, y); break;
    case Q_ARRAY:    fprintf(out, "array %s[%s]   (%s)", r, x, type_name(q->type)); break;
    case Q_LABEL:    fprintf(out, "%s:", r); break;
    case Q_GOTO:     fprintf(out, "goto %s", r); break;
    case Q_IFFALSE:  fprintf(out, "ifFalse %s goto %s", x, r); break;
    case Q_IFTRUE:   fprintf(out, "if %s goto %s", x, r); break;
    case Q_PARAM:    fprintf(out, "param %s", x); break;
    case Q_CALL:
        if (q->res.kind != A_NONE) fprintf(out, "%s = call %s, %s", r, x, y);
        else                       fprintf(out, "call %s, %s", x, y);
        break;
    case Q_RETURN:   fprintf(out, q->a1.kind ? "return %s" : "return", x); break;
    case Q_FUNC:     fprintf(out, "func %s", r); break;
    case Q_FPARAM:   fprintf(out, "formal %s%s", r, q->a1.ival ? "[]" : ""); break;
    case Q_ENDFUNC:  fprintf(out, "endfunc"); break;
    case Q_WRITE:    fprintf(out, "write %s", x); break;
    case Q_WRITELN:  fprintf(out, "writeln"); break;
    case Q_READ:     fprintf(out, "read %s", r); break;
    case Q_HALT:     fprintf(out, "halt"); break;
    case Q_NOP:      fprintf(out, "nop"); break;
    default:
        if (q_is_binary(q->op)) {
            const char *tag = (q->type == T_DECIMAL && q->op <= Q_NE) ? "f" : "";
            fprintf(out, "%s = %s %s%s %s", r, x, qop_symbol(q->op), tag, y);
        }
        break;
    }
}

void tac_print(FILE *out, Quad *q, int n) {
    for (int i = 0; i < n; i++) {
        if (q[i].op == Q_FUNC) { fprintf(out, "\n"); tac_print_one(out, &q[i]); fprintf(out, ":\n"); continue; }
        if (q[i].op == Q_LABEL) { fprintf(out, "%4d  ", i); tac_print_one(out, &q[i]); fprintf(out, "\n"); continue; }
        fprintf(out, "%4d      ", i);
        tac_print_one(out, &q[i]);
        fprintf(out, "\n");
    }
}

void tac_print_quads(FILE *out, Quad *q, int n) {
    fprintf(out, "%-5s %-9s %-22s %-22s %-14s\n", "#", "OP", "ARG1", "ARG2", "RESULT");
    fprintf(out, "------------------------------------------------------------------------------\n");
    for (int i = 0; i < n; i++)
        fprintf(out, "%-5d %-9s %-22s %-22s %-14s\n", i, qop_symbol(q[i].op),
                addr_str(&q[i].a1), addr_str(&q[i].a2), addr_str(&q[i].res));
}

/* Triples: no result field; a temporary is referred to by the number
 * of the instruction that computed it, e.g. (4). When the result is a
 * program variable or label it becomes an ordinary operand, e.g.
 * x = t3  is the triple  (=, x, (2)).                               */
void tac_print_triples(FILE *out, Quad *q, int n) {
    int *def = calloc(ntemps + 2, sizeof(int));
    for (int i = 0; i < n; i++)
        if (q[i].res.kind == A_TEMP) def[atoi(q[i].res.name + 1)] = i;

    fprintf(out, "%-5s %-9s %-20s %-20s %s\n", "#", "OP", "ARG1", "ARG2", "ARG3");
    fprintf(out, "----------------------------------------------------------------------\n");
    for (int i = 0; i < n; i++) {
        Addr *ops[3];
        int k = 0;
        if (q[i].res.kind == A_VAR || q[i].res.kind == A_LABEL) ops[k++] = &q[i].res;
        if (q[i].a1.kind != A_NONE) ops[k++] = &q[i].a1;
        if (q[i].a2.kind != A_NONE) ops[k++] = &q[i].a2;
        char s[3][64] = {"", "", ""};
        for (int j = 0; j < k; j++) {
            if (ops[j]->kind == A_TEMP) snprintf(s[j], 64, "(%d)", def[atoi(ops[j]->name + 1)]);
            else snprintf(s[j], 64, "%s", addr_str(ops[j]));
        }
        fprintf(out, "%-5d %-9s %-20s %-20s %s\n", i, qop_symbol(q[i].op), s[0], s[1], s[2]);
    }
    free(def);
}

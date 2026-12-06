/* ===================================================================
 * semantic.c  -  Phase 4: Semantic Analysis for SigmaLang
 *
 * Walks the AST once (after functions are registered) and checks the
 * rules that a context-free grammar cannot express:
 *   - declare before use, no redeclaration in the same scope
 *   - static (block) scoping with a stack of scopes
 *   - type checking of every expression and statement
 *   - implicit conversion num -> decimal (an explicit node is inserted)
 *   - function calls: number/types of arguments, overloading, return type
 *   - stop/skip only in the right places
 *
 * Attribute view (syntax-directed definition):
 *   E.type is a SYNTHESIZED attribute: computed from the children
 *   (check_expr returns it bottom-up).
 *   The expected type of an initialiser / argument / give value is an
 *   INHERITED attribute: it comes from the declaration or the function
 *   (passed down into coerce()), so the whole scheme is L-attributed.
 * =================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "ast.h"
#include "symtab.h"
#include "semantic.h"

extern const char *src_file;

static int     errors      = 0;
static Symbol *cur_func    = NULL;   /* function being checked (NULL = main) */
static int     loop_depth  = 0;
static int     switch_depth = 0;
static int     give_count  = 0;

static void sem_error(int line, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "%s:%d: semantic error: ", src_file, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    errors++;
}

/* ---------------- type helpers ---------------- */

static int is_numeric(Type t) { return t == T_NUM || t == T_DECIMAL || t == T_LETTER; }
static int is_integer(Type t) { return t == T_NUM || t == T_LETTER; }

/* can a value of type 'from' be stored in a variable of type 'to'? */
static int assignable(Type to, Type from) {
    if (to == from) return 1;
    if (to == T_DECIMAL && is_integer(from)) return 1;   /* widening */
    if (to == T_NUM && from == T_LETTER) return 1;       /* character code */
    return 0;
}

/* Make the expression in *slot have type 'to'. For num -> decimal we
 * insert an explicit conversion node, so later phases see it.        */
static void coerce(Node **slot, Type to) {
    Node *e = *slot;
    if (!e || e->etype == to || e->etype == T_ERROR) return;
    if (to == T_DECIMAL && is_integer(e->etype)) {
        Node *conv = new_node(N_UNOP, e->line);
        conv->op = OP_I2F;
        conv->a = e;
        conv->etype = T_DECIMAL;
        conv->next = e->next;       /* keep list links intact */
        e->next = NULL;
        *slot = conv;
    }
}

/* ---------------- expressions ---------------- */

static Type check_expr(Node **slot, int allow_array, int allow_none);
static void check_stmts(Node *list);
static void check_stmt(Node *s);

static void type_list(Symbol *f, char *buf, size_t sz) {
    int n = snprintf(buf, sz, "%s(", f->name);
    for (int i = 0; i < f->nparams && n < (int)sz; i++)
        n += snprintf(buf + n, sz - n, "%s%s%s", i ? ", " : "",
                      type_name(f->ptypes[i]), f->parray[i] ? "[]" : "");
    snprintf(buf + n, sz - n, ")");
}

/* Resolve a call, choosing among overloads, and check the arguments. */
static Type check_call(Node *call, int allow_none) {
    Type   at[MAX_PARAMS];
    int    aarr[MAX_PARAMS];
    int    nargs = 0, bad = 0;

    for (Node **pp = &call->a; *pp; pp = &(*pp)->next) {
        Type t = check_expr(pp, 1, 0);
        if (nargs < MAX_PARAMS) {
            at[nargs] = t;
            aarr[nargs] = ((*pp)->kind == N_ID && (*pp)->sym && (*pp)->sym->is_array);
        }
        if (t == T_ERROR) bad = 1;
        nargs++;
    }

    Symbol *cands[32];
    int ncand;
    st_functions(call->name, cands, 32, &ncand);
    if (ncand == 0) {
        Symbol *v = st_lookup(call->name);
        if (v) sem_error(call->line, "'%s' is a %s, not a function", call->name, type_name(v->type));
        else   sem_error(call->line, "call to undeclared function '%s'", call->name);
        return call->etype = T_ERROR;
    }
    if (bad) return call->etype = T_ERROR;

    /* pass 1: exact match, pass 2: match with widening conversions */
    Symbol *pick = NULL;
    int matches = 0;
    for (int pass = 0; pass < 2 && !pick; pass++) {
        matches = 0;
        for (int c = 0; c < ncand; c++) {
            Symbol *f = cands[c];
            if (f->nparams != nargs) continue;
            int ok = 1;
            for (int i = 0; i < nargs && ok; i++) {
                if (f->parray[i] != aarr[i]) ok = 0;
                else if (pass == 0 ? f->ptypes[i] != at[i] : !assignable(f->ptypes[i], at[i])) ok = 0;
            }
            if (ok) { matches++; if (!pick) pick = f; }
        }
        if (matches > 1) {
            sem_error(call->line, "call to '%s' is ambiguous between overloads", call->name);
            return call->etype = T_ERROR;
        }
    }

    if (!pick) {
        char sig[256];
        if (ncand == 1) {
            Symbol *f = cands[0];
            type_list(f, sig, sizeof sig);
            if (f->nparams != nargs)
                sem_error(call->line, "function %s expects %d argument(s) but %d given",
                          sig, f->nparams, nargs);
            else
                sem_error(call->line, "argument types do not match function %s", sig);
        } else {
            sem_error(call->line, "no overload of '%s' accepts these %d argument(s)", call->name, nargs);
        }
        return call->etype = T_ERROR;
    }

    /* convert arguments to the parameter types (num -> decimal) */
    int i = 0;
    for (Node **pp = &call->a; *pp; pp = &(*pp)->next, i++)
        if (!pick->parray[i]) coerce(pp, pick->ptypes[i]);

    call->sym = pick;
    if (pick->type == T_NONE && !allow_none) {
        sem_error(call->line, "function '%s' gives no value (none) and cannot be used in an expression",
                  call->name);
        return call->etype = T_ERROR;
    }
    return call->etype = pick->type;
}

static Type check_expr(Node **slot, int allow_array, int allow_none) {
    Node *e = *slot;
    Type l, r;
    Symbol *s;

    switch (e->kind) {
    case N_INT:   return e->etype = T_NUM;
    case N_FLOAT: return e->etype = T_DECIMAL;
    case N_CHAR:  return e->etype = T_LETTER;
    case N_STR:   return e->etype = T_TEXT;
    case N_BOOL:  return e->etype = T_FLAG;

    case N_ID:
        s = st_lookup(e->name);
        if (!s || s->kind == S_FUNC) {
            sem_error(e->line, s ? "function '%s' used as a variable" : "undeclared variable '%s'", e->name);
            return e->etype = T_ERROR;
        }
        e->sym = s;
        if (s->is_array && !allow_array) {
            sem_error(e->line, "array '%s' must be used with an index, e.g. %s[0]", e->name, e->name);
            return e->etype = T_ERROR;
        }
        return e->etype = s->type;

    case N_INDEX:
        s = st_lookup(e->name);
        if (!s || s->kind == S_FUNC) {
            sem_error(e->line, "undeclared array '%s'", e->name);
            return e->etype = T_ERROR;
        }
        e->sym = s;
        if (!s->is_array) {
            sem_error(e->line, "'%s' is not an array and cannot be indexed", e->name);
            return e->etype = T_ERROR;
        }
        l = check_expr(&e->a, 0, 0);
        if (l != T_ERROR && !is_integer(l))
            sem_error(e->line, "array index must be num, not %s", type_name(l));
        /* constant index out of range */
        if (e->a->kind == N_INT && s->arr_size && (e->a->ival < 0 || e->a->ival >= s->arr_size))
            sem_error(e->line, "index %ld is outside array '%s' (size %d)", e->a->ival, e->name, s->arr_size);
        return e->etype = s->type;

    case N_CALL:
        return check_call(e, allow_none);

    case N_UNOP:
        if (e->op == OP_I2F) return e->etype = T_DECIMAL;
        l = check_expr(&e->a, 0, 0);
        if (l == T_ERROR) return e->etype = T_ERROR;
        if (e->op == OP_NOT) {
            if (l != T_FLAG) { sem_error(e->line, "'not' needs a flag operand, got %s", type_name(l)); return e->etype = T_ERROR; }
            return e->etype = T_FLAG;
        }
        /* unary minus */
        if (!is_numeric(l)) { sem_error(e->line, "unary '-' needs a number, got %s", type_name(l)); return e->etype = T_ERROR; }
        return e->etype = (l == T_DECIMAL ? T_DECIMAL : T_NUM);

    case N_BINOP:
        l = check_expr(&e->a, 0, 0);
        r = check_expr(&e->b, 0, 0);
        if (l == T_ERROR || r == T_ERROR) return e->etype = T_ERROR;
        switch (e->op) {
        case OP_ADD:
            if (l == T_TEXT && r == T_TEXT) return e->etype = T_TEXT;   /* operator overloading: concat */
            /* fall through */
        case OP_SUB: case OP_MUL: case OP_DIV:
            if (!is_numeric(l) || !is_numeric(r)) {
                sem_error(e->line, "operator '%s' cannot be applied to %s and %s",
                          op_name(e->op), type_name(l), type_name(r));
                return e->etype = T_ERROR;
            }
            if (l == T_DECIMAL || r == T_DECIMAL) {
                coerce(&e->a, T_DECIMAL); coerce(&e->b, T_DECIMAL);
                return e->etype = T_DECIMAL;
            }
            return e->etype = T_NUM;
        case OP_MOD:
            if (!is_integer(l) || !is_integer(r)) {
                sem_error(e->line, "operator '%%' needs num operands, got %s and %s", type_name(l), type_name(r));
                return e->etype = T_ERROR;
            }
            return e->etype = T_NUM;
        case OP_LT: case OP_GT: case OP_LE: case OP_GE:
            if (!is_numeric(l) || !is_numeric(r)) {
                sem_error(e->line, "cannot compare %s %s %s", type_name(l), op_name(e->op), type_name(r));
                return e->etype = T_ERROR;
            }
            if (l == T_DECIMAL || r == T_DECIMAL) { coerce(&e->a, T_DECIMAL); coerce(&e->b, T_DECIMAL); }
            return e->etype = T_FLAG;
        case OP_EQ: case OP_NE:
            if (is_numeric(l) && is_numeric(r)) {
                if (l == T_DECIMAL || r == T_DECIMAL) { coerce(&e->a, T_DECIMAL); coerce(&e->b, T_DECIMAL); }
                return e->etype = T_FLAG;
            }
            if (l == r) return e->etype = T_FLAG;               /* text==text, flag==flag */
            sem_error(e->line, "cannot compare %s %s %s", type_name(l), op_name(e->op), type_name(r));
            return e->etype = T_ERROR;
        case OP_AND: case OP_OR:
            if (l != T_FLAG || r != T_FLAG) {
                sem_error(e->line, "'%s' needs flag operands, got %s and %s", op_name(e->op), type_name(l), type_name(r));
                return e->etype = T_ERROR;
            }
            return e->etype = T_FLAG;
        default:
            return e->etype = T_ERROR;
        }

    default:
        return e->etype = T_ERROR;
    }
}

/* check a condition of when / repeat / aslongas */
static void check_cond(Node **slot, const char *what) {
    Type t = check_expr(slot, 0, 0);
    if (t != T_ERROR && t != T_FLAG)
        sem_error((*slot)->line, "condition of '%s' must be a flag (true/false), got %s", what, type_name(t));
}

/* type of an assignment target (variable or array element) */
static Type check_lvalue(Node **slot) {
    Node *lv = *slot;
    Type t = check_expr(slot, 0, 0);
    if (t != T_ERROR && lv->sym && lv->sym->kind == S_FUNC) return T_ERROR;
    return t;
}

/* ---------------- statements ---------------- */

static void check_block(Node *block, const char *owner) {
    char name[96];
    snprintf(name, sizeof name, "%s (line %d)", owner, block->line);
    st_open_scope(name);
    check_stmts(block->a);
    st_close_scope();
}

static void check_decl(Node *d) {
    Symbol *old = st_lookup_current(d->name);
    if (d->dtype == T_NONE) {
        sem_error(d->line, "variable '%s' cannot have type none", d->name);
        return;
    }

    if (d->kind == N_DECL) {
        if (d->a) {
            Type t = check_expr(&d->a, 0, 0);
            if (t != T_ERROR) {
                if (!assignable(d->dtype, t))
                    sem_error(d->line, "cannot initialise %s '%s' with a %s value",
                              type_name(d->dtype), d->name, type_name(t));
                else coerce(&d->a, d->dtype);
            }
        }
    } else { /* array */
        if (d->arr_size <= 0)
            sem_error(d->line, "array '%s' must have a size greater than 0", d->name);
        int count = 0;
        for (Node **pp = &d->a; *pp; pp = &(*pp)->next) {
            Type t = check_expr(pp, 0, 0);
            count++;
            if (t == T_ERROR) continue;
            if (!assignable(d->dtype, t))
                sem_error((*pp)->line, "array '%s' holds %s but element %d is %s",
                          d->name, type_name(d->dtype), count, type_name(t));
            else coerce(pp, d->dtype);
        }
        if (count > d->arr_size && d->arr_size > 0)
            sem_error(d->line, "too many initial values for array '%s' (%d given, size %d)",
                      d->name, count, d->arr_size);
    }

    if (old) {
        sem_error(d->line, "'%s' is already declared in this scope (line %d)", d->name, old->line);
        return;
    }
    /* insert AFTER checking the initialiser, so  num x = x;  is an error */
    Symbol *s = st_insert(d->name, S_VAR, d->dtype, d->line);
    s->is_array = (d->kind == N_ARRDECL);
    s->arr_size = d->arr_size;
    d->sym = s;
}

static void check_assign(Node *a) {
    Type lt = check_lvalue(&a->a);
    Type rt = check_expr(&a->b, 0, 0);
    if (lt == T_ERROR || rt == T_ERROR) return;

    if (a->op == OP_ASSIGN) {
        if (!assignable(lt, rt))
            sem_error(a->line, "cannot assign a %s value to %s '%s'%s", type_name(rt), type_name(lt),
                      a->a->name, (lt == T_NUM && rt == T_DECIMAL) ? " (no automatic decimal -> num)" : "");
        else coerce(&a->b, lt);
        return;
    }
    /* compound assignment  x op= e  means  x = x op e */
    if (a->op == OP_ADD_ASSIGN && lt == T_TEXT && rt == T_TEXT) return;   /* text += text */
    if (!is_numeric(lt) || !is_numeric(rt)) {
        sem_error(a->line, "operator '%s' cannot be used with %s and %s", op_name(a->op), type_name(lt), type_name(rt));
        return;
    }
    if (a->op == OP_MOD_ASSIGN && (!is_integer(lt) || !is_integer(rt))) {
        sem_error(a->line, "operator '%%=' needs num operands");
        return;
    }
    if (is_integer(lt) && rt == T_DECIMAL) {
        sem_error(a->line, "cannot use a decimal value with %s '%s' (no automatic decimal -> num)",
                  type_name(lt), a->a->name);
        return;
    }
    coerce(&a->b, lt == T_DECIMAL ? T_DECIMAL : rt);
}

static void check_stmt(Node *s) {
    if (!s) return;
    switch (s->kind) {
    case N_DECL: case N_ARRDECL:
        check_decl(s);
        break;
    case N_ASSIGN:
        check_assign(s);
        break;
    case N_CALLSTMT:
        check_call(s->a, 1);
        break;
    case N_BLOCK:
        check_block(s, "block");
        break;
    case N_IF:
        check_cond(&s->a, "when");
        check_block(s->b, "when");
        if (s->c) {
            if (s->c->kind == N_IF) check_stmt(s->c);
            else check_block(s->c, "otherwise");
        }
        break;
    case N_SWITCH: {
        Type t = check_expr(&s->a, 0, 0);
        if (t != T_ERROR && !is_integer(t))
            sem_error(s->line, "choose needs a num or letter value, got %s", type_name(t));
        switch_depth++;
        for (Node *c = s->b; c; c = c->next) {
            for (Node *d = s->b; d != c; d = d->next)
                if (d->ival == c->ival) {
                    sem_error(c->line, "duplicate option %ld in choose", c->ival);
                    break;
                }
            char name[64];
            snprintf(name, sizeof name, "option %ld (line %d)", c->ival, c->line);
            st_open_scope(name);
            check_stmts(c->a);
            st_close_scope();
        }
        if (s->c) {
            st_open_scope("fallback");
            check_stmts(s->c->kind == N_BLOCK && s->c->a == NULL ? NULL : s->c);
            st_close_scope();
        }
        switch_depth--;
        break;
    }
    case N_FOR: {
        char name[64];
        snprintf(name, sizeof name, "repeat (line %d)", s->line);
        st_open_scope(name);                 /* the loop variable lives here */
        check_stmt(s->a);
        check_cond(&s->b, "repeat");
        check_stmt(s->c);
        loop_depth++;
        check_block(s->d, "repeat body");
        loop_depth--;
        st_close_scope();
        break;
    }
    case N_WHILE:
        check_cond(&s->a, "aslongas");
        loop_depth++;
        check_block(s->b, "aslongas");
        loop_depth--;
        break;
    case N_DOWHILE:
        loop_depth++;
        check_block(s->a, "do");
        loop_depth--;
        check_cond(&s->b, "do-aslongas");
        break;
    case N_SHOW:
        for (Node **pp = &s->a; *pp; pp = &(*pp)->next)
            check_expr(pp, 0, 0);
        break;
    case N_TAKE: {
        Type t = check_lvalue(&s->a);
        if (t == T_FLAG)
            sem_error(s->line, "take cannot read a flag value");
        break;
    }
    case N_GIVE:
        give_count++;
        if (!cur_func) {
            sem_error(s->line, "'give' can only be used inside a function, not in main");
            if (s->a) check_expr(&s->a, 0, 0);
            break;
        }
        if (cur_func->type == T_NONE) {
            if (s->a) sem_error(s->line, "function '%s' is none and cannot give a value", cur_func->name);
            break;
        }
        if (!s->a) {
            sem_error(s->line, "function '%s' must give a %s value", cur_func->name, type_name(cur_func->type));
            break;
        }
        {
            Type t = check_expr(&s->a, 0, 0);
            if (t == T_ERROR) break;
            if (!assignable(cur_func->type, t))
                sem_error(s->line, "function '%s' must give %s, but this value is %s",
                          cur_func->name, type_name(cur_func->type), type_name(t));
            else coerce(&s->a, cur_func->type);
        }
        break;
    case N_STOP:
        if (loop_depth == 0 && switch_depth == 0)
            sem_error(s->line, "'stop' is only allowed inside a loop or choose");
        break;
    case N_SKIP:
        if (loop_depth == 0)
            sem_error(s->line, "'skip' is only allowed inside a loop");
        break;
    default:
        break;
    }
}

static void check_stmts(Node *list) {
    for (Node *s = list; s; s = s->next) check_stmt(s);
}

/* ---------------- functions and program ---------------- */

static int same_signature(Symbol *f, Node *params) {
    int i = 0;
    for (Node *p = params; p; p = p->next, i++)
        if (i >= f->nparams || f->ptypes[i] != p->dtype || f->parray[i] != p->is_array) return 0;
    return i == f->nparams;
}

static void register_function(Node *fn) {
    Symbol *cands[32];
    int n;
    st_functions(fn->name, cands, 32, &n);
    for (int i = 0; i < n; i++)
        if (same_signature(cands[i], fn->a)) {
            sem_error(fn->line, "function '%s' with the same parameter types is already declared (line %d)",
                      fn->name, cands[i]->line);
            return;
        }
    Symbol *v = st_lookup_current(fn->name);
    if (v && v->kind != S_FUNC) {
        sem_error(fn->line, "'%s' is already declared", fn->name);
        return;
    }
    Symbol *f = st_insert(fn->name, S_FUNC, fn->dtype, fn->line);
    f->decl = fn;
    fn->sym = f;
    for (Node *p = fn->a; p; p = p->next) {
        if (f->nparams >= MAX_PARAMS) { sem_error(fn->line, "too many parameters"); break; }
        if (p->dtype == T_NONE) sem_error(p->line, "parameter '%s' cannot have type none", p->name);
        f->ptypes[f->nparams] = p->dtype;
        f->parray[f->nparams] = p->is_array;
        f->nparams++;
    }
}

/* overloaded functions get unique names: square_num, square_decimal */
static void name_overloads(Node *funcs) {
    for (Node *fn = funcs; fn; fn = fn->next) {
        if (!fn->sym) continue;
        Symbol *cands[32];
        int n;
        st_functions(fn->name, cands, 32, &n);
        if (n < 2) continue;
        char buf[256];
        int len = snprintf(buf, sizeof buf, "%s", fn->name);
        for (int i = 0; i < fn->sym->nparams && len < (int)sizeof buf; i++)
            len += snprintf(buf + len, sizeof buf - len, "_%s%s",
                            type_name(fn->sym->ptypes[i]), fn->sym->parray[i] ? "arr" : "");
        if (fn->sym->nparams == 0) snprintf(buf + len, sizeof buf - len, "_void");
        free(fn->sym->uname);
        fn->sym->uname = strdup(buf);
    }
}

static void check_function(Node *fn) {
    if (!fn->sym) return;          /* was a duplicate */
    char owner[96];
    type_list(fn->sym, owner, sizeof owner);
    char scope[110];
    snprintf(scope, sizeof scope, "func %s", owner);

    cur_func = fn->sym;
    give_count = 0;
    st_open_scope(scope);
    for (Node *p = fn->a; p; p = p->next) {
        Symbol *old = st_lookup_current(p->name);
        if (old) { sem_error(p->line, "parameter '%s' is declared twice", p->name); continue; }
        Symbol *s = st_insert(p->name, S_PARAM, p->dtype, p->line);
        s->is_array = p->is_array;
        p->sym = s;
    }
    /* the body shares the parameters' scope, so a local cannot redeclare a parameter */
    check_stmts(fn->b->a);
    st_close_scope();

    if (fn->dtype != T_NONE && give_count == 0)
        sem_error(fn->line, "function '%s' must give a %s value but has no 'give'",
                  fn->name, type_name(fn->dtype));
    cur_func = NULL;
}

int analyze(Node *prog) {
    errors = 0;
    st_init();
    st_open_scope("global");

    for (Node *fn = prog->a; fn; fn = fn->next) register_function(fn);
    name_overloads(prog->a);
    for (Node *fn = prog->a; fn; fn = fn->next) check_function(fn);

    cur_func = NULL;
    st_open_scope("main");
    check_stmts(prog->b->a);
    st_close_scope();

    st_close_scope();
    return errors;
}

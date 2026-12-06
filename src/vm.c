/* vm.c - Phase 7: simulator for the Sigma Register Machine (SRM)
 *
 * Runs the instructions in mcode[] produced by codegen.c.
 *   - registers R0..R7 and RV hold values (num, decimal, letter, flag,
 *     text or an array reference)
 *   - each CALL creates an activation record (frame): the memory slots of
 *     the called function, the return address and the saved registers
 *   - PUSH puts arguments on an argument stack; CALL moves them into the
 *     new frame where LDA reads them
 * It also counts the executed instructions and their cost (cycles).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codegen.h"

typedef enum { V_INT, V_FLOAT, V_CHAR, V_BOOL, V_STR, V_ARR } VTag;

typedef struct Value {
    VTag   tag;
    long   i;
    double f;
    char  *s;
    struct Value *arr;
    int    len;
} Value;

typedef struct {
    Value *slots;
    int    ret_pc;
    Value  saved[NREG];
    Value  args[64];
    int    nargs;
} Frame;

#define MAX_DEPTH 10000
#define MAX_STEPS 50000000L

static Value  R[NREG], RV;
static Frame *frames;
static int    depth;
static Value  argstack[256];
static int    nargstack;

static void die(int pc, const char *msg) {
    fflush(stdout);
    fprintf(stderr, "runtime error at instruction %d: %s\n", pc, msg);
    exit(2);
}

static Value from_imm(Addr *a) {
    Value v; memset(&v, 0, sizeof v);
    switch (a->kind) {
    case A_FLOAT: v.tag = V_FLOAT; v.f = a->fval; break;
    case A_STR:   v.tag = V_STR; v.s = a->sval; break;
    default:
        v.tag = a->type == T_LETTER ? V_CHAR : a->type == T_FLAG ? V_BOOL : V_INT;
        v.i = a->ival;
        break;
    }
    return v;
}

static Value zero_of(Type t) {
    Value v; memset(&v, 0, sizeof v);
    switch (t) {
    case T_DECIMAL: v.tag = V_FLOAT; break;
    case T_TEXT:    v.tag = V_STR; v.s = ""; break;
    case T_LETTER:  v.tag = V_CHAR; break;
    case T_FLAG:    v.tag = V_BOOL; break;
    default:        v.tag = V_INT; break;
    }
    return v;
}

static Value mk_int(long x)    { Value v; memset(&v, 0, sizeof v); v.tag = V_INT; v.i = x; return v; }
static Value mk_bool(int x)    { Value v = mk_int(x != 0); v.tag = V_BOOL; return v; }
static Value mk_float(double x){ Value v; memset(&v, 0, sizeof v); v.tag = V_FLOAT; v.f = x; return v; }

static double as_f(Value v) { return v.tag == V_FLOAT ? v.f : (double)v.i; }

static void fmt_decimal(double d, char *b, int n) {
    if (d == (long)d && d < 1e15 && d > -1e15) snprintf(b, n, "%.1f", d);
    else snprintf(b, n, "%g", d);
}

static char *to_text(Value v) {
    char b[64];
    switch (v.tag) {
    case V_STR:   return v.s;
    case V_FLOAT: fmt_decimal(v.f, b, sizeof b); break;
    case V_CHAR:  b[0] = (char)v.i; b[1] = 0; break;
    case V_BOOL:  strcpy(b, v.i ? "true" : "false"); break;
    default:      snprintf(b, sizeof b, "%ld", v.i); break;
    }
    return strdup(b);
}

/* compare two values: <0, 0, >0 (numbers, letters, flags or text) */
static int compare(Value a, Value b) {
    if (a.tag == V_STR && b.tag == V_STR) return strcmp(a.s, b.s);
    if (a.tag == V_FLOAT || b.tag == V_FLOAT) { double x = as_f(a), y = as_f(b); return (x > y) - (x < y); }
    return (a.i > b.i) - (a.i < b.i);
}

/* read one whitespace-separated word from the input */
static int read_word(char *b, int n) {
    int c, k = 0;
    while ((c = getchar()) != EOF && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) { }
    while (c != EOF && c != ' ' && c != '\t' && c != '\n' && c != '\r') {
        if (k < n - 1) b[k++] = (char)c;
        c = getchar();
    }
    b[k] = 0;
    return k > 0;
}

static Value *slot(int pc, MInstr *m) {
    if (m->slot < 0) die(pc, "bad memory slot");
    return &frames[depth].slots[m->slot];
}

static void enter(int pc, int fpc) {
    if (depth + 1 >= MAX_DEPTH) die(pc, "too many nested calls (infinite recursion?)");
    Frame *f = &frames[++depth];
    f->slots = calloc(mcode[fpc].nslots + 1, sizeof(Value));
    f->ret_pc = pc + 1;
    memcpy(f->saved, R, sizeof R);       /* the caller's registers are kept safe */
    f->nargs = 0;
}

int vm_run(int stats) {
    int main_pc = -1;
    for (int i = 0; i < nmcode; i++)
        if (mcode[i].op == M_FUNC && !strcmp(mcode[i].name, "main")) main_pc = i;
    if (main_pc < 0) { fprintf(stderr, "no main\n"); return 1; }

    frames = calloc(MAX_DEPTH, sizeof(Frame));
    depth = -1;
    enter(-1, main_pc);
    memset(R, 0, sizeof R);

    long steps = 0, cycles = 0;
    int pc = main_pc + 1;
    char word[512];

    for (;;) {
        if (pc < 0 || pc >= nmcode) die(pc, "program counter out of range");
        MInstr *m = &mcode[pc];
        if (++steps > MAX_STEPS) die(pc, "too many steps (infinite loop?)");
        if (m->op != M_FUNC && m->op != M_LABEL) cycles += minstr_cost(m);
        Value b = m->has_imm ? from_imm(&m->imm) : (m->rt >= 0 ? R[m->rt] : mk_int(0));
        Value a = m->rs >= 0 ? R[m->rs] : mk_int(0);
        int next = pc + 1;

        switch (m->op) {
        case M_NOP: case M_FUNC: case M_LABEL: break;
        case M_LD:   R[m->rd] = *slot(pc, m); break;
        case M_LDI:  R[m->rd] = from_imm(&m->imm); break;
        case M_ST:   *slot(pc, m) = a; break;
        case M_MOV:  R[m->rd] = a; break;
        case M_LDA:
            if (m->imm.ival >= frames[depth].nargs) die(pc, "missing argument");
            R[m->rd] = frames[depth].args[m->imm.ival];
            break;
        case M_ALLOC: {
            Value *s = slot(pc, m);
            int n = (int)m->imm.ival;
            s->tag = V_ARR; s->len = n; s->arr = malloc((n ? n : 1) * sizeof(Value));
            for (int k = 0; k < n; k++) s->arr[k] = zero_of(m->imm.type);
            break;
        }
        case M_LDX: case M_STX: {
            Value *s = slot(pc, m);
            if (s->tag != V_ARR) die(pc, "not an array");
            long idx = a.i / 4;
            if (a.i % 4 || idx < 0 || idx >= s->len) {
                char msg[96]; snprintf(msg, sizeof msg, "array index %ld out of range for %s[%d]", a.i / 4, m->name, s->len);
                die(pc, msg);
            }
            if (m->op == M_LDX) R[m->rd] = s->arr[idx]; else s->arr[idx] = R[m->rt];
            break;
        }
        case M_ADD: R[m->rd] = mk_int(a.i + b.i); break;
        case M_SUB: R[m->rd] = mk_int(a.i - b.i); break;
        case M_MUL: R[m->rd] = mk_int(a.i * b.i); break;
        case M_DIV: if (!b.i) die(pc, "division by zero"); R[m->rd] = mk_int(a.i / b.i); break;
        case M_MOD: if (!b.i) die(pc, "division by zero"); R[m->rd] = mk_int(a.i % b.i); break;
        case M_SHL: R[m->rd] = mk_int(a.i << b.i); break;
        case M_INC: R[m->rd] = mk_int(R[m->rd].i + 1); break;
        case M_DEC: R[m->rd] = mk_int(R[m->rd].i - 1); break;
        case M_FADD: R[m->rd] = mk_float(as_f(a) + as_f(b)); break;
        case M_FSUB: R[m->rd] = mk_float(as_f(a) - as_f(b)); break;
        case M_FMUL: R[m->rd] = mk_float(as_f(a) * as_f(b)); break;
        case M_FDIV: if (as_f(b) == 0) die(pc, "division by zero"); R[m->rd] = mk_float(as_f(a) / as_f(b)); break;
        case M_CAT: {
            char *x = to_text(a), *y = to_text(b);
            char *s = malloc(strlen(x) + strlen(y) + 1);
            strcpy(s, x); strcat(s, y);
            Value v; memset(&v, 0, sizeof v); v.tag = V_STR; v.s = s;
            R[m->rd] = v;
            break;
        }
        case M_SLT: case M_FSLT: R[m->rd] = mk_bool(compare(a, b) <  0); break;
        case M_SGT: case M_FSGT: R[m->rd] = mk_bool(compare(a, b) >  0); break;
        case M_SLE: case M_FSLE: R[m->rd] = mk_bool(compare(a, b) <= 0); break;
        case M_SGE: case M_FSGE: R[m->rd] = mk_bool(compare(a, b) >= 0); break;
        case M_SEQ: case M_FSEQ: R[m->rd] = mk_bool(compare(a, b) == 0); break;
        case M_SNE: case M_FSNE: R[m->rd] = mk_bool(compare(a, b) != 0); break;
        case M_AND: R[m->rd] = mk_bool(a.i && b.i); break;
        case M_OR:  R[m->rd] = mk_bool(a.i || b.i); break;
        case M_NOT: R[m->rd] = mk_bool(!a.i); break;
        case M_NEG: R[m->rd] = mk_int(-a.i); break;
        case M_FNEG: R[m->rd] = mk_float(-a.f); break;
        case M_ITOF: R[m->rd] = mk_float((double)a.i); break;

        case M_JMP: next = m->target; break;
        case M_BZ:  if (!a.i) next = m->target; break;
        case M_BNZ: if (a.i)  next = m->target; break;
        case M_BLT: if (compare(a, b) <  0) next = m->target; break;
        case M_BGT: if (compare(a, b) >  0) next = m->target; break;
        case M_BLE: if (compare(a, b) <= 0) next = m->target; break;
        case M_BGE: if (compare(a, b) >= 0) next = m->target; break;
        case M_BEQ: if (compare(a, b) == 0) next = m->target; break;
        case M_BNE: if (compare(a, b) != 0) next = m->target; break;

        case M_PUSH:
            if (nargstack >= 256) die(pc, "argument stack overflow");
            argstack[nargstack++] = m->has_imm ? b : a;
            break;
        case M_CALL: {
            int n = (int)m->imm.ival;
            enter(pc, m->target);
            for (int k = 0; k < n; k++) frames[depth].args[k] = argstack[nargstack - n + k];
            frames[depth].nargs = n;
            nargstack -= n;
            next = m->target + 1;
            break;
        }
        case M_SETRV: RV = m->has_imm ? b : a; break;
        case M_GETRV: R[m->rd] = RV; break;
        case M_RET: {
            Frame *f = &frames[depth];
            next = f->ret_pc;
            memcpy(R, f->saved, sizeof R);    /* restore the caller's registers */
            free(f->slots);
            depth--;
            break;
        }
        case M_HALT:
            fflush(stdout);
            if (stats)
                fprintf(stderr, "[sigma-vm] program finished: %ld instructions executed, %ld cycles\n",
                        steps, cycles);
            return 0;

        case M_PRINTI: printf("%ld", (m->has_imm ? b : a).i); break;
        case M_PRINTC: putchar((int)(m->has_imm ? b : a).i); break;
        case M_PRINTB: printf("%s", (m->has_imm ? b : a).i ? "true" : "false"); break;
        case M_PRINTF: { char t[64]; fmt_decimal(as_f(m->has_imm ? b : a), t, sizeof t); printf("%s", t); break; }
        case M_PRINTS: printf("%s", (m->has_imm ? b : a).s); break;
        case M_PRINTLN: printf("\n"); break;

        case M_READI: fflush(stdout); if (!read_word(word, sizeof word)) die(pc, "no input for take");
                      R[m->rd] = mk_int(strtol(word, NULL, 10)); break;
        case M_READF: fflush(stdout); if (!read_word(word, sizeof word)) die(pc, "no input for take");
                      R[m->rd] = mk_float(strtod(word, NULL)); break;
        case M_READC: fflush(stdout); if (!read_word(word, sizeof word)) die(pc, "no input for take");
                      R[m->rd] = mk_int(word[0]); R[m->rd].tag = V_CHAR; break;
        case M_READB: fflush(stdout); if (!read_word(word, sizeof word)) die(pc, "no input for take");
                      R[m->rd] = mk_bool(!strcmp(word, "true") || !strcmp(word, "1")); break;
        case M_READS: {
            fflush(stdout);
            if (!read_word(word, sizeof word)) die(pc, "no input for take");
            Value v; memset(&v, 0, sizeof v); v.tag = V_STR; v.s = strdup(word);
            R[m->rd] = v; break;
        }
        }
        pc = next;
    }
}

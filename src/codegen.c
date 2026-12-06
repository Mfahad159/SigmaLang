/* codegen.c - Phase 7: target code generation for the Sigma Register Machine
 *
 * Input : the optimized three-address code (code[], ncode) from Phase 6.
 * Output: SRM instructions in mcode[] (run them with vm.c).
 *
 * The code generator works one basic block at a time (Dragon book 8.6):
 *   - instruction selection: each TAC operation maps to SRM instructions,
 *     chosen by the operand type (ADD for num, FADD for decimal, CAT for
 *     text, PRINTI / PRINTF / PRINTS ... for show) and by the operand kind
 *     (register form "ADD R1, R2, R3" or constant form "ADD R1, R2, #4").
 *   - register descriptors: which names each register holds.
 *   - address descriptors : for every name, its register (if any) and
 *     whether the copy in memory is up to date.
 *   - getReg: picks a register for an operand or a result. It prefers a
 *     register that already holds the value, then an empty register, then
 *     the register that is cheapest to spill (fewest values that must be
 *     stored first).
 *   - next-use information decides when a temporary is dead, so its
 *     register can be reused without storing it.
 *   - at the end of each block, variables (and temporaries used in other
 *     blocks) that changed are stored back to memory.
 * Finally a peephole pass does the machine-dependent optimizations.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codegen.h"

MInstr *mcode;
int     nmcode;
static int mcap;
static int cur_src;          /* TAC instruction being translated */
static int cur_i;

static MInstr *memit(MOp op) {
    if (nmcode == mcap) { mcap = mcap ? mcap * 2 : 256; mcode = realloc(mcode, mcap * sizeof *mcode); }
    MInstr *m = &mcode[nmcode++];
    memset(m, 0, sizeof *m);
    m->op = op; m->rd = m->rs = m->rt = -1; m->slot = -1; m->target = -1; m->src = cur_src;
    return m;
}

/* ------------------------------------------------------------------ */
/* instruction names and costs                                        */
/* ------------------------------------------------------------------ */

static const char *mname[] = {
    "NOP", "FUNC", "LABEL", "LD", "LDI", "ST", "MOV", "LDA", "ALLOC", "LDX", "STX",
    "ADD", "SUB", "MUL", "DIV", "MOD", "FADD", "FSUB", "FMUL", "FDIV", "CAT",
    "SLT", "SGT", "SLE", "SGE", "SEQ", "SNE", "FSLT", "FSGT", "FSLE", "FSGE", "FSEQ", "FSNE",
    "AND", "OR", "NOT", "NEG", "FNEG", "ITOF", "SHL", "INC", "DEC",
    "JMP", "BZ", "BNZ", "BLT", "BGT", "BLE", "BGE", "BEQ", "BNE",
    "PUSH", "CALL", "GETRV", "SETRV", "RET", "HALT",
    "PRINTI", "PRINTF", "PRINTC", "PRINTB", "PRINTS", "PRINTLN",
    "READI", "READF", "READC", "READB", "READS"
};

/* base cost in machine cycles; a constant operand (#c) adds 1 */
int minstr_cost(MInstr *m) {
    int c;
    switch (m->op) {
    case M_NOP: case M_FUNC: case M_LABEL: return 0;
    case M_LD: case M_ST: case M_LDX: case M_STX: case M_LDA: c = 2; break;   /* memory access */
    case M_LDI: c = 1; break;
    case M_MUL: case M_FMUL: case M_CAT: c = 3; break;
    case M_DIV: case M_MOD: case M_FDIV: c = 4; break;
    case M_FADD: case M_FSUB: case M_ITOF: case M_FNEG:
    case M_FSLT: case M_FSGT: case M_FSLE: case M_FSGE: case M_FSEQ: case M_FSNE: c = 2; break;
    case M_CALL: c = 3; break;
    case M_RET: c = 2; break;
    default: c = 1; break;      /* ADD, SUB, compare, logic, MOV, jumps, I/O ... */
    }
    return c + (m->has_imm ? 1 : 0);
}

static const char *immstr(Addr *a) { static char b[300]; snprintf(b, sizeof b, "#%s", addr_str(a)); return b; }

void minstr_str(MInstr *m, char *buf, int size) {
    char a[400] = "";
    const char *op = mname[m->op];
    char rd[8], rs[8], rt[8];
    snprintf(rd, 8, "R%d", m->rd); snprintf(rs, 8, "R%d", m->rs); snprintf(rt, 8, "R%d", m->rt);
    const char *second = m->has_imm ? immstr(&m->imm) : rt;   /* last operand: register or #c */

    switch (m->op) {
    case M_NOP:   snprintf(buf, size, "NOP"); return;
    case M_FUNC:  snprintf(buf, size, "%s:", m->name); return;
    case M_LABEL: snprintf(buf, size, "%s:", m->name); return;
    case M_LD:    snprintf(a, sizeof a, "%s, %s", rd, m->name); break;
    case M_LDI:   snprintf(a, sizeof a, "%s, %s", rd, immstr(&m->imm)); break;
    case M_ST:    snprintf(a, sizeof a, "%s, %s", m->name, rs); break;
    case M_MOV:   snprintf(a, sizeof a, "%s, %s", rd, rs); break;
    case M_LDA:   snprintf(a, sizeof a, "%s, %s", rd, immstr(&m->imm)); break;
    case M_ALLOC: snprintf(a, sizeof a, "%s, %s", m->name, immstr(&m->imm)); break;
    case M_LDX:   snprintf(a, sizeof a, "%s, %s(%s)", rd, m->name, rs); break;
    case M_STX:   snprintf(a, sizeof a, "%s(%s), %s", m->name, rs, rt); break;
    case M_NOT: case M_NEG: case M_FNEG: case M_ITOF:
                  snprintf(a, sizeof a, "%s, %s", rd, rs); break;
    case M_INC: case M_DEC: snprintf(a, sizeof a, "%s", rd); break;
    case M_JMP:   snprintf(a, sizeof a, "%s", m->name); break;
    case M_BZ: case M_BNZ: snprintf(a, sizeof a, "%s, %s", rs, m->name); break;
    case M_BLT: case M_BGT: case M_BLE: case M_BGE: case M_BEQ: case M_BNE:
                  snprintf(a, sizeof a, "%s, %s, %s", rs, second, m->name); break;
    case M_PUSH: case M_SETRV:
    case M_PRINTI: case M_PRINTF: case M_PRINTC: case M_PRINTB: case M_PRINTS:
                  snprintf(a, sizeof a, "%s", m->has_imm ? immstr(&m->imm) : rs); break;
    case M_CALL:  snprintf(a, sizeof a, "%s, %s", m->name, immstr(&m->imm)); break;
    case M_GETRV:
    case M_READI: case M_READF: case M_READC: case M_READB: case M_READS:
                  snprintf(a, sizeof a, "%s", rd); break;
    case M_RET: case M_HALT: case M_PRINTLN: break;
    default:      snprintf(a, sizeof a, "%s, %s, %s", rd, rs, second); break;   /* 3-address ALU */
    }
    snprintf(buf, size, "%-7s%s", op, a);
}

/* ------------------------------------------------------------------ */
/* descriptors                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;
    int   reg;       /* register holding the current value, -1 = none */
    int   in_mem;    /* the memory copy is up to date                 */
    int   is_var;    /* program variable (not a temporary)           */
    int   cross;     /* temporary that is used in another block      */
} Desc;

static Desc *ds;  static int nds, dcap;
static int   rnames[NREG][32];      /* register descriptor: descriptor indices */
static int   rcount[NREG];
static int   scratch;               /* registers holding constants for this instruction */
static int  *blk;                   /* basic block number of each TAC instruction */

/* register assignment of temporaries, for the report */
static char  assign_log[4096][48];
static int   nassign;

static int is_name(Addr *a) { return a->kind == A_VAR || a->kind == A_TEMP; }
static int is_const(Addr *a) { return a->kind == A_INT || a->kind == A_FLOAT || a->kind == A_STR; }

static int find_desc(const char *n) {
    for (int d = 0; d < nds; d++) if (!strcmp(ds[d].name, n)) return d;
    return -1;
}

static int desc_of(Addr *a) {
    int d = find_desc(a->name);
    if (d >= 0) return d;
    if (nds == dcap) { dcap = dcap ? dcap * 2 : 64; ds = realloc(ds, dcap * sizeof *ds); }
    ds[nds] = (Desc){ a->name, -1, 1, a->kind == A_VAR, 0 };
    return nds++;
}

/* does quad q read the name n? */
static int reads(Quad *q, const char *n) {
    if (is_name(&q->a1) && !strcmp(q->a1.name, n)) return 1;
    if (is_name(&q->a2) && !strcmp(q->a2.name, n)) return 1;
    if (q->op == Q_STOREIDX && !strcmp(q->res.name, n)) return 1;
    return 0;
}
static int writes(Quad *q, const char *n) {
    return q_defines(q) && is_name(&q->res) && !strcmp(q->res.name, n);
}

/* next-use: is n read later in the same block before being overwritten? */
static int used_later(const char *n, int i) {
    for (int j = i + 1; j < ncode && blk[j] == blk[i]; j++) {
        if (reads(&code[j], n)) return 1;
        if (writes(&code[j], n)) return 0;
    }
    return 0;
}

/* must the value of descriptor d be kept after instruction i? */
static int needed_after(int d, int i) {
    return ds[d].is_var || ds[d].cross || used_later(ds[d].name, i);
}

static void reg_remove(int r, int d) {
    for (int k = 0; k < rcount[r]; k++)
        if (rnames[r][k] == d) { rnames[r][k] = rnames[r][--rcount[r]]; return; }
}
static void reg_add(int r, int d) { if (rcount[r] < 32) rnames[r][rcount[r]++] = d; ds[d].reg = r; }

static void clear_reg(int r) {
    for (int k = 0; k < rcount[r]; k++) ds[rnames[r][k]].reg = -1;
    rcount[r] = 0;
}

static int in_flush;

static void emit_store(int d, int r) {
    MInstr *m = memit(M_ST);
    m->note = in_flush;
    m->name = ds[d].name; m->slot = d; m->rs = r;
    ds[d].in_mem = 1;
}

/* store the values in r that would otherwise be lost, then empty r */
static void spill_reg(int r) {
    for (int k = 0; k < rcount[r]; k++) {
        int d = rnames[r][k];
        if (!ds[d].in_mem && needed_after(d, cur_i)) emit_store(d, r);
    }
    clear_reg(r);
}

static int spill_cost(int r) {
    int c = 0;
    for (int k = 0; k < rcount[r]; k++) {
        int d = rnames[r][k];
        if (!ds[d].in_mem && needed_after(d, cur_i)) c++;
    }
    return c;
}

/* getReg: a register that is not in the 'avoid' mask */
static int getreg(int avoid) {
    avoid |= scratch;
    for (int r = 0; r < NREG; r++)                 /* 1. an empty register */
        if (!(avoid >> r & 1) && rcount[r] == 0) return r;
    int best = -1, bc = 1 << 30;
    for (int r = 0; r < NREG; r++) {               /* 2. the cheapest one to spill */
        if (avoid >> r & 1) continue;
        int c = spill_cost(r);
        if (c < bc) { bc = c; best = r; }
    }
    spill_reg(best);
    return best;
}

static void set_imm(MInstr *m, Addr *a) { m->has_imm = 1; m->imm = *a; }

/* registers that hold an operand of the current TAC instruction:
 * loading one operand must never throw out another one */
static int operand_regs(void) {
    int mask = 0;
    for (int r = 0; r < NREG; r++)
        for (int k = 0; k < rcount[r]; k++)
            if (reads(&code[cur_i], ds[rnames[r][k]].name)) mask |= 1 << r;
    return mask;
}

/* get operand a into a register (loading it if needed) */
static int ensure(Addr *a, int avoid) {
    avoid |= operand_regs();
    if (is_const(a)) {
        int r = getreg(avoid);
        MInstr *m = memit(M_LDI); m->rd = r; set_imm(m, a);
        scratch |= 1 << r;
        return r;
    }
    int d = desc_of(a);
    if (ds[d].reg >= 0) return ds[d].reg;
    int r = getreg(avoid);
    MInstr *m = memit(M_LD); m->rd = r; m->name = ds[d].name; m->slot = d;
    reg_add(r, d);
    return r;
}

/* the result x will be written into register r */
static void set_dest(int d, int r) {
    clear_reg(r);
    if (ds[d].reg >= 0) reg_remove(ds[d].reg, d);
    reg_add(r, d);
    ds[d].in_mem = 0;
    if (!ds[d].is_var && nassign < 4096) {
        int seen = 0;
        char line[48];
        snprintf(line, sizeof line, "%s -> R%d", ds[d].name, r);
        for (int k = 0; k < nassign; k++) if (!strcmp(assign_log[k], line)) { seen = 1; break; }
        if (!seen) strcpy(assign_log[nassign++], line);
    }
}

/* choose the register for x = y op z: reuse y's or z's register when the
 * values in it are no longer needed, otherwise ask getReg */
static int pick_dest(int dx, int ry, int rz) {
    int cand[2] = { ry, rz };
    for (int c = 0; c < 2; c++) {
        int r = cand[c];
        if (r < 0) continue;
        int ok = 1;
        for (int k = 0; k < rcount[r]; k++) {
            int d = rnames[r][k];
            if (d != dx && !ds[d].in_mem && needed_after(d, cur_i)) { ok = 0; break; }
        }
        if (ok) return r;
    }
    return getreg(0);
}

/* end of a basic block: store changed variables and cross-block temporaries */
static void flush(void) {
    in_flush = 1;
    for (int d = 0; d < nds; d++)
        if (ds[d].reg >= 0 && !ds[d].in_mem && (ds[d].is_var || ds[d].cross))
            emit_store(d, ds[d].reg);
    in_flush = 0;
}
static void reset_regs(void) {
    for (int r = 0; r < NREG; r++) clear_reg(r);
}

/* LDX / STX read the array from memory: make sure a parameter array that
 * is still only in a register has been stored first */
static void array_in_memory(int da) {
    if (ds[da].reg >= 0 && !ds[da].in_mem) emit_store(da, ds[da].reg);
}

/* ------------------------------------------------------------------ */
/* blocks                                                             */
/* ------------------------------------------------------------------ */

static void number_blocks(void) {
    free(blk);
    blk = malloc((ncode + 1) * sizeof *blk);
    int b = 0;
    for (int i = 0; i < ncode; i++) {
        QOp p = i ? code[i - 1].op : Q_NOP;
        if (i == 0 || code[i].op == Q_LABEL || code[i].op == Q_FUNC || code[i].op == Q_ENDFUNC ||
            p == Q_GOTO || p == Q_IFFALSE || p == Q_IFTRUE || p == Q_RETURN || p == Q_HALT)
            b++;
        blk[i] = b;
    }
}

/* temporaries that are read in a block where they were not defined */
static void mark_cross(int from, int to) {
    for (int j = from; j < to; j++) {
        Addr *ops[3] = { &code[j].a1, &code[j].a2, NULL };
        for (int k = 0; ops[k]; k++) {
            if (ops[k]->kind != A_TEMP) continue;
            int local = 0;
            for (int p = j - 1; p >= from && blk[p] == blk[j]; p--)
                if (writes(&code[p], ops[k]->name)) { local = 1; break; }
            if (!local) ds[desc_of(ops[k])].cross = 1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* instruction selection                                              */
/* ------------------------------------------------------------------ */

static MOp select_binop(QOp op, Type t) {
    int f = (t == T_DECIMAL);
    switch (op) {
    case Q_ADD: return f ? M_FADD : M_ADD;
    case Q_SUB: return f ? M_FSUB : M_SUB;
    case Q_MUL: return f ? M_FMUL : M_MUL;
    case Q_DIV: return f ? M_FDIV : M_DIV;
    case Q_MOD: return M_MOD;
    case Q_LT:  return f ? M_FSLT : M_SLT;
    case Q_GT:  return f ? M_FSGT : M_SGT;
    case Q_LE:  return f ? M_FSLE : M_SLE;
    case Q_GE:  return f ? M_FSGE : M_SGE;
    case Q_EQ:  return f ? M_FSEQ : M_SEQ;
    case Q_NE:  return f ? M_FSNE : M_SNE;
    case Q_AND: return M_AND;
    case Q_OR:  return M_OR;
    case Q_CONCAT: return M_CAT;
    default:    return M_NOP;
    }
}

/* a < b  is the same as  b > a : used to put a constant on the right */
static QOp swapped(QOp op) {
    switch (op) {
    case Q_LT: return Q_GT; case Q_GT: return Q_LT;
    case Q_LE: return Q_GE; case Q_GE: return Q_LE;
    case Q_ADD: case Q_MUL: case Q_EQ: case Q_NE: case Q_AND: case Q_OR: return op;
    default: return Q_NOP;    /* not commutative */
    }
}

static MOp print_op(Type t) {
    switch (t) {
    case T_DECIMAL: return M_PRINTF; case T_LETTER: return M_PRINTC;
    case T_FLAG: return M_PRINTB;    case T_TEXT: return M_PRINTS;
    default: return M_PRINTI;
    }
}
static MOp read_op(Type t) {
    switch (t) {
    case T_DECIMAL: return M_READF; case T_LETTER: return M_READC;
    case T_FLAG: return M_READB;    case T_TEXT: return M_READS;
    default: return M_READI;
    }
}

static void gen_binary(Quad *q) {
    Addr a = q->a1, b = q->a2;
    QOp op = q->op;
    int imm_ok = (op != Q_CONCAT);
    if (imm_ok && is_const(&a) && !is_const(&b) && swapped(op) != Q_NOP) {
        Addr t = a; a = b; b = t; op = swapped(op);
    }
    int ry = ensure(&a, 0), rz = -1;
    if (!(imm_ok && is_const(&b))) rz = ensure(&b, 1 << ry);
    int dx = desc_of(&q->res);
    int rd = pick_dest(dx, ry, rz);
    MInstr *m = memit(select_binop(op, q->type));
    m->rd = rd; m->rs = ry; m->rt = rz;
    if (rz < 0) set_imm(m, &b);
    set_dest(dx, rd);
}

static void gen_unary(Quad *q) {
    int rs = ensure(&q->a1, 0);
    int dx = desc_of(&q->res);
    int rd = pick_dest(dx, rs, -1);
    MOp op = q->op == Q_NOT ? M_NOT : q->op == Q_I2F ? M_ITOF : (q->type == T_DECIMAL ? M_FNEG : M_NEG);
    MInstr *m = memit(op);
    m->rd = rd; m->rs = rs;
    set_dest(dx, rd);
}

/* ------------------------------------------------------------------ */
/* peephole optimization (machine dependent)                          */
/* ------------------------------------------------------------------ */

static char peep_log[2048][400];
static int  npeep;

static void plog(const char *before, MInstr *after, const char *why) {
    if (npeep >= 2048) return;
    char a[128];
    if (after) minstr_str(after, a, sizeof a); else strcpy(a, "(removed)");
    snprintf(peep_log[npeep++], 400, "%-26s => %-26s %s", before, a, why);
}

static int next_real(int i) {
    for (int j = i + 1; j < nmcode; j++) if (mcode[j].op != M_NOP) return j;
    return -1;
}

static int log2_exact(long v) {
    if (v < 2 || (v & (v - 1))) return -1;
    int k = 0; while (v > 1) { v >>= 1; k++; }
    return k;
}

static MOp branch_of(MOp set, int invert) {
    static const MOp br[]  = { M_BLT, M_BGT, M_BLE, M_BGE, M_BEQ, M_BNE };
    static const MOp inv[] = { M_BGE, M_BLE, M_BGT, M_BLT, M_BNE, M_BEQ };
    int k = set - M_SLT;
    return invert ? inv[k] : br[k];
}
static MOp invert_branch(MOp b) {
    switch (b) {
    case M_BZ: return M_BNZ;  case M_BNZ: return M_BZ;
    case M_BLT: return M_BGE; case M_BGE: return M_BLT;
    case M_BGT: return M_BLE; case M_BLE: return M_BGT;
    case M_BEQ: return M_BNE; case M_BNE: return M_BEQ;
    default: return M_NOP;
    }
}

static void peephole(void) {
    char before[128];
    int changed = 1;
    while (changed) {
        changed = 0;
        for (int i = 0; i < nmcode; i++) {
            MInstr *m = &mcode[i];
            if (m->op == M_NOP) continue;
            int j = next_real(i);
            MInstr *n = j >= 0 ? &mcode[j] : NULL;
            minstr_str(m, before, sizeof before);

            /* 1. multiply by a power of two -> shift left */
            if (m->op == M_MUL && m->has_imm && m->imm.kind == A_INT && log2_exact(m->imm.ival) > 0) {
                int k = log2_exact(m->imm.ival);
                m->op = M_SHL; m->imm = addr_int(k, T_NUM);
                plog(before, m, "(MUL costs 3, SHL costs 1)"); changed = 1; continue;
            }
            /* 2. R = R + 1  ->  INC R   (and DEC) */
            if ((m->op == M_ADD || m->op == M_SUB) && m->has_imm && m->imm.kind == A_INT &&
                m->imm.ival == 1 && m->rd == m->rs) {
                m->op = (m->op == M_ADD) ? M_INC : M_DEC; m->has_imm = 0;
                plog(before, m, "(no constant operand)"); changed = 1; continue;
            }
            /* 3. MOV R, R does nothing */
            if (m->op == M_MOV && m->rd == m->rs) {
                m->op = M_NOP; plog(before, NULL, "(copies a register to itself)"); changed = 1; continue;
            }
            if (!n) continue;
            /* 4. compare + branch on the result -> one compare-and-branch.
             *    The flag register is dead: the branch ends the block.     */
            if (m->op >= M_SLT && m->op <= M_SNE && (n->op == M_BZ || n->op == M_BNZ) && n->rs == m->rd) {
                char b2[128]; minstr_str(n, b2, sizeof b2);
                n->op = branch_of(m->op, n->op == M_BZ);
                n->rs = m->rs; n->rt = m->rt; n->has_imm = m->has_imm; n->imm = m->imm;
                m->op = M_NOP;
                char both[300]; snprintf(both, sizeof both, "%s; %s", before, b2);
                plog(both, n, "(compare and branch in one instruction)");
                changed = 1; continue;
            }
            /* 5. jump to the very next instruction */
            if (m->op == M_JMP && n->op == M_LABEL && !strcmp(m->name, n->name)) {
                m->op = M_NOP; plog(before, NULL, "(jumps to the next instruction)"); changed = 1; continue;
            }
            /* 6. Bcond L1; JMP L2; L1:   ->   B!cond L2; L1: */
            if (invert_branch(m->op) != M_NOP && n->op == M_JMP) {
                int k = next_real(j);
                if (k >= 0 && mcode[k].op == M_LABEL && !strcmp(mcode[k].name, m->name)) {
                    m->op = invert_branch(m->op); m->name = n->name;
                    n->op = M_NOP;
                    plog(before, m, "(branch over a jump: invert the condition)");
                    changed = 1; continue;
                }
            }
            /* 7. ST x, Ri ; LD Rj, x   -> the value is already in Ri */
            if (m->op == M_ST && n->op == M_LD && m->slot == n->slot) {
                char b2[128]; minstr_str(n, b2, sizeof b2);
                if (n->rd == m->rs) { n->op = M_NOP; plog(b2, NULL, "(value is already in the register)"); }
                else { n->op = M_MOV; n->rs = m->rs; plog(b2, n, "(register copy is cheaper than a load)"); }
                changed = 1; continue;
            }
            /* 8. LD Ri, x ; ST x, Ri  -> the store writes back the same value */
            if (m->op == M_LD && n->op == M_ST && m->slot == n->slot && m->rd == n->rs) {
                char b2[128]; minstr_str(n, b2, sizeof b2);
                n->op = M_NOP; plog(b2, NULL, "(stores the value that was just loaded)");
                changed = 1; continue;
            }
        }
    }
    /* remove the deleted instructions */
    int k = 0;
    for (int i = 0; i < nmcode; i++) if (mcode[i].op != M_NOP) mcode[k++] = mcode[i];
    nmcode = k;
}

/* fill in jump and call targets */
static void resolve(void) {
    for (int i = 0; i < nmcode; i++) {
        MInstr *m = &mcode[i];
        int is_jump = (m->op >= M_JMP && m->op <= M_BNE);
        if (!is_jump && m->op != M_CALL) continue;
        MOp want = (m->op == M_CALL) ? M_FUNC : M_LABEL;
        for (int j = 0; j < nmcode; j++)
            if (mcode[j].op == want && !strcmp(mcode[j].name, m->name)) { m->target = j; break; }
    }
}

static int total_cost(void) {
    int c = 0;
    for (int i = 0; i < nmcode; i++) c += minstr_cost(&mcode[i]);
    return c;
}
static int count_real(void) {
    int c = 0;
    for (int i = 0; i < nmcode; i++) if (mcode[i].op != M_FUNC && mcode[i].op != M_LABEL && mcode[i].op != M_NOP) c++;
    return c;
}

/* ------------------------------------------------------------------ */
/* driver                                                             */
/* ------------------------------------------------------------------ */

void codegen(FILE *out, int report) {
    nmcode = 0; npeep = 0; nassign = 0;
    number_blocks();
    int fidx = -1, argk = 0;

    for (int i = 0; i < ncode; i++) {
        Quad *q = &code[i];
        cur_i = i; cur_src = i; scratch = 0;
        MInstr *m;
        int r, d;

        switch (q->op) {
        case Q_FUNC: {
            nds = 0; argk = 0;
            for (int k = 0; k < NREG; k++) rcount[k] = 0;
            int end = i;
            while (end < ncode && code[end].op != Q_ENDFUNC) end++;
            mark_cross(i, end);
            m = memit(M_FUNC); m->name = q->res.name;
            fidx = nmcode - 1;
            break;
        }
        case Q_ENDFUNC:
            if (fidx >= 0) mcode[fidx].nslots = nds;
            break;
        case Q_FPARAM:       /* formal parameter k: load argument k */
            d = desc_of(&q->res);
            r = getreg(0);
            m = memit(M_LDA); m->rd = r; m->imm = addr_int(argk++, T_NUM); m->has_imm = 1;
            set_dest(d, r);
            break;
        case Q_LABEL:        /* a new block starts here */
            flush(); reset_regs();
            m = memit(M_LABEL); m->name = q->res.name;
            break;
        case Q_GOTO:
            flush();
            m = memit(M_JMP); m->name = q->res.name;
            reset_regs();
            break;
        case Q_IFFALSE: case Q_IFTRUE:
            r = ensure(&q->a1, 0);
            flush();
            m = memit(q->op == Q_IFFALSE ? M_BZ : M_BNZ); m->rs = r; m->name = q->res.name;
            reset_regs();
            break;
        case Q_ASSIGN:
            d = desc_of(&q->res);
            if (is_const(&q->a1)) {
                r = getreg(0);
                m = memit(M_LDI); m->rd = r; set_imm(m, &q->a1);
                set_dest(d, r);
            } else if (strcmp(q->a1.name, q->res.name)) {
                r = ensure(&q->a1, 0);           /* x = y: x now lives in y's register */
                if (ds[d].reg >= 0) reg_remove(ds[d].reg, d);
                reg_add(r, d);
                ds[d].in_mem = 0;
            }
            break;
        case Q_NOT: case Q_NEG: case Q_I2F:
            gen_unary(q);
            break;
        case Q_ARRAY:
            d = desc_of(&q->res);
            m = memit(M_ALLOC); m->name = q->res.name; m->slot = d;
            m->imm = addr_int(q->a1.ival, q->type); m->has_imm = 1;
            break;
        case Q_LOADIDX: {    /* x = arr[off] */
            int da = desc_of(&q->a1);
            array_in_memory(da);
            int ro = ensure(&q->a2, 0);
            d = desc_of(&q->res);
            r = pick_dest(d, ro, -1);
            m = memit(M_LDX); m->rd = r; m->rs = ro; m->name = ds[da].name; m->slot = da;
            set_dest(d, r);
            break;
        }
        case Q_STOREIDX: {   /* arr[off] = v */
            int da = desc_of(&q->res);
            array_in_memory(da);
            int ro = ensure(&q->a1, 0);
            int rv = ensure(&q->a2, 1 << ro);
            m = memit(M_STX); m->rs = ro; m->rt = rv; m->name = ds[da].name; m->slot = da;
            break;
        }
        case Q_PARAM:
            if (is_const(&q->a1)) { m = memit(M_PUSH); set_imm(m, &q->a1); }
            else { r = ensure(&q->a1, 0); m = memit(M_PUSH); m->rs = r; }
            break;
        case Q_CALL:
            m = memit(M_CALL); m->name = q->a1.name; m->imm = q->a2; m->has_imm = 1;
            if (q->res.kind != A_NONE) {
                d = desc_of(&q->res);
                r = getreg(0);
                m = memit(M_GETRV); m->rd = r;
                set_dest(d, r);
            }
            break;
        case Q_RETURN:
            if (q->a1.kind != A_NONE) {
                if (is_const(&q->a1)) { m = memit(M_SETRV); set_imm(m, &q->a1); }
                else { r = ensure(&q->a1, 0); m = memit(M_SETRV); m->rs = r; }
            }
            memit(M_RET);
            reset_regs();          /* the frame is gone: nothing to store */
            break;
        case Q_HALT:
            memit(M_HALT);
            reset_regs();
            break;
        case Q_WRITE:
            if (is_const(&q->a1)) { m = memit(print_op(q->type)); set_imm(m, &q->a1); }
            else { r = ensure(&q->a1, 0); m = memit(print_op(q->type)); m->rs = r; }
            break;
        case Q_WRITELN:
            memit(M_PRINTLN);
            break;
        case Q_READ:
            d = desc_of(&q->res);
            r = getreg(0);
            m = memit(read_op(q->type)); m->rd = r;
            set_dest(d, r);
            break;
        case Q_NOP:
            break;
        default:
            if (q_is_binary(q->op)) gen_binary(q);
            break;
        }
    }

    int cost_before = total_cost(), n_before = count_real();
    MInstr *copy = NULL; int ncopy = 0;
    if (report) {               /* keep the code before the peephole pass */
        copy = malloc((nmcode + 1) * sizeof *copy);
        memcpy(copy, mcode, nmcode * sizeof *copy);
        ncopy = nmcode;
    }
    peephole();
    resolve();
    int cost_after = total_cost(), n_after = count_real();

    if (!report) { free(copy); return; }

    fprintf(out, "=== Phase 7: Sigma Register Machine code (after peephole) ===\n");
    fprintf(out, "%-40s %s\n", "", "cost");
    int last_src = -1;
    for (int i = 0; i < nmcode; i++) {
        MInstr *m = &mcode[i];
        char b[160];
        minstr_str(m, b, sizeof b);
        if (m->op == M_FUNC) { fprintf(out, "\n%s            ; frame of %d slots\n", b, m->nslots); last_src = m->src; continue; }
        if (m->op == M_LABEL) { fprintf(out, "%s\n", b); last_src = m->src; continue; }
        if (m->note) {
            if (last_src != -2) fprintf(out, "%44s; end of block: store changed values\n", "");
            last_src = -2;
        } else if (m->src != last_src) {
            fprintf(out, "%44s; ", "");
            tac_print_one(out, &code[m->src]);
            fprintf(out, "\n");
            last_src = m->src;
        }
        fprintf(out, "%4d    %-32s %4d\n", i, b, minstr_cost(m));
    }

    fprintf(out, "\n=== Phase 7: register assignment of temporaries ===\n");
    for (int k = 0; k < nassign; k++)
        fprintf(out, "   %-16s%s", assign_log[k], (k % 4 == 3 || k == nassign - 1) ? "\n" : "");

    fprintf(out, "\n=== Phase 7: peephole optimization (machine dependent) ===\n");
    if (!npeep) fprintf(out, "   (nothing to improve)\n");
    for (int k = 0; k < npeep; k++) fprintf(out, "   %s\n", peep_log[k]);

    fprintf(out, "\n=== Phase 7: summary ===\n");
    fprintf(out, "Registers available:       R0-R%d (+ RV for results)\n", NREG - 1);
    fprintf(out, "Before peephole:           %d instructions, cost %d\n", n_before, cost_before);
    fprintf(out, "After peephole:            %d instructions, cost %d\n", n_after, cost_after);
    (void)ncopy;
    free(copy);
}

/* ------------------------------------------------------------------ */
/* Ershov numbers (Dragon book 8.10)                                  */
/* The label of a node is the fewest registers needed to evaluate it  */
/* without storing anything:                                          */
/*   leaf -> 1;  children with labels l1 == l2 -> l1 + 1;             */
/*   otherwise max(l1, l2). The child with the bigger label is         */
/*   evaluated first, so its result occupies only one register.       */
/* ------------------------------------------------------------------ */

static int ershov(Node *e) {
    switch (e->kind) {
    case N_BINOP: {
        int l = ershov(e->a), r = ershov(e->b);
        return l == r ? l + 1 : (l > r ? l : r);
    }
    case N_UNOP:  return ershov(e->a);
    case N_INDEX: { int k = ershov(e->a); return k > 1 ? k : 1; }
    default:      return 1;          /* variable, constant or call result */
    }
}

static int count_ops(Node *e) {
    if (!e) return 0;
    if (e->kind == N_BINOP) return 1 + count_ops(e->a) + count_ops(e->b);
    if (e->kind == N_UNOP) return count_ops(e->a);
    return 0;
}

static void leaf_text(Node *e, char *b, int n) {
    switch (e->kind) {
    case N_ID:    snprintf(b, n, "%s", e->name); break;
    case N_INT:   snprintf(b, n, "%ld", e->ival); break;
    case N_FLOAT: snprintf(b, n, "%g", e->fval); break;
    case N_CHAR:  snprintf(b, n, "'%c'", (int)e->ival); break;
    case N_BOOL:  snprintf(b, n, "%s", e->ival ? "true" : "false"); break;
    case N_STR:   snprintf(b, n, "\"%s\"", e->sval); break;
    case N_INDEX: snprintf(b, n, "%s[...]", e->name); break;
    case N_CALL:  snprintf(b, n, "%s(...)", e->name); break;
    default:      snprintf(b, n, "?"); break;
    }
}

static void print_labels(FILE *out, Node *e, int depth) {
    char b[128];
    if (e->kind == N_UNOP) {
        if (e->op == OP_I2F) { print_labels(out, e->a, depth); return; }   /* conversion: no new register */
        fprintf(out, "%*s%s  [%d]\n", 6 + 4 * depth, "", op_name(e->op), ershov(e));
        print_labels(out, e->a, depth + 1);
        return;
    }
    if (e->kind != N_BINOP) {
        leaf_text(e, b, sizeof b);
        fprintf(out, "%*s%s  [1]\n", 6 + 4 * depth, "", b);
        return;
    }
    int l = ershov(e->a), r = ershov(e->b);
    fprintf(out, "%*s%s  [%d]%s\n", 6 + 4 * depth, "", op_name(e->op), ershov(e),
            r > l ? "   (right side first: it needs more registers)" : "");
    print_labels(out, e->a, depth + 1);
    print_labels(out, e->b, depth + 1);
}

static int nershov;

static void ershov_walk(FILE *out, Node *n, int in_expr) {
    for (; n; n = n->next) {
        int is_expr = (n->kind == N_BINOP || n->kind == N_UNOP);
        if (is_expr && !in_expr && count_ops(n) >= 2) {
            fprintf(out, "   line %d: needs %d register(s)\n", n->line, ershov(n));
            print_labels(out, n, 0);
            nershov++;
        }
        ershov_walk(out, n->a, is_expr);
        ershov_walk(out, n->b, is_expr);
        ershov_walk(out, n->c, is_expr);
        ershov_walk(out, n->d, is_expr);
    }
}

void ershov_report(FILE *out, Node *program) {
    fprintf(out, "\n=== Phase 7: Ershov numbers of the expression trees (registers needed) ===\n");
    nershov = 0;
    ershov_walk(out, program, 0);
    if (!nershov) fprintf(out, "   (no expression with two or more operators)\n");
}

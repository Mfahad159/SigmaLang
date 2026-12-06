/* codegen.h - Phase 7: target code for the Sigma Register Machine (SRM)
 *
 * The SRM is a small load/store machine (like the target machine of the
 * Dragon book, chapter 8):
 *   - 8 general registers R0..R7, plus RV that carries a function's result
 *   - every function call gets its own frame of memory slots (variables,
 *     temporaries, arrays), so recursion works
 *   - arithmetic only works on registers; LD / ST move values between a
 *     register and memory
 * Instruction cost = base cost + 1 when the instruction has a constant (#c)
 * operand. The base costs are in minstr_cost() in codegen.c.
 */
#ifndef CODEGEN_H
#define CODEGEN_H
#include <stdio.h>
#include "tac.h"

#ifndef NREG
#define NREG 8            /* R0 .. R7 */
#endif

typedef enum {
    M_NOP,
    M_FUNC, M_LABEL,                              /* pseudo instructions (cost 0) */
    M_LD, M_LDI, M_ST, M_MOV, M_LDA,              /* data movement                */
    M_ALLOC, M_LDX, M_STX,                        /* arrays                       */
    M_ADD, M_SUB, M_MUL, M_DIV, M_MOD,            /* num arithmetic               */
    M_FADD, M_FSUB, M_FMUL, M_FDIV,               /* decimal arithmetic           */
    M_CAT,                                        /* text concatenation           */
    M_SLT, M_SGT, M_SLE, M_SGE, M_SEQ, M_SNE,     /* set on compare (num/letter/text/flag) */
    M_FSLT, M_FSGT, M_FSLE, M_FSGE, M_FSEQ, M_FSNE, /* set on compare (decimal)   */
    M_AND, M_OR, M_NOT, M_NEG, M_FNEG, M_ITOF,
    M_SHL, M_INC, M_DEC,                          /* used by the peephole optimizer */
    M_JMP, M_BZ, M_BNZ,                           /* jumps                        */
    M_BLT, M_BGT, M_BLE, M_BGE, M_BEQ, M_BNE,     /* compare-and-branch (peephole) */
    M_PUSH, M_CALL, M_GETRV, M_SETRV, M_RET, M_HALT,
    M_PRINTI, M_PRINTF, M_PRINTC, M_PRINTB, M_PRINTS, M_PRINTLN,
    M_READI, M_READF, M_READC, M_READB, M_READS
} MOp;

typedef struct {
    MOp   op;
    int   rd, rs, rt;   /* registers, -1 = not used               */
    int   has_imm;      /* 1 = there is a constant operand #c      */
    Addr  imm;          /* the constant (num, decimal, text ...)  */
    char *name;         /* memory name / label / function          */
    int   slot;         /* frame slot of 'name'                    */
    int   target;       /* index of the jump / call target         */
    int   nslots;       /* M_FUNC: size of the function's frame    */
    int   src;          /* the TAC instruction it was generated from */
    int   note;         /* 1 = store made at the end of a basic block */
} MInstr;

extern MInstr *mcode;
extern int     nmcode;

/* translate the (optimized) TAC in code[] to SRM instructions.
 * report = 1 prints the assembly listing, register assignment,
 * peephole log and cost summary.                                    */
void codegen(FILE *out, int report);

/* Ershov numbers: registers needed by each expression tree of the AST */
void ershov_report(FILE *out, Node *program);

int  minstr_cost(MInstr *m);
void minstr_str(MInstr *m, char *buf, int size);

/* Phase 7 simulator (vm.c): run the program. Returns 0 on success. */
int  vm_run(int stats);

#endif

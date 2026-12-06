/* tac.h - Phase 5: three-address code (stored as quadruples) */
#ifndef TAC_H
#define TAC_H

#include <stdio.h>
#include "ast.h"

/* ---------- operands ---------- */
typedef enum {
    A_NONE,     /* unused field                 */
    A_VAR,      /* program variable (unique name) */
    A_TEMP,     /* compiler temporary t1, t2 ...  */
    A_INT,      /* num / letter / flag constant   */
    A_FLOAT,    /* decimal constant               */
    A_STR,      /* text constant                  */
    A_LABEL     /* jump target L1, L2 ...         */
} AddrKind;

typedef struct {
    AddrKind kind;
    Type     type;      /* SigmaLang type of the value */
    char    *name;      /* VAR / TEMP / LABEL name     */
    long     ival;
    double   fval;
    char    *sval;
} Addr;

/* ---------- operations ---------- */
typedef enum {
    Q_ASSIGN,       /* res = a1                              */
    Q_ADD, Q_SUB, Q_MUL, Q_DIV, Q_MOD,           /* res = a1 op a2 */
    Q_LT, Q_GT, Q_LE, Q_GE, Q_EQ, Q_NE,          /* res = a1 relop a2 (0/1) */
    Q_AND, Q_OR,    /* res = a1 and/or a2                    */
    Q_NOT,          /* res = not a1                          */
    Q_NEG,          /* res = - a1                            */
    Q_I2F,          /* res = (decimal) a1                    */
    Q_CONCAT,       /* res = a1 + a2   (text)                */
    Q_LOADIDX,      /* res = a1[a2]     (a2 = byte offset)   */
    Q_STOREIDX,     /* res[a1] = a2                          */
    Q_ARRAY,        /* array res, size a1   (declaration)    */
    Q_LABEL,        /* res:                                   */
    Q_GOTO,         /* goto res                              */
    Q_IFFALSE,      /* ifFalse a1 goto res                   */
    Q_IFTRUE,       /* if a1 goto res                        */
    Q_PARAM,        /* param a1                              */
    Q_CALL,         /* res = call a1, a2 (a2 = number of args) */
    Q_RETURN,       /* return a1                             */
    Q_FUNC,         /* func res (start of a function)        */
    Q_FPARAM,       /* formal parameter res (in order)       */
    Q_ENDFUNC,      /* end of function                       */
    Q_WRITE,        /* write a1 (show one value)             */
    Q_WRITELN,      /* end of a show statement (newline)     */
    Q_READ,         /* read res (take)                       */
    Q_HALT,         /* end of main                           */
    Q_NOP           /* deleted instruction (used by the optimizer) */
} QOp;

typedef struct {
    QOp  op;
    Type type;      /* operation type: decides num or decimal arithmetic */
    Addr res, a1, a2;
} Quad;

/* the generated code */
extern Quad *code;
extern int   ncode;

#define ELEM_SIZE 4   /* every array element takes 4 bytes */

void tac_generate(Node *program);
void tac_print(FILE *out, Quad *q, int n);          /* readable listing   */
void tac_print_quads(FILE *out, Quad *q, int n);    /* quadruple table    */
void tac_print_triples(FILE *out, Quad *q, int n);  /* triple table       */
void tac_print_one(FILE *out, Quad *q);             /* one instruction    */
const char *addr_str(Addr *a);                      /* operand as text    */

/* helpers shared with the optimizer and code generator */
int  q_is_binary(QOp op);
int  q_defines(Quad *q);        /* does q write to q->res as a value?    */
Addr addr_int(long v, Type t);
Addr addr_float(double v);
const char *qop_symbol(QOp op);

#endif

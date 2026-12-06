/* ast.h - Abstract Syntax Tree for SigmaLang */
#ifndef AST_H
#define AST_H

#include <stdio.h>

/* ---- SigmaLang data types ---- */
typedef enum {
    T_NUM, T_DECIMAL, T_LETTER, T_TEXT, T_FLAG, T_NONE, T_ERROR
} Type;

/* ---- kinds of AST nodes ---- */
typedef enum {
    N_PROGRAM,   /* name; a = function list, b = main block            */
    N_FUNC,      /* name, dtype = return type; a = params, b = body    */
    N_PARAM,     /* name, dtype, is_array                              */
    N_BLOCK,     /* a = statement list                                 */
    N_DECL,      /* name, dtype; a = initial value (or NULL)           */
    N_ARRDECL,   /* name, dtype, arr_size; a = initialiser list        */
    N_ASSIGN,    /* op (=, +=, ...); a = lvalue, b = expression        */
    N_IF,        /* a = condition, b = then block, c = else part       */
    N_SWITCH,    /* a = expression, b = case list, c = fallback list   */
    N_CASE,      /* ival = label value; a = statement list             */
    N_FOR,       /* a = init, b = condition, c = update, d = body      */
    N_WHILE,     /* a = condition, b = body                            */
    N_DOWHILE,   /* a = body, b = condition                            */
    N_SHOW,      /* a = argument list                                  */
    N_TAKE,      /* a = lvalue                                         */
    N_GIVE,      /* a = expression (or NULL)                           */
    N_STOP,
    N_SKIP,
    N_CALLSTMT,  /* a = call (a call used as a statement)              */
    N_CALL,      /* name; a = argument list                            */
    N_BINOP,     /* op; a = left, b = right                            */
    N_UNOP,      /* op; a = operand                                    */
    N_INT, N_FLOAT, N_CHAR, N_STR, N_BOOL,   /* literals               */
    N_ID,        /* name                                               */
    N_INDEX      /* name; a = index expression  (arr[i])               */
} NodeKind;

/* ---- operators ---- */
typedef enum {
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD,
    OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE,
    OP_AND, OP_OR, OP_NOT, OP_NEG,
    OP_ASSIGN, OP_ADD_ASSIGN, OP_SUB_ASSIGN, OP_MUL_ASSIGN, OP_DIV_ASSIGN, OP_MOD_ASSIGN,
    OP_I2F       /* implicit num -> decimal conversion, inserted by the semantic phase */
} Op;

struct Symbol;

typedef struct Node {
    NodeKind kind;
    int      line;
    Op       op;
    char    *name;         /* identifier / function name                  */
    Type     dtype;        /* declared type (declarations, params, funcs)  */
    int      is_array;     /* parameter is an array                        */
    int      arr_size;     /* declared array size                          */
    long     ival;         /* num / letter / flag literal value            */
    double   fval;         /* decimal literal value                        */
    char    *sval;         /* text literal value (without quotes)          */
    struct Node *a, *b, *c, *d;   /* children                              */
    struct Node *next;     /* next item in a list                          */
    /* filled in by semantic analysis */
    Type     etype;        /* type of an expression                        */
    struct Symbol *sym;    /* symbol this name refers to                   */
} Node;

Node *new_node(NodeKind k, int line);
Node *append(Node *list, Node *item);       /* add item at end of a list */
const char *type_name(Type t);
const char *op_name(Op o);
void print_ast(Node *n, FILE *out);

#endif

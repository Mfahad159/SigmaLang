/* ===================================================================
 * parser.y  -  Phase 3: Syntax Analyzer for SigmaLang  (Bison, LALR(1))
 *
 * Bison reads this grammar and builds an LALR(1) parsing table
 * (run  "bison -v parser.y"  to see every state in parser.output).
 * yyparse() is a shift-reduce parser driven by that table: it asks
 * the lexer for tokens with yylex() and runs the action in { } each
 * time it REDUCES by a rule. The actions build the Abstract Syntax
 * Tree bottom-up: $$ is the node for the left side, $1 $2 ... are the
 * values of the symbols on the right side (synthesized attributes,
 * i.e. an S-attributed definition).
 * =================================================================== */

%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"

int  yylex(void);
void yyerror(const char *msg);
extern int yylineno;
extern const char *src_file;

Node *ast_root   = NULL;      /* the finished tree               */
int   syn_errors = 0;         /* number of syntax errors         */

static Node *binop(Op op, Node *l, Node *r, int line) {
    Node *n = new_node(N_BINOP, line);
    n->op = op; n->a = l; n->b = r;
    return n;
}
static Node *unop(Op op, Node *x, int line) {
    Node *n = new_node(N_UNOP, line);
    n->op = op; n->a = x;
    return n;
}
%}

/* Better messages: "unexpected X, expecting Y" */
%define parse.error verbose

/* values carried by tokens and grammar symbols */
%union {
    long   ival;
    double fval;
    char  *sval;
    Node  *node;
    int    type;
    int    op;
}

/* ---------- tokens ---------- */
%token PROGRAM MAIN FUNC GIVE
%token NUM DECIMAL LETTER_T TEXT FLAG NONE
%token WHEN OTHERWISE CHOOSE OPTION FALLBACK STOP SKIP
%token REPEAT ASLONGAS DO SHOW TAKE
%token ADD_ASSIGN SUB_ASSIGN MUL_ASSIGN DIV_ASSIGN MOD_ASSIGN
%token LE GE EQ NE
%token <ival> INT_LIT CHAR_LIT BOOL_LIT
%token <fval> FLOAT_LIT
%token <sval> STRING_LIT ID

/* ---------- precedence: lowest first ---------- */
%left     OR
%left     AND
%right    NOT
%nonassoc EQ NE
%nonassoc '<' '>' LE GE
%left     '+' '-'
%left     '*' '/' '%'
%right    UMINUS

/* ---------- types of non-terminals ---------- */
%type <node> program func_list func_def param_opt param_list param main_block
%type <node> block stmt_list stmt decl assign lvalue if_stmt switch_stmt
%type <node> case_list case default_opt for_stmt for_init while_stmt do_while_stmt
%type <node> call arg_opt arg_list expr primary
%type <type> type
%type <op>   assign_op
%type <ival> case_label

%start program

%%

/* ================= program structure ================= */

program
    : PROGRAM ID '{' func_list main_block '}'
        { $$ = new_node(N_PROGRAM, @1.first_line);
          $$->name = $2; $$->a = $4; $$->b = $5;
          ast_root = $$; }
    ;

func_list
    : func_list func_def        { $$ = append($1, $2); }
    | /* empty */               { $$ = NULL; }
    ;

func_def
    : FUNC type ID '(' param_opt ')' block
        { $$ = new_node(N_FUNC, @1.first_line);
          $$->dtype = $2; $$->name = $3; $$->a = $5; $$->b = $7; }
    ;

param_opt
    : param_list                { $$ = $1; }
    | /* empty */               { $$ = NULL; }
    ;

param_list
    : param_list ',' param      { $$ = append($1, $3); }
    | param                     { $$ = $1; }
    ;

param
    : type ID                   { $$ = new_node(N_PARAM, @2.first_line); $$->dtype = $1; $$->name = $2; }
    | type ID '[' ']'           { $$ = new_node(N_PARAM, @2.first_line); $$->dtype = $1; $$->name = $2; $$->is_array = 1; }
    ;

main_block
    : MAIN block                { $$ = $2; }
    ;

type
    : NUM       { $$ = T_NUM; }
    | DECIMAL   { $$ = T_DECIMAL; }
    | LETTER_T  { $$ = T_LETTER; }
    | TEXT      { $$ = T_TEXT; }
    | FLAG      { $$ = T_FLAG; }
    | NONE      { $$ = T_NONE; }
    ;

/* ================= statements ================= */

block
    : '{' stmt_list '}'         { $$ = new_node(N_BLOCK, @1.first_line); $$->a = $2; }
    ;

stmt_list
    : stmt_list stmt            { $$ = $2 ? append($1, $2) : $1; }
    | /* empty */               { $$ = NULL; }
    ;

stmt
    : decl ';'                  { $$ = $1; }
    | assign ';'                { $$ = $1; }
    | call ';'                  { $$ = new_node(N_CALLSTMT, @1.first_line); $$->a = $1; }
    | if_stmt                   { $$ = $1; }
    | switch_stmt               { $$ = $1; }
    | for_stmt                  { $$ = $1; }
    | while_stmt                { $$ = $1; }
    | do_while_stmt ';'         { $$ = $1; }
    | SHOW '(' arg_list ')' ';' { $$ = new_node(N_SHOW, @1.first_line); $$->a = $3; }
    | TAKE '(' lvalue ')' ';'   { $$ = new_node(N_TAKE, @1.first_line); $$->a = $3; }
    | GIVE expr ';'             { $$ = new_node(N_GIVE, @1.first_line); $$->a = $2; }
    | GIVE ';'                  { $$ = new_node(N_GIVE, @1.first_line); }
    | STOP ';'                  { $$ = new_node(N_STOP, @1.first_line); }
    | SKIP ';'                  { $$ = new_node(N_SKIP, @1.first_line); }
    | block                     { $$ = $1; }
    /* error recovery: skip to the next ';' and keep parsing */
    | error ';'                 { $$ = NULL; yyerrok; }
    /* or skip a whole broken block such as  when (a > b { ... }  */
    | error block               { $$ = NULL; yyerrok; }
    ;

decl
    : type ID
        { $$ = new_node(N_DECL, @2.first_line); $$->dtype = $1; $$->name = $2; }
    | type ID '=' expr
        { $$ = new_node(N_DECL, @2.first_line); $$->dtype = $1; $$->name = $2; $$->a = $4; }
    | type ID '[' INT_LIT ']'
        { $$ = new_node(N_ARRDECL, @2.first_line); $$->dtype = $1; $$->name = $2; $$->arr_size = $4; }
    | type ID '[' INT_LIT ']' '=' '{' arg_list '}'
        { $$ = new_node(N_ARRDECL, @2.first_line); $$->dtype = $1; $$->name = $2;
          $$->arr_size = $4; $$->a = $8; }
    ;

assign
    : lvalue assign_op expr
        { $$ = new_node(N_ASSIGN, @1.first_line); $$->op = $2; $$->a = $1; $$->b = $3; }
    ;

assign_op
    : '='           { $$ = OP_ASSIGN; }
    | ADD_ASSIGN    { $$ = OP_ADD_ASSIGN; }
    | SUB_ASSIGN    { $$ = OP_SUB_ASSIGN; }
    | MUL_ASSIGN    { $$ = OP_MUL_ASSIGN; }
    | DIV_ASSIGN    { $$ = OP_DIV_ASSIGN; }
    | MOD_ASSIGN    { $$ = OP_MOD_ASSIGN; }
    ;

lvalue
    : ID                        { $$ = new_node(N_ID, @1.first_line); $$->name = $1; }
    | ID '[' expr ']'           { $$ = new_node(N_INDEX, @1.first_line); $$->name = $1; $$->a = $3; }
    ;

/* when / otherwise: braces are mandatory, so there is no dangling else */
if_stmt
    : WHEN '(' expr ')' block
        { $$ = new_node(N_IF, @1.first_line); $$->a = $3; $$->b = $5; }
    | WHEN '(' expr ')' block OTHERWISE block
        { $$ = new_node(N_IF, @1.first_line); $$->a = $3; $$->b = $5; $$->c = $7; }
    | WHEN '(' expr ')' block OTHERWISE if_stmt
        { $$ = new_node(N_IF, @1.first_line); $$->a = $3; $$->b = $5; $$->c = $7; }
    ;

switch_stmt
    : CHOOSE '(' expr ')' '{' case_list default_opt '}'
        { $$ = new_node(N_SWITCH, @1.first_line); $$->a = $3; $$->b = $6; $$->c = $7; }
    ;

case_list
    : case_list case            { $$ = append($1, $2); }
    | case                      { $$ = $1; }
    ;

case
    : OPTION case_label ':' stmt_list
        { $$ = new_node(N_CASE, @1.first_line); $$->ival = $2; $$->a = $4; }
    ;

case_label
    : INT_LIT                   { $$ = $1; }
    | '-' INT_LIT               { $$ = -$2; }
    | CHAR_LIT                  { $$ = $1; }
    ;

default_opt
    : FALLBACK ':' stmt_list    { $$ = $3 ? $3 : new_node(N_BLOCK, @1.first_line); }
    | /* empty */               { $$ = NULL; }
    ;

for_stmt
    : REPEAT '(' for_init ';' expr ';' assign ')' block
        { $$ = new_node(N_FOR, @1.first_line); $$->a = $3; $$->b = $5; $$->c = $7; $$->d = $9; }
    ;

for_init
    : decl                      { $$ = $1; }
    | assign                    { $$ = $1; }
    ;

while_stmt
    : ASLONGAS '(' expr ')' block
        { $$ = new_node(N_WHILE, @1.first_line); $$->a = $3; $$->b = $5; }
    ;

do_while_stmt
    : DO block ASLONGAS '(' expr ')'
        { $$ = new_node(N_DOWHILE, @1.first_line); $$->a = $2; $$->b = $5; }
    ;

/* ================= expressions ================= */

call
    : ID '(' arg_opt ')'        { $$ = new_node(N_CALL, @1.first_line); $$->name = $1; $$->a = $3; }
    ;

arg_opt
    : arg_list                  { $$ = $1; }
    | /* empty */               { $$ = NULL; }
    ;

arg_list
    : arg_list ',' expr         { $$ = append($1, $3); }
    | expr                      { $$ = $1; }
    ;

/* Ambiguous on purpose: the %left/%right/%nonassoc declarations above
 * tell Bison how to resolve each shift/reduce conflict.              */
expr
    : expr OR  expr             { $$ = binop(OP_OR,  $1, $3, @2.first_line); }
    | expr AND expr             { $$ = binop(OP_AND, $1, $3, @2.first_line); }
    | NOT expr                  { $$ = unop(OP_NOT, $2, @1.first_line); }
    | expr EQ  expr             { $$ = binop(OP_EQ,  $1, $3, @2.first_line); }
    | expr NE  expr             { $$ = binop(OP_NE,  $1, $3, @2.first_line); }
    | expr '<' expr             { $$ = binop(OP_LT,  $1, $3, @2.first_line); }
    | expr '>' expr             { $$ = binop(OP_GT,  $1, $3, @2.first_line); }
    | expr LE  expr             { $$ = binop(OP_LE,  $1, $3, @2.first_line); }
    | expr GE  expr             { $$ = binop(OP_GE,  $1, $3, @2.first_line); }
    | expr '+' expr             { $$ = binop(OP_ADD, $1, $3, @2.first_line); }
    | expr '-' expr             { $$ = binop(OP_SUB, $1, $3, @2.first_line); }
    | expr '*' expr             { $$ = binop(OP_MUL, $1, $3, @2.first_line); }
    | expr '/' expr             { $$ = binop(OP_DIV, $1, $3, @2.first_line); }
    | expr '%' expr             { $$ = binop(OP_MOD, $1, $3, @2.first_line); }
    | '-' expr %prec UMINUS     { $$ = unop(OP_NEG, $2, @1.first_line); }
    | '(' expr ')'              { $$ = $2; }
    | primary                   { $$ = $1; }
    ;

primary
    : INT_LIT       { $$ = new_node(N_INT,   @1.first_line); $$->ival = $1; }
    | FLOAT_LIT     { $$ = new_node(N_FLOAT, @1.first_line); $$->fval = $1; }
    | CHAR_LIT      { $$ = new_node(N_CHAR,  @1.first_line); $$->ival = $1; }
    | STRING_LIT    { $$ = new_node(N_STR,   @1.first_line); $$->sval = $1; }
    | BOOL_LIT      { $$ = new_node(N_BOOL,  @1.first_line); $$->ival = $1; }
    | ID            { $$ = new_node(N_ID,    @1.first_line); $$->name = $1; }
    | ID '[' expr ']' { $$ = new_node(N_INDEX, @1.first_line); $$->name = $1; $$->a = $3; }
    | call          { $$ = $1; }
    ;

%%

void yyerror(const char *msg) {
    const char *prefix = "syntax error, ";          /* Bison adds this; we print our own */
    if (!strncmp(msg, prefix, strlen(prefix))) msg += strlen(prefix);
    fprintf(stderr, "%s:%d: syntax error: %s\n", src_file, yylineno, msg);
    syn_errors++;
}

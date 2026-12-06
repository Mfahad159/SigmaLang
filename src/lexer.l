/* ===================================================================
 * lexer.l  -  Phase 2: Lexical Analyzer for SigmaLang  (Flex)
 *
 * Input buffering: Flex reads the source in large blocks into a
 * buffer (YY_BUF_SIZE = 16 KB) and scans it with two pointers
 * (start of lexeme / forward), the same idea as the buffer pair with
 * sentinels from Lecture 3. When the forward pointer reaches the end
 * of the buffer, Flex refills it automatically.
 *
 * Each rule below is a regular expression. Flex turns all of them
 * into ONE deterministic finite automaton (DFA). When two rules match,
 * Flex picks the LONGEST match; if the lengths are equal, the rule
 * written FIRST wins. That is why keywords are listed before the
 * identifier rule.
 * =================================================================== */

%option noyywrap yylineno nounput noinput

%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"
#include "parser.tab.h"

int print_tokens = 0;          /* set by  sigmac --tokens            */
int lex_errors   = 0;          /* number of lexical errors found     */
extern const char *src_file;

/* record the line of every token so the parser can report it (@1) */
#define YY_USER_ACTION  yylloc.first_line = yylloc.last_line = yylineno;

/* Print the token (in --tokens mode), then return it to the parser. */
#define TOK(code, name) do {                                          \
        if (print_tokens)                                             \
            printf("%-5d %-12s %s\n", yylineno, name, yytext);        \
        return code;                                                  \
    } while (0)

static void lex_error(const char *msg) {
    fprintf(stderr, "%s:%d: lexical error: %s '%s'\n",
            src_file, yylineno, msg, yytext);
    lex_errors++;
}

/* turn an escape sequence like \n into its character */
static char unescape(char c) {
    switch (c) {
        case 'n': return '\n';
        case 't': return '\t';
        case '0': return '\0';
        default:  return c;      /* \\  \'  \"  */
    }
}

static char *copy_string(const char *s, int len) {
    char *r = malloc(len + 1);
    int j = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == '\\' && i + 1 < len) r[j++] = unescape(s[++i]);
        else r[j++] = s[i];
    }
    r[j] = '\0';
    return r;
}
%}

/* ---------- regular definitions ---------- */
DIGIT       [0-9]
LETTER      [A-Za-z_]
ID          {LETTER}({LETTER}|{DIGIT})*
INT         {DIGIT}+
FLOAT       {DIGIT}+"."{DIGIT}+
CHAR        \'([^'\\\n]|\\.)\'
STRING      \"([^"\\\n]|\\.)*\"
WS          [ \t\r]+

/* exclusive start condition for multi-line comments */
%x COMMENT

%%

 /* ---------- comments and white space ---------- */
"@@".*                  { /* single-line comment: ignore */ }
"@*"                    { BEGIN(COMMENT); }
<COMMENT>"*@"           { BEGIN(INITIAL); }
<COMMENT>\n             { /* yylineno is updated automatically */ }
<COMMENT>.              { /* skip comment text */ }
<COMMENT><<EOF>>        { fprintf(stderr, "%s:%d: lexical error: unterminated comment '@*'\n",
                                  src_file, yylineno);
                          lex_errors++; BEGIN(INITIAL); return 0; }
{WS}                    { }
\n                      { }

 /* ---------- keywords (before ID so they are reserved) ---------- */
"program"               TOK(PROGRAM,  "PROGRAM");
"main"                  TOK(MAIN,     "MAIN");
"func"                  TOK(FUNC,     "FUNC");
"give"                  TOK(GIVE,     "GIVE");
"num"                   TOK(NUM,      "NUM");
"decimal"               TOK(DECIMAL,  "DECIMAL");
"letter"                TOK(LETTER_T, "LETTER");
"text"                  TOK(TEXT,     "TEXT");
"flag"                  TOK(FLAG,     "FLAG");
"none"                  TOK(NONE,     "NONE");
"when"                  TOK(WHEN,     "WHEN");
"otherwise"             TOK(OTHERWISE,"OTHERWISE");
"choose"                TOK(CHOOSE,   "CHOOSE");
"option"                TOK(OPTION,   "OPTION");
"fallback"              TOK(FALLBACK, "FALLBACK");
"stop"                  TOK(STOP,     "STOP");
"skip"                  TOK(SKIP,     "SKIP");
"repeat"                TOK(REPEAT,   "REPEAT");
"aslongas"              TOK(ASLONGAS, "ASLONGAS");
"do"                    TOK(DO,       "DO");
"show"                  TOK(SHOW,     "SHOW");
"take"                  TOK(TAKE,     "TAKE");
"and"                   TOK(AND,      "AND");
"or"                    TOK(OR,       "OR");
"not"                   TOK(NOT,      "NOT");
"true"                  { yylval.ival = 1; TOK(BOOL_LIT, "BOOL_LIT"); }
"false"                 { yylval.ival = 0; TOK(BOOL_LIT, "BOOL_LIT"); }

 /* ---------- literals ---------- */
{FLOAT}                 { yylval.fval = atof(yytext); TOK(FLOAT_LIT, "FLOAT_LIT"); }
{INT}                   { yylval.ival = atol(yytext); TOK(INT_LIT, "INT_LIT"); }
{CHAR}                  { yylval.ival = (yytext[1] == '\\') ? unescape(yytext[2]) : yytext[1];
                          TOK(CHAR_LIT, "CHAR_LIT"); }
{STRING}                { yylval.sval = copy_string(yytext + 1, yyleng - 2);
                          TOK(STRING_LIT, "STRING_LIT"); }

 /* ---------- identifiers ---------- */
{ID}                    { if (yyleng > 31) lex_error("identifier longer than 31 characters:");
                          yylval.sval = strdup(yytext); TOK(ID, "ID"); }

 /* ---------- operators (longest match: "<=" before "<") ---------- */
"+="                    TOK(ADD_ASSIGN, "ADD_ASSIGN");
"-="                    TOK(SUB_ASSIGN, "SUB_ASSIGN");
"*="                    TOK(MUL_ASSIGN, "MUL_ASSIGN");
"/="                    TOK(DIV_ASSIGN, "DIV_ASSIGN");
"%="                    TOK(MOD_ASSIGN, "MOD_ASSIGN");
"<="                    TOK(LE, "LE");
">="                    TOK(GE, "GE");
"=="                    TOK(EQ, "EQ");
"!="                    TOK(NE, "NE");
"<"                     TOK('<', "LT");
">"                     TOK('>', "GT");
"="                     TOK('=', "ASSIGN");
"+"                     TOK('+', "PLUS");
"-"                     TOK('-', "MINUS");
"*"                     TOK('*', "MUL");
"/"                     TOK('/', "DIV");
"%"                     TOK('%', "MOD");

 /* ---------- delimiters ---------- */
";"                     TOK(';', "SEMICOLON");
","                     TOK(',', "COMMA");
":"                     TOK(':', "COLON");
"("                     TOK('(', "LPAREN");
")"                     TOK(')', "RPAREN");
"{"                     TOK('{', "LBRACE");
"}"                     TOK('}', "RBRACE");
"["                     TOK('[', "LBRACKET");
"]"                     TOK(']', "RBRACKET");

 /* ---------- lexical errors ---------- */
 /* After reporting an error we still return a sensible token, so the
    parser can carry on and we do not get extra (cascading) errors.  */
\"([^"\\\n]|\\.)*       { lex_error("unterminated string literal");
                          yylval.sval = strdup(""); TOK(STRING_LIT, "STRING_LIT"); }
\'[^'\n]*\'             { lex_error("character literal must hold exactly one character:");
                          yylval.ival = yytext[1]; TOK(CHAR_LIT, "CHAR_LIT"); }
\'[^'\n]*               { lex_error("unterminated character literal");
                          yylval.ival = 0; TOK(CHAR_LIT, "CHAR_LIT"); }
{DIGIT}+{LETTER}({LETTER}|{DIGIT})* { lex_error("identifier cannot start with a digit:");
                          yylval.sval = strdup(yytext); TOK(ID, "ID"); }
.                       { lex_error("unknown character"); }

%%

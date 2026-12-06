/* semantic.h - Phase 4: semantic analysis */
#ifndef SEMANTIC_H
#define SEMANTIC_H
#include "ast.h"

/* Checks the whole program, fills in expression types (etype) and
 * symbol links (sym), inserts num->decimal conversions.
 * Returns the number of semantic errors. */
int analyze(Node *program);

#endif

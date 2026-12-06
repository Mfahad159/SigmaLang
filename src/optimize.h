/* optimize.h - Phase 6: code optimization on three-address code */
#ifndef OPTIMIZE_H
#define OPTIMIZE_H
#include <stdio.h>

/* Optimizes the global TAC (code / ncode) in place.
 * report: print blocks, CFG, every transformation and a summary.
 * dag:    print the DAG built for each basic block.              */
void optimize(FILE *out, int report, int dag);

/* print the basic blocks and control-flow graph of the current code */
void print_cfg(FILE *out);

#endif

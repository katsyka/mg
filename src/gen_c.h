#ifndef MG_GEN_C_H
#define MG_GEN_C_H

#include <stdbool.h>
#include <stdio.h>
#include "ast.h"

bool gen_c(const char *file, const char *src, size_t src_len,
           const Program *prog, FILE *out);

void print_outline(const char *src, const Program *prog, FILE *out);

#endif

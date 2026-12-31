#ifndef MG_GEN_JS_H
#define MG_GEN_JS_H

#include <stdbool.h>
#include <stdio.h>
#include "ast.h"

void gen_js(const char *src, const Program *prog, Span entry_valley, FILE *out);

#endif

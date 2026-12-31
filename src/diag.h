#ifndef MG_DIAG_H
#define MG_DIAG_H

#include <stdbool.h>
#include "lexer.h"

void diag_set_llm_mode(bool enabled);
void diag_error(const char *file, const char *src, size_t src_len,
                Span span, const char *msg, const char *hint);

#endif

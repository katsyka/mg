#ifndef MG_PARSER_H
#define MG_PARSER_H

#include <stdbool.h>
#include "ast.h"

bool parse_program(const char *file, const char *src, size_t src_len,
                    Arena *arena, Program *out);

#endif
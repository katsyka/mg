#ifndef MG_RUNTIME_EMIT_H
#define MG_RUNTIME_EMIT_H

#include <stdbool.h>
#include <stdio.h>

void emit_list_decl(FILE *out, const char *suffix, const char *ctype);
void emit_map_decl(FILE *out, const char *suffix, const char *ctype, const char *zero_expr);
void emit_runtime(FILE *out, bool with_http, bool with_cave,
                  bool with_crypto, bool with_json, bool with_server);

#endif

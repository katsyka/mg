#include "diag.h"
#include <stdio.h>

static bool g_llm_mode = false;

void diag_set_llm_mode(bool enabled) {
    g_llm_mode = enabled;
}

void diag_error(const char *file, const char *src, size_t src_len,
                Span span, const char *msg, const char *hint) {
    size_t pos = span.start <= src_len ? span.start : src_len;
    size_t line = 1;
    size_t line_start = 0;
    for (size_t i = 0; i < pos; i++) {
        if (src[i] == '\n') {
            line++;
            line_start = i + 1;
        }
    }

    size_t col = (pos - line_start) + 1;

    if (g_llm_mode) {
        fprintf(stderr, "ERR %s:%zu:%zu | %s", file, line, col, msg);
        if (hint) fprintf(stderr, " | fix: %s", hint);
        fprintf(stderr, "\n");
        return;
    }

    size_t line_end = line_start;
    while (line_end < src_len && src[line_end] != '\n') {
        line_end++;
    }

    fprintf(stderr, "slipped in %s:%zu:%zu — %s\n\n", file, line, col, msg);
    fprintf(stderr, " %4zu | %.*s\n", line, (int)(line_end - line_start), src + line_start);
    fprintf(stderr, "      | ");
    for (size_t i = 1; i < col; i++) fputc(' ', stderr);
    size_t width = span.len > 0 ? span.len : 1;
    for (size_t i = 0; i < width; i++) fputc('^', stderr);
    fprintf(stderr, "\n");

    if (hint) {
        fprintf(stderr, "\n  Try: %s\n", hint);
    }
    fprintf(stderr, "\n");
}

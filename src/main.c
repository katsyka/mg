#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "lexer.h"
#include "diag.h"
#include "ast.h"
#include "parser.h"
#include "gen_c.h"

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size < 0) { fclose(f); return NULL; }
    rewind(f);

    char *buf = malloc((size_t)size + 1);
    if (!buf) { fclose(f); return NULL; }

    size_t n = fread(buf, 1, (size_t)size, f);
    buf[n] = '\0';
    fclose(f);

    *out_len = n;
    return buf;
}

static void dump_tokens(const char *file, const char *src, size_t len) {
    Lexer l = lexer_new(src, len);
    for (;;) {
        Token t = lexer_next(&l);
        if (t.kind == TOK_NEWLINE) {
            printf("%-10s \\n\n", token_kind_name(t.kind));
        } else if (t.kind == TOK_ERROR) {
            diag_error(file, src, len, t.span, t.error_msg, NULL);
        } else {
            printf("%-10s %.*s\n", token_kind_name(t.kind),
                   (int)t.span.len, src + t.span.start);
        }
        if (t.kind == TOK_EOF) break;
    }
}

static void resolve_rel_path(const char *base_file, const char *rel, char *out, size_t cap) {
    const char *s1 = strrchr(base_file, '/');
    const char *s2 = strrchr(base_file, '\\');
    const char *slash = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    if (!slash) {
        snprintf(out, cap, "%s", rel);
    } else {
        size_t dir_len = (size_t)(slash - base_file);
        snprintf(out, cap, "%.*s/%s", (int)dir_len, base_file, rel);
    }
}

static bool load_local_herds(const char *main_path, const char *main_src,
                             Arena *arena, Program *main_prog, char **extra_bufs, size_t *extra_count) {
    for (size_t i = 0; i < main_prog->herd_count; i++) {
        Span hs = main_prog->herds[i];
        if (hs.len < 4) continue;
        const char *raw = main_src + hs.start + 1;
        size_t rlen = hs.len - 2;
        if (!(raw[0] == '.' && (raw[1] == '/' || (rlen > 2 && raw[1] == '.' && raw[2] == '/')))) {
            continue; // built-in herd like "http"
        }

        char rel[512];
        if (rlen >= sizeof(rel)) rlen = sizeof(rel) - 1;
        memcpy(rel, raw, rlen);
        rel[rlen] = '\0';

        char full_path[1024];
        resolve_rel_path(main_path, rel, full_path, sizeof(full_path));

        size_t ilen = 0;
        char *isrc = read_file(full_path, &ilen);
        if (!isrc) {
            diag_error(main_path, main_src, strlen(main_src), hs,
                       "could not open local herd file", full_path);
            return false;
        }
        extra_bufs[(*extra_count)++] = isrc;

        Program iprog = { 0 };
        if (!parse_program(full_path, isrc, ilen, arena, &iprog)) {
            return false;
        }

        // Convert relative Spans in iprog to a merged view? Simpler: we already kept isrc alive in extra_bufs,
        // wait: Spans are byte offsets into `src`, so we merge imported stones/fns by concatenating `isrc`
        // (handled cleanly in build_merged_program below).
        (void)iprog;
    }
    return true;
}

// Re-parse a single merged source buffer (main herds + imported declarations + main body)
// after validating each imported file individually with its real filename.
static bool compile_with_herds(const char *path, char **out_src, size_t *out_len,
                               Arena *arena, Program *out_prog) {
    size_t mlen = 0;
    char *msrc = read_file(path, &mlen);
    if (!msrc) {
        fprintf(stderr, "could not open: %s\n", path);
        return false;
    }

    Program mprog = { 0 };
    if (!parse_program(path, msrc, mlen, arena, &mprog)) {
        free(msrc);
        return false;
    }

    bool has_local = false;
    for (size_t i = 0; i < mprog.herd_count; i++) {
        Span hs = mprog.herds[i];
        const char *raw = msrc + hs.start + 1;
        if (hs.len >= 4 && raw[0] == '.' && (raw[1] == '/' || raw[1] == '.')) {
            has_local = true;
            break;
        }
    }

    if (!has_local) {
        *out_src = msrc;
        *out_len = mlen;
        *out_prog = mprog;
        return true;
    }

    char *extra_bufs[32];
    size_t extra_count = 0;
    if (!load_local_herds(path, msrc, arena, &mprog, extra_bufs, &extra_count)) {
        for (size_t i = 0; i < extra_count; i++) free(extra_bufs[i]);
        free(msrc);
        return false;
    }

    // Build merged source: main header (beee + herds) + imported stone/fn/peak/valley blocks + main body
    size_t body_start = mlen;
    if (mprog.stone_count > 0) body_start = mprog.stones[0].name.start; // fallback
    // Find first line after last herd
    if (mprog.herd_count > 0) {
        Span lh = mprog.herds[mprog.herd_count - 1];
        size_t pos = lh.start + lh.len;
        while (pos < mlen && msrc[pos] != '\n') pos++;
        body_start = pos < mlen ? pos + 1 : mlen;
    }

    size_t total = mlen + 16;
    for (size_t i = 0; i < extra_count; i++) total += strlen(extra_bufs[i]) + 4;
    char *merged = malloc(total);
    size_t used = 0;

    memcpy(merged + used, msrc, body_start);
    used += body_start;
    merged[used++] = '\n';

    // Append each imported file's contents skipping its `beee ...` and `herd ...` lines
    for (size_t i = 0; i < extra_count; i++) {
        const char *es = extra_bufs[i];
        size_t el = strlen(es);
        size_t p = 0;
        while (p < el) {
            size_t ls = p;
            while (p < el && es[p] != '\n') p++;
            size_t ll = p - ls;
            if (p < el && es[p] == '\n') p++;
            const char *line = es + ls;
            while (ll > 0 && (*line == ' ' || *line == '\t')) { line++; ll--; }
            if ((ll >= 4 && memcmp(line, "beee", 4) == 0 && (ll == 4 || line[4] == ' ')) ||
                (ll >= 4 && memcmp(line, "herd", 4) == 0 && (ll == 4 || line[4] == ' '))) {
                continue;
            }
            memcpy(merged + used, es + ls, (p - ls));
            used += (p - ls);
        }
        merged[used++] = '\n';
        free(extra_bufs[i]);
    }

    memcpy(merged + used, msrc + body_start, mlen - body_start);
    used += (mlen - body_start);
    merged[used] = '\0';
    free(msrc);

    arena_free(arena);
    *arena = arena_new(2 * 1024 * 1024);
    Program final_prog = { 0 };
    if (!parse_program(path, merged, used, arena, &final_prog)) {
        free(merged);
        return false;
    }

    *out_src = merged;
    *out_len = used;
    *out_prog = final_prog;
    return true;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);
#endif
    enum { MODE_RUN, MODE_CHECK, MODE_OUTLINE, MODE_BUILD, MODE_EMIT_C, MODE_TOKENS } mode = MODE_RUN;
    const char *path = NULL;
    const char *out_bin = "a.out";

    int i = 1;
    if (i < argc) {
        if (strcmp(argv[i], "run") == 0)          { mode = MODE_RUN; i++; }
        else if (strcmp(argv[i], "check") == 0)   { mode = MODE_CHECK; i++; }
        else if (strcmp(argv[i], "outline") == 0) { mode = MODE_OUTLINE; i++; }
        else if (strcmp(argv[i], "build") == 0)   { mode = MODE_BUILD; i++; }
    }

    for (; i < argc; i++) {
        if (strcmp(argv[i], "--llm") == 0)         diag_set_llm_mode(true);
        else if (strcmp(argv[i], "--tokens") == 0) mode = MODE_TOKENS;
        else if (strcmp(argv[i], "--emit-c") == 0) mode = MODE_EMIT_C;
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_bin = argv[++i];
        else path = argv[i];
    }

    if (!path) {
        fprintf(stderr, "usage: mg [run|check|outline|build] [--llm|--emit-c|--tokens] [-o out] <file.mg>\n");
        return 1;
    }

    if (mode == MODE_TOKENS) {
        size_t len = 0;
        char *src = read_file(path, &len);
        if (!src) { fprintf(stderr, "could not open: %s\n", path); return 1; }
        dump_tokens(path, src, len);
        free(src);
        return 0;
    }

    Arena arena = arena_new(2 * 1024 * 1024);
    char *src = NULL;
    size_t len = 0;
    Program prog = { 0 };
    if (!compile_with_herds(path, &src, &len, &arena, &prog)) {
        arena_free(&arena);
        return 1;
    }

    if (mode == MODE_OUTLINE) {
        print_outline(src, &prog, stdout);
        arena_free(&arena);
        free(src);
        return 0;
    }

    if (mode == MODE_CHECK) {
        bool ok = gen_c(path, src, len, &prog, NULL);
        if (ok) printf("ok\n");
        arena_free(&arena);
        free(src);
        return ok ? 0 : 1;
    }

    if (mode == MODE_EMIT_C) {
        bool ok = gen_c(path, src, len, &prog, stdout);
        arena_free(&arena);
        free(src);
        return ok ? 0 : 1;
    }

#ifdef _WIN32
    const char *tmp = getenv("TEMP");
    if (!tmp) tmp = ".";
    char out_c[512], out_exe[512];
    snprintf(out_c, sizeof(out_c), "%s\\mg_out.c", tmp);
    snprintf(out_exe, sizeof(out_exe), "%s\\mg_out.exe", tmp);
#else
    const char *out_c = "/tmp/mg_out.c";
#endif

    FILE *out = fopen(out_c, "w");
    if (!out) {
        fprintf(stderr, "could not write %s\n", out_c);
        arena_free(&arena);
        free(src);
        return 1;
    }
    bool ok = gen_c(path, src, len, &prog, out);
    fclose(out);
    arena_free(&arena);
    free(src);
    if (!ok) return 1;

    char cmd[1200];
#ifdef _WIN32
    const char *target = (mode == MODE_BUILD) ? out_bin : out_exe;
    snprintf(cmd, sizeof(cmd), "gcc -O2 \"%s\" -o \"%s\" -lws2_32", out_c, target);
#else
    const char *target = (mode == MODE_BUILD) ? out_bin : "/tmp/mg_out";
    snprintf(cmd, sizeof(cmd), "gcc -O2 \"%s\" -o \"%s\" -pthread", out_c, target);
#endif
    if (system(cmd) != 0) {
        fprintf(stderr, "slipped during C backend compilation\n");
        return 1;
    }

    if (mode == MODE_BUILD) return 0;
#ifdef _WIN32
    char run_cmd[600];
    snprintf(run_cmd, sizeof(run_cmd), "\"%s\"", target);
    return system(run_cmd);
#else
    return system(target);
#endif
}

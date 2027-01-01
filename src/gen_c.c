#include "gen_c.h"
#include "gen_js.h"
#include "runtime_emit.h"
#include "diag.h"
#include <stdlib.h>
#include <string.h>

typedef enum {
    TY_VOID,
    TY_INT,
    TY_FLOAT,
    TY_TEXT,
    TY_BOOL,
    TY_STONE,
} TypeKind;

typedef struct {
    TypeKind kind;
    int stone_idx; // >= 0 when kind == TY_STONE
    bool is_list;
    bool is_map;
} Type;

typedef struct {
    Span name;
    Type type;
    size_t scope_depth;
} VarEntry;

typedef struct {
    const char *file;
    const char *src;
    size_t src_len;
    const Program *prog;
    FILE *out; // NULL when running `mg check`
    VarEntry vars[256];
    size_t var_count;
    size_t scope_depth;
    Type cur_fn_ret;
    FnKind cur_fn_kind;
    bool in_fn;
    bool has_http_herd;
    bool has_cave_herd;
    bool has_crypto_herd;
    bool has_json_herd;
    bool had_error;
    int loop_depth;
    int tmp_counter;
} Gen;

static Type ty_prim(TypeKind k, bool is_list) {
    Type t = { .kind = k, .stone_idx = -1, .is_list = is_list, .is_map = false };
    return t;
}

static Type ty_map(TypeKind k) {
    Type t = { .kind = k, .stone_idx = -1, .is_list = false, .is_map = true };
    return t;
}

static bool type_eq(Type a, Type b) {
    return a.kind == b.kind && a.is_list == b.is_list && a.is_map == b.is_map &&
           (a.kind != TY_STONE || a.stone_idx == b.stone_idx);
}

static bool span_eq(const char *src, Span a, Span b) {
    return a.len == b.len && memcmp(src + a.start, src + b.start, a.len) == 0;
}

static bool span_eq_str(const char *src, Span s, const char *lit) {
    return s.len == strlen(lit) && memcmp(src + s.start, lit, s.len) == 0;
}

static bool herd_matches(const char *src, Span h, const char *name) {
    if (h.len < 2) return false;
    size_t n = strlen(name);
    return (h.len - 2) == n && memcmp(src + h.start + 1, name, n) == 0;
}

static int find_stone(Gen *g, Span name) {
    for (size_t i = 0; i < g->prog->stone_count; i++) {
        if (span_eq(g->src, g->prog->stones[i].name, name)) return (int)i;
    }
    return -1;
}

static int find_fn(Gen *g, Span name) {
    for (size_t i = 0; i < g->prog->fn_count; i++) {
        if (span_eq(g->src, g->prog->fns[i].name, name)) return (int)i;
    }
    return -1;
}

static int find_var(Gen *g, Span name) {
    for (size_t i = g->var_count; i > 0; i--) {
        if (span_eq(g->src, g->vars[i - 1].name, name)) return (int)(i - 1);
    }
    return -1;
}

static void push_scope(Gen *g) { g->scope_depth++; }

static void pop_scope(Gen *g) {
    while (g->var_count > 0 && g->vars[g->var_count - 1].scope_depth == g->scope_depth) {
        g->var_count--;
    }
    g->scope_depth--;
}

static void add_var(Gen *g, Span name, Type t) {
    if (g->var_count < 256) {
        g->vars[g->var_count].name = name;
        g->vars[g->var_count].type = t;
        g->vars[g->var_count].scope_depth = g->scope_depth;
        g->var_count++;
    }
}

static Type resolve_type_ref(Gen *g, Span s, bool is_list) {
    if (s.len == 0) return ty_prim(TY_VOID, false);
    if (span_eq_str(g->src, s, "int"))   return ty_prim(TY_INT, is_list);
    if (span_eq_str(g->src, s, "float")) return ty_prim(TY_FLOAT, is_list);
    if (span_eq_str(g->src, s, "text"))  return ty_prim(TY_TEXT, is_list);
    if (span_eq_str(g->src, s, "bool"))  return ty_prim(TY_BOOL, is_list);
    int st = find_stone(g, s);
    if (st >= 0) {
        Type t = { .kind = TY_STONE, .stone_idx = st, .is_list = is_list };
        return t;
    }
    diag_error(g->file, g->src, g->src_len, s, "unknown type", "use int, float, text, bool, or a stone name");
    g->had_error = true;
    return ty_prim(TY_INT, false);
}

static const char *type_label(Gen *g, Type t) {
    (void)g;
    if (t.is_list) return "list";
    if (t.is_map) return "map";
    switch (t.kind) {
        case TY_VOID:  return "void";
        case TY_INT:   return "int";
        case TY_FLOAT: return "float";
        case TY_TEXT:  return "text";
        case TY_BOOL:  return "bool";
        case TY_STONE: return "stone";
    }
    return "unknown";
}

static void emit_list_suffix(Gen *g, Type t) {
    switch (t.kind) {
        case TY_INT:   fputs("int", g->out); break;
        case TY_FLOAT: fputs("float", g->out); break;
        case TY_TEXT:  fputs("text", g->out); break;
        case TY_BOOL:  fputs("bool", g->out); break;
        case TY_STONE: {
            Span n = g->prog->stones[t.stone_idx].name;
            fprintf(g->out, "%.*s", (int)n.len, g->src + n.start);
            break;
        }
        case TY_VOID:  fputs("int", g->out); break;
    }
}

static void emit_c_type(Gen *g, Type t) {
    if (!g->out) return;
    if (t.is_list) {
        fputs("MgList_", g->out);
        emit_list_suffix(g, t);
        return;
    }
    if (t.is_map) {
        fputs("MgMap_", g->out);
        emit_list_suffix(g, t);
        return;
    }
    switch (t.kind) {
        case TY_VOID:  fputs("void", g->out); break;
        case TY_INT:   fputs("long long", g->out); break;
        case TY_FLOAT: fputs("double", g->out); break;
        case TY_TEXT:  fputs("const char *", g->out); break;
        case TY_BOOL:  fputs("bool", g->out); break;
        case TY_STONE: {
            Span n = g->prog->stones[t.stone_idx].name;
            fprintf(g->out, "%.*s", (int)n.len, g->src + n.start);
            break;
        }
    }
}

static Type infer_type(Gen *g, Expr *e);

static Type infer_call(Gen *g, Expr *e) {
    Span callee = e->as.call.callee;

    // Receiver calls: http.get, http.post, beee.app
    if (e->as.call.receiver) {
        Expr *rec = e->as.call.receiver;
        if (rec->kind == EXPR_IDENT && span_eq_str(g->src, rec->as.ident, "http")) {
            if (!g->has_http_herd) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "missing 'herd \"http\"'", "add herd \"http\" at the top of the file");
                g->had_error = true;
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "get")) {
                if (e->as.call.arg_count < 1 || e->as.call.arg_count > 2) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.get() takes (url[, header])", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type ut = infer_type(g, e->as.call.args[0]);
                if (!g->had_error && ut.kind != TY_TEXT) {
                    diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "url must be text", NULL);
                    g->had_error = true;
                }
                if (!g->had_error && e->as.call.arg_count == 2) {
                    Type ht = infer_type(g, e->as.call.args[1]);
                    if (!g->had_error && ht.kind != TY_TEXT) {
                        diag_error(g->file, g->src, g->src_len, e->as.call.args[1]->span, "header must be text", NULL);
                        g->had_error = true;
                    }
                }
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "post")) {
                if (e->as.call.arg_count < 2 || e->as.call.arg_count > 3) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.post() takes (url, body[, header])", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type ut = infer_type(g, e->as.call.args[0]);
                Type bt = infer_type(g, e->as.call.args[1]);
                if (!g->had_error && (ut.kind != TY_TEXT || bt.kind != TY_TEXT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.post() expects (text, text)", NULL);
                    g->had_error = true;
                }
                if (!g->had_error && e->as.call.arg_count == 3) {
                    Type ht = infer_type(g, e->as.call.args[2]);
                    if (!g->had_error && ht.kind != TY_TEXT) {
                        diag_error(g->file, g->src, g->src_len, e->as.call.args[2]->span, "header must be text", NULL);
                        g->had_error = true;
                    }
                }
                return ty_prim(TY_TEXT, false);
            }
        }
        if (rec->kind == EXPR_IDENT && span_eq_str(g->src, rec->as.ident, "crypto")) {
            if (!g->has_crypto_herd) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "missing 'herd \"crypto\"'", "add herd \"crypto\" at the top of the file");
                g->had_error = true;
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "sha256") || span_eq_str(g->src, callee, "hash_pass")) {
                if (e->as.call.arg_count != 1) {
                    diag_error(g->file, g->src, g->src_len, e->span, "expects 1 text argument", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                if (!g->had_error && t0.kind != TY_TEXT) {
                    diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "expects text", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "rand_hex")) {
                if (e->as.call.arg_count != 1) {
                    diag_error(g->file, g->src, g->src_len, e->span, "crypto.rand_hex() takes (bytes: int)", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                if (!g->had_error && t0.kind != TY_INT) {
                    diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "expects int", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "verify_pass")) {
                if (e->as.call.arg_count != 2) {
                    diag_error(g->file, g->src, g->src_len, e->span, "crypto.verify_pass() takes (pass, stored)", NULL);
                    g->had_error = true;
                    return ty_prim(TY_BOOL, false);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                Type t1 = infer_type(g, e->as.call.args[1]);
                if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "expects (text, text)", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_BOOL, false);
            }
        }
        if (rec->kind == EXPR_IDENT && span_eq_str(g->src, rec->as.ident, "json")) {
            if (!g->has_json_herd) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "missing 'herd \"json\"'", "add herd \"json\" at the top of the file");
                g->had_error = true;
                return ty_prim(TY_TEXT, false);
            }
            if (e->as.call.arg_count != 2) {
                diag_error(g->file, g->src, g->src_len, e->span, "json.* takes (raw: text, path: text)", NULL);
                g->had_error = true;
                return ty_prim(TY_TEXT, false);
            }
            Type t0 = infer_type(g, e->as.call.args[0]);
            Type t1 = infer_type(g, e->as.call.args[1]);
            if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
                diag_error(g->file, g->src, g->src_len, e->span, "json.* expects (text, text)", NULL);
                g->had_error = true;
            }
            if (span_eq_str(g->src, callee, "int") || span_eq_str(g->src, callee, "len")) return ty_prim(TY_INT, false);
            if (span_eq_str(g->src, callee, "float")) return ty_prim(TY_FLOAT, false);
            if (span_eq_str(g->src, callee, "bool") || span_eq_str(g->src, callee, "has")) return ty_prim(TY_BOOL, false);
            if (span_eq_str(g->src, callee, "get")) return ty_prim(TY_TEXT, false);
        }
        if (rec->kind == EXPR_IDENT && span_eq_str(g->src, rec->as.ident, "cave")) {
            if (!g->has_cave_herd) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "missing 'herd \"cave\"'", "add herd \"cave\" at the top of the file");
                g->had_error = true;
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "exec") || span_eq_str(g->src, callee, "one")) {
                if (e->as.call.arg_count != 2) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cave.exec/one takes (db, sql)", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                Type t1 = infer_type(g, e->as.call.args[1]);
                if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cave.exec/one expects (text, text)", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "query")) {
                if (e->as.call.arg_count != 2) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cave.query takes (db, sql)", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, true);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                Type t1 = infer_type(g, e->as.call.args[1]);
                if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cave.query expects (text, text)", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, true);
            }
            if (span_eq_str(g->src, callee, "esc")) {
                if (e->as.call.arg_count != 1) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cave.esc takes 1 text argument", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type t0 = infer_type(g, e->as.call.args[0]);
                if (!g->had_error && t0.kind != TY_TEXT) {
                    diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "cave.esc expects text", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
        }
        if (rec->kind == EXPR_IDENT && span_eq_str(g->src, rec->as.ident, "beee") &&
            (span_eq_str(g->src, callee, "app") || span_eq_str(g->src, callee, "route"))) {
            return ty_prim(TY_VOID, false);
        }
        diag_error(g->file, g->src, g->src_len, e->span, "unknown method call", NULL);
        g->had_error = true;
        return ty_prim(TY_VOID, false);
    }

    if (span_eq_str(g->src, callee, "print") || span_eq_str(g->src, callee, "bleat")) {
        for (size_t i = 0; i < e->as.call.arg_count; i++) {
            infer_type(g, e->as.call.args[i]);
            if (g->had_error) return ty_prim(TY_VOID, false);
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "show") || span_eq_str(g->src, callee, "html")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span,
                       "show()/html() can only be called inside a valley function", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        for (size_t i = 0; i < e->as.call.arg_count; i++) {
            infer_type(g, e->as.call.args[i]);
            if (g->had_error) return ty_prim(TY_VOID, false);
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "dom_val") || span_eq_str(g->src, callee, "store_get")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span,
                       "dom_val()/store_get() can only be called inside a valley function", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes 1 text argument", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        infer_type(g, e->as.call.args[0]);
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "dom_set") || span_eq_str(g->src, callee, "dom_html") ||
        span_eq_str(g->src, callee, "store_set")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span,
                       "dom_set()/dom_html()/store_set() can only be called inside a valley function", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes 2 text arguments", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        infer_type(g, e->as.call.args[0]);
        infer_type(g, e->as.call.args[1]);
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "write_file") || span_eq_str(g->src, callee, "carve") ||
        span_eq_str(g->src, callee, "append_file") || span_eq_str(g->src, callee, "stack")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes (path: text, data: text)", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "expects (text, text)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "url_path")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span, "url_path() can only be called inside a valley function", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "query_param") || span_eq_str(g->src, callee, "go")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span, "query_param()/go() can only be called inside a valley function", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes 1 text argument", NULL);
            g->had_error = true;
        } else {
            infer_type(g, e->as.call.args[0]);
        }
        return span_eq_str(g->src, callee, "go") ? ty_prim(TY_VOID, false) : ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "on")) {
        if (!g->in_fn || g->cur_fn_kind != FN_VALLEY) {
            diag_error(g->file, g->src, g->src_len, e->span, "on() can only be called inside a valley function", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        if (e->as.call.arg_count != 3 || e->as.call.args[2]->kind != EXPR_IDENT) {
            diag_error(g->file, g->src, g->src_len, e->span, "on() takes (id: text, event: text, handler_fn)", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        infer_type(g, e->as.call.args[0]);
        infer_type(g, e->as.call.args[1]);
        int fidx = find_fn(g, e->as.call.args[2]->as.ident);
        if (fidx < 0 || g->prog->fns[fidx].param_count != 0) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[2]->span,
                       "on() handler must be a 0-arg valley/fn function", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "req_path")) {
        if (e->as.call.arg_count != 0) {
            diag_error(g->file, g->src, g->src_len, e->span, "req_path() takes 0 arguments", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "req_query") || span_eq_str(g->src, callee, "req_header") ||
        span_eq_str(g->src, callee, "req_cookie")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes 1 text argument", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && t0.kind != TY_TEXT) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "expects text", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "len")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "len() takes 1 argument", "len(x)");
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        Type t = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && t.kind != TY_TEXT && !t.is_list && !t.is_map) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span,
                       "len() expects text, list, or map", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_INT, false);
    }
    if (span_eq_str(g->src, callee, "str")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "str() takes 1 argument", "str(x)");
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        infer_type(g, e->as.call.args[0]);
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "int")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "int() takes 1 argument", "int(x)");
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        infer_type(g, e->as.call.args[0]);
        return ty_prim(TY_INT, false);
    }
    if (span_eq_str(g->src, callee, "input") || span_eq_str(g->src, callee, "sniff")) {
        if (e->as.call.arg_count > 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "input() takes 0 or 1 prompt argument", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        if (e->as.call.arg_count == 1) {
            Type pt = infer_type(g, e->as.call.args[0]);
            if (!g->had_error && pt.kind != TY_TEXT) {
                diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "input() prompt must be text", NULL);
                g->had_error = true;
            }
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "push") || span_eq_str(g->src, callee, "hoof")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "push() takes (list, value)", "push(xs, 42)");
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        Type lt = infer_type(g, e->as.call.args[0]);
        Type vt = infer_type(g, e->as.call.args[1]);
        if (g->had_error) return ty_prim(TY_VOID, false);
        if (!lt.is_list) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span,
                       "first argument to push() must be a list", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        Type elem = lt;
        elem.is_list = false;
        if (!type_eq(elem, vt)) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[1]->span,
                       "pushed value type does not match list element type", type_label(g, elem));
            g->had_error = true;
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "read_file") || span_eq_str(g->src, callee, "graze")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "read_file() takes 1 path argument", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type pt = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && pt.kind != TY_TEXT) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "read_file() path must be text", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "split")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "split() takes (text, sep)", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, true);
        }
        Type st = infer_type(g, e->as.call.args[0]);
        Type dt = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (st.kind != TY_TEXT || dt.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "split() expects (text, text)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, true);
    }
    if (span_eq_str(g->src, callee, "contains")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "contains() takes (text, sub)", NULL);
            g->had_error = true;
            return ty_prim(TY_BOOL, false);
        }
        Type st = infer_type(g, e->as.call.args[0]);
        Type dt = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (st.kind != TY_TEXT || dt.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "contains() expects (text, text)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_BOOL, false);
    }
    if (span_eq_str(g->src, callee, "replace")) {
        if (e->as.call.arg_count < 3 || e->as.call.arg_count > 4) {
            diag_error(g->file, g->src, g->src_len, e->span, "replace() takes (text, old, new[, count])", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        Type t2 = infer_type(g, e->as.call.args[2]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT || t2.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "replace() first 3 args must be text", NULL);
            g->had_error = true;
        }
        if (!g->had_error && e->as.call.arg_count == 4) {
            Type t3 = infer_type(g, e->as.call.args[3]);
            if (!g->had_error && t3.kind != TY_INT) {
                diag_error(g->file, g->src, g->src_len, e->as.call.args[3]->span, "replace() count must be int", NULL);
                g->had_error = true;
            }
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "list_int"))   return ty_prim(TY_INT, true);
    if (span_eq_str(g->src, callee, "list_float")) return ty_prim(TY_FLOAT, true);
    if (span_eq_str(g->src, callee, "list_text"))  return ty_prim(TY_TEXT, true);
    if (span_eq_str(g->src, callee, "list_bool"))  return ty_prim(TY_BOOL, true);
    if (span_eq_str(g->src, callee, "list")) {
        if (e->as.call.arg_count != 1 || e->as.call.args[0]->kind != EXPR_IDENT) {
            diag_error(g->file, g->src, g->src_len, e->span, "list() takes 1 type name", "list(Post)");
            g->had_error = true;
            return ty_prim(TY_INT, true);
        }
        return resolve_type_ref(g, e->as.call.args[0]->as.ident, true);
    }
    if (span_eq_str(g->src, callee, "map_int"))   return ty_map(TY_INT);
    if (span_eq_str(g->src, callee, "map_float")) return ty_map(TY_FLOAT);
    if (span_eq_str(g->src, callee, "map_text"))  return ty_map(TY_TEXT);
    if (span_eq_str(g->src, callee, "map_bool"))  return ty_map(TY_BOOL);
    if (span_eq_str(g->src, callee, "map")) {
        if (e->as.call.arg_count != 1 || e->as.call.args[0]->kind != EXPR_IDENT) {
            diag_error(g->file, g->src, g->src_len, e->span, "map() takes 1 value type name", "map(text)");
            g->had_error = true;
            return ty_map(TY_TEXT);
        }
        Type vt = resolve_type_ref(g, e->as.call.args[0]->as.ident, false);
        if (!g->had_error && vt.kind == TY_STONE) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "map() supports int, float, text, bool", NULL);
            g->had_error = true;
        }
        vt.is_map = true;
        return vt;
    }
    if (span_eq_str(g->src, callee, "has") || span_eq_str(g->src, callee, "del")) {
        bool is_has = span_eq_str(g->src, callee, "has");
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes (map, key: text)", NULL);
            g->had_error = true;
            return is_has ? ty_prim(TY_BOOL, false) : ty_prim(TY_VOID, false);
        }
        Type mt = infer_type(g, e->as.call.args[0]);
        Type kt = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (!mt.is_map || kt.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "expects (map, text)", NULL);
            g->had_error = true;
        }
        return is_has ? ty_prim(TY_BOOL, false) : ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "keys")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "keys() takes (map)", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, true);
        }
        Type mt = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && !mt.is_map) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "keys() expects a map", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, true);
    }
    if (span_eq_str(g->src, callee, "trim") || span_eq_str(g->src, callee, "lower") ||
        span_eq_str(g->src, callee, "upper") || span_eq_str(g->src, callee, "html_esc")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes 1 text argument", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && t0.kind != TY_TEXT) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "expects text", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "starts_with") || span_eq_str(g->src, callee, "ends_with") ||
        span_eq_str(g->src, callee, "index_of")) {
        bool is_idx = span_eq_str(g->src, callee, "index_of");
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "takes (text, text)", NULL);
            g->had_error = true;
            return is_idx ? ty_prim(TY_INT, false) : ty_prim(TY_BOOL, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "expects (text, text)", NULL);
            g->had_error = true;
        }
        return is_idx ? ty_prim(TY_INT, false) : ty_prim(TY_BOOL, false);
    }
    if (span_eq_str(g->src, callee, "slice")) {
        if (e->as.call.arg_count != 3) {
            diag_error(g->file, g->src, g->src_len, e->span, "slice() takes (text, start: int, end: int)", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        Type t2 = infer_type(g, e->as.call.args[2]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_INT || t2.kind != TY_INT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "slice() expects (text, int, int)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "now")) {
        if (e->as.call.arg_count != 0) {
            diag_error(g->file, g->src, g->src_len, e->span, "now() takes 0 arguments", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_INT, false);
    }
    if (span_eq_str(g->src, callee, "env")) {
        if (e->as.call.arg_count < 1 || e->as.call.arg_count > 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "env() takes (key: text[, default: text])", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && t0.kind != TY_TEXT) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "env() key must be text", NULL);
            g->had_error = true;
        }
        if (!g->had_error && e->as.call.arg_count == 2) {
            Type t1 = infer_type(g, e->as.call.args[1]);
            if (!g->had_error && t1.kind != TY_TEXT) {
                diag_error(g->file, g->src, g->src_len, e->as.call.args[1]->span, "env() default must be text", NULL);
                g->had_error = true;
            }
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "sort") || span_eq_str(g->src, callee, "ridge")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "sort() takes 1 list argument", NULL);
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
        Type lt = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && (!lt.is_list || (lt.kind != TY_INT && lt.kind != TY_FLOAT && lt.kind != TY_TEXT))) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span,
                       "sort() requires [int], [float], or [text]", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_VOID, false);
    }
    if (span_eq_str(g->src, callee, "to_base")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "to_base() takes (n: int, base: int)", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (t0.kind != TY_INT || t1.kind != TY_INT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "to_base() expects (int, int)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "from_base")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "from_base() takes (s: text, base: int)", NULL);
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_INT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "from_base() expects (text, int)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_INT, false);
    }
    if (span_eq_str(g->src, callee, "convert_base")) {
        if (e->as.call.arg_count != 3) {
            diag_error(g->file, g->src, g->src_len, e->span, "convert_base() takes (s: text, from_b: int, to_b: int)", NULL);
            g->had_error = true;
            return ty_prim(TY_TEXT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        Type t2 = infer_type(g, e->as.call.args[2]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_INT || t2.kind != TY_INT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "convert_base() expects (text, int, int)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_TEXT, false);
    }
    if (span_eq_str(g->src, callee, "count_char")) {
        if (e->as.call.arg_count != 2) {
            diag_error(g->file, g->src, g->src_len, e->span, "count_char() takes (s: text, sub: text)", NULL);
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        Type t0 = infer_type(g, e->as.call.args[0]);
        Type t1 = infer_type(g, e->as.call.args[1]);
        if (!g->had_error && (t0.kind != TY_TEXT || t1.kind != TY_TEXT)) {
            diag_error(g->file, g->src, g->src_len, e->span, "count_char() expects (text, text)", NULL);
            g->had_error = true;
        }
        return ty_prim(TY_INT, false);
    }

    int fn_idx = find_fn(g, callee);
    if (fn_idx < 0) {
        diag_error(g->file, g->src, g->src_len, e->span, "unknown function", "define it with fn name(...) { ... }");
        g->had_error = true;
        return ty_prim(TY_VOID, false);
    }
    FnDecl *fn = &g->prog->fns[fn_idx];
    if (e->as.call.arg_count != fn->param_count) {
        diag_error(g->file, g->src, g->src_len, e->span, "wrong number of arguments", NULL);
        g->had_error = true;
        return ty_prim(TY_VOID, false);
    }
    for (size_t i = 0; i < fn->param_count; i++) {
        Type expected = resolve_type_ref(g, fn->params[i].type_name, fn->params[i].is_list);
        Type got = infer_type(g, e->as.call.args[i]);
        if (g->had_error) return ty_prim(TY_VOID, false);
        if (!type_eq(expected, got)) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[i]->span,
                       "argument type mismatch", type_label(g, expected));
            g->had_error = true;
            return ty_prim(TY_VOID, false);
        }
    }
    return resolve_type_ref(g, fn->return_type, fn->return_is_list);
}

static Type infer_type(Gen *g, Expr *e) {
    if (!e || g->had_error) return ty_prim(TY_INT, false);

    switch (e->kind) {
        case EXPR_INT:    return ty_prim(TY_INT, false);
        case EXPR_FLOAT:  return ty_prim(TY_FLOAT, false);
        case EXPR_STRING: return ty_prim(TY_TEXT, false);
        case EXPR_BOOL:   return ty_prim(TY_BOOL, false);
        case EXPR_IDENT: {
            int idx = find_var(g, e->as.ident);
            if (idx < 0) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "undefined variable", "assign it first, e.g. x = 10");
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            return g->vars[idx].type;
        }
        case EXPR_UNARY: {
            Type t = infer_type(g, e->as.unary.operand);
            if (g->had_error) return t;
            if (e->as.unary.op == TOK_NOT) {
                if (t.kind != TY_BOOL || t.is_list) {
                    diag_error(g->file, g->src, g->src_len, e->span, "'not' expects a bool", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_BOOL, false);
            }
            if ((t.kind != TY_INT && t.kind != TY_FLOAT) || t.is_list) {
                diag_error(g->file, g->src, g->src_len, e->span, "unary '-' requires int or float", NULL);
                g->had_error = true;
            }
            return t;
        }
        case EXPR_BIN: {
            Type lt = infer_type(g, e->as.bin.left);
            Type rt = infer_type(g, e->as.bin.right);
            if (g->had_error) return ty_prim(TY_INT, false);
            TokenKind op = e->as.bin.op;

            if (op == TOK_AND || op == TOK_OR) {
                if (lt.kind != TY_BOOL || rt.kind != TY_BOOL || lt.is_list || rt.is_list) {
                    diag_error(g->file, g->src, g->src_len, e->span, "logical operator requires bool values", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_BOOL, false);
            }
            if (op == TOK_EQEQ || op == TOK_NEQ) {
                if (!type_eq(lt, rt) && !(lt.kind == TY_INT && rt.kind == TY_FLOAT) &&
                    !(lt.kind == TY_FLOAT && rt.kind == TY_INT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "cannot compare values of different types", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_BOOL, false);
            }
            if (op == TOK_LT || op == TOK_LE || op == TOK_GT || op == TOK_GE) {
                if ((lt.kind != TY_INT && lt.kind != TY_FLOAT) ||
                    (rt.kind != TY_INT && rt.kind != TY_FLOAT) || lt.is_list || rt.is_list) {
                    diag_error(g->file, g->src, g->src_len, e->span, "comparison requires int or float values", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_BOOL, false);
            }
            if (op == TOK_PLUS && lt.kind == TY_TEXT && rt.kind == TY_TEXT && !lt.is_list && !rt.is_list) {
                return ty_prim(TY_TEXT, false);
            }
            if ((lt.kind != TY_INT && lt.kind != TY_FLOAT) ||
                (rt.kind != TY_INT && rt.kind != TY_FLOAT) || lt.is_list || rt.is_list) {
                diag_error(g->file, g->src, g->src_len, e->span, "arithmetic requires int or float values", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            if (op == TOK_PERCENT && (lt.kind != TY_INT || rt.kind != TY_INT)) {
                diag_error(g->file, g->src, g->src_len, e->span, "'%' modulo only works on int values", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            return (lt.kind == TY_FLOAT || rt.kind == TY_FLOAT) ? ty_prim(TY_FLOAT, false) : ty_prim(TY_INT, false);
        }
        case EXPR_CALL:
            return infer_call(g, e);
        case EXPR_FIELD: {
            Type obj_t = infer_type(g, e->as.field.object);
            if (g->had_error) return ty_prim(TY_INT, false);
            if (obj_t.kind != TY_STONE || obj_t.is_list) {
                diag_error(g->file, g->src, g->src_len, e->span, "field access requires a stone value", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            StoneDecl *st = &g->prog->stones[obj_t.stone_idx];
            for (size_t i = 0; i < st->field_count; i++) {
                if (span_eq(g->src, st->fields[i].name, e->as.field.field)) {
                    return resolve_type_ref(g, st->fields[i].type_name, st->fields[i].is_list);
                }
            }
            diag_error(g->file, g->src, g->src_len, e->span, "unknown field on stone", NULL);
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        case EXPR_STRUCT_LIT: {
            int st_idx = find_stone(g, e->as.struct_lit.type_name);
            if (st_idx < 0) {
                diag_error(g->file, g->src, g->src_len, e->span, "unknown stone type", "declare it with stone Name { ... }");
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            StoneDecl *st = &g->prog->stones[st_idx];
            for (size_t i = 0; i < e->as.struct_lit.field_count; i++) {
                Span fn = e->as.struct_lit.field_names[i];
                int matched = -1;
                for (size_t j = 0; j < st->field_count; j++) {
                    if (span_eq(g->src, st->fields[j].name, fn)) { matched = (int)j; break; }
                }
                if (matched < 0) {
                    diag_error(g->file, g->src, g->src_len, fn, "unknown field in stone literal", NULL);
                    g->had_error = true;
                    return ty_prim(TY_INT, false);
                }
                Type expected = resolve_type_ref(g, st->fields[matched].type_name, st->fields[matched].is_list);
                Type got = infer_type(g, e->as.struct_lit.field_vals[i]);
                if (g->had_error) return ty_prim(TY_INT, false);
                if (!type_eq(expected, got)) {
                    diag_error(g->file, g->src, g->src_len, e->as.struct_lit.field_vals[i]->span,
                               "field type mismatch", type_label(g, expected));
                    g->had_error = true;
                    return ty_prim(TY_INT, false);
                }
            }
            Type t = { .kind = TY_STONE, .stone_idx = st_idx, .is_list = false };
            return t;
        }
        case EXPR_LIST: {
            if (e->as.list.count == 0) {
                diag_error(g->file, g->src, g->src_len, e->span,
                           "cannot infer type of empty list", "add an initial element, e.g. [0]");
                g->had_error = true;
                return ty_prim(TY_INT, true);
            }
            Type first = infer_type(g, e->as.list.items[0]);
            if (g->had_error) return first;
            for (size_t i = 1; i < e->as.list.count; i++) {
                Type it = infer_type(g, e->as.list.items[i]);
                if (g->had_error) return first;
                if (!type_eq(first, it)) {
                    diag_error(g->file, g->src, g->src_len, e->as.list.items[i]->span,
                               "list elements must all have the same type", type_label(g, first));
                    g->had_error = true;
                    return first;
                }
            }
            first.is_list = true;
            return first;
        }
        case EXPR_INDEX: {
            Type lt = infer_type(g, e->as.index.target);
            Type it = infer_type(g, e->as.index.index);
            if (g->had_error) return ty_prim(TY_INT, false);
            if (lt.is_map) {
                if (it.kind != TY_TEXT || it.is_list || it.is_map) {
                    diag_error(g->file, g->src, g->src_len, e->as.index.index->span, "map key must be text", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                lt.is_map = false;
                return lt;
            }
            if (it.kind != TY_INT || it.is_list) {
                diag_error(g->file, g->src, g->src_len, e->as.index.index->span, "index must be int", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            if (!lt.is_list && lt.kind == TY_TEXT) {
                return ty_prim(TY_TEXT, false);
            }
            if (!lt.is_list) {
                diag_error(g->file, g->src, g->src_len, e->span, "indexing requires a list, map, or text", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            lt.is_list = false;
            return lt;
        }
    }
    return ty_prim(TY_INT, false);
}

static void emit_string_lit(Gen *g, Span s) {
    bool triple = s.len >= 6 && memcmp(g->src + s.start, "\"\"\"", 3) == 0;
    const char *raw = g->src + s.start + (triple ? 3 : 1);
    size_t len = triple ? (s.len - 6) : (s.len >= 2 ? s.len - 2 : 0);
    fputc('"', g->out);
    for (size_t i = 0; i < len; i++) {
        char c = raw[i];
        if (c == '\n') fputs("\\n", g->out);
        else if (c == '\r') {}
        else if (c == '"' && (i == 0 || raw[i - 1] != '\\')) fputs("\\\"", g->out);
        else fputc(c, g->out);
    }
    fputc('"', g->out);
}

static void emit_expr(Gen *g, Expr *e) {
    if (!g->out) return;
    switch (e->kind) {
        case EXPR_INT:
            fprintf(g->out, "%lldLL", e->as.int_val);
            break;
        case EXPR_FLOAT:
            fprintf(g->out, "%g", e->as.float_val);
            break;
        case EXPR_STRING:
            emit_string_lit(g, e->as.str_val);
            break;
        case EXPR_BOOL:
            fputs(e->as.bool_val ? "true" : "false", g->out);
            break;
        case EXPR_IDENT:
            fprintf(g->out, "%.*s", (int)e->as.ident.len, g->src + e->as.ident.start);
            break;
        case EXPR_UNARY:
            fputs(e->as.unary.op == TOK_NOT ? "(!" : "(-", g->out);
            emit_expr(g, e->as.unary.operand);
            fputc(')', g->out);
            break;
        case EXPR_BIN: {
            TokenKind op = e->as.bin.op;
            Type lt = infer_type(g, e->as.bin.left);
            Type rt = infer_type(g, e->as.bin.right);
            if ((op == TOK_EQEQ || op == TOK_NEQ) && lt.kind == TY_TEXT && rt.kind == TY_TEXT) {
                if (op == TOK_NEQ) fputc('!', g->out);
                fputs("mg_str_eq(", g->out);
                emit_expr(g, e->as.bin.left);
                fputs(", ", g->out);
                emit_expr(g, e->as.bin.right);
                fputc(')', g->out);
                break;
            }
            if (op == TOK_PLUS && lt.kind == TY_TEXT && rt.kind == TY_TEXT) {
                fputs("mg_str_cat(", g->out);
                emit_expr(g, e->as.bin.left);
                fputs(", ", g->out);
                emit_expr(g, e->as.bin.right);
                fputc(')', g->out);
                break;
            }
            const char *cop = "+";
            if (op == TOK_MINUS) cop = "-";
            else if (op == TOK_STAR) cop = "*";
            else if (op == TOK_SLASH) cop = "/";
            else if (op == TOK_PERCENT) cop = "%";
            else if (op == TOK_EQEQ) cop = "==";
            else if (op == TOK_NEQ) cop = "!=";
            else if (op == TOK_LT) cop = "<";
            else if (op == TOK_LE) cop = "<=";
            else if (op == TOK_GT) cop = ">";
            else if (op == TOK_GE) cop = ">=";
            else if (op == TOK_AND) cop = "&&";
            else if (op == TOK_OR) cop = "||";
            fputc('(', g->out);
            emit_expr(g, e->as.bin.left);
            fprintf(g->out, " %s ", cop);
            emit_expr(g, e->as.bin.right);
            fputc(')', g->out);
            break;
        }
        case EXPR_CALL: {
            Span callee = e->as.call.callee;
            if (e->as.call.receiver && e->as.call.receiver->kind == EXPR_IDENT &&
                span_eq_str(g->src, e->as.call.receiver->as.ident, "http")) {
                if (span_eq_str(g->src, callee, "get")) {
                    fputs("mg_http_get(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    if (e->as.call.arg_count == 2) emit_expr(g, e->as.call.args[1]);
                    else fputs("\"\"", g->out);
                    fputc(')', g->out);
                    break;
                }
                if (span_eq_str(g->src, callee, "post")) {
                    fputs("mg_http_post(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    emit_expr(g, e->as.call.args[1]);
                    fputs(", ", g->out);
                    if (e->as.call.arg_count == 3) emit_expr(g, e->as.call.args[2]);
                    else fputs("\"\"", g->out);
                    fputc(')', g->out);
                    break;
                }
            }
            if (e->as.call.receiver && e->as.call.receiver->kind == EXPR_IDENT &&
                span_eq_str(g->src, e->as.call.receiver->as.ident, "crypto")) {
                if (span_eq_str(g->src, callee, "sha256")) { fputs("mg_sha256(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
                if (span_eq_str(g->src, callee, "rand_hex")) { fputs("mg_rand_hex(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
                if (span_eq_str(g->src, callee, "hash_pass")) { fputs("mg_hash_pass(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
                if (span_eq_str(g->src, callee, "verify_pass")) {
                    fputs("mg_verify_pass(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out); break;
                }
            }
            if (e->as.call.receiver && e->as.call.receiver->kind == EXPR_IDENT &&
                span_eq_str(g->src, e->as.call.receiver->as.ident, "json")) {
                if (span_eq_str(g->src, callee, "get")) fputs("mg_jget(", g->out);
                else if (span_eq_str(g->src, callee, "int")) fputs("mg_jint(", g->out);
                else if (span_eq_str(g->src, callee, "float")) fputs("mg_jfloat(", g->out);
                else if (span_eq_str(g->src, callee, "bool")) fputs("mg_jbool(", g->out);
                else if (span_eq_str(g->src, callee, "len")) fputs("mg_jlen(", g->out);
                else if (span_eq_str(g->src, callee, "has")) fputs("mg_jhas(", g->out);
                emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out);
                break;
            }
            if (e->as.call.receiver && e->as.call.receiver->kind == EXPR_IDENT &&
                span_eq_str(g->src, e->as.call.receiver->as.ident, "cave")) {
                if (span_eq_str(g->src, callee, "exec")) {
                    fputs("mg_cave_exec(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    emit_expr(g, e->as.call.args[1]);
                    fputc(')', g->out);
                    break;
                }
                if (span_eq_str(g->src, callee, "query")) {
                    fputs("mg_cave_query(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    emit_expr(g, e->as.call.args[1]);
                    fputc(')', g->out);
                    break;
                }
                if (span_eq_str(g->src, callee, "one")) {
                    fputs("mg_cave_one(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    emit_expr(g, e->as.call.args[1]);
                    fputc(')', g->out);
                    break;
                }
                if (span_eq_str(g->src, callee, "esc")) {
                    fputs("mg_cave_esc(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputc(')', g->out);
                    break;
                }
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "write_file") || span_eq_str(g->src, callee, "carve"))) {
                fputs("mg_write_file(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "append_file") || span_eq_str(g->src, callee, "stack"))) {
                fputs("mg_append_file(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "len")) {
                Type t = infer_type(g, e->as.call.args[0]);
                if (t.is_list || t.is_map) {
                    fputs("(long long)(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(").len", g->out);
                } else {
                    fputs("(long long)strlen(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputc(')', g->out);
                }
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "str")) {
                Type t = infer_type(g, e->as.call.args[0]);
                if (t.kind == TY_INT) fputs("mg_int_str(", g->out);
                else if (t.kind == TY_FLOAT) fputs("mg_float_str(", g->out);
                else if (t.kind == TY_BOOL) fputs("mg_bool_str(", g->out);
                else fputs("(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "int")) {
                Type t = infer_type(g, e->as.call.args[0]);
                if (t.kind == TY_TEXT) {
                    fputs("atoll(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputc(')', g->out);
                } else {
                    fputs("(long long)(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputc(')', g->out);
                }
                break;
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "input") || span_eq_str(g->src, callee, "sniff"))) {
                fputs("mg_input(", g->out);
                if (e->as.call.arg_count == 1) emit_expr(g, e->as.call.args[0]);
                else fputs("NULL", g->out);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "push") || span_eq_str(g->src, callee, "hoof"))) {
                Type lt = infer_type(g, e->as.call.args[0]);
                fputs("mg_push_", g->out);
                emit_list_suffix(g, lt);
                fputs("(&(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs("), ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "read_file") || span_eq_str(g->src, callee, "graze"))) {
                fputs("mg_read_file(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "split")) {
                fputs("mg_split(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "contains")) {
                fputs("(strstr(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputs(") != NULL)", g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "replace")) {
                fputs("mg_replace(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[2]);
                fputs(", ", g->out);
                if (e->as.call.arg_count == 4) emit_expr(g, e->as.call.args[3]);
                else fputs("-1", g->out);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "list_int")) { fputs("((MgList_int){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "list_float")) { fputs("((MgList_float){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "list_text")) { fputs("((MgList_text){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "list_bool")) { fputs("((MgList_bool){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "list")) {
                Type lt = resolve_type_ref(g, e->as.call.args[0]->as.ident, true);
                fputs("((", g->out); emit_c_type(g, lt); fputs("){0})", g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "map_int")) { fputs("((MgMap_int){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "map_float")) { fputs("((MgMap_float){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "map_text")) { fputs("((MgMap_text){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "map_bool")) { fputs("((MgMap_bool){0})", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "map")) {
                Type vt = resolve_type_ref(g, e->as.call.args[0]->as.ident, false);
                vt.is_map = true;
                fputs("((", g->out); emit_c_type(g, vt); fputs("){0})", g->out); break;
            }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "has") || span_eq_str(g->src, callee, "del"))) {
                Type mt = infer_type(g, e->as.call.args[0]);
                fputs("mg_map_", g->out); emit_list_suffix(g, mt);
                fputs(span_eq_str(g->src, callee, "has") ? "_has(&(" : "_del(&(", g->out);
                emit_expr(g, e->as.call.args[0]); fputs("), ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "keys")) {
                Type mt = infer_type(g, e->as.call.args[0]);
                fputs("mg_map_", g->out); emit_list_suffix(g, mt); fputs("_keys(&(", g->out);
                emit_expr(g, e->as.call.args[0]); fputs("))", g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "trim")) { fputs("mg_trim(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "lower")) { fputs("mg_lower(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "upper")) { fputs("mg_upper(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "html_esc")) { fputs("mg_html_esc(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "starts_with")) {
                fputs("mg_starts_with(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "ends_with")) {
                fputs("mg_ends_with(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "index_of")) {
                fputs("mg_index_of(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "slice")) {
                fputs("mg_slice(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out); emit_expr(g, e->as.call.args[1]); fputs(", ", g->out); emit_expr(g, e->as.call.args[2]); fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "now")) { fputs("mg_now()", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "env")) {
                fputs("mg_env(", g->out); emit_expr(g, e->as.call.args[0]); fputs(", ", g->out);
                if (e->as.call.arg_count == 2) emit_expr(g, e->as.call.args[1]); else fputs("\"\"", g->out);
                fputc(')', g->out); break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "req_path")) { fputs("mg_req_path()", g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "req_query")) { fputs("mg_req_query(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "req_header")) { fputs("mg_req_header(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "req_cookie")) { fputs("mg_req_cookie(", g->out); emit_expr(g, e->as.call.args[0]); fputc(')', g->out); break; }
            if (!e->as.call.receiver && (span_eq_str(g->src, callee, "sort") || span_eq_str(g->src, callee, "ridge"))) {
                Type lt = infer_type(g, e->as.call.args[0]);
                fputs("mg_sort_", g->out);
                emit_list_suffix(g, lt);
                fputs("(&(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs("))", g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "to_base")) {
                fputs("mg_to_base(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "from_base")) {
                fputs("mg_from_base(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "convert_base")) {
                fputs("mg_to_base(mg_from_base(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputs("), ", g->out);
                emit_expr(g, e->as.call.args[2]);
                fputc(')', g->out);
                break;
            }
            if (!e->as.call.receiver && span_eq_str(g->src, callee, "count_char")) {
                fputs("mg_count_char(", g->out);
                emit_expr(g, e->as.call.args[0]);
                fputs(", ", g->out);
                emit_expr(g, e->as.call.args[1]);
                fputc(')', g->out);
                break;
            }
            fprintf(g->out, "%.*s(", (int)callee.len, g->src + callee.start);
            for (size_t i = 0; i < e->as.call.arg_count; i++) {
                if (i > 0) fputs(", ", g->out);
                emit_expr(g, e->as.call.args[i]);
            }
            fputc(')', g->out);
            break;
        }
        case EXPR_FIELD:
            emit_expr(g, e->as.field.object);
            fprintf(g->out, ".%.*s", (int)e->as.field.field.len, g->src + e->as.field.field.start);
            break;
        case EXPR_STRUCT_LIT: {
            Span tn = e->as.struct_lit.type_name;
            fprintf(g->out, "(%.*s){ ", (int)tn.len, g->src + tn.start);
            for (size_t i = 0; i < e->as.struct_lit.field_count; i++) {
                if (i > 0) fputs(", ", g->out);
                Span fn = e->as.struct_lit.field_names[i];
                fprintf(g->out, ".%.*s = ", (int)fn.len, g->src + fn.start);
                emit_expr(g, e->as.struct_lit.field_vals[i]);
            }
            if (e->as.struct_lit.field_count == 0) fputc('0', g->out);
            fputs(" }", g->out);
            break;
        }
        case EXPR_LIST: {
            Type lt = infer_type(g, e);
            fputs("({ ", g->out);
            emit_c_type(g, lt);
            fputs(" _l = {0}; ", g->out);
            for (size_t i = 0; i < e->as.list.count; i++) {
                fputs("mg_push_", g->out);
                emit_list_suffix(g, lt);
                fputs("(&_l, ", g->out);
                emit_expr(g, e->as.list.items[i]);
                fputs("); ", g->out);
            }
            fputs("_l; })", g->out);
            break;
        }
        case EXPR_INDEX: {
            Type tt = infer_type(g, e->as.index.target);
            if (tt.is_map) {
                fputs("mg_map_", g->out);
                emit_list_suffix(g, tt);
                fputs("_get(&(", g->out);
                emit_expr(g, e->as.index.target);
                fputs("), ", g->out);
                emit_expr(g, e->as.index.index);
                fputc(')', g->out);
            } else if (!tt.is_list && tt.kind == TY_TEXT) {
                fputs("mg_str_at(", g->out);
                emit_expr(g, e->as.index.target);
                fputs(", ", g->out);
                emit_expr(g, e->as.index.index);
                fputc(')', g->out);
            } else {
                fputc('(', g->out);
                emit_expr(g, e->as.index.target);
                fputs(").data[", g->out);
                emit_expr(g, e->as.index.index);
                fputc(']', g->out);
            }
            break;
        }
    }
}

static void emit_indent(Gen *g, int indent) {
    if (!g->out) return;
    for (int i = 0; i < indent; i++) fputs("    ", g->out);
}

static void emit_print(Gen *g, Expr *call, int indent) {
    for (size_t i = 0; i < call->as.call.arg_count; i++) {
        infer_type(g, call->as.call.args[i]);
        if (g->had_error) return;
    }
    if (!g->out) return;
    emit_indent(g, indent);
    fputs("printf(\"", g->out);
    for (size_t i = 0; i < call->as.call.arg_count; i++) {
        if (i > 0) fputc(' ', g->out);
        Type t = infer_type(g, call->as.call.args[i]);
        if (t.is_list) { fputs("[list len=%zu]", g->out); continue; }
        switch (t.kind) {
            case TY_INT:   fputs("%lld", g->out); break;
            case TY_FLOAT: fputs("%g", g->out); break;
            case TY_TEXT:  fputs("%s", g->out); break;
            case TY_BOOL:  fputs("%s", g->out); break;
            case TY_STONE: fputs("<stone>", g->out); break;
            case TY_VOID:  fputs("<void>", g->out); break;
        }
    }
    fputs("\\n\"", g->out);
    for (size_t i = 0; i < call->as.call.arg_count; i++) {
        Type t = infer_type(g, call->as.call.args[i]);
        if (t.is_list) {
            fputs(", (", g->out);
            emit_expr(g, call->as.call.args[i]);
            fputs(").len", g->out);
            continue;
        }
        if (t.kind == TY_STONE || t.kind == TY_VOID) continue;
        fputs(", ", g->out);
        if (t.kind == TY_BOOL) {
            fputc('(', g->out);
            emit_expr(g, call->as.call.args[i]);
            fputs(" ? \"true\" : \"false\")", g->out);
        } else {
            emit_expr(g, call->as.call.args[i]);
        }
    }
    fputs(");\n", g->out);
}

typedef struct {
    Span entry;
    long long port;
    Span static_dir;
    Span title;
    Span css;
    Span head;
} BeeeAppConfig;

typedef struct {
    Span path;
    Span handler;
    Span ctype;
} BeeeRoute;

static bool is_beee_app(const char *src, Stmt *s, BeeeAppConfig *cfg) {
    if (!s || s->kind != STMT_EXPR || !s->as.expr || s->as.expr->kind != EXPR_CALL) return false;
    Expr *c = s->as.expr;
    if (!c->as.call.receiver || c->as.call.receiver->kind != EXPR_IDENT) return false;
    if (!span_eq_str(src, c->as.call.receiver->as.ident, "beee") ||
        !span_eq_str(src, c->as.call.callee, "app")) return false;
    if (cfg) {
        memset(cfg, 0, sizeof(*cfg));
        cfg->port = 8080;
        if (c->as.call.arg_count >= 1 && c->as.call.args[0]->kind == EXPR_IDENT) {
            cfg->entry = c->as.call.args[0]->as.ident;
        }
        for (size_t i = 0; i < c->as.call.arg_count; i++) {
            Span an = c->as.call.arg_names[i];
            Expr *av = c->as.call.args[i];
            if (span_eq_str(src, an, "port") && av->kind == EXPR_INT) cfg->port = av->as.int_val;
            else if (span_eq_str(src, an, "static") && av->kind == EXPR_STRING) cfg->static_dir = av->as.str_val;
            else if (span_eq_str(src, an, "title") && av->kind == EXPR_STRING) cfg->title = av->as.str_val;
            else if (span_eq_str(src, an, "css") && av->kind == EXPR_STRING) cfg->css = av->as.str_val;
            else if (span_eq_str(src, an, "head") && av->kind == EXPR_STRING) cfg->head = av->as.str_val;
        }
    }
    return true;
}

static bool is_beee_route(const char *src, Stmt *s, BeeeRoute *rt) {
    if (!s || s->kind != STMT_EXPR || !s->as.expr || s->as.expr->kind != EXPR_CALL) return false;
    Expr *c = s->as.expr;
    if (!c->as.call.receiver || c->as.call.receiver->kind != EXPR_IDENT) return false;
    if (!span_eq_str(src, c->as.call.receiver->as.ident, "beee") ||
        !span_eq_str(src, c->as.call.callee, "route")) return false;
    if (rt) {
        memset(rt, 0, sizeof(*rt));
        if (c->as.call.arg_count >= 1 && c->as.call.args[0]->kind == EXPR_STRING) rt->path = c->as.call.args[0]->as.str_val;
        if (c->as.call.arg_count >= 2 && c->as.call.args[1]->kind == EXPR_IDENT) rt->handler = c->as.call.args[1]->as.ident;
        for (size_t i = 0; i < c->as.call.arg_count; i++) {
            if (span_eq_str(src, c->as.call.arg_names[i], "ctype") && c->as.call.args[i]->kind == EXPR_STRING) {
                rt->ctype = c->as.call.args[i]->as.str_val;
            }
        }
    }
    return true;
}

static void emit_block(Gen *g, Stmt **stmts, size_t count, int indent);

static void emit_stmt(Gen *g, Stmt *s, int indent) {
    if (!s || g->had_error) return;
    switch (s->kind) {
        case STMT_ASSIGN: {
            Span name = s->as.assign.name;
            Type val_t = infer_type(g, s->as.assign.value);
            if (g->had_error) return;
            if (val_t.kind == TY_VOID) {
                diag_error(g->file, g->src, g->src_len, s->as.assign.value->span,
                           "cannot assign a void value", NULL);
                g->had_error = true;
                return;
            }
            int idx = find_var(g, name);
            if (idx < 0) {
                add_var(g, name, val_t);
                if (g->out) {
                    emit_indent(g, indent);
                    emit_c_type(g, val_t);
                    fprintf(g->out, " %.*s = ", (int)name.len, g->src + name.start);
                    emit_expr(g, s->as.assign.value);
                    fputs(";\n", g->out);
                }
            } else {
                if (!type_eq(g->vars[idx].type, val_t)) {
                    diag_error(g->file, g->src, g->src_len, s->as.assign.value->span,
                               "type mismatch on reassignment", type_label(g, g->vars[idx].type));
                    g->had_error = true;
                    return;
                }
                if (g->out) {
                    emit_indent(g, indent);
                    fprintf(g->out, "%.*s = ", (int)name.len, g->src + name.start);
                    emit_expr(g, s->as.assign.value);
                    fputs(";\n", g->out);
                }
            }
            break;
        }
        case STMT_FIELD_ASSIGN: {
            Expr fake = { .kind = EXPR_FIELD, .span = s->span };
            fake.as.field.object = s->as.field_assign.object;
            fake.as.field.field = s->as.field_assign.field;
            Type ft = infer_type(g, &fake);
            Type vt = infer_type(g, s->as.field_assign.value);
            if (g->had_error) return;
            if (!type_eq(ft, vt)) {
                diag_error(g->file, g->src, g->src_len, s->as.field_assign.value->span,
                           "field assignment type mismatch", type_label(g, ft));
                g->had_error = true;
                return;
            }
            if (g->out) {
                emit_indent(g, indent);
                emit_expr(g, s->as.field_assign.object);
                fprintf(g->out, ".%.*s = ", (int)s->as.field_assign.field.len,
                        g->src + s->as.field_assign.field.start);
                emit_expr(g, s->as.field_assign.value);
                fputs(";\n", g->out);
            }
            break;
        }
        case STMT_INDEX_ASSIGN: {
            Expr fake = { .kind = EXPR_INDEX, .span = s->span };
            fake.as.index.target = s->as.index_assign.target;
            fake.as.index.index = s->as.index_assign.index;
            Type et = infer_type(g, &fake);
            Type vt = infer_type(g, s->as.index_assign.value);
            if (g->had_error) return;
            if (!type_eq(et, vt)) {
                diag_error(g->file, g->src, g->src_len, s->as.index_assign.value->span,
                           "element type mismatch", type_label(g, et));
                g->had_error = true;
                return;
            }
            Type tt = infer_type(g, s->as.index_assign.target);
            if (g->out) {
                emit_indent(g, indent);
                if (tt.is_map) {
                    fputs("mg_map_", g->out);
                    emit_list_suffix(g, tt);
                    fputs("_set(&(", g->out);
                    emit_expr(g, s->as.index_assign.target);
                    fputs("), ", g->out);
                    emit_expr(g, s->as.index_assign.index);
                    fputs(", ", g->out);
                    emit_expr(g, s->as.index_assign.value);
                    fputs(");\n", g->out);
                } else {
                    fputc('(', g->out);
                    emit_expr(g, s->as.index_assign.target);
                    fputs(").data[", g->out);
                    emit_expr(g, s->as.index_assign.index);
                    fputs("] = ", g->out);
                    emit_expr(g, s->as.index_assign.value);
                    fputs(";\n", g->out);
                }
            }
            break;
        }
        case STMT_EXPR: {
            Expr *e = s->as.expr;
            if (e->kind == EXPR_CALL && !e->as.call.receiver &&
                (span_eq_str(g->src, e->as.call.callee, "print") || span_eq_str(g->src, e->as.call.callee, "bleat"))) {
                emit_print(g, e, indent);
            } else {
                infer_type(g, e);
                if (g->had_error) return;
                if (g->out) {
                    emit_indent(g, indent);
                    emit_expr(g, e);
                    fputs(";\n", g->out);
                }
            }
            break;
        }
        case STMT_IF: {
            Type ct = infer_type(g, s->as.if_stmt.cond);
            if (g->had_error) return;
            if (ct.kind != TY_BOOL || ct.is_list) {
                diag_error(g->file, g->src, g->src_len, s->as.if_stmt.cond->span,
                           "'if' condition must be bool", NULL);
                g->had_error = true;
                return;
            }
            if (g->out) {
                emit_indent(g, indent);
                fputs("if (", g->out);
                emit_expr(g, s->as.if_stmt.cond);
                fputs(") {\n", g->out);
            }
            emit_block(g, s->as.if_stmt.then_stmts, s->as.if_stmt.then_count, indent + 1);
            if (s->as.if_stmt.else_count > 0 && !g->had_error) {
                if (g->out) {
                    emit_indent(g, indent);
                    fputs("} else {\n", g->out);
                }
                emit_block(g, s->as.if_stmt.else_stmts, s->as.if_stmt.else_count, indent + 1);
            }
            if (g->out && !g->had_error) {
                emit_indent(g, indent);
                fputs("}\n", g->out);
            }
            break;
        }
        case STMT_WHILE: {
            Type ct = infer_type(g, s->as.while_stmt.cond);
            if (g->had_error) return;
            if (ct.kind != TY_BOOL || ct.is_list) {
                diag_error(g->file, g->src, g->src_len, s->as.while_stmt.cond->span,
                           "'while' condition must be bool", NULL);
                g->had_error = true;
                return;
            }
            if (g->out) {
                emit_indent(g, indent);
                fputs("while (", g->out);
                emit_expr(g, s->as.while_stmt.cond);
                fputs(") {\n", g->out);
            }
            g->loop_depth++;
            emit_block(g, s->as.while_stmt.body, s->as.while_stmt.body_count, indent + 1);
            g->loop_depth--;
            if (g->out && !g->had_error) {
                emit_indent(g, indent);
                fputs("}\n", g->out);
            }
            break;
        }
        case STMT_FOR: {
            if (s->as.for_stmt.end) {
                Type st = infer_type(g, s->as.for_stmt.start);
                Type et = infer_type(g, s->as.for_stmt.end);
                if (g->had_error) return;
                if (st.kind != TY_INT || et.kind != TY_INT || st.is_list || et.is_list) {
                    diag_error(g->file, g->src, g->src_len, s->span,
                               "'for' range bounds must be int", "for i in 0..10 { ... }");
                    g->had_error = true;
                    return;
                }
                push_scope(g);
                add_var(g, s->as.for_stmt.var, ty_prim(TY_INT, false));
                if (g->out) {
                    Span v = s->as.for_stmt.var;
                    emit_indent(g, indent);
                    fprintf(g->out, "for (long long %.*s = ", (int)v.len, g->src + v.start);
                    emit_expr(g, s->as.for_stmt.start);
                    fprintf(g->out, "; %.*s < ", (int)v.len, g->src + v.start);
                    emit_expr(g, s->as.for_stmt.end);
                    fprintf(g->out, "; %.*s++) {\n", (int)v.len, g->src + v.start);
                }
                g->loop_depth++;
                for (size_t i = 0; i < s->as.for_stmt.body_count && !g->had_error; i++) {
                    emit_stmt(g, s->as.for_stmt.body[i], indent + 1);
                }
                g->loop_depth--;
                pop_scope(g);
                if (g->out && !g->had_error) {
                    emit_indent(g, indent);
                    fputs("}\n", g->out);
                }
            } else {
                Type lt = infer_type(g, s->as.for_stmt.start);
                if (g->had_error) return;
                if (!lt.is_list) {
                    diag_error(g->file, g->src, g->src_len, s->as.for_stmt.start->span,
                               "'for x in xs' requires a list", NULL);
                    g->had_error = true;
                    return;
                }
                Type elem = lt;
                elem.is_list = false;
                push_scope(g);
                add_var(g, s->as.for_stmt.var, elem);
                int id = g->tmp_counter++;
                if (g->out) {
                    Span v = s->as.for_stmt.var;
                    emit_indent(g, indent);
                    emit_c_type(g, lt);
                    fprintf(g->out, " _arr%d = ", id);
                    emit_expr(g, s->as.for_stmt.start);
                    fputs(";\n", g->out);
                    emit_indent(g, indent);
                    fprintf(g->out, "for (size_t _i%d = 0; _i%d < _arr%d.len; _i%d++) {\n", id, id, id, id);
                    emit_indent(g, indent + 1);
                    emit_c_type(g, elem);
                    fprintf(g->out, " %.*s = _arr%d.data[_i%d];\n", (int)v.len, g->src + v.start, id, id);
                }
                g->loop_depth++;
                for (size_t i = 0; i < s->as.for_stmt.body_count && !g->had_error; i++) {
                    emit_stmt(g, s->as.for_stmt.body[i], indent + 1);
                }
                g->loop_depth--;
                pop_scope(g);
                if (g->out && !g->had_error) {
                    emit_indent(g, indent);
                    fputs("}\n", g->out);
                }
            }
            break;
        }
        case STMT_BREAK:
            if (g->loop_depth <= 0) {
                diag_error(g->file, g->src, g->src_len, s->span,
                           "'break' can only be used inside a loop", NULL);
                g->had_error = true;
                return;
            }
            if (g->out) { emit_indent(g, indent); fputs("break;\n", g->out); }
            break;
        case STMT_CONTINUE:
            if (g->loop_depth <= 0) {
                diag_error(g->file, g->src, g->src_len, s->span,
                           "'continue' can only be used inside a loop", NULL);
                g->had_error = true;
                return;
            }
            if (g->out) { emit_indent(g, indent); fputs("continue;\n", g->out); }
            break;
        case STMT_RETURN: {
            if (!g->in_fn) {
                diag_error(g->file, g->src, g->src_len, s->span,
                           "'return' can only be used inside a function", NULL);
                g->had_error = true;
                return;
            }
            if (s->as.ret.value) {
                Type vt = infer_type(g, s->as.ret.value);
                if (g->had_error) return;
                if (!type_eq(g->cur_fn_ret, vt)) {
                    diag_error(g->file, g->src, g->src_len, s->as.ret.value->span,
                               "return type mismatch", type_label(g, g->cur_fn_ret));
                    g->had_error = true;
                    return;
                }
                if (g->out) {
                    emit_indent(g, indent);
                    fputs("return ", g->out);
                    emit_expr(g, s->as.ret.value);
                    fputs(";\n", g->out);
                }
            } else {
                if (g->cur_fn_ret.kind != TY_VOID) {
                    diag_error(g->file, g->src, g->src_len, s->span,
                               "non-void function must return a value", type_label(g, g->cur_fn_ret));
                    g->had_error = true;
                    return;
                }
                if (g->out) {
                    emit_indent(g, indent);
                    fputs("return;\n", g->out);
                }
            }
            break;
        }
    }
}

static void emit_block(Gen *g, Stmt **stmts, size_t count, int indent) {
    push_scope(g);
    for (size_t i = 0; i < count && !g->had_error; i++) {
        emit_stmt(g, stmts[i], indent);
    }
    pop_scope(g);
}

static void emit_fn_sig(Gen *g, FnDecl *fn) {
    if (!g->out) return;
    Type ret = resolve_type_ref(g, fn->return_type, fn->return_is_list);
    emit_c_type(g, ret);
    fprintf(g->out, " %.*s(", (int)fn->name.len, g->src + fn->name.start);
    if (fn->param_count == 0) {
        fputs("void", g->out);
    } else {
        for (size_t i = 0; i < fn->param_count; i++) {
            if (i > 0) fputs(", ", g->out);
            Type pt = resolve_type_ref(g, fn->params[i].type_name, fn->params[i].is_list);
            emit_c_type(g, pt);
            fprintf(g->out, " %.*s", (int)fn->params[i].name.len, g->src + fn->params[i].name.start);
        }
    }
    fputc(')', g->out);
}

static void emit_c_escaped_file(FILE *js_file, FILE *out) {
    rewind(js_file);
    int ch;
    while ((ch = fgetc(js_file)) != EOF) {
        if (ch == '\\') fputs("\\\\", out);
        else if (ch == '"') fputs("\\\"", out);
        else if (ch == '\n') fputs("\\n", out);
        else if (ch == '\r') {}
        else fputc(ch, out);
    }
}

static void emit_c_str_raw(const char *s, size_t len, FILE *out) {
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\\') fputs("\\\\", out);
        else if (c == '"') fputs("\\\"", out);
        else if (c == '\n') fputs("\\n", out);
        else if (c == '\r') {}
        else fputc(c, out);
    }
}

static void emit_span_unquoted_c(const char *src, Span sp, FILE *out) {
    if (sp.len < 2) return;
    bool triple = sp.len >= 6 && memcmp(src + sp.start, "\"\"\"", 3) == 0;
    const char *raw = src + sp.start + (triple ? 3 : 1);
    size_t len = triple ? (sp.len - 6) : (sp.len - 2);
    emit_c_str_raw(raw, len, out);
}

static void emit_json_val(Gen *g, Type t, const char *expr, int depth) {
    if (t.is_list) {
        Type elem = t;
        elem.is_list = false;
        fprintf(g->out, "        mg_sb_add(&_sb, \"[\");\n");
        fprintf(g->out, "        for (size_t _ji%d = 0; _ji%d < (%s).len; _ji%d++) {\n", depth, depth, expr, depth);
        fprintf(g->out, "            if (_ji%d > 0) mg_sb_add(&_sb, \",\");\n", depth);
        char sub[128];
        snprintf(sub, sizeof(sub), "(%s).data[_ji%d]", expr, depth);
        emit_json_val(g, elem, sub, depth + 1);
        fprintf(g->out, "        }\n        mg_sb_add(&_sb, \"]\");\n");
        return;
    }
    if (t.kind == TY_INT) {
        fprintf(g->out, "        { char _nb[64]; snprintf(_nb, sizeof(_nb), \"%%lld\", (long long)(%s)); mg_sb_add(&_sb, _nb); }\n", expr);
    } else if (t.kind == TY_FLOAT) {
        fprintf(g->out, "        { char _nb[64]; snprintf(_nb, sizeof(_nb), \"%%g\", (double)(%s)); mg_sb_add(&_sb, _nb); }\n", expr);
    } else if (t.kind == TY_BOOL) {
        fprintf(g->out, "        mg_sb_add(&_sb, (%s) ? \"true\" : \"false\");\n", expr);
    } else if (t.kind == TY_TEXT) {
        fprintf(g->out, "        mg_sb_json_str(&_sb, (%s));\n", expr);
    } else if (t.kind == TY_STONE) {
        StoneDecl *st = &g->prog->stones[t.stone_idx];
        fprintf(g->out, "        mg_sb_add(&_sb, \"{\");\n");
        for (size_t i = 0; i < st->field_count; i++) {
            if (i > 0) fprintf(g->out, "        mg_sb_add(&_sb, \",\");\n");
            Type ft = resolve_type_ref(g, st->fields[i].type_name, st->fields[i].is_list);
            Span fn = st->fields[i].name;
            fprintf(g->out, "        mg_sb_add(&_sb, \"\\\"%.*s\\\":\");\n", (int)fn.len, g->src + fn.start);
            char fexpr[160];
            snprintf(fexpr, sizeof(fexpr), "%s.%.*s", expr, (int)fn.len, g->src + fn.start);
            emit_json_val(g, ft, fexpr, depth + 1);
        }
        fprintf(g->out, "        mg_sb_add(&_sb, \"}\");\n");
    } else {
        fputs("        mg_sb_add(&_sb, \"null\");\n", g->out);
    }
}

static void emit_json_return(Gen *g, Type ret) {
    if (ret.kind == TY_VOID) {
        fputs("            mg_send(cfd, \"application/json\", \"null\");\n", g->out);
        return;
    }
    fputs("            MgStrBuf _sb = {0};\n", g->out);
    emit_json_val(g, ret, "_res", 0);
    fputs("            mg_send(cfd, \"application/json\", _sb.data ? _sb.data : \"null\");\n", g->out);
}

bool gen_c(const char *file, const char *src, size_t src_len,
           const Program *prog, FILE *out) {
    bool has_http = false;
    bool has_cave = false;
    bool has_crypto = false;
    bool has_json = false;
    for (size_t i = 0; i < prog->herd_count; i++) {
        if (herd_matches(src, prog->herds[i], "http")) has_http = true;
        if (herd_matches(src, prog->herds[i], "cave")) has_cave = true;
        if (herd_matches(src, prog->herds[i], "crypto")) has_crypto = true;
        if (herd_matches(src, prog->herds[i], "json")) has_json = true;
    }

    bool has_app = false;
    BeeeAppConfig app_cfg = { .port = 8080 };
    BeeeRoute routes[64];
    size_t route_count = 0;
    for (size_t i = 0; i < prog->stmt_count; i++) {
        if (is_beee_app(src, prog->stmts[i], &app_cfg)) has_app = true;
        else if (route_count < 64 && is_beee_route(src, prog->stmts[i], &routes[route_count])) route_count++;
    }

    Gen g = {
        .file = file, .src = src, .src_len = src_len,
        .prog = prog, .out = out,
        .has_http_herd = has_http, .has_cave_herd = has_cave,
        .has_crypto_herd = has_crypto, .has_json_herd = has_json,
        .had_error = false
    };

    emit_runtime(out, has_http, has_cave, has_crypto, has_json, has_app);

    // 1. Emit & validate stones + stone list types
    for (size_t i = 0; i < prog->stone_count && !g.had_error; i++) {
        StoneDecl *st = &prog->stones[i];
        if (out) fputs("typedef struct {\n", out);
        for (size_t j = 0; j < st->field_count && !g.had_error; j++) {
            Type ft = resolve_type_ref(&g, st->fields[j].type_name, st->fields[j].is_list);
            if (g.had_error) return false;
            if (out) {
                fputs("    ", out);
                emit_c_type(&g, ft);
                fprintf(out, " %.*s;\n", (int)st->fields[j].name.len, src + st->fields[j].name.start);
            }
        }
        if (out) {
            fprintf(out, "} %.*s;\n", (int)st->name.len, src + st->name.start);
            char sname[128];
            snprintf(sname, sizeof(sname), "%.*s", (int)st->name.len, src + st->name.start);
            emit_list_decl(out, sname, sname);
            fputc('\n', out);
        }
    }

    // 2. Forward-declare C functions (shared + peak; valley runs in browser JS)
    for (size_t i = 0; i < prog->fn_count && !g.had_error; i++) {
        FnDecl *fn = &prog->fns[i];
        resolve_type_ref(&g, fn->return_type, fn->return_is_list);
        for (size_t j = 0; j < fn->param_count && !g.had_error; j++) {
            resolve_type_ref(&g, fn->params[j].type_name, fn->params[j].is_list);
        }
        if (g.had_error) return false;
        if (out && fn->kind != FN_VALLEY) {
            emit_fn_sig(&g, fn);
            fputs(";\n", out);
        }
    }
    if (out && prog->fn_count > 0) fputc('\n', out);

    // 3. Validate all functions & emit C bodies for shared + peak
    for (size_t i = 0; i < prog->fn_count && !g.had_error; i++) {
        FnDecl *fn = &prog->fns[i];
        FILE *saved_out = g.out;
        if (fn->kind == FN_VALLEY) g.out = NULL;
        g.in_fn = true;
        g.cur_fn_kind = fn->kind;
        g.cur_fn_ret = resolve_type_ref(&g, fn->return_type, fn->return_is_list);
        if (g.out) {
            emit_fn_sig(&g, fn);
            fputs(" {\n", g.out);
        }
        push_scope(&g);
        for (size_t j = 0; j < fn->param_count; j++) {
            add_var(&g, fn->params[j].name,
                    resolve_type_ref(&g, fn->params[j].type_name, fn->params[j].is_list));
        }
        for (size_t j = 0; j < fn->body_count && !g.had_error; j++) {
            emit_stmt(&g, fn->body[j], 1);
        }
        pop_scope(&g);
        g.in_fn = false;
        if (g.out) fputs("}\n\n", g.out);
        g.out = saved_out;
    }
    if (g.had_error) return false;

    // Validate custom beee.route handlers
    for (size_t i = 0; i < route_count; i++) {
        int fidx = find_fn(&g, routes[i].handler);
        if (fidx < 0 || prog->fns[fidx].param_count != 0) {
            diag_error(file, src, src_len, routes[i].handler,
                       "beee.route() handler must be a 0-arg peak or fn", NULL);
            return false;
        }
        Type rt = resolve_type_ref(&g, prog->fns[fidx].return_type, prog->fns[fidx].return_is_list);
        if (rt.kind != TY_TEXT || rt.is_list) {
            diag_error(file, src, src_len, routes[i].handler,
                       "beee.route() handler must return text", NULL);
            return false;
        }
    }

    // 4. Emit embedded HTML+JS + threaded HTTP server if beee.app(...) is used
    if (has_app && out) {
        FILE *js_tmp = tmpfile();
        if (!js_tmp) return false;
        gen_js(src, prog, app_cfg.entry, js_tmp);
        fputs("static const char *MG_INDEX_HTML =\n"
              "\"<!DOCTYPE html><html><head><meta charset=\\\"utf-8\\\"><meta name=\\\"viewport\\\" content=\\\"width=device-width,initial-scale=1\\\">"
              "<title>", out);
        if (app_cfg.title.len >= 2) emit_span_unquoted_c(src, app_cfg.title, out);
        else fputs("Mountain Goat App", out);
        fputs("</title>", out);
        if (app_cfg.css.len >= 2) {
            fputs("<link rel=\\\"stylesheet\\\" href=\\\"", out);
            emit_span_unquoted_c(src, app_cfg.css, out);
            fputs("\\\">", out);
        } else {
            fputs("<style>body{font-family:system-ui,sans-serif;max-width:680px;margin:48px auto;padding:0 20px;background:#0b0c0d;color:#f4f5f6}</style>", out);
        }
        if (app_cfg.head.len >= 2) emit_span_unquoted_c(src, app_cfg.head, out);
        fputs("</head><body><div id=\\\"mg-app\\\"></div><script>\"\n\"", out);
        emit_c_escaped_file(js_tmp, out);
        fputs("</script></body></html>\";\n\n", out);
        fclose(js_tmp);

        fputs("static const char *MG_STATIC_DIR = \"", out);
        if (app_cfg.static_dir.len >= 2) emit_span_unquoted_c(src, app_cfg.static_dir, out);
        fputs("\";\n\n", out);

        fputs("static void mg_handle_client(int cfd) {\n"
              "    mg_use_arena = true;\n"
              "    size_t hdr_end = 0, total = 0;\n"
              "    char *req = mg_read_http_req(cfd, &hdr_end, &total);\n"
              "    if (!req) { mg_close_sock(cfd); mg_arena_reset(); return; }\n"
              "    const char *body = req + hdr_end;\n"
              "    const char *sp1 = strchr(req, ' ');\n"
              "    const char *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;\n"
              "    char method[16] = {0}; char full_url[2048] = {0};\n"
              "    if (sp1 && sp2) {\n"
              "        size_t ml = (size_t)(sp1 - req); if (ml > 15) ml = 15;\n"
              "        memcpy(method, req, ml);\n"
              "        size_t ul = (size_t)(sp2 - (sp1 + 1)); if (ul > 2047) ul = 2047;\n"
              "        memcpy(full_url, sp1 + 1, ul);\n"
              "    }\n"
              "    char *qmark = strchr(full_url, '?');\n"
              "    if (qmark) { *qmark = '\\0'; mg_req_query_val = qmark + 1; } else { mg_req_query_val = \"\"; }\n"
              "    mg_req_path_val = full_url[0] ? full_url : \"/\";\n"
              "    const char *hstart = strstr(req, \"\\r\\n\");\n"
              "    mg_req_hdrs_val = hstart ? hstart + 2 : \"\";\n\n"
              "    bool is_get = (strcmp(method, \"GET\") == 0 || strcmp(method, \"HEAD\") == 0);\n"
              "    if (false) {\n", out);

        for (size_t i = 0; i < prog->fn_count; i++) {
            FnDecl *fn = &prog->fns[i];
            if (fn->kind != FN_PEAK) continue;
            fprintf(out, "    } else if (strcmp(method, \"POST\") == 0 && strcmp(mg_req_path_val, \"/_mg/%.*s\") == 0) {\n",
                    (int)fn->name.len, src + fn->name.start);
            Type ret = resolve_type_ref(&g, fn->return_type, fn->return_is_list);
            fputs("        ", out);
            if (ret.kind != TY_VOID) {
                emit_c_type(&g, ret);
                fputs(" _res = ", out);
            }
            fprintf(out, "%.*s(", (int)fn->name.len, src + fn->name.start);
            for (size_t j = 0; j < fn->param_count; j++) {
                if (j > 0) fputs(", ", out);
                Type pt = resolve_type_ref(&g, fn->params[j].type_name, fn->params[j].is_list);
                Span pn = fn->params[j].name;
                if (pt.kind == TY_INT) fprintf(out, "mg_json_int(body, \"%.*s\")", (int)pn.len, src + pn.start);
                else if (pt.kind == TY_FLOAT) fprintf(out, "mg_json_float(body, \"%.*s\")", (int)pn.len, src + pn.start);
                else if (pt.kind == TY_BOOL) fprintf(out, "mg_json_bool(body, \"%.*s\")", (int)pn.len, src + pn.start);
                else fprintf(out, "mg_json_str(body, \"%.*s\")", (int)pn.len, src + pn.start);
            }
            fputs(");\n", out);
            emit_json_return(&g, ret);
        }

        for (size_t i = 0; i < route_count; i++) {
            fputs("    } else if (is_get && strcmp(mg_req_path_val, \"", out);
            emit_span_unquoted_c(src, routes[i].path, out);
            fputs("\") == 0) {\n", out);
            fprintf(out, "        const char *_rb = %.*s();\n", (int)routes[i].handler.len, src + routes[i].handler.start);
            fputs("        mg_send(cfd, \"", out);
            if (routes[i].ctype.len >= 2) emit_span_unquoted_c(src, routes[i].ctype, out);
            else fputs("text/plain; charset=utf-8", out);
            fputs("\", _rb ? _rb : \"\");\n", out);
        }

        fputs("    } else if (is_get && strcmp(mg_req_path_val, \"/\") != 0 && mg_serve_static(cfd, MG_STATIC_DIR, mg_req_path_val)) {\n"
              "    } else if (is_get && strchr(mg_req_path_val, '.') == NULL && !strstr(mg_req_path_val, \"..\")) {\n"
              "        mg_send(cfd, \"text/html; charset=utf-8\", MG_INDEX_HTML);\n"
              "    } else {\n"
              "        mg_send_status(cfd, 404, \"Not Found\", \"text/plain\", \"not found\", 9);\n"
              "    }\n"
              "    mg_close_sock(cfd);\n"
              "    mg_arena_reset();\n"
              "}\n\n", out);

        fputs("#ifdef _WIN32\n"
              "static DWORD WINAPI mg_client_thread(LPVOID arg) { mg_handle_client((int)(intptr_t)arg); return 0; }\n"
              "#else\n"
              "static void *mg_client_thread(void *arg) { mg_handle_client((int)(intptr_t)arg); return NULL; }\n"
              "#endif\n\n"
              "static void mg_serve(int port) {\n"
              "#ifdef _WIN32\n"
              "    WSADATA _wsa; WSAStartup(MAKEWORD(2, 2), &_wsa);\n"
              "#else\n"
              "    signal(SIGPIPE, SIG_IGN);\n"
              "#endif\n"
              "    int sfd = (int)socket(AF_INET, SOCK_STREAM, 0);\n"
              "    int opt = 1; setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));\n"
              "    struct sockaddr_in addr = {0}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = INADDR_ANY; addr.sin_port = htons((uint16_t)port);\n"
              "    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { perror(\"bind\"); exit(1); }\n"
              "    listen(sfd, 64);\n"
              "    printf(\"mg listening on http://127.0.0.1:%d\\n\", port); fflush(stdout);\n"
              "    for (;;) {\n"
              "        int cfd = (int)accept(sfd, NULL, NULL); if (cfd < 0) continue;\n"
              "#ifdef _WIN32\n"
              "        HANDLE th = CreateThread(NULL, 0, mg_client_thread, (LPVOID)(intptr_t)cfd, 0, NULL);\n"
              "        if (th) CloseHandle(th); else mg_close_sock(cfd);\n"
              "#else\n"
              "        pthread_t th;\n"
              "        if (pthread_create(&th, NULL, mg_client_thread, (void *)(intptr_t)cfd) == 0) pthread_detach(th);\n"
              "        else mg_close_sock(cfd);\n"
              "#endif\n"
              "    }\n"
              "}\n\n", out);
    }

    // 5. Emit main()
    if (out) {
        fputs("int main(void) {\n"
              "#ifdef _WIN32\n"
              "    SetConsoleOutputCP(65001); SetConsoleCP(65001);\n"
              "#endif\n", out);
    }
    for (size_t i = 0; i < prog->stmt_count && !g.had_error; i++) {
        if (is_beee_app(src, prog->stmts[i], NULL)) {
            if (out) fprintf(out, "    mg_serve(%lld);\n", app_cfg.port);
        } else if (is_beee_route(src, prog->stmts[i], NULL)) {
            // registered above in mg_handle_client
        } else {
            emit_stmt(&g, prog->stmts[i], 1);
        }
    }
    if (out) fputs("    return 0;\n}\n", out);
    return !g.had_error;
}

void print_outline(const char *src, const Program *prog, FILE *out) {
    fprintf(out, "beee %.*s\n", (int)prog->name.len, src + prog->name.start);
    for (size_t i = 0; i < prog->herd_count; i++) {
        fprintf(out, "herd %.*s\n", (int)prog->herds[i].len, src + prog->herds[i].start);
    }
    for (size_t i = 0; i < prog->stone_count; i++) {
        StoneDecl *st = &prog->stones[i];
        fprintf(out, "stone %.*s { ", (int)st->name.len, src + st->name.start);
        for (size_t j = 0; j < st->field_count; j++) {
            if (j > 0) fputs(", ", out);
            fprintf(out, "%.*s: %s%.*s%s",
                    (int)st->fields[j].name.len, src + st->fields[j].name.start,
                    st->fields[j].is_list ? "[" : "",
                    (int)st->fields[j].type_name.len, src + st->fields[j].type_name.start,
                    st->fields[j].is_list ? "]" : "");
        }
        fputs(" }\n", out);
    }
    for (size_t i = 0; i < prog->fn_count; i++) {
        FnDecl *fn = &prog->fns[i];
        const char *kw = fn->kind == FN_PEAK ? "peak" : (fn->kind == FN_VALLEY ? "valley" : "fn");
        fprintf(out, "%s %.*s(", kw, (int)fn->name.len, src + fn->name.start);
        for (size_t j = 0; j < fn->param_count; j++) {
            if (j > 0) fputs(", ", out);
            fprintf(out, "%.*s: %s%.*s%s",
                    (int)fn->params[j].name.len, src + fn->params[j].name.start,
                    fn->params[j].is_list ? "[" : "",
                    (int)fn->params[j].type_name.len, src + fn->params[j].type_name.start,
                    fn->params[j].is_list ? "]" : "");
        }
        fputc(')', out);
        if (fn->return_type.len > 0) {
            fprintf(out, " -> %s%.*s%s",
                    fn->return_is_list ? "[" : "",
                    (int)fn->return_type.len, src + fn->return_type.start,
                    fn->return_is_list ? "]" : "");
        }
        fputc('\n', out);
    }
}

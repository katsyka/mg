#include "gen_c.h"
#include "gen_js.h"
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
    bool had_error;
    int loop_depth;
    int tmp_counter;
} Gen;

static Type ty_prim(TypeKind k, bool is_list) {
    Type t = { .kind = k, .stone_idx = -1, .is_list = is_list };
    return t;
}

static bool type_eq(Type a, Type b) {
    return a.kind == b.kind && a.is_list == b.is_list &&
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
                if (e->as.call.arg_count != 1) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.get() takes 1 url argument", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type ut = infer_type(g, e->as.call.args[0]);
                if (!g->had_error && ut.kind != TY_TEXT) {
                    diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span, "url must be text", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
            if (span_eq_str(g->src, callee, "post")) {
                if (e->as.call.arg_count != 2) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.post() takes (url, body)", NULL);
                    g->had_error = true;
                    return ty_prim(TY_TEXT, false);
                }
                Type ut = infer_type(g, e->as.call.args[0]);
                Type bt = infer_type(g, e->as.call.args[1]);
                if (!g->had_error && (ut.kind != TY_TEXT || bt.kind != TY_TEXT)) {
                    diag_error(g->file, g->src, g->src_len, e->span, "http.post() expects (text, text)", NULL);
                    g->had_error = true;
                }
                return ty_prim(TY_TEXT, false);
            }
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
            span_eq_str(g->src, callee, "app")) {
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
    if (span_eq_str(g->src, callee, "len")) {
        if (e->as.call.arg_count != 1) {
            diag_error(g->file, g->src, g->src_len, e->span, "len() takes 1 argument", "len(x)");
            g->had_error = true;
            return ty_prim(TY_INT, false);
        }
        Type t = infer_type(g, e->as.call.args[0]);
        if (!g->had_error && t.kind != TY_TEXT && !t.is_list) {
            diag_error(g->file, g->src, g->src_len, e->as.call.args[0]->span,
                       "len() expects text or a list", NULL);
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
            if (it.kind != TY_INT || it.is_list) {
                diag_error(g->file, g->src, g->src_len, e->as.index.index->span, "index must be int", NULL);
                g->had_error = true;
                return ty_prim(TY_INT, false);
            }
            if (!lt.is_list && lt.kind == TY_TEXT) {
                return ty_prim(TY_TEXT, false);
            }
            if (!lt.is_list) {
                diag_error(g->file, g->src, g->src_len, e->span, "indexing requires a list or text", NULL);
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
    const char *raw = g->src + s.start + 1;
    size_t len = s.len >= 2 ? s.len - 2 : 0;
    fputc('"', g->out);
    for (size_t i = 0; i < len; i++) {
        char c = raw[i];
        if (c == '"' && (i == 0 || raw[i - 1] != '\\')) fputs("\\\"", g->out);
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
                    fputc(')', g->out);
                    break;
                }
                if (span_eq_str(g->src, callee, "post")) {
                    fputs("mg_http_post(", g->out);
                    emit_expr(g, e->as.call.args[0]);
                    fputs(", ", g->out);
                    emit_expr(g, e->as.call.args[1]);
                    fputc(')', g->out);
                    break;
                }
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
                if (t.is_list) {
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
            if (!tt.is_list && tt.kind == TY_TEXT) {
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

static bool is_beee_app(const char *src, Stmt *s, Span *out_entry, long long *out_port) {
    if (!s || s->kind != STMT_EXPR || !s->as.expr || s->as.expr->kind != EXPR_CALL) return false;
    Expr *c = s->as.expr;
    if (!c->as.call.receiver || c->as.call.receiver->kind != EXPR_IDENT) return false;
    if (!span_eq_str(src, c->as.call.receiver->as.ident, "beee") ||
        !span_eq_str(src, c->as.call.callee, "app")) return false;
    if (out_entry && c->as.call.arg_count >= 1 && c->as.call.args[0]->kind == EXPR_IDENT) {
        *out_entry = c->as.call.args[0]->as.ident;
    }
    if (out_port) {
        *out_port = 8080;
        for (size_t i = 0; i < c->as.call.arg_count; i++) {
            if (span_eq_str(src, c->as.call.arg_names[i], "port") &&
                c->as.call.args[i]->kind == EXPR_INT) {
                *out_port = c->as.call.args[i]->as.int_val;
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
                           "list element type mismatch", type_label(g, et));
                g->had_error = true;
                return;
            }
            if (g->out) {
                emit_indent(g, indent);
                fputc('(', g->out);
                emit_expr(g, s->as.index_assign.target);
                fputs(").data[", g->out);
                emit_expr(g, s->as.index_assign.index);
                fputs("] = ", g->out);
                emit_expr(g, s->as.index_assign.value);
                fputs(";\n", g->out);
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

static void emit_list_decl(FILE *out, const char *suffix, const char *ctype) {
    fprintf(out,
        "typedef struct { %s *data; size_t len; size_t cap; } MgList_%s;\n"
        "static void mg_push_%s(MgList_%s *l, %s v) {\n"
        "    if (l->len == l->cap) { l->cap = l->cap ? l->cap * 2 : 8; l->data = realloc(l->data, l->cap * sizeof(%s)); }\n"
        "    l->data[l->len++] = v;\n"
        "}\n",
        ctype, suffix, suffix, suffix, ctype, ctype);
}

static void emit_runtime(FILE *out, bool with_http, bool with_cave, bool with_server) {
    if (!out) return;
    fputs("#define _POSIX_C_SOURCE 200809L\n"
          "#include <stdio.h>\n"
          "#include <stdlib.h>\n"
          "#include <stdbool.h>\n"
          "#include <string.h>\n", out);
    if (with_http || with_cave) {
        fputs("#ifndef _WIN32\n"
              "#include <unistd.h>\n"
              "#include <sys/wait.h>\n"
              "#endif\n", out);
    }
    if (with_server) {
        fputs("#ifdef _WIN32\n"
              "#include <winsock2.h>\n"
              "#include <ws2tcpip.h>\n"
              "#include <stdint.h>\n"
              "#define mg_close_sock closesocket\n"
              "#else\n"
              "#include <unistd.h>\n"
              "#include <sys/socket.h>\n"
              "#include <netinet/in.h>\n"
              "#define mg_close_sock close\n"
              "#endif\n", out);
    }
    fputs("\nstatic bool mg_str_eq(const char *a, const char *b) { return strcmp(a, b) == 0; }\n"
          "static const char *mg_str_cat(const char *a, const char *b) {\n"
          "    size_t la = strlen(a), lb = strlen(b);\n"
          "    char *r = malloc(la + lb + 1);\n"
          "    memcpy(r, a, la); memcpy(r + la, b, lb + 1);\n"
          "    return r;\n"
          "}\n"
          "static const char *mg_int_str(long long v) { char *r = malloc(32); snprintf(r, 32, \"%lld\", v); return r; }\n"
          "static const char *mg_float_str(double v) { char *r = malloc(32); snprintf(r, 32, \"%g\", v); return r; }\n"
          "static const char *mg_bool_str(bool v) { return v ? \"true\" : \"false\"; }\n"
          "static const char *mg_input(const char *prompt) {\n"
          "    if (prompt) { fputs(prompt, stdout); fflush(stdout); }\n"
          "    char buf[4096];\n"
          "    if (!fgets(buf, sizeof(buf), stdin)) return \"\";\n"
          "    size_t n = strlen(buf);\n"
          "    while (n > 0 && (buf[n - 1] == '\\n' || buf[n - 1] == '\\r')) buf[--n] = '\\0';\n"
          "    char *r = malloc(n + 1); memcpy(r, buf, n + 1); return r;\n"
          "}\n\n", out);

    emit_list_decl(out, "int", "long long");
    emit_list_decl(out, "float", "double");
    emit_list_decl(out, "text", "const char *");
    emit_list_decl(out, "bool", "bool");
    fputs("static const char *mg_str_at(const char *s, long long i) {\n"
          "    size_t n = strlen(s);\n"
          "    if (i < 0 || (size_t)i >= n) return \"\";\n"
          "    char *r = malloc(2); r[0] = s[i]; r[1] = '\\0'; return r;\n"
          "}\n"
          "static const char *mg_read_file(const char *path) {\n"
          "    FILE *f = fopen(path, \"rb\"); if (!f) return \"\";\n"
          "    fseek(f, 0, SEEK_END); long sz = ftell(f); if (sz < 0) { fclose(f); return \"\"; }\n"
          "    rewind(f); char *b = malloc((size_t)sz + 1); size_t n = fread(b, 1, (size_t)sz, f);\n"
          "    b[n] = '\\0'; fclose(f); return b;\n"
          "}\n"
          "static MgList_text mg_split(const char *s, const char *sep) {\n"
          "    MgList_text out = {0}; size_t sl = strlen(sep);\n"
          "    if (sl == 0) { mg_push_text(&out, s); return out; }\n"
          "    const char *p = s;\n"
          "    for (;;) {\n"
          "        const char *hit = strstr(p, sep);\n"
          "        size_t len = hit ? (size_t)(hit - p) : strlen(p);\n"
          "        char *part = malloc(len + 1); memcpy(part, p, len); part[len] = '\\0';\n"
          "        mg_push_text(&out, part);\n"
          "        if (!hit) break;\n"
          "        p = hit + sl;\n"
          "    }\n"
          "    return out;\n"
          "}\n"
          "static const char *mg_replace(const char *s, const char *old_s, const char *new_s, long long count) {\n"
          "    size_t ol = strlen(old_s), nl = strlen(new_s);\n"
          "    if (ol == 0 || count == 0) return s;\n"
          "    size_t cap = strlen(s) * 2 + 64, len = 0; char *r = malloc(cap);\n"
          "    const char *p = s; long long done = 0;\n"
          "    while (*p) {\n"
          "        const char *hit = (count < 0 || done < count) ? strstr(p, old_s) : NULL;\n"
          "        if (!hit) {\n"
          "            size_t tail = strlen(p);\n"
          "            if (len + tail + 1 > cap) { cap = len + tail + 64; r = realloc(r, cap); }\n"
          "            memcpy(r + len, p, tail); len += tail; break;\n"
          "        }\n"
          "        size_t pre = (size_t)(hit - p);\n"
          "        if (len + pre + nl + 1 > cap) { cap = (len + pre + nl) * 2 + 64; r = realloc(r, cap); }\n"
          "        memcpy(r + len, p, pre); len += pre;\n"
          "        memcpy(r + len, new_s, nl); len += nl;\n"
          "        p = hit + ol; done++;\n"
          "    }\n"
          "    r[len] = '\\0'; return r;\n"
          "}\n"
          "static int mg_cmp_int(const void *a, const void *b) { long long x = *(const long long *)a, y = *(const long long *)b; return (x > y) - (x < y); }\n"
          "static int mg_cmp_float(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }\n"
          "static int mg_cmp_text(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }\n"
          "static void mg_sort_int(MgList_int *l) { if (l->len > 1) qsort(l->data, l->len, sizeof(long long), mg_cmp_int); }\n"
          "static void mg_sort_float(MgList_float *l) { if (l->len > 1) qsort(l->data, l->len, sizeof(double), mg_cmp_float); }\n"
          "static void mg_sort_text(MgList_text *l) { if (l->len > 1) qsort(l->data, l->len, sizeof(const char *), mg_cmp_text); }\n"
          "static const char *mg_to_base(long long n, long long base) {\n"
          "    if (base < 2 || base > 36) return \"0\";\n"
          "    if (n == 0) return \"0\";\n"
          "    const char *digits = \"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ\";\n"
          "    bool neg = n < 0;\n"
          "    unsigned long long u = neg ? (unsigned long long)(-(n + 1)) + 1ULL : (unsigned long long)n;\n"
          "    char tmp[70]; int i = 0;\n"
          "    while (u > 0) { tmp[i++] = digits[u % (unsigned long long)base]; u /= (unsigned long long)base; }\n"
          "    if (neg) tmp[i++] = '-';\n"
          "    char *r = malloc((size_t)i + 1);\n"
          "    for (int j = 0; j < i; j++) r[j] = tmp[i - 1 - j];\n"
          "    r[i] = '\\0'; return r;\n"
          "}\n"
          "static long long mg_from_base(const char *s, long long base) {\n"
          "    if (base < 2 || base > 36 || !s) return 0;\n"
          "    return strtoll(s, NULL, (int)base);\n"
          "}\n"
          "static long long mg_count_char(const char *s, const char *sub) {\n"
          "    size_t sl = strlen(sub); if (sl == 0) return 0;\n"
          "    long long c = 0; const char *p = s;\n"
          "    while ((p = strstr(p, sub)) != NULL) { c++; p += sl; }\n"
          "    return c;\n"
          "}\n"
          "static void mg_write_file(const char *path, const char *data) {\n"
          "    FILE *f = fopen(path, \"wb\"); if (!f) return; fwrite(data, 1, strlen(data), f); fclose(f);\n"
          "}\n"
          "static void mg_append_file(const char *path, const char *data) {\n"
          "    FILE *f = fopen(path, \"ab\"); if (!f) return; fwrite(data, 1, strlen(data), f); fclose(f);\n"
          "}\n\n", out);

    if (with_http || with_cave) {
        fputs("#ifdef _WIN32\n"
              "static char *mg_win_quote(const char *s) {\n"
              "    size_t n = strlen(s); char *r = malloc(n * 2 + 3); size_t j = 0;\n"
              "    r[j++] = '\"';\n"
              "    for (size_t i = 0; i < n; i++) { if (s[i] == '\"') r[j++] = '\\\\'; r[j++] = s[i]; }\n"
              "    r[j++] = '\"'; r[j] = '\\0'; return r;\n"
              "}\n"
              "static const char *mg_win_popen(const char *cmd) {\n"
              "    FILE *p = _popen(cmd, \"rb\"); if (!p) return \"\";\n"
              "    size_t cap = 4096, len = 0; char *buf = malloc(cap);\n"
              "    for (;;) {\n"
              "        if (len + 1024 > cap) { cap *= 2; buf = realloc(buf, cap); }\n"
              "        size_t n = fread(buf + len, 1, cap - len - 1, p);\n"
              "        if (n == 0) break;\n"
              "        len += n;\n"
              "    }\n"
              "    _pclose(p); buf[len] = '\\0'; return buf;\n"
              "}\n"
              "#endif\n\n", out);
    }

    if (with_cave) {
        fputs("#ifdef _WIN32\n"
              "static const char *mg_cave_exec(const char *db, const char *sql) {\n"
              "    char *qd = mg_win_quote(db), *qs = mg_win_quote(sql);\n"
              "    size_t cap = strlen(qd) + strlen(qs) + 32; char *cmd = malloc(cap);\n"
              "    snprintf(cmd, cap, \"sqlite3 %s %s\", qd, qs);\n"
              "    const char *r = mg_win_popen(cmd); free(qd); free(qs); free(cmd); return r;\n"
              "}\n"
              "#else\n"
              "static const char *mg_cave_exec(const char *db, const char *sql) {\n"
              "    int fds[2]; if (pipe(fds) != 0) return \"\";\n"
              "    pid_t pid = fork();\n"
              "    if (pid == 0) { close(fds[0]); dup2(fds[1], STDOUT_FILENO); close(fds[1]);\n"
              "        char *argv[] = { \"sqlite3\", (char *)db, (char *)sql, NULL };\n"
              "        execvp(\"sqlite3\", argv); _exit(127); }\n"
              "    close(fds[1]);\n"
              "    size_t cap = 4096, len = 0; char *buf = malloc(cap);\n"
              "    for (;;) {\n"
              "        if (len + 1024 > cap) { cap *= 2; buf = realloc(buf, cap); }\n"
              "        ssize_t n = read(fds[0], buf + len, cap - len - 1);\n"
              "        if (n <= 0) break;\n"
              "        len += (size_t)n;\n"
              "    }\n"
              "    close(fds[0]); waitpid(pid, NULL, 0); buf[len] = '\\0'; return buf;\n"
              "}\n"
              "#endif\n"
              "static MgList_text mg_cave_query(const char *db, const char *sql) {\n"
              "    const char *raw = mg_cave_exec(db, sql); MgList_text out = {0};\n"
              "    const char *p = raw;\n"
              "    while (*p) {\n"
              "        const char *nl = strchr(p, '\\n');\n"
              "        size_t len = nl ? (size_t)(nl - p) : strlen(p);\n"
              "        if (len > 0) { char *row = malloc(len + 1); memcpy(row, p, len); row[len] = '\\0'; mg_push_text(&out, row); }\n"
              "        if (!nl) break; p = nl + 1;\n"
              "    }\n"
              "    return out;\n"
              "}\n"
              "static const char *mg_cave_one(const char *db, const char *sql) {\n"
              "    const char *raw = mg_cave_exec(db, sql);\n"
              "    const char *nl = strchr(raw, '\\n');\n"
              "    size_t len = nl ? (size_t)(nl - raw) : strlen(raw);\n"
              "    char *r = malloc(len + 1); memcpy(r, raw, len); r[len] = '\\0'; return r;\n"
              "}\n"
              "static const char *mg_cave_esc(const char *s) {\n"
              "    size_t n = strlen(s); char *r = malloc(n * 2 + 1); size_t j = 0;\n"
              "    for (size_t i = 0; i < n; i++) { if (s[i] == '\\'') r[j++] = '\\''; r[j++] = s[i]; }\n"
              "    r[j] = '\\0'; return r;\n"
              "}\n\n", out);
    }

    if (with_http) {
        fputs("#ifdef _WIN32\n"
              "static const char *mg_http_get(const char *url) {\n"
              "    char *qu = mg_win_quote(url); size_t cap = strlen(qu) + 32;\n"
              "    char *cmd = malloc(cap); snprintf(cmd, cap, \"curl.exe -sL %s\", qu);\n"
              "    const char *r = mg_win_popen(cmd); free(qu); free(cmd); return r;\n"
              "}\n"
              "static const char *mg_http_post(const char *url, const char *body) {\n"
              "    char *qu = mg_win_quote(url), *qb = mg_win_quote(body);\n"
              "    size_t cap = strlen(qu) + strlen(qb) + 80; char *cmd = malloc(cap);\n"
              "    snprintf(cmd, cap, \"curl.exe -sL -X POST -H \\\"Content-Type: application/json\\\" -d %s %s\", qb, qu);\n"
              "    const char *r = mg_win_popen(cmd); free(qu); free(qb); free(cmd); return r;\n"
              "}\n"
              "#else\n"
              "static const char *mg_run_curl(char *const argv[]) {\n"
              "    int fds[2]; if (pipe(fds) != 0) return \"\";\n"
              "    pid_t pid = fork();\n"
              "    if (pid == 0) { close(fds[0]); dup2(fds[1], STDOUT_FILENO); close(fds[1]); execvp(\"curl\", argv); _exit(127); }\n"
              "    close(fds[1]);\n"
              "    size_t cap = 4096, len = 0; char *buf = malloc(cap);\n"
              "    for (;;) {\n"
              "        if (len + 1024 > cap) { cap *= 2; buf = realloc(buf, cap); }\n"
              "        ssize_t n = read(fds[0], buf + len, cap - len - 1);\n"
              "        if (n <= 0) break;\n"
              "        len += (size_t)n;\n"
              "    }\n"
              "    close(fds[0]); waitpid(pid, NULL, 0); buf[len] = '\\0'; return buf;\n"
              "}\n"
              "static const char *mg_http_get(const char *url) {\n"
              "    char *argv[] = { \"curl\", \"-sL\", (char *)url, NULL };\n"
              "    return mg_run_curl(argv);\n"
              "}\n"
              "static const char *mg_http_post(const char *url, const char *body) {\n"
              "    char *argv[] = { \"curl\", \"-sL\", \"-X\", \"POST\", \"-H\", \"Content-Type: application/json\", \"-d\", (char *)body, (char *)url, NULL };\n"
              "    return mg_run_curl(argv);\n"
              "}\n"
              "#endif\n\n", out);
    }

    if (with_server) {
        fputs("static const char *mg_json_find(const char *json, const char *key) {\n"
              "    char pat[128]; snprintf(pat, sizeof(pat), \"\\\"%s\\\"\", key);\n"
              "    const char *p = strstr(json, pat); if (!p) return NULL;\n"
              "    p = strchr(p + strlen(pat), ':'); if (!p) return NULL;\n"
              "    p++; while (*p == ' ' || *p == '\\t') p++; return p;\n"
              "}\n"
              "static const char *mg_json_str(const char *json, const char *key) {\n"
              "    const char *p = mg_json_find(json, key); if (!p || *p != '\"') return \"\";\n"
              "    p++; const char *e = p; while (*e && !(*e == '\"' && e[-1] != '\\\\')) e++;\n"
              "    size_t n = (size_t)(e - p); char *r = malloc(n + 1); memcpy(r, p, n); r[n] = '\\0'; return r;\n"
              "}\n"
              "static long long mg_json_int(const char *json, const char *key) {\n"
              "    const char *p = mg_json_find(json, key); return p ? atoll(p) : 0;\n"
              "}\n"
              "static double mg_json_float(const char *json, const char *key) {\n"
              "    const char *p = mg_json_find(json, key); return p ? atof(p) : 0.0;\n"
              "}\n"
              "static bool mg_json_bool(const char *json, const char *key) {\n"
              "    const char *p = mg_json_find(json, key); return p && strncmp(p, \"true\", 4) == 0;\n"
              "}\n"
              "static const char *mg_json_escape(const char *s) {\n"
              "    size_t n = strlen(s); char *r = malloc(n * 2 + 1); size_t j = 0;\n"
              "    for (size_t i = 0; i < n; i++) {\n"
              "        char c = s[i];\n"
              "        if (c == '\"' || c == '\\\\') { r[j++] = '\\\\'; r[j++] = c; }\n"
              "        else if (c == '\\n') { r[j++] = '\\\\'; r[j++] = 'n'; }\n"
              "        else if (c == '\\r') { r[j++] = '\\\\'; r[j++] = 'r'; }\n"
              "        else if (c == '\\t') { r[j++] = '\\\\'; r[j++] = 't'; }\n"
              "        else r[j++] = c;\n"
              "    }\n"
              "    r[j] = '\\0'; return r;\n"
              "}\n"
              "static void mg_send(int fd, const char *ctype, const char *body) {\n"
              "    char hdr[512];\n"
              "    int hl = snprintf(hdr, sizeof(hdr), \"HTTP/1.1 200 OK\\r\\nContent-Type: %s\\r\\nContent-Length: %zu\\r\\nConnection: close\\r\\n\\r\\n\", ctype, strlen(body));\n"
              "    send(fd, hdr, (int)hl, 0); send(fd, body, (int)strlen(body), 0);\n"
              "}\n\n", out);
    }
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

static void emit_json_return(Gen *g, Type ret) {
    if (ret.kind == TY_INT) {
        fputs("        char jbuf[64]; snprintf(jbuf, sizeof(jbuf), \"%lld\", _res);\n"
              "        mg_send(cfd, \"application/json\", jbuf);\n", g->out);
    } else if (ret.kind == TY_FLOAT) {
        fputs("        char jbuf[64]; snprintf(jbuf, sizeof(jbuf), \"%g\", _res);\n"
              "        mg_send(cfd, \"application/json\", jbuf);\n", g->out);
    } else if (ret.kind == TY_BOOL) {
        fputs("        mg_send(cfd, \"application/json\", _res ? \"true\" : \"false\");\n", g->out);
    } else if (ret.kind == TY_TEXT) {
        fputs("        const char *_esc = mg_json_escape(_res);\n"
              "        size_t _jcap = strlen(_esc) + 4; char *jbuf = malloc(_jcap);\n"
              "        snprintf(jbuf, _jcap, \"\\\"%s\\\"\", _esc);\n"
              "        mg_send(cfd, \"application/json\", jbuf); free(jbuf);\n", g->out);
    } else if (ret.kind == TY_STONE) {
        StoneDecl *st = &g->prog->stones[ret.stone_idx];
        fputs("        char jbuf[4096]; snprintf(jbuf, sizeof(jbuf), \"{", g->out);
        for (size_t i = 0; i < st->field_count; i++) {
            if (i > 0) fputs(",", g->out);
            Type ft = resolve_type_ref(g, st->fields[i].type_name, st->fields[i].is_list);
            Span fn = st->fields[i].name;
            fprintf(g->out, "\\\"%.*s\\\":", (int)fn.len, g->src + fn.start);
            if (ft.kind == TY_INT) fputs("%lld", g->out);
            else if (ft.kind == TY_FLOAT) fputs("%g", g->out);
            else if (ft.kind == TY_BOOL) fputs("%s", g->out);
            else if (ft.kind == TY_TEXT) fputs("\\\"%s\\\"", g->out);
            else fputs("null", g->out);
        }
        fputs("}\" ", g->out);
        for (size_t i = 0; i < st->field_count; i++) {
            Type ft = resolve_type_ref(g, st->fields[i].type_name, st->fields[i].is_list);
            Span fn = st->fields[i].name;
            if (ft.kind == TY_BOOL) {
                fprintf(g->out, ", _res.%.*s ? \"true\" : \"false\"", (int)fn.len, g->src + fn.start);
            } else if (ft.kind == TY_TEXT) {
                fprintf(g->out, ", mg_json_escape(_res.%.*s)", (int)fn.len, g->src + fn.start);
            } else if (ft.kind == TY_INT || ft.kind == TY_FLOAT) {
                fprintf(g->out, ", _res.%.*s", (int)fn.len, g->src + fn.start);
            }
        }
        fputs(");\n        mg_send(cfd, \"application/json\", jbuf);\n", g->out);
    } else {
        fputs("        mg_send(cfd, \"application/json\", \"null\");\n", g->out);
    }
}

bool gen_c(const char *file, const char *src, size_t src_len,
           const Program *prog, FILE *out) {
    bool has_http = false;
    bool has_cave = false;
    for (size_t i = 0; i < prog->herd_count; i++) {
        if (herd_matches(src, prog->herds[i], "http")) has_http = true;
        if (herd_matches(src, prog->herds[i], "cave")) has_cave = true;
    }

    bool has_app = false;
    Span app_entry = { 0, 0 };
    long long app_port = 8080;
    for (size_t i = 0; i < prog->stmt_count; i++) {
        if (is_beee_app(src, prog->stmts[i], &app_entry, &app_port)) {
            has_app = true;
        }
    }

    Gen g = {
        .file = file, .src = src, .src_len = src_len,
        .prog = prog, .out = out, .has_http_herd = has_http, .has_cave_herd = has_cave, .had_error = false
    };

    emit_runtime(out, has_http, has_cave, has_app);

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
        if (fn->kind == FN_VALLEY) g.out = NULL; // type-check only for valley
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

    // 4. Emit embedded HTML+JS + HTTP server if beee.app(...) is used
    if (has_app && out) {
        FILE *js_tmp = tmpfile();
        if (!js_tmp) return false;
        gen_js(src, prog, app_entry, js_tmp);
        fputs("static const char *MG_INDEX_HTML =\n"
              "\"<!DOCTYPE html><html><head><meta charset=\\\"utf-8\\\"><meta name=\\\"viewport\\\" content=\\\"width=device-width,initial-scale=1\\\">"
              "<title>Mountain Goat App</title>"
              "<style>body{font-family:system-ui,sans-serif;max-width:680px;margin:48px auto;padding:0 20px;background:#0b0c0d;color:#f4f5f6}</style>"
              "</head><body><div id=\\\"mg-app\\\"></div><script>\"\n\"", out);
        emit_c_escaped_file(js_tmp, out);
        fputs("</script></body></html>\";\n\n", out);
        fclose(js_tmp);

        fprintf(out,
            "static void mg_serve(int port) {\n"
            "#ifdef _WIN32\n"
            "    WSADATA _wsa; WSAStartup(MAKEWORD(2, 2), &_wsa);\n"
            "#endif\n"
            "    int sfd = (int)socket(AF_INET, SOCK_STREAM, 0);\n"
            "    int opt = 1; setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));\n"
            "    struct sockaddr_in addr = {0}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = INADDR_ANY; addr.sin_port = htons((uint16_t)port);\n"
            "    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { perror(\"bind\"); exit(1); }\n"
            "    listen(sfd, 16);\n"
            "    printf(\"mg listening on http://127.0.0.1:%%d\\n\", port); fflush(stdout);\n"
            "    for (;;) {\n"
            "        int cfd = (int)accept(sfd, NULL, NULL); if (cfd < 0) continue;\n"
            "        char req[16384]; int n = (int)recv(cfd, req, sizeof(req) - 1, 0);\n"
            "        if (n <= 0) { mg_close_sock(cfd); continue; }\n"
            "        req[n] = '\\0';\n"
            "        const char *body = strstr(req, \"\\r\\n\\r\\n\"); body = body ? body + 4 : \"{}\";\n"
            "        if (strncmp(req, \"GET / \", 6) == 0) {\n"
            "            mg_send(cfd, \"text/html; charset=utf-8\", MG_INDEX_HTML);\n");

        for (size_t i = 0; i < prog->fn_count; i++) {
            FnDecl *fn = &prog->fns[i];
            if (fn->kind != FN_PEAK) continue;
            fprintf(out, "        } else if (strncmp(req, \"POST /_mg/%.*s \", %zu) == 0) {\n",
                    (int)fn->name.len, src + fn->name.start, 11 + fn->name.len);
            Type ret = resolve_type_ref(&g, fn->return_type, fn->return_is_list);
            fputs("            ", out);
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

        fputs("        } else {\n"
              "            mg_send(cfd, \"text/plain\", \"not found\");\n"
              "        }\n"
              "        mg_close_sock(cfd);\n"
              "    }\n"
              "}\n\n", out);
    }

    // 5. Emit main()
    if (out) fputs("int main(void) {\n", out);
    for (size_t i = 0; i < prog->stmt_count && !g.had_error; i++) {
        if (is_beee_app(src, prog->stmts[i], NULL, NULL)) {
            if (out) fprintf(out, "    mg_serve(%lld);\n", app_port);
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

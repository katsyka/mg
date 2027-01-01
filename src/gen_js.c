#include "gen_js.h"
#include <string.h>

static bool js_span_eq(const char *src, Span a, Span b) {
    return a.len == b.len && memcmp(src + a.start, src + b.start, a.len) == 0;
}

static bool js_span_eq_str(const char *src, Span s, const char *lit) {
    return s.len == strlen(lit) && memcmp(src + s.start, lit, s.len) == 0;
}

static const FnDecl *find_js_fn(const char *src, const Program *prog, Span name) {
    for (size_t i = 0; i < prog->fn_count; i++) {
        if (js_span_eq(src, prog->fns[i].name, name)) return &prog->fns[i];
    }
    return NULL;
}

static void js_emit_str(const char *src, Span s, FILE *out) {
    bool triple = s.len >= 6 && memcmp(src + s.start, "\"\"\"", 3) == 0;
    const char *raw = src + s.start + (triple ? 3 : 1);
    size_t len = triple ? (s.len - 6) : (s.len >= 2 ? s.len - 2 : 0);
    fputc('"', out);
    for (size_t i = 0; i < len; i++) {
        char c = raw[i];
        if (c == '\n') fputs("\\n", out);
        else if (c == '\r') {}
        else if (c == '"' && (i == 0 || raw[i - 1] != '\\')) fputs("\\\"", out);
        else fputc(c, out);
    }
    fputc('"', out);
}

static void js_emit_expr(const char *src, const Program *prog, Expr *e, FILE *out) {
    if (!e) return;
    switch (e->kind) {
        case EXPR_INT:
            fprintf(out, "%lld", e->as.int_val);
            break;
        case EXPR_FLOAT:
            fprintf(out, "%g", e->as.float_val);
            break;
        case EXPR_STRING:
            js_emit_str(src, e->as.str_val, out);
            break;
        case EXPR_BOOL:
            fputs(e->as.bool_val ? "true" : "false", out);
            break;
        case EXPR_IDENT:
            fprintf(out, "%.*s", (int)e->as.ident.len, src + e->as.ident.start);
            break;
        case EXPR_UNARY:
            fputs(e->as.unary.op == TOK_NOT ? "(!" : "(-", out);
            js_emit_expr(src, prog, e->as.unary.operand, out);
            fputc(')', out);
            break;
        case EXPR_BIN: {
            TokenKind op = e->as.bin.op;
            const char *jop = "+";
            if (op == TOK_MINUS) jop = "-";
            else if (op == TOK_STAR) jop = "*";
            else if (op == TOK_SLASH) jop = "/";
            else if (op == TOK_PERCENT) jop = "%";
            else if (op == TOK_EQEQ) jop = "===";
            else if (op == TOK_NEQ) jop = "!==";
            else if (op == TOK_LT) jop = "<";
            else if (op == TOK_LE) jop = "<=";
            else if (op == TOK_GT) jop = ">";
            else if (op == TOK_GE) jop = ">=";
            else if (op == TOK_AND) jop = "&&";
            else if (op == TOK_OR) jop = "||";
            fputc('(', out);
            js_emit_expr(src, prog, e->as.bin.left, out);
            fprintf(out, " %s ", jop);
            js_emit_expr(src, prog, e->as.bin.right, out);
            fputc(')', out);
            break;
        }
        case EXPR_CALL: {
            Span callee = e->as.call.callee;
            if (js_span_eq_str(src, callee, "list_int") || js_span_eq_str(src, callee, "list_float") ||
                js_span_eq_str(src, callee, "list_text") || js_span_eq_str(src, callee, "list_bool") ||
                js_span_eq_str(src, callee, "list")) {
                fputs("[]", out);
                break;
            }
            if (js_span_eq_str(src, callee, "map_int") || js_span_eq_str(src, callee, "map_float") ||
                js_span_eq_str(src, callee, "map_text") || js_span_eq_str(src, callee, "map_bool") ||
                js_span_eq_str(src, callee, "map")) {
                fputs("({})", out);
                break;
            }
            const FnDecl *target = e->as.call.receiver ? NULL : find_js_fn(src, prog, callee);
            if (target) fputs("(await ", out);
            if (js_span_eq_str(src, callee, "str")) fputs("mg_str(", out);
            else if (js_span_eq_str(src, callee, "len")) fputs("mg_len(", out);
            else if (js_span_eq_str(src, callee, "int")) fputs("mg_int(", out);
            else if (js_span_eq_str(src, callee, "push") || js_span_eq_str(src, callee, "hoof")) fputs("mg_push(", out);
            else if (js_span_eq_str(src, callee, "sort") || js_span_eq_str(src, callee, "ridge")) fputs("mg_ridge(", out);
            else if (js_span_eq_str(src, callee, "show")) fputs("mg_show(", out);
            else if (js_span_eq_str(src, callee, "html")) fputs("mg_html(", out);
            else if (js_span_eq_str(src, callee, "dom_val")) fputs("mg_dom_val(", out);
            else if (js_span_eq_str(src, callee, "dom_set")) fputs("mg_dom_set(", out);
            else if (js_span_eq_str(src, callee, "dom_html")) fputs("mg_dom_html(", out);
            else if (js_span_eq_str(src, callee, "store_get")) fputs("mg_store_get(", out);
            else if (js_span_eq_str(src, callee, "store_set")) fputs("mg_store_set(", out);
            else if (js_span_eq_str(src, callee, "url_path")) fputs("mg_url_path(", out);
            else if (js_span_eq_str(src, callee, "query_param")) fputs("mg_query_param(", out);
            else if (js_span_eq_str(src, callee, "go")) fputs("mg_go(", out);
            else if (js_span_eq_str(src, callee, "on")) fputs("mg_on(", out);
            else if (js_span_eq_str(src, callee, "has")) fputs("mg_has(", out);
            else if (js_span_eq_str(src, callee, "del")) fputs("mg_del(", out);
            else if (js_span_eq_str(src, callee, "keys")) fputs("mg_keys(", out);
            else if (js_span_eq_str(src, callee, "trim")) fputs("mg_trim(", out);
            else if (js_span_eq_str(src, callee, "lower")) fputs("mg_lower(", out);
            else if (js_span_eq_str(src, callee, "upper")) fputs("mg_upper(", out);
            else if (js_span_eq_str(src, callee, "starts_with")) fputs("mg_starts_with(", out);
            else if (js_span_eq_str(src, callee, "ends_with")) fputs("mg_ends_with(", out);
            else if (js_span_eq_str(src, callee, "index_of")) fputs("mg_index_of(", out);
            else if (js_span_eq_str(src, callee, "slice")) fputs("mg_slice(", out);
            else if (js_span_eq_str(src, callee, "html_esc")) fputs("mg_html_esc(", out);
            else if (js_span_eq_str(src, callee, "now")) fputs("mg_now(", out);
            else if (js_span_eq_str(src, callee, "contains")) fputs("mg_contains(", out);
            else if (js_span_eq_str(src, callee, "replace")) fputs("mg_replace(", out);
            else if (js_span_eq_str(src, callee, "split")) fputs("mg_split(", out);
            else if (js_span_eq_str(src, callee, "to_base")) fputs("mg_to_base(", out);
            else if (js_span_eq_str(src, callee, "from_base")) fputs("mg_from_base(", out);
            else if (js_span_eq_str(src, callee, "convert_base")) fputs("mg_convert_base(", out);
            else if (js_span_eq_str(src, callee, "count_char")) fputs("mg_count_char(", out);
            else if (js_span_eq_str(src, callee, "print") || js_span_eq_str(src, callee, "bleat")) fputs("console.log(", out);
            else {
                if (e->as.call.receiver) {
                    js_emit_expr(src, prog, e->as.call.receiver, out);
                    fputc('.', out);
                }
                fprintf(out, "%.*s(", (int)callee.len, src + callee.start);
            }
            for (size_t i = 0; i < e->as.call.arg_count; i++) {
                if (i > 0) fputs(", ", out);
                js_emit_expr(src, prog, e->as.call.args[i], out);
            }
            fputc(')', out);
            if (target) fputc(')', out);
            break;
        }
        case EXPR_FIELD:
            js_emit_expr(src, prog, e->as.field.object, out);
            fprintf(out, ".%.*s", (int)e->as.field.field.len, src + e->as.field.field.start);
            break;
        case EXPR_STRUCT_LIT:
            fputs("({ ", out);
            for (size_t i = 0; i < e->as.struct_lit.field_count; i++) {
                if (i > 0) fputs(", ", out);
                Span fn = e->as.struct_lit.field_names[i];
                fprintf(out, "%.*s: ", (int)fn.len, src + fn.start);
                js_emit_expr(src, prog, e->as.struct_lit.field_vals[i], out);
            }
            fputs(" })", out);
            break;
        case EXPR_LIST:
            fputc('[', out);
            for (size_t i = 0; i < e->as.list.count; i++) {
                if (i > 0) fputs(", ", out);
                js_emit_expr(src, prog, e->as.list.items[i], out);
            }
            fputc(']', out);
            break;
        case EXPR_INDEX:
            js_emit_expr(src, prog, e->as.index.target, out);
            fputc('[', out);
            js_emit_expr(src, prog, e->as.index.index, out);
            fputc(']', out);
            break;
    }
}

typedef struct {
    Span names[128];
    size_t count;
} JsScope;

static bool js_has_var(JsScope *sc, Span name, const char *src) {
    for (size_t i = 0; i < sc->count; i++) {
        if (js_span_eq(src, sc->names[i], name)) return true;
    }
    return false;
}

static void js_emit_block(const char *src, const Program *prog, Stmt **stmts, size_t count, JsScope *sc, int indent, FILE *out);

static void js_indent(int indent, FILE *out) {
    for (int i = 0; i < indent; i++) fputs("  ", out);
}

static void js_emit_stmt(const char *src, const Program *prog, Stmt *s, JsScope *sc, int indent, FILE *out) {
    if (!s) return;
    switch (s->kind) {
        case STMT_ASSIGN: {
            js_indent(indent, out);
            if (!js_has_var(sc, s->as.assign.name, src)) {
                if (sc->count < 128) sc->names[sc->count++] = s->as.assign.name;
                fputs("let ", out);
            }
            fprintf(out, "%.*s = ", (int)s->as.assign.name.len, src + s->as.assign.name.start);
            js_emit_expr(src, prog, s->as.assign.value, out);
            fputs(";\n", out);
            break;
        }
        case STMT_FIELD_ASSIGN:
            js_indent(indent, out);
            js_emit_expr(src, prog, s->as.field_assign.object, out);
            fprintf(out, ".%.*s = ", (int)s->as.field_assign.field.len, src + s->as.field_assign.field.start);
            js_emit_expr(src, prog, s->as.field_assign.value, out);
            fputs(";\n", out);
            break;
        case STMT_INDEX_ASSIGN:
            js_indent(indent, out);
            js_emit_expr(src, prog, s->as.index_assign.target, out);
            fputc('[', out);
            js_emit_expr(src, prog, s->as.index_assign.index, out);
            fputs("] = ", out);
            js_emit_expr(src, prog, s->as.index_assign.value, out);
            fputs(";\n", out);
            break;
        case STMT_EXPR:
            js_indent(indent, out);
            js_emit_expr(src, prog, s->as.expr, out);
            fputs(";\n", out);
            break;
        case STMT_IF:
            js_indent(indent, out);
            fputs("if (", out);
            js_emit_expr(src, prog, s->as.if_stmt.cond, out);
            fputs(") {\n", out);
            js_emit_block(src, prog, s->as.if_stmt.then_stmts, s->as.if_stmt.then_count, sc, indent + 1, out);
            if (s->as.if_stmt.else_count > 0) {
                js_indent(indent, out);
                fputs("} else {\n", out);
                js_emit_block(src, prog, s->as.if_stmt.else_stmts, s->as.if_stmt.else_count, sc, indent + 1, out);
            }
            js_indent(indent, out);
            fputs("}\n", out);
            break;
        case STMT_WHILE:
            js_indent(indent, out);
            fputs("while (", out);
            js_emit_expr(src, prog, s->as.while_stmt.cond, out);
            fputs(") {\n", out);
            js_emit_block(src, prog, s->as.while_stmt.body, s->as.while_stmt.body_count, sc, indent + 1, out);
            js_indent(indent, out);
            fputs("}\n", out);
            break;
        case STMT_FOR: {
            js_indent(indent, out);
            Span v = s->as.for_stmt.var;
            if (s->as.for_stmt.end) {
                fprintf(out, "for (let %.*s = ", (int)v.len, src + v.start);
                js_emit_expr(src, prog, s->as.for_stmt.start, out);
                fprintf(out, "; %.*s < ", (int)v.len, src + v.start);
                js_emit_expr(src, prog, s->as.for_stmt.end, out);
                fprintf(out, "; %.*s++) {\n", (int)v.len, src + v.start);
            } else {
                fprintf(out, "for (const %.*s of ", (int)v.len, src + v.start);
                js_emit_expr(src, prog, s->as.for_stmt.start, out);
                fputs(") {\n", out);
            }
            js_emit_block(src, prog, s->as.for_stmt.body, s->as.for_stmt.body_count, sc, indent + 1, out);
            js_indent(indent, out);
            fputs("}\n", out);
            break;
        }
        case STMT_BREAK:
            js_indent(indent, out);
            fputs("break;\n", out);
            break;
        case STMT_CONTINUE:
            js_indent(indent, out);
            fputs("continue;\n", out);
            break;
        case STMT_RETURN:
            js_indent(indent, out);
            if (s->as.ret.value) {
                fputs("return ", out);
                js_emit_expr(src, prog, s->as.ret.value, out);
                fputs(";\n", out);
            } else {
                fputs("return;\n", out);
            }
            break;
    }
}

static void js_emit_block(const char *src, const Program *prog, Stmt **stmts, size_t count, JsScope *sc, int indent, FILE *out) {
    size_t saved = sc->count;
    for (size_t i = 0; i < count; i++) {
        js_emit_stmt(src, prog, stmts[i], sc, indent, out);
    }
    sc->count = saved;
}

void gen_js(const char *src, const Program *prog, Span entry_valley, FILE *out) {
    fputs("const mg_root = document.getElementById('mg-app');\n"
          "function mg_show(...args) {\n"
          "  const p = document.createElement('p');\n"
          "  p.textContent = args.map(a => typeof a === 'object' ? JSON.stringify(a) : String(a)).join(' ');\n"
          "  mg_root.appendChild(p);\n"
          "}\n"
          "function mg_html(s) { mg_root.insertAdjacentHTML('beforeend', s); }\n"
          "function mg_dom_val(id) { const el = document.getElementById(id); return el ? el.value : ''; }\n"
          "function mg_dom_set(id, v) { const el = document.getElementById(id); if (el) el.textContent = v; }\n"
          "function mg_dom_html(id, h) { const el = document.getElementById(id); if (el) el.innerHTML = h; }\n"
          "function mg_store_get(k) { return localStorage.getItem(k) || ''; }\n"
          "function mg_store_set(k, v) { localStorage.setItem(k, v); }\n"
          "function mg_url_path() { return location.pathname || '/'; }\n"
          "function mg_query_param(k) { return new URLSearchParams(location.search).get(k) || ''; }\n"
          "function mg_go(p) { history.pushState(null, '', p); mg_root.innerHTML = ''; if (typeof mg_entry_fn === 'function') mg_entry_fn(); }\n"
          "function mg_on(id, ev, fn) {\n"
          "  const el = document.getElementById(id);\n"
          "  if (el) el.addEventListener(ev, (e) => { if (ev === 'submit') e.preventDefault(); fn(); });\n"
          "}\n"
          "function mg_has(m, k) { return Object.prototype.hasOwnProperty.call(m, k); }\n"
          "function mg_del(m, k) { delete m[k]; }\n"
          "function mg_keys(m) { return Object.keys(m); }\n"
          "function mg_trim(s) { return s.trim(); }\n"
          "function mg_lower(s) { return s.toLowerCase(); }\n"
          "function mg_upper(s) { return s.toUpperCase(); }\n"
          "function mg_starts_with(s, p) { return s.startsWith(p); }\n"
          "function mg_ends_with(s, suf) { return s.endsWith(suf); }\n"
          "function mg_index_of(s, sub) { return s.indexOf(sub); }\n"
          "function mg_slice(s, a, b) { return s.slice(Math.max(0, a), b); }\n"
          "function mg_html_esc(s) { return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/\"/g,'&quot;').replace(/'/g,'&#39;'); }\n"
          "function mg_now() { return Math.floor(Date.now() / 1000); }\n"
          "function mg_str(x) { return String(x); }\n"
          "function mg_len(x) { return (typeof x === 'string' || Array.isArray(x)) ? x.length : Object.keys(x).length; }\n"
          "function mg_int(x) { return parseInt(x, 10) || 0; }\n"
          "function mg_push(a, v) { a.push(v); }\n"
          "function mg_ridge(a) { a.sort((x, y) => typeof x === 'number' ? x - y : String(x).localeCompare(String(y))); }\n"
          "function mg_contains(s, sub) { return s.includes(sub); }\n"
          "function mg_split(s, sep) { return s.split(sep); }\n"
          "function mg_replace(s, oldS, newS, count = -1) {\n"
          "  if (count < 0) return s.split(oldS).join(newS);\n"
          "  let r = s; for (let i = 0; i < count; i++) r = r.replace(oldS, newS); return r;\n"
          "}\n"
          "function mg_to_base(n, b) { return n.toString(b).toUpperCase(); }\n"
          "function mg_from_base(s, b) { return parseInt(s, b) || 0; }\n"
          "function mg_convert_base(s, fb, tb) { return mg_to_base(mg_from_base(s, fb), tb); }\n"
          "function mg_count_char(s, sub) { return sub ? s.split(sub).length - 1 : 0; }\n\n", out);

    for (size_t i = 0; i < prog->fn_count; i++) {
        const FnDecl *fn = &prog->fns[i];
        if (fn->kind == FN_PEAK) {
            fprintf(out, "async function %.*s(", (int)fn->name.len, src + fn->name.start);
            for (size_t j = 0; j < fn->param_count; j++) {
                if (j > 0) fputs(", ", out);
                fprintf(out, "%.*s", (int)fn->params[j].name.len, src + fn->params[j].name.start);
            }
            fprintf(out, ") {\n  const r = await fetch('/_mg/%.*s', {\n    method: 'POST',\n    headers: { 'Content-Type': 'application/json' },\n    body: JSON.stringify({ ",
                    (int)fn->name.len, src + fn->name.start);
            for (size_t j = 0; j < fn->param_count; j++) {
                if (j > 0) fputs(", ", out);
                fprintf(out, "%.*s", (int)fn->params[j].name.len, src + fn->params[j].name.start);
            }
            fputs(" })\n  });\n  return r.json();\n}\n\n", out);
        } else {
            fprintf(out, "async function %.*s(", (int)fn->name.len, src + fn->name.start);
            JsScope sc = { 0 };
            for (size_t j = 0; j < fn->param_count; j++) {
                if (j > 0) fputs(", ", out);
                fprintf(out, "%.*s", (int)fn->params[j].name.len, src + fn->params[j].name.start);
                sc.names[sc.count++] = fn->params[j].name;
            }
            fputs(") {\n", out);
            js_emit_block(src, prog, fn->body, fn->body_count, &sc, 1, out);
            fputs("}\n\n", out);
        }
    }

    if (entry_valley.len > 0) {
        fprintf(out, "const mg_entry_fn = %.*s;\nwindow.addEventListener('popstate', () => { mg_root.innerHTML = ''; mg_entry_fn(); });\n%.*s();\n",
                (int)entry_valley.len, src + entry_valley.start,
                (int)entry_valley.len, src + entry_valley.start);
    }
}

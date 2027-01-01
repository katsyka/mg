#include "parser.h"
#include "diag.h"
#include <stdlib.h>

typedef struct {
    const char *file;
    const char *src;
    size_t src_len;
    Lexer lexer;
    Token cur;
    Token next;
    Arena *arena;
    bool had_error;
    bool allow_struct_lit;
} Parser;

static void advance(Parser *p) {
    p->cur = p->next;
    p->next = lexer_next(&p->lexer);
    if (p->cur.kind == TOK_ERROR && !p->had_error) {
        diag_error(p->file, p->src, p->src_len, p->cur.span, p->cur.error_msg, NULL);
        p->had_error = true;
    }
}

static void skip_newlines(Parser *p) {
    while (p->cur.kind == TOK_NEWLINE) advance(p);
}

static void error_here(Parser *p, const char *msg, const char *hint) {
    if (p->had_error) return;
    diag_error(p->file, p->src, p->src_len, p->cur.span, msg, hint);
    p->had_error = true;
}

static bool expect(Parser *p, TokenKind kind, const char *msg, const char *hint) {
    if (p->cur.kind == kind) {
        advance(p);
        return true;
    }
    error_here(p, msg, hint);
    return false;
}

static Expr *new_expr(Parser *p, ExprKind kind, Span span) {
    Expr *e = arena_alloc(p->arena, sizeof(Expr));
    e->kind = kind;
    e->span = span;
    return e;
}

static Expr *parse_expr(Parser *p);
static Stmt *parse_stmt(Parser *p);

static Expr *parse_header_expr(Parser *p) {
    bool prev = p->allow_struct_lit;
    p->allow_struct_lit = false;
    Expr *e = parse_expr(p);
    p->allow_struct_lit = prev;
    return e;
}

static bool parse_type_ref(Parser *p, Span *out_name, bool *out_is_list) {
    if (p->cur.kind == TOK_LBRACKET) {
        advance(p);
        Token inner = p->cur;
        if (!expect(p, TOK_IDENT, "expected element type inside '[...]'", "[int], [text]"))
            return false;
        if (!expect(p, TOK_RBRACKET, "expected ']' after element type", "[int]"))
            return false;
        *out_name = inner.span;
        *out_is_list = true;
        return true;
    }
    Token t = p->cur;
    if (!expect(p, TOK_IDENT, "expected type name", "int, float, text, bool, [int]"))
        return false;
    *out_name = t.span;
    *out_is_list = false;
    return true;
}

static Expr *parse_primary(Parser *p) {
    Token t = p->cur;

    if (t.kind == TOK_INT) {
        advance(p);
        Expr *e = new_expr(p, EXPR_INT, t.span);
        e->as.int_val = strtoll(p->src + t.span.start, NULL, 10);
        return e;
    }
    if (t.kind == TOK_FLOAT) {
        advance(p);
        Expr *e = new_expr(p, EXPR_FLOAT, t.span);
        e->as.float_val = strtod(p->src + t.span.start, NULL);
        return e;
    }
    if (t.kind == TOK_STRING) {
        advance(p);
        Expr *e = new_expr(p, EXPR_STRING, t.span);
        e->as.str_val = t.span;
        return e;
    }
    if (t.kind == TOK_TRUE || t.kind == TOK_FALSE) {
        advance(p);
        Expr *e = new_expr(p, EXPR_BOOL, t.span);
        e->as.bool_val = (t.kind == TOK_TRUE);
        return e;
    }
    if (t.kind == TOK_LPAREN) {
        advance(p);
        bool prev = p->allow_struct_lit;
        p->allow_struct_lit = true;
        Expr *inner = parse_expr(p);
        p->allow_struct_lit = prev;
        expect(p, TOK_RPAREN, "expected ')' after expression", "add closing ')'");
        return inner;
    }
    if (t.kind == TOK_LBRACKET) {
        advance(p);
        skip_newlines(p);
        bool prev = p->allow_struct_lit;
        p->allow_struct_lit = true;
        Expr *items[64];
        size_t count = 0;
        while (p->cur.kind != TOK_RBRACKET && p->cur.kind != TOK_EOF && !p->had_error) {
            if (count < 64) items[count++] = parse_expr(p);
            skip_newlines(p);
            if (p->cur.kind == TOK_COMMA) {
                advance(p);
                skip_newlines(p);
            } else {
                break;
            }
        }
        p->allow_struct_lit = prev;
        expect(p, TOK_RBRACKET, "expected ']' to close list", "[1, 2, 3]");
        Expr *e = new_expr(p, EXPR_LIST, t.span);
        e->as.list.count = count;
        if (count > 0) {
            e->as.list.items = arena_alloc(p->arena, count * sizeof(Expr *));
            for (size_t i = 0; i < count; i++) e->as.list.items[i] = items[i];
        }
        return e;
    }
    if (t.kind == TOK_BEEE && p->next.kind == TOK_DOT) {
        advance(p);
        Expr *e = new_expr(p, EXPR_IDENT, t.span);
        e->as.ident = t.span;
        return e;
    }
    if (t.kind == TOK_IDENT) {
        advance(p);
        if (p->allow_struct_lit && p->cur.kind == TOK_LBRACE) {
            advance(p);
            skip_newlines(p);
            Span names[32];
            Expr *vals[32];
            size_t count = 0;
            while (p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_EOF && !p->had_error) {
                Token fname = p->cur;
                if (!expect(p, TOK_IDENT, "expected field name in struct literal", "User { name: \"Ada\" }"))
                    return NULL;
                if (!expect(p, TOK_COLON, "expected ':' after field name", "field: value"))
                    return NULL;
                Expr *val = parse_expr(p);
                if (count < 32) {
                    names[count] = fname.span;
                    vals[count] = val;
                    count++;
                }
                if (p->cur.kind == TOK_COMMA) {
                    advance(p);
                    skip_newlines(p);
                } else {
                    skip_newlines(p);
                    if (p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_IDENT) break;
                }
            }
            expect(p, TOK_RBRACE, "expected '}' to close struct literal", "add '}'");
            Expr *e = new_expr(p, EXPR_STRUCT_LIT, t.span);
            e->as.struct_lit.type_name = t.span;
            e->as.struct_lit.field_count = count;
            if (count > 0) {
                e->as.struct_lit.field_names = arena_alloc(p->arena, count * sizeof(Span));
                e->as.struct_lit.field_vals = arena_alloc(p->arena, count * sizeof(Expr *));
                for (size_t i = 0; i < count; i++) {
                    e->as.struct_lit.field_names[i] = names[i];
                    e->as.struct_lit.field_vals[i] = vals[i];
                }
            }
            return e;
        }
        Expr *e = new_expr(p, EXPR_IDENT, t.span);
        e->as.ident = t.span;
        return e;
    }

    error_here(p, "expected an expression", "write a number, string, list, or variable name");
    return NULL;
}

static Expr *parse_postfix(Parser *p) {
    Expr *expr = parse_primary(p);
    while (!p->had_error) {
        if (p->cur.kind == TOK_LPAREN && expr &&
            (expr->kind == EXPR_IDENT || expr->kind == EXPR_FIELD)) {
            advance(p); // consume '('
            skip_newlines(p);
            bool prev = p->allow_struct_lit;
            p->allow_struct_lit = true;
            Expr *tmp[16];
            Span tmp_names[16];
            size_t count = 0;
            while (p->cur.kind != TOK_RPAREN && p->cur.kind != TOK_EOF && !p->had_error) {
                Span arg_name = { 0, 0 };
                if (p->cur.kind == TOK_IDENT && p->next.kind == TOK_EQ) {
                    arg_name = p->cur.span;
                    advance(p);
                    advance(p);
                    skip_newlines(p);
                }
                Expr *val = parse_expr(p);
                if (count < 16) {
                    tmp[count] = val;
                    tmp_names[count] = arg_name;
                    count++;
                }
                skip_newlines(p);
                if (p->cur.kind == TOK_COMMA) {
                    advance(p);
                    skip_newlines(p);
                } else {
                    break;
                }
            }
            p->allow_struct_lit = prev;
            expect(p, TOK_RPAREN, "expected ')' after arguments", "close the call with ')'");

            Expr *call = new_expr(p, EXPR_CALL, expr->span);
            if (expr->kind == EXPR_FIELD) {
                call->as.call.receiver = expr->as.field.object;
                call->as.call.callee = expr->as.field.field;
            } else {
                call->as.call.receiver = NULL;
                call->as.call.callee = expr->as.ident;
            }
            call->as.call.arg_count = count;
            if (count > 0) {
                call->as.call.args = arena_alloc(p->arena, count * sizeof(Expr *));
                call->as.call.arg_names = arena_alloc(p->arena, count * sizeof(Span));
                for (size_t i = 0; i < count; i++) {
                    call->as.call.args[i] = tmp[i];
                    call->as.call.arg_names[i] = tmp_names[i];
                }
            }
            expr = call;
        } else if (p->cur.kind == TOK_DOT) {
            advance(p);
            Token fld = p->cur;
            if (!expect(p, TOK_IDENT, "expected field or method name after '.'", "obj.field"))
                return expr;
            Expr *fe = new_expr(p, EXPR_FIELD, fld.span);
            fe->as.field.object = expr;
            fe->as.field.field = fld.span;
            expr = fe;
        } else if (p->cur.kind == TOK_LBRACKET) {
            Token lb = p->cur;
            advance(p);
            bool prev = p->allow_struct_lit;
            p->allow_struct_lit = true;
            Expr *idx = parse_expr(p);
            p->allow_struct_lit = prev;
            expect(p, TOK_RBRACKET, "expected ']' after index", "xs[0]");
            Expr *ie = new_expr(p, EXPR_INDEX, lb.span);
            ie->as.index.target = expr;
            ie->as.index.index = idx;
            expr = ie;
        } else {
            break;
        }
    }
    return expr;
}

static Expr *parse_unary(Parser *p) {
    if (p->cur.kind == TOK_MINUS || p->cur.kind == TOK_NOT) {
        Token t = p->cur;
        advance(p);
        Expr *operand = parse_unary(p);
        Expr *u = new_expr(p, EXPR_UNARY, t.span);
        u->as.unary.op = t.kind;
        u->as.unary.operand = operand;
        return u;
    }
    return parse_postfix(p);
}

static Expr *parse_mul(Parser *p) {
    Expr *left = parse_unary(p);
    while (p->cur.kind == TOK_STAR || p->cur.kind == TOK_SLASH || p->cur.kind == TOK_PERCENT) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_unary(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_add(Parser *p) {
    Expr *left = parse_mul(p);
    while (p->cur.kind == TOK_PLUS || p->cur.kind == TOK_MINUS) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_mul(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_comparison(Parser *p) {
    Expr *left = parse_add(p);
    while (p->cur.kind == TOK_LT || p->cur.kind == TOK_LE ||
           p->cur.kind == TOK_GT || p->cur.kind == TOK_GE) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_add(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_equality(Parser *p) {
    Expr *left = parse_comparison(p);
    while (p->cur.kind == TOK_EQEQ || p->cur.kind == TOK_NEQ) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_comparison(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_and(Parser *p) {
    Expr *left = parse_equality(p);
    while (p->cur.kind == TOK_AND) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_equality(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_or(Parser *p) {
    Expr *left = parse_and(p);
    while (p->cur.kind == TOK_OR) {
        TokenKind op = p->cur.kind;
        advance(p);
        Expr *right = parse_and(p);
        Expr *bin = new_expr(p, EXPR_BIN, left ? left->span : p->cur.span);
        bin->as.bin.op = op;
        bin->as.bin.left = left;
        bin->as.bin.right = right;
        left = bin;
    }
    return left;
}

static Expr *parse_expr(Parser *p) {
    return parse_or(p);
}

static Stmt **parse_block(Parser *p, size_t *out_count) {
    *out_count = 0;
    if (!expect(p, TOK_LBRACE, "expected '{' to start block", "{ ... }"))
        return NULL;
    skip_newlines(p);

    Stmt *tmp[256];
    size_t count = 0;
    while (p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_EOF && !p->had_error) {
        Stmt *s = parse_stmt(p);
        if (count < 256) tmp[count++] = s;
        if (p->cur.kind != TOK_NEWLINE && p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_EOF) {
            error_here(p, "unexpected token at end of line", "put each statement on its own line");
            break;
        }
        skip_newlines(p);
    }
    expect(p, TOK_RBRACE, "expected '}' to close block", "add closing '}'");

    *out_count = count;
    if (count == 0) return NULL;
    Stmt **arr = arena_alloc(p->arena, count * sizeof(Stmt *));
    for (size_t i = 0; i < count; i++) arr[i] = tmp[i];
    return arr;
}

static Stmt *parse_if(Parser *p) {
    Span sp = p->cur.span;
    advance(p);
    Expr *cond = parse_header_expr(p);
    size_t then_count = 0;
    Stmt **then_stmts = parse_block(p, &then_count);

    Stmt **else_stmts = NULL;
    size_t else_count = 0;
    if (p->cur.kind == TOK_NEWLINE && p->next.kind == TOK_ELSE) advance(p);
    if (p->cur.kind == TOK_ELSE && !p->had_error) {
        advance(p);
        if (p->cur.kind == TOK_IF) {
            else_count = 1;
            else_stmts = arena_alloc(p->arena, sizeof(Stmt *));
            else_stmts[0] = parse_if(p);
        } else {
            else_stmts = parse_block(p, &else_count);
        }
    }

    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->kind = STMT_IF;
    s->span = sp;
    s->as.if_stmt.cond = cond;
    s->as.if_stmt.then_stmts = then_stmts;
    s->as.if_stmt.then_count = then_count;
    s->as.if_stmt.else_stmts = else_stmts;
    s->as.if_stmt.else_count = else_count;
    return s;
}

static Stmt *parse_while(Parser *p) {
    Span sp = p->cur.span;
    advance(p);
    Expr *cond = parse_header_expr(p);
    size_t body_count = 0;
    Stmt **body = parse_block(p, &body_count);

    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->kind = STMT_WHILE;
    s->span = sp;
    s->as.while_stmt.cond = cond;
    s->as.while_stmt.body = body;
    s->as.while_stmt.body_count = body_count;
    return s;
}

static Stmt *parse_for(Parser *p) {
    Span sp = p->cur.span;
    advance(p);
    Token var = p->cur;
    if (!expect(p, TOK_IDENT, "expected loop variable after 'for'", "for i in 0..10 { ... }"))
        return NULL;
    if (!expect(p, TOK_IN, "expected 'in' after loop variable", "for i in 0..10 { ... }"))
        return NULL;
    Expr *start = parse_header_expr(p);
    Expr *end = NULL;
    if (p->cur.kind == TOK_DOTDOT) {
        advance(p);
        end = parse_header_expr(p);
    }
    size_t body_count = 0;
    Stmt **body = parse_block(p, &body_count);

    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->kind = STMT_FOR;
    s->span = sp;
    s->as.for_stmt.var = var.span;
    s->as.for_stmt.start = start;
    s->as.for_stmt.end = end;
    s->as.for_stmt.body = body;
    s->as.for_stmt.body_count = body_count;
    return s;
}

static Stmt *parse_return(Parser *p) {
    Span sp = p->cur.span;
    advance(p);
    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->kind = STMT_RETURN;
    s->span = sp;
    if (p->cur.kind != TOK_NEWLINE && p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_EOF) {
        s->as.ret.value = parse_expr(p);
    }
    return s;
}

static Stmt *parse_stmt(Parser *p) {
    if (p->cur.kind == TOK_IF) return parse_if(p);
    if (p->cur.kind == TOK_WHILE) return parse_while(p);
    if (p->cur.kind == TOK_FOR) return parse_for(p);
    if (p->cur.kind == TOK_BREAK) {
        Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
        s->kind = STMT_BREAK;
        s->span = p->cur.span;
        advance(p);
        return s;
    }
    if (p->cur.kind == TOK_CONTINUE) {
        Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
        s->kind = STMT_CONTINUE;
        s->span = p->cur.span;
        advance(p);
        return s;
    }
    if (p->cur.kind == TOK_RETURN) return parse_return(p);

    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->span = p->cur.span;

    if (p->cur.kind == TOK_IDENT && p->next.kind == TOK_EQ) {
        Token name = p->cur;
        advance(p);
        advance(p);
        s->kind = STMT_ASSIGN;
        s->as.assign.name = name.span;
        s->as.assign.value = parse_expr(p);
        return s;
    }

    Expr *lhs = parse_expr(p);
    if (p->cur.kind == TOK_EQ && lhs && lhs->kind == EXPR_FIELD) {
        advance(p);
        s->kind = STMT_FIELD_ASSIGN;
        s->as.field_assign.object = lhs->as.field.object;
        s->as.field_assign.field = lhs->as.field.field;
        s->as.field_assign.value = parse_expr(p);
        return s;
    }
    if (p->cur.kind == TOK_EQ && lhs && lhs->kind == EXPR_INDEX) {
        advance(p);
        s->kind = STMT_INDEX_ASSIGN;
        s->as.index_assign.target = lhs->as.index.target;
        s->as.index_assign.index = lhs->as.index.index;
        s->as.index_assign.value = parse_expr(p);
        return s;
    }

    s->kind = STMT_EXPR;
    s->as.expr = lhs;
    return s;
}

static StoneDecl parse_stone(Parser *p) {
    StoneDecl st = { 0 };
    advance(p);
    Token name = p->cur;
    if (!expect(p, TOK_IDENT, "expected struct name after 'stone'", "stone User { id: int }"))
        return st;
    st.name = name.span;

    if (!expect(p, TOK_LBRACE, "expected '{' after stone name", "stone User { id: int }"))
        return st;
    skip_newlines(p);

    StoneField fields[64];
    size_t count = 0;
    while (p->cur.kind != TOK_RBRACE && p->cur.kind != TOK_EOF && !p->had_error) {
        Token fname = p->cur;
        if (!expect(p, TOK_IDENT, "expected field name", "id: int")) return st;
        if (!expect(p, TOK_COLON, "expected ':' after field name", "id: int")) return st;
        Span ftype = { 0 };
        bool is_list = false;
        if (!parse_type_ref(p, &ftype, &is_list)) return st;
        if (count < 64) {
            fields[count].name = fname.span;
            fields[count].type_name = ftype;
            fields[count].is_list = is_list;
            count++;
        }
        if (p->cur.kind == TOK_COMMA) advance(p);
        skip_newlines(p);
    }
    expect(p, TOK_RBRACE, "expected '}' to close stone", "add '}'");

    st.field_count = count;
    if (count > 0) {
        st.fields = arena_alloc(p->arena, count * sizeof(StoneField));
        for (size_t i = 0; i < count; i++) st.fields[i] = fields[i];
    }
    return st;
}

static FnDecl parse_fn(Parser *p, FnKind kind) {
    FnDecl fn = { 0 };
    fn.kind = kind;
    fn.span = p->cur.span;
    advance(p);

    Token name = p->cur;
    if (!expect(p, TOK_IDENT, "expected function name", "fn add(a: int, b: int) -> int { ... }"))
        return fn;
    fn.name = name.span;

    if (!expect(p, TOK_LPAREN, "expected '(' after function name", "fn name() { ... }"))
        return fn;

    Param params[32];
    size_t pcount = 0;
    while (p->cur.kind != TOK_RPAREN && p->cur.kind != TOK_EOF && !p->had_error) {
        Token pname = p->cur;
        if (!expect(p, TOK_IDENT, "expected parameter name", "a: int")) return fn;
        if (!expect(p, TOK_COLON, "expected ':' after parameter name", "a: int")) return fn;
        Span ptype = { 0 };
        bool is_list = false;
        if (!parse_type_ref(p, &ptype, &is_list)) return fn;
        if (pcount < 32) {
            params[pcount].name = pname.span;
            params[pcount].type_name = ptype;
            params[pcount].is_list = is_list;
            pcount++;
        }
        if (p->cur.kind == TOK_COMMA) advance(p);
        else break;
    }
    expect(p, TOK_RPAREN, "expected ')' after parameters", "close parameters with ')'");

    if (p->cur.kind == TOK_ARROW) {
        advance(p);
        if (!parse_type_ref(p, &fn.return_type, &fn.return_is_list)) return fn;
    }

    fn.param_count = pcount;
    if (pcount > 0) {
        fn.params = arena_alloc(p->arena, pcount * sizeof(Param));
        for (size_t i = 0; i < pcount; i++) fn.params[i] = params[i];
    }

    fn.body = parse_block(p, &fn.body_count);
    return fn;
}

bool parse_program(const char *file, const char *src, size_t src_len,
                   Arena *arena, Program *out) {
    Parser p = {
        .file = file, .src = src, .src_len = src_len,
        .lexer = lexer_new(src, src_len), .arena = arena,
        .had_error = false, .allow_struct_lit = true
    };
    p.next = lexer_next(&p.lexer);
    advance(&p);
    skip_newlines(&p);

    if (!expect(&p, TOK_BEEE, "missing project declaration — every .mg file must start with 'beee'", "beee \"my-app\""))
        return false;
    out->name = p.cur.span;
    if (!expect(&p, TOK_STRING, "expected project name string after 'beee'", "beee \"my-app\""))
        return false;
    skip_newlines(&p);

    Span herds[64];
    size_t herd_count = 0;
    while (p.cur.kind == TOK_HERD && !p.had_error) {
        advance(&p);
        Span h = p.cur.span;
        if (!expect(&p, TOK_STRING, "expected package name after 'herd'", "herd \"http\""))
            return false;
        if (herd_count < 64) herds[herd_count++] = h;
        skip_newlines(&p);
    }

    StoneDecl stones[64];
    size_t stone_count = 0;
    FnDecl fns[128];
    size_t fn_count = 0;
    Stmt *stmts[256];
    size_t stmt_count = 0;

    while (p.cur.kind != TOK_EOF && !p.had_error) {
        if (p.cur.kind == TOK_STONE) {
            StoneDecl st = parse_stone(&p);
            if (stone_count < 64) stones[stone_count++] = st;
        } else if (p.cur.kind == TOK_FN) {
            FnDecl fn = parse_fn(&p, FN_SHARED);
            if (fn_count < 128) fns[fn_count++] = fn;
        } else if (p.cur.kind == TOK_PEAK) {
            FnDecl fn = parse_fn(&p, FN_PEAK);
            if (fn_count < 128) fns[fn_count++] = fn;
        } else if (p.cur.kind == TOK_VALLEY) {
            FnDecl fn = parse_fn(&p, FN_VALLEY);
            if (fn_count < 128) fns[fn_count++] = fn;
        } else {
            Stmt *s = parse_stmt(&p);
            if (stmt_count < 256) stmts[stmt_count++] = s;
            if (p.cur.kind != TOK_NEWLINE && p.cur.kind != TOK_EOF) {
                error_here(&p, "unexpected token at end of line", "put each statement on its own line");
                break;
            }
        }
        skip_newlines(&p);
    }
    if (p.had_error) return false;

    out->herd_count = herd_count;
    if (herd_count > 0) {
        out->herds = arena_alloc(arena, herd_count * sizeof(Span));
        for (size_t i = 0; i < herd_count; i++) out->herds[i] = herds[i];
    }
    out->stone_count = stone_count;
    if (stone_count > 0) {
        out->stones = arena_alloc(arena, stone_count * sizeof(StoneDecl));
        for (size_t i = 0; i < stone_count; i++) out->stones[i] = stones[i];
    }
    out->fn_count = fn_count;
    if (fn_count > 0) {
        out->fns = arena_alloc(arena, fn_count * sizeof(FnDecl));
        for (size_t i = 0; i < fn_count; i++) out->fns[i] = fns[i];
    }
    out->stmt_count = stmt_count;
    if (stmt_count > 0) {
        out->stmts = arena_alloc(arena, stmt_count * sizeof(Stmt *));
        for (size_t i = 0; i < stmt_count; i++) out->stmts[i] = stmts[i];
    }
    return true;
}

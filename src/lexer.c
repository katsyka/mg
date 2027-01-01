#include "lexer.h"
#include <ctype.h>
#include <stdbool.h>
#include <string.h>

Lexer lexer_new(const char *src, size_t len) {
    Lexer l = { .src = src, .len = len, .pos = 0 };
    return l;
}

static bool at_end(Lexer *l) {
    return l->pos >= l->len;
}

static char peek(Lexer *l) {
    if (at_end(l)) return '\0';
    return l->src[l->pos];
}

static char peek_next(Lexer *l) {
    if (l->pos + 1 >= l->len) return '\0';
    return l->src[l->pos + 1];
}

static char advance(Lexer *l) {
    return l->src[l->pos++];
}

static Token make_token(TokenKind kind, size_t start, size_t len) {
    Token t = { .kind = kind, .span = { start, len }, .error_msg = NULL };
    return t;
}

static Token make_error(size_t start, size_t len, const char *msg) {
    Token t = { .kind = TOK_ERROR, .span = { start, len }, .error_msg = msg };
    return t;
}

static void skip_ignored(Lexer *l) {
    while (!at_end(l)) {
        char c = peek(l);
        if (c == ' ' || c == '\t' || c == '\r') {
            advance(l);
        } else if (c == '/' && peek_next(l) == '/') {
            while (!at_end(l) && peek(l) != '\n') {
                advance(l);
            }
        } else {
            break;
        }
    }
}

static bool is_kw(const char *s, size_t len, const char *kw) {
    return len == strlen(kw) && memcmp(s, kw, len) == 0;
}

static TokenKind match_keyword(const char *s, size_t len) {
    if (is_kw(s, len, "beee")) return TOK_BEEE;
    if (is_kw(s, len, "herd")) return TOK_HERD;
    if (is_kw(s, len, "peak")) return TOK_PEAK;
    if (is_kw(s, len, "valley")) return TOK_VALLEY;
    if (is_kw(s, len, "stone")) return TOK_STONE;
    if (is_kw(s, len, "fn")) return TOK_FN;
    if (is_kw(s, len, "if")) return TOK_IF;
    if (is_kw(s, len, "else")) return TOK_ELSE;
    if (is_kw(s, len, "for")) return TOK_FOR;
    if (is_kw(s, len, "while")) return TOK_WHILE;
    if (is_kw(s, len, "in")) return TOK_IN;
    if (is_kw(s, len, "break")) return TOK_BREAK;
    if (is_kw(s, len, "continue")) return TOK_CONTINUE;
    if (is_kw(s, len, "return")) return TOK_RETURN;
    if (is_kw(s, len, "true")) return TOK_TRUE;
    if (is_kw(s, len, "false")) return TOK_FALSE;
    if (is_kw(s, len, "and")) return TOK_AND;
    if (is_kw(s, len, "or")) return TOK_OR;
    if (is_kw(s, len, "not")) return TOK_NOT;
    return TOK_IDENT;
}

Token lexer_next(Lexer *l) {
    for (;;) {
        skip_ignored(l);
        if (peek(l) == '/' && peek_next(l) == '*') {
            size_t cstart = l->pos;
            advance(l);
            advance(l);
            while (!at_end(l)) {
                if (peek(l) == '*' && peek_next(l) == '/') {
                    advance(l);
                    advance(l);
                    break;
                }
                advance(l);
            }
            if (at_end(l) && !(l->pos >= 2 && l->src[l->pos - 2] == '*' && l->src[l->pos - 1] == '/')) {
                return make_error(cstart, l->pos - cstart, "unterminated block comment — missing closing '*/'");
            }
            continue;
        }
        break;
    }
    if (at_end(l)) return make_token(TOK_EOF, l->pos, 0);

    size_t start = l->pos;
    char c = advance(l);

    if (c == '\n') return make_token(TOK_NEWLINE, start, 1);

    if (isdigit((unsigned char)c)) {
        while (isdigit((unsigned char)peek(l))) advance(l);
        if (peek(l) == '.' && isdigit((unsigned char)peek_next(l))) {
            advance(l);
            while (isdigit((unsigned char)peek(l))) advance(l);
            return make_token(TOK_FLOAT, start, l->pos - start);
        }
        return make_token(TOK_INT, start, l->pos - start);
    }

    if (isalpha((unsigned char)c) || c == '_') {
        while (isalnum((unsigned char)peek(l)) || peek(l) == '_') advance(l);
        size_t len = l->pos - start;
        return make_token(match_keyword(l->src + start, len), start, len);
    }

    if (c == '"' && peek(l) == '"' && peek_next(l) == '"') {
        advance(l);
        advance(l);
        while (!at_end(l)) {
            if (peek(l) == '"' && peek_next(l) == '"' &&
                (l->pos + 2 < l->len && l->src[l->pos + 2] == '"')) {
                advance(l);
                advance(l);
                advance(l);
                return make_token(TOK_STRING, start, l->pos - start);
            }
            if (peek(l) == '\\' && l->pos + 1 < l->len) advance(l);
            advance(l);
        }
        return make_error(start, l->pos - start, "unterminated multiline string — missing closing \"\"\"");
    }

    if (c == '"' || c == '\'') {
        while (!at_end(l) && peek(l) != c && peek(l) != '\n') {
            if (peek(l) == '\\' && l->pos + 1 < l->len) advance(l);
            advance(l);
        }
        if (at_end(l) || peek(l) == '\n') {
            return make_error(start, l->pos - start, "unterminated string — missing closing quote");
        }
        advance(l);
        return make_token(TOK_STRING, start, l->pos - start);
    }

    switch(c) {
        case '+': return make_token(TOK_PLUS, start, 1);
        case '-':
            if (peek(l) == '>') { advance(l); return make_token(TOK_ARROW, start, 2); }
            return make_token(TOK_MINUS, start, 1);
        case '*': return make_token(TOK_STAR, start, 1);
        case '/': return make_token(TOK_SLASH, start, 1);
        case '(': return make_token(TOK_LPAREN, start, 1);
        case ')': return make_token(TOK_RPAREN, start, 1);
        case '{': return make_token(TOK_LBRACE, start, 1);
        case '}': return make_token(TOK_RBRACE, start, 1);
        case ',': return make_token(TOK_COMMA, start, 1);
        case '.':
            if (peek(l) == '.') { advance(l); return make_token(TOK_DOTDOT, start, 2); }
            return make_token(TOK_DOT, start, 1);
        case ':': return make_token(TOK_COLON, start, 1);
        case '[': return make_token(TOK_LBRACKET, start, 1);
        case ']': return make_token(TOK_RBRACKET, start, 1);
        case '%': return make_token(TOK_PERCENT, start, 1);
        case '=':
            if (peek(l) == '=') { advance(l); return make_token(TOK_EQEQ, start, 2); }
            return make_token(TOK_EQ, start, 1);
        case '!':
            if (peek(l) == '=') { advance(l); return make_token(TOK_NEQ, start, 2); }
            return make_error(start, 1, "unexpected '!' - did you mean '!='?");
        case '<':
            if (peek(l) == '=') { advance(l); return make_token(TOK_LE, start, 2); }
            return make_token(TOK_LT, start, 1);
        case '>':
            if (peek(l) == '=') { advance(l); return make_token(TOK_GE, start, 2); }
            return make_token(TOK_GT, start, 1);
        default:
            return make_error(start, 1, "unexpected character");
    }
}

const char *token_kind_name(TokenKind kind) {
    switch (kind) {
        case TOK_EOF:     return "EOF";
        case TOK_NEWLINE: return "NEWLINE";
        case TOK_ERROR:   return "ERROR";
        case TOK_IDENT:   return "IDENT";
        case TOK_INT:     return "INT";
        case TOK_FLOAT:   return "FLOAT";
        case TOK_STRING:  return "STRING";
        case TOK_BEEE:    return "BEEE";
        case TOK_HERD:    return "HERD";
        case TOK_PEAK:    return "PEAK";
        case TOK_VALLEY:  return "VALLEY";
        case TOK_STONE:   return "STONE";
        case TOK_FN:      return "FN";
        case TOK_IF:      return "IF";
        case TOK_ELSE:    return "ELSE";
        case TOK_FOR:     return "FOR";
        case TOK_WHILE:    return "WHILE";
        case TOK_IN:       return "IN";
        case TOK_BREAK:    return "BREAK";
        case TOK_CONTINUE: return "CONTINUE";
        case TOK_RETURN:   return "RETURN";
        case TOK_TRUE:    return "TRUE";
        case TOK_FALSE:   return "FALSE";
        case TOK_AND:     return "AND";
        case TOK_OR:      return "OR";
        case TOK_NOT:     return "NOT";
        case TOK_PLUS:    return "PLUS";
        case TOK_MINUS:   return "MINUS";
        case TOK_STAR:    return "STAR";
        case TOK_SLASH:   return "SLASH";
        case TOK_EQ:      return "EQ";
        case TOK_EQEQ:    return "EQEQ";
        case TOK_NEQ:     return "NEQ";
        case TOK_LT:      return "LT";
        case TOK_GT:      return "GT";
        case TOK_LE:      return "LE";
        case TOK_GE:      return "GE";
        case TOK_LPAREN:  return "LPAREN";
        case TOK_RPAREN:  return "RPAREN";
        case TOK_LBRACE:  return "LBRACE";
        case TOK_RBRACE:  return "RBRACE";
        case TOK_COMMA:    return "COMMA";
        case TOK_DOT:      return "DOT";
        case TOK_DOTDOT:   return "DOTDOT";
        case TOK_COLON:    return "COLON";
        case TOK_ARROW:    return "ARROW";
        case TOK_LBRACKET: return "LBRACKET";
        case TOK_RBRACKET: return "RBRACKET";
        case TOK_PERCENT:   return "PERCENT";
        default:          return "UNKNOWN";
    }
}
#ifndef MG_LEXER_H
#define MG_LEXER_H

#include <stddef.h>

typedef enum {
    //special
    TOK_EOF,
    TOK_NEWLINE,
    TOK_ERROR,

    // valudes and names
    TOK_IDENT,
    TOK_INT,
    TOK_FLOAT,
    TOK_STRING,

    // keywords
    TOK_BEEE,
    TOK_HERD,
    TOK_PEAK,
    TOK_VALLEY,
    TOK_STONE,
    TOK_FN,
    TOK_IF,
    TOK_ELSE,
    TOK_FOR,
    TOK_WHILE,
    TOK_IN,
    TOK_BREAK,
    TOK_CONTINUE,
    TOK_RETURN,
    TOK_TRUE,
    TOK_FALSE,
    TOK_AND,
    TOK_OR,
    TOK_NOT,

    // separators etc
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_EQ,
    TOK_EQEQ,
    TOK_NEQ,
    TOK_LT,
    TOK_GT,
    TOK_LE,
    TOK_GE,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_COMMA,
    TOK_DOT,
    TOK_DOTDOT,
    TOK_COLON,
    TOK_PERCENT,
    TOK_ARROW,
    TOK_LBRACKET,
    TOK_RBRACKET,
} TokenKind;

typedef struct {
    size_t start;
    size_t len;
} Span;

typedef struct {
    TokenKind kind;
    Span span;
    const char *error_msg;
} Token;

typedef struct {
    const char *src;
    size_t len;
    size_t pos;
} Lexer;

Lexer lexer_new(const char *src, size_t len);
Token lexer_next(Lexer *i);
const char *token_kind_name(TokenKind kind);

#endif
#ifndef MG_AST_H
#define MG_AST_H

#include <stdbool.h>
#include "lexer.h"

typedef struct {
    unsigned char *buf;
    size_t cap;
    size_t used;
} Arena;

Arena arena_new(size_t cap);
void *arena_alloc(Arena *a, size_t size);
void arena_free(Arena *a);

typedef enum {
    EXPR_INT,
    EXPR_FLOAT,
    EXPR_STRING,
    EXPR_BOOL,
    EXPR_IDENT,
    EXPR_UNARY,
    EXPR_BIN,
    EXPR_CALL,
    EXPR_FIELD,
    EXPR_STRUCT_LIT,
    EXPR_LIST,
    EXPR_INDEX,
} ExprKind;

typedef struct Expr Expr;

struct Expr {
    ExprKind kind;
    Span span;
    union {
        long long int_val;
        double float_val;
        Span str_val;
        bool bool_val;
        Span ident;
        struct { TokenKind op; Expr *operand; } unary;
        struct { TokenKind op; Expr *left; Expr *right; } bin;
        struct {
            Expr *receiver;
            Span callee;
            Expr **args;
            Span *arg_names;
            size_t arg_count;
        } call;
        struct { Expr *object; Span field; } field;
        struct {
            Span type_name;
            Span *field_names;
            Expr **field_vals;
            size_t field_count;
        } struct_lit;
        struct { Expr **items; size_t count; } list;
        struct { Expr *target; Expr *index; } index;
    } as;
};

typedef enum {
    STMT_ASSIGN,
    STMT_FIELD_ASSIGN,
    STMT_INDEX_ASSIGN,
    STMT_EXPR,
    STMT_IF,
    STMT_WHILE,
    STMT_FOR,
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_RETURN,
} StmtKind;

typedef struct Stmt Stmt;

struct Stmt {
    StmtKind kind;
    Span span;
    union {
        struct { Span name; Expr *value; } assign;
        struct { Expr *object; Span field; Expr *value; } field_assign;
        struct { Expr *target; Expr *index; Expr *value; } index_assign;
        Expr *expr;
        struct {
            Expr *cond;
            Stmt **then_stmts;
            size_t then_count;
            Stmt **else_stmts;
            size_t else_count;
        } if_stmt;
        struct {
            Expr *cond;
            Stmt **body;
            size_t body_count;
        } while_stmt;
        struct {
            Span var;
            Expr *start;
            Expr *end; // NULL => list iteration (for x in xs)
            Stmt **body;
            size_t body_count;
        } for_stmt;
        struct { Expr *value; } ret;
    } as;
};

typedef struct {
    Span name;
    Span type_name;
    bool is_list;
} StoneField;

typedef struct {
    Span name;
    StoneField *fields;
    size_t field_count;
} StoneDecl;

typedef struct {
    Span name;
    Span type_name;
    bool is_list;
} Param;

typedef enum {
    FN_SHARED,
    FN_PEAK,
    FN_VALLEY,
} FnKind;

typedef struct {
    FnKind kind;
    Span name;
    Param *params;
    size_t param_count;
    Span return_type; // len == 0 if void
    bool return_is_list;
    Stmt **body;
    size_t body_count;
    Span span;
} FnDecl;

typedef struct {
    Span name;
    Span *herds;
    size_t herd_count;
    StoneDecl *stones;
    size_t stone_count;
    FnDecl *fns;
    size_t fn_count;
    Stmt **stmts;
    size_t stmt_count;
} Program;

#endif

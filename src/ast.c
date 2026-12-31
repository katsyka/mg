#include "ast.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Arena arena_new(size_t cap) {
    unsigned char *buf = malloc(cap);
    if (!buf) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    Arena a = { .buf = buf, .cap = cap, .used = 0 };
    return a;
}

void *arena_alloc(Arena *a, size_t size) {
    size_t aligned = (size + 7) & ~(size_t)7;
    if (a->used + aligned > a->cap) {
        fprintf(stderr, "arena out of memory\n");
        exit(1);
    }
    void *ptr = a->buf + a->used;
    a->used += aligned;
    memset(ptr, 0, size);
    return ptr;
}

void arena_free(Arena *a) {
    free(a->buf);
    a->buf = NULL;
    a->cap = 0;
    a->used = 0;
}
#ifndef MCP_CORE_ARENA_H
#define MCP_CORE_ARENA_H

#include <stddef.h>

typedef struct arena_block {
    struct arena_block *next;
    size_t cap;
    size_t used;
    unsigned char data[];
} arena_block_t;

typedef struct {
    arena_block_t *head;
    size_t default_block_size;
} arena_t;

void arena_init(arena_t *a, size_t block_size);
void arena_destroy(arena_t *a);
void *arena_alloc(arena_t *a, size_t size);
void *arena_calloc(arena_t *a, size_t count, size_t size);
char *arena_strdup(arena_t *a, const char *s);
char *arena_strndup(arena_t *a, const char *s, size_t n);
char *arena_sprintf(arena_t *a, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#endif

#include "core/arena.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t align8(size_t n) {
    return (n + 7u) & ~7u;
}

void arena_init(arena_t *a, size_t block_size) {
    a->head = nullptr;
    a->default_block_size = block_size > 0 ? block_size : 16384;
}

void arena_destroy(arena_t *a) {
    arena_block_t *b = a->head;
    while (b) {
        arena_block_t *next = b->next;
        free(b);
        b = next;
    }
    a->head = nullptr;
}

void *arena_alloc(arena_t *a, size_t size) {
    size_t aligned = align8(size == 0 ? 1 : size);
    if (!a->head || a->head->cap - a->head->used < aligned) {
        size_t cap = a->default_block_size;
        if (aligned > cap) {
            cap = aligned;
        }
        arena_block_t *b = malloc(sizeof(arena_block_t) + cap);
        if (!b) {
            return nullptr;
        }
        b->next = a->head;
        b->cap = cap;
        b->used = 0;
        a->head = b;
    }
    void *ptr = a->head->data + a->head->used;
    a->head->used += aligned;
    return ptr;
}

void *arena_calloc(arena_t *a, size_t count, size_t size) {
    if (count != 0 && size > SIZE_MAX / count) {
        return nullptr;
    }
    size_t total = count * size;
    void *ptr = arena_alloc(a, total);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

char *arena_strdup(arena_t *a, const char *s) {
    if (!s) {
        return nullptr;
    }
    return arena_strndup(a, s, strlen(s));
}

char *arena_strndup(arena_t *a, const char *s, size_t n) {
    if (!s) {
        return nullptr;
    }
    char *copy = arena_alloc(a, n + 1);
    if (!copy) {
        return nullptr;
    }
    memcpy(copy, s, n);
    copy[n] = '\0';
    return copy;
}

char *arena_sprintf(arena_t *a, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int needed = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (needed < 0) {
        va_end(ap2);
        return nullptr;
    }
    char *buf = arena_alloc(a, (size_t)needed + 1);
    if (!buf) {
        va_end(ap2);
        return nullptr;
    }
    vsnprintf(buf, (size_t)needed + 1, fmt, ap2);
    va_end(ap2);
    return buf;
}

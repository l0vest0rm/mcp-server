#ifndef MCP_CORE_STRBUF_H
#define MCP_CORE_STRBUF_H

#include "core/arena.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} strbuf_t;

void sb_init(strbuf_t *sb);
void sb_free(strbuf_t *sb);
void sb_reset(strbuf_t *sb);
bool sb_reserve(strbuf_t *sb, size_t extra);
bool sb_append(strbuf_t *sb, const char *data, size_t len);
bool sb_append_str(strbuf_t *sb, const char *s);
bool sb_append_char(strbuf_t *sb, char c);
bool sb_appendf(strbuf_t *sb, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
bool sb_append_html_escaped(strbuf_t *sb, const char *s);
bool sb_append_url_encoded(strbuf_t *sb, const char *s);

typedef struct {
    const char *key;
    const char *val;
} kv_pair_t;

typedef struct {
    kv_pair_t *items;
    size_t count;
    size_t cap;
} kv_list_t;

char *url_decode_arena(arena_t *a, const char *s, size_t len, bool plus_as_space);
bool parse_urlencoded(arena_t *a, const char *s, size_t len, bool plus_as_space, kv_list_t *out);
const char *kv_get(const kv_list_t *list, const char *key);

#endif

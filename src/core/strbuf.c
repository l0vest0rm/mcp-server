#include "core/strbuf.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sb_init(strbuf_t *sb) {
    sb->data = nullptr;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(strbuf_t *sb) {
    free(sb->data);
    sb->data = nullptr;
    sb->len = 0;
    sb->cap = 0;
}

void sb_reset(strbuf_t *sb) {
    sb->len = 0;
    if (sb->data) {
        sb->data[0] = '\0';
    }
}

bool sb_reserve(strbuf_t *sb, size_t extra) {
    if (extra > SIZE_MAX - sb->len - 1) {
        return false;
    }
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) {
        return true;
    }
    size_t new_cap = sb->cap ? sb->cap : 256;
    while (new_cap < needed) {
        if (new_cap > SIZE_MAX / 2) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    char *p = realloc(sb->data, new_cap);
    if (!p) {
        return false;
    }
    sb->data = p;
    sb->cap = new_cap;
    return true;
}

bool sb_append(strbuf_t *sb, const char *data, size_t len) {
    if (len == 0) {
        if (!sb->data && !sb_reserve(sb, 1)) {
            return false;
        }
        sb->data[sb->len] = '\0';
        return true;
    }
    if (!sb_reserve(sb, len)) {
        return false;
    }
    memcpy(sb->data + sb->len, data, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
    return true;
}

bool sb_append_str(strbuf_t *sb, const char *s) {
    if (!s) {
        return true;
    }
    return sb_append(sb, s, strlen(s));
}

bool sb_append_char(strbuf_t *sb, char c) {
    return sb_append(sb, &c, 1);
}

bool sb_appendf(strbuf_t *sb, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int needed = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (needed < 0) {
        va_end(ap2);
        return false;
    }
    if (!sb_reserve(sb, (size_t)needed)) {
        va_end(ap2);
        return false;
    }
    vsnprintf(sb->data + sb->len, (size_t)needed + 1, fmt, ap2);
    va_end(ap2);
    sb->len += (size_t)needed;
    return true;
}

bool sb_append_html_escaped(strbuf_t *sb, const char *s) {
    if (!s) {
        return true;
    }
    for (const char *p = s; *p; p++) {
        switch (*p) {
        case '&':
            if (!sb_append_str(sb, "&amp;")) return false;
            break;
        case '"':
            if (!sb_append_str(sb, "&quot;")) return false;
            break;
        case '<':
            if (!sb_append_str(sb, "&lt;")) return false;
            break;
        case '>':
            if (!sb_append_str(sb, "&gt;")) return false;
            break;
        default:
            if (!sb_append_char(sb, *p)) return false;
            break;
        }
    }
    return true;
}

bool sb_append_url_encoded(strbuf_t *sb, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    if (!s) {
        return true;
    }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            if (!sb_append_char(sb, (char)c)) return false;
        } else {
            char enc[3] = {'%', hex[c >> 4], hex[c & 0x0f]};
            if (!sb_append(sb, enc, 3)) return false;
        }
    }
    return true;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

char *url_decode_arena(arena_t *a, const char *s, size_t len, bool plus_as_space) {
    char *out = arena_alloc(a, len + 1);
    if (!out) {
        return nullptr;
    }
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out[j++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        } else if (plus_as_space && s[i] == '+') {
            out[j++] = ' ';
            continue;
        }
        out[j++] = s[i];
    }
    out[j] = '\0';
    return out;
}

bool parse_urlencoded(arena_t *a, const char *s, size_t len, bool plus_as_space, kv_list_t *out) {
    out->items = nullptr;
    out->count = 0;
    out->cap = 0;
    if (!s || len == 0) {
        return true;
    }
    size_t max_pairs = 1;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '&') max_pairs++;
    }
    out->items = arena_calloc(a, max_pairs, sizeof(kv_pair_t));
    if (!out->items) {
        return false;
    }
    out->cap = max_pairs;

    size_t start = 0;
    while (start <= len) {
        size_t end = start;
        while (end < len && s[end] != '&') end++;
        if (end > start) {
            size_t eq = start;
            while (eq < end && s[eq] != '=') eq++;
            char *k = url_decode_arena(a, s + start, eq - start, plus_as_space);
            char *v = (eq < end)
                ? url_decode_arena(a, s + eq + 1, end - (eq + 1), plus_as_space)
                : arena_strdup(a, "");
            if (!k || !v) return false;
            out->items[out->count].key = k;
            out->items[out->count].val = v;
            out->count++;
        }
        if (end == len) break;
        start = end + 1;
    }
    return true;
}

const char *kv_get(const kv_list_t *list, const char *key) {
    if (!list || !key) return nullptr;
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].key, key) == 0) {
            return list->items[i].val;
        }
    }
    return nullptr;
}

#include "exec/registry.h"
#include "core/crypto.h"
#include "core/strbuf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *xstrdup(const char *s) {
    if (!s) return nullptr;
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (!p) return nullptr;
    memcpy(p, s, n + 1);
    return p;
}

tool_snapshot_t *tool_snapshot_new(void) {
    tool_snapshot_t *snap = calloc(1, sizeof(tool_snapshot_t));
    if (!snap) return nullptr;
    atomic_init(&snap->refcount, 1);
    return snap;
}

void tool_snapshot_retain(tool_snapshot_t *snap) {
    if (snap) atomic_fetch_add(&snap->refcount, 1);
}

void tool_snapshot_release(tool_snapshot_t *snap) {
    if (!snap) return;
    if (atomic_fetch_sub(&snap->refcount, 1) == 1) {
        for (size_t i = 0; i < snap->count; i++) {
            tool_entry_t *e = &snap->entries[i];
            free(e->name);
            free(e->title);
            free(e->description);
            for (size_t k = 0; k < e->keywords_count; k++) {
                free(e->keywords[k]);
            }
            free(e->keywords);
            free(e->input_schema_json);
            free(e->output_schema_json);
            free(e->provider_id);
            free(e->toolkit_summary);
            free(e->upstream_name);
        }
        free(snap->entries);
        free(snap);
    }
}

bool tool_snapshot_add_ex(tool_snapshot_t *snap,
                          const char *name,
                          const char *title,
                          const char *description,
                          const char *const *keywords,
                          size_t keywords_count,
                          const char *input_schema_json,
                          const char *output_schema_json,
                          tool_kind_t kind,
                          tool_visibility_t visibility,
                          const char *provider_id,
                          const char *toolkit_summary,
                          const char *upstream_name,
                          builtin_tool_fn fn) {
    if (!snap || !name || !input_schema_json) return false;
    /* Disallow reserved meta-tool names and duplicates */
    if (strcmp(name, "search_tools") == 0 || strcmp(name, "call_tool") == 0) return false;
    if (tool_snapshot_find_by_name(snap, name) != nullptr) return false;

    if (snap->count == snap->cap) {
        size_t ncap = snap->cap ? snap->cap * 2 : 32;
        tool_entry_t *ne = realloc(snap->entries, ncap * sizeof(tool_entry_t));
        if (!ne) return false;
        snap->entries = ne;
        snap->cap = ncap;
    }

    tool_entry_t *e = &snap->entries[snap->count];
    memset(e, 0, sizeof(*e));
    e->name = xstrdup(name);
    e->title = xstrdup(title ? title : name);
    e->description = xstrdup(description ? description : "");
    e->input_schema_json = xstrdup(input_schema_json);
    e->output_schema_json = output_schema_json ? xstrdup(output_schema_json) : nullptr;
    e->kind = kind;
    e->visibility = visibility;
    e->provider_id = provider_id ? xstrdup(provider_id) : nullptr;
    e->toolkit_summary = toolkit_summary ? xstrdup(toolkit_summary) : nullptr;
    e->upstream_name = upstream_name ? xstrdup(upstream_name) : nullptr;
    e->fn = fn;

    if (keywords && keywords_count > 0) {
        e->keywords = calloc(keywords_count, sizeof(char *));
        if (e->keywords) {
            for (size_t i = 0; i < keywords_count; i++) {
                if (keywords[i] && keywords[i][0]) {
                    e->keywords[e->keywords_count++] = xstrdup(keywords[i]);
                }
            }
        }
    }

    /* Compute deterministic tool_ref: tr_v1_<sha256(name + schema + kind + provider)> */
    strbuf_t ref_in;
    sb_init(&ref_in);
    sb_appendf(&ref_in, "v1|%s|%d|%s|%s|%s",
               e->name, (int)e->kind,
               e->provider_id ? e->provider_id : "",
               e->input_schema_json,
               e->output_schema_json ? e->output_schema_json : "");
    char digest[65];
    crypto_sha256_hex(ref_in.data, ref_in.len, digest);
    sb_free(&ref_in);
    snprintf(e->tool_ref, sizeof(e->tool_ref), "tr_v1_%s", digest);

    snap->count++;
    return true;
}

bool tool_snapshot_add(tool_snapshot_t *snap,
                       const char *name,
                       const char *title,
                       const char *description,
                       const char *const *keywords,
                       size_t keywords_count,
                       const char *input_schema_json,
                       const char *output_schema_json,
                       tool_kind_t kind,
                       const char *provider_id,
                       const char *upstream_name,
                       builtin_tool_fn fn) {
    return tool_snapshot_add_ex(snap, name, title, description, keywords, keywords_count,
                                input_schema_json, output_schema_json, kind, TOOL_VIS_ALL,
                                provider_id, nullptr, upstream_name, fn);
}

static int cmp_entry(const void *a, const void *b) {
    const tool_entry_t *ea = (const tool_entry_t *)a;
    const tool_entry_t *eb = (const tool_entry_t *)b;
    return strcmp(ea->name, eb->name);
}

void tool_snapshot_finalize(tool_snapshot_t *snap) {
    if (!snap) return;
    if (snap->count > 1) {
        qsort(snap->entries, snap->count, sizeof(tool_entry_t), cmp_entry);
    }
    strbuf_t gen_in;
    sb_init(&gen_in);
    for (size_t i = 0; i < snap->count; i++) {
        sb_appendf(&gen_in, "%s:%s\n", snap->entries[i].name, snap->entries[i].tool_ref);
    }
    crypto_sha256_hex(gen_in.data ? gen_in.data : "", gen_in.len, snap->generation);
    sb_free(&gen_in);
}

bool tool_visible_on_plane(const tool_entry_t *entry, mcp_plane_t plane, bool local_include_public) {
    if (!entry) return false;
    if (plane == MCP_PLANE_PUBLIC) {
        return entry->visibility == TOOL_VIS_PUBLIC || entry->visibility == TOOL_VIS_ALL;
    }
    /* MCP_PLANE_LOCAL */
    if (entry->visibility == TOOL_VIS_LOCAL || entry->visibility == TOOL_VIS_ALL) return true;
    return local_include_public;
}

size_t tool_snapshot_stats_for_plane(const tool_snapshot_t *snap, mcp_plane_t plane,
                                     bool local_include_public, char out_gen[65]) {
    if (!snap) {
        if (out_gen) crypto_sha256_hex("", 0, out_gen);
        return 0;
    }
    strbuf_t gen_in;
    if (out_gen) sb_init(&gen_in);
    size_t count = 0;
    for (size_t i = 0; i < snap->count; i++) {
        if (!tool_visible_on_plane(&snap->entries[i], plane, local_include_public)) continue;
        count++;
        if (out_gen) {
            sb_appendf(&gen_in, "%s:%s\n", snap->entries[i].name, snap->entries[i].tool_ref);
        }
    }
    if (out_gen) {
        crypto_sha256_hex(gen_in.data ? gen_in.data : "", gen_in.len, out_gen);
        sb_free(&gen_in);
    }
    return count;
}

const tool_entry_t *tool_snapshot_find_by_name(const tool_snapshot_t *snap, const char *name) {
    if (!snap || !name) return nullptr;
    for (size_t i = 0; i < snap->count; i++) {
        if (strcmp(snap->entries[i].name, name) == 0) {
            return &snap->entries[i];
        }
    }
    return nullptr;
}

const tool_entry_t *tool_snapshot_find_by_ref(const tool_snapshot_t *snap, const char *tool_ref) {
    if (!snap || !tool_ref) return nullptr;
    for (size_t i = 0; i < snap->count; i++) {
        if (strcmp(snap->entries[i].tool_ref, tool_ref) == 0) {
            return &snap->entries[i];
        }
    }
    return nullptr;
}

void tool_registry_init(tool_registry_t *reg) {
    pthread_mutex_init(&reg->mu, nullptr);
    reg->current = tool_snapshot_new();
    tool_snapshot_finalize(reg->current);
}

void tool_registry_destroy(tool_registry_t *reg) {
    pthread_mutex_lock(&reg->mu);
    tool_snapshot_release(reg->current);
    reg->current = nullptr;
    pthread_mutex_unlock(&reg->mu);
    pthread_mutex_destroy(&reg->mu);
}

void tool_registry_swap(tool_registry_t *reg, tool_snapshot_t *next) {
    if (!next) return;
    tool_snapshot_finalize(next);
    pthread_mutex_lock(&reg->mu);
    tool_snapshot_t *old = reg->current;
    reg->current = next;
    pthread_mutex_unlock(&reg->mu);
    tool_snapshot_release(old);
}

tool_snapshot_t *tool_registry_get(tool_registry_t *reg) {
    pthread_mutex_lock(&reg->mu);
    tool_snapshot_t *snap = reg->current;
    tool_snapshot_retain(snap);
    pthread_mutex_unlock(&reg->mu);
    return snap;
}

tool_exec_result_t tool_ok_json(arena_t *a, yyjson_mut_doc *structured_doc) {
    tool_exec_result_t res = { .result_json = nullptr, .is_error = false };
    char *text_json = yyjson_mut_write(structured_doc, 0, nullptr);
    if (!text_json) {
        return tool_err_json(a, "serialization_failed", "failed to serialize tool result");
    }

    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, root);

    yyjson_mut_val *content = yyjson_mut_arr(out);
    yyjson_mut_val *item = yyjson_mut_obj(out);
    yyjson_mut_obj_add_str(out, item, "type", "text");
    yyjson_mut_obj_add_strcpy(out, item, "text", text_json);
    yyjson_mut_arr_append(content, item);
    yyjson_mut_obj_add_val(out, root, "content", content);

    yyjson_doc *parsed = yyjson_read(text_json, strlen(text_json), 0);
    if (parsed && yyjson_is_obj(yyjson_doc_get_root(parsed))) {
        yyjson_mut_obj_add_val(out, root, "structuredContent",
                               yyjson_val_mut_copy(out, yyjson_doc_get_root(parsed)));
    }
    if (parsed) yyjson_doc_free(parsed);
    yyjson_mut_obj_add_bool(out, root, "isError", false);

    char *final_json = yyjson_mut_write(out, 0, nullptr);
    res.result_json = arena_strdup(a, final_json ? final_json : "{\"content\":[],\"isError\":false}");
    free(final_json);
    free(text_json);
    yyjson_mut_doc_free(out);
    return res;
}

tool_exec_result_t tool_err_json(arena_t *a, const char *code, const char *message) {
    tool_exec_result_t res = { .result_json = nullptr, .is_error = true };
    yyjson_mut_doc *payload = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *proot = yyjson_mut_obj(payload);
    yyjson_mut_doc_set_root(payload, proot);
    yyjson_mut_obj_add_str(payload, proot, "error", code ? code : "tool_error");
    yyjson_mut_obj_add_str(payload, proot, "message", message ? message : "tool execution failed");
    char *text_json = yyjson_mut_write(payload, 0, nullptr);
    yyjson_mut_doc_free(payload);

    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, root);
    yyjson_mut_val *content = yyjson_mut_arr(out);
    yyjson_mut_val *item = yyjson_mut_obj(out);
    yyjson_mut_obj_add_str(out, item, "type", "text");
    yyjson_mut_obj_add_strcpy(out, item, "text", text_json ? text_json : "{\"error\":\"tool_error\"}");
    yyjson_mut_arr_append(content, item);
    yyjson_mut_obj_add_val(out, root, "content", content);
    yyjson_mut_obj_add_bool(out, root, "isError", true);

    char *final_json = yyjson_mut_write(out, 0, nullptr);
    res.result_json = arena_strdup(a, final_json ? final_json : "{\"content\":[],\"isError\":true}");
    free(final_json);
    free(text_json);
    yyjson_mut_doc_free(out);
    return res;
}

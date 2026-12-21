#include "mcp/discovery.h"
#include "core/crypto.h"
#include "core/strbuf.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

bool principal_allows_tool(const oauth_principal_t *p, const char *tool_name) {
    if (!p || !p->scoped) return true;
    for (size_t i = 0; i < p->allowed_tools_count; i++) {
        if (strcmp(p->allowed_tools[i], tool_name) == 0) return true;
    }
    return false;
}

bool principal_can_access_tool(const mcp_config_t *cfg, const oauth_principal_t *p, const tool_entry_t *e) {
    if (!e) return false;
    mcp_plane_t plane = p ? p->plane : MCP_PLANE_PUBLIC;
    bool local_inc_pub = cfg ? cfg->local_listener.include_public_tools : true;
    if (!tool_visible_on_plane(e, plane, local_inc_pub)) return false;
    return principal_allows_tool(p, e->name);
}

typedef struct {
    const char *id;
    const char *summary;
    size_t count;
} toolkit_bucket_t;

char *mcp_build_l0_toolkit_index(arena_t *a,
                                 const mcp_config_t *cfg,
                                 const tool_snapshot_t *snap,
                                 const oauth_principal_t *principal) {
    if (!snap || snap->count == 0) return arena_strdup(a, "");
    toolkit_bucket_t buckets[64];
    size_t bcount = 0;

    for (size_t i = 0; i < snap->count; i++) {
        const tool_entry_t *e = &snap->entries[i];
        if (!principal_can_access_tool(cfg, principal, e)) continue;
        const char *tk = e->provider_id ? e->provider_id : "builtin";
        size_t found = bcount;
        for (size_t b = 0; b < bcount; b++) {
            if (strcmp(buckets[b].id, tk) == 0) {
                found = b;
                break;
            }
        }
        if (found == bcount) {
            if (bcount >= 64) continue;
            buckets[bcount].id = tk;
            buckets[bcount].summary = e->toolkit_summary;
            buckets[bcount].count = 1;
            bcount++;
        } else {
            buckets[found].count++;
            if (!buckets[found].summary && e->toolkit_summary) {
                buckets[found].summary = e->toolkit_summary;
            }
        }
    }

    if (bcount == 0) return arena_strdup(a, "");

    strbuf_t sb;
    sb_init(&sb);
    sb_append_str(&sb, "Available toolkits (use search_tools with toolkit/query, then detail=\"schema\" before call_tool):");
    for (size_t b = 0; b < bcount; b++) {
        if (buckets[b].summary && buckets[b].summary[0]) {
            sb_appendf(&sb, "\n- %s: %s (%zu tools)", buckets[b].id, buckets[b].summary, buckets[b].count);
        } else {
            sb_appendf(&sb, "\n- %s (%zu tools)", buckets[b].id, buckets[b].count);
        }
    }
    char *out = arena_strdup(a, sb.data ? sb.data : "");
    sb_free(&sb);
    return out;
}

/* Normalize ASCII lowercase and map '_' and '-' to ' ' for lexical matching */
static char *normalize_text(arena_t *a, const char *s) {
    if (!s) return arena_strdup(a, "");
    size_t n = strlen(s);
    char *out = arena_alloc(a, n + 1);
    if (!out) return nullptr;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '_' || c == '-') out[i] = ' ';
        else if (c < 128) out[i] = (char)tolower(c);
        else out[i] = (char)c;
    }
    out[n] = '\0';
    return out;
}

typedef struct {
    const tool_entry_t *entry;
    int score;
} ranked_tool_t;

static int cmp_ranked(const void *a, const void *b) {
    const ranked_tool_t *ra = (const ranked_tool_t *)a;
    const ranked_tool_t *rb = (const ranked_tool_t *)b;
    if (rb->score != ra->score) return rb->score - ra->score;
    return strcmp(ra->entry->name, rb->entry->name);
}

static int score_tool(arena_t *a, const tool_entry_t *e, const char *norm_query,
                      char **terms, size_t term_count) {
    if (term_count == 0) return 10;

    char *n_name = normalize_text(a, e->name);
    char *n_title = normalize_text(a, e->title);
    char *n_desc = normalize_text(a, e->description);

    int score = 0;
    if (strcmp(n_name, norm_query) == 0) score += 1000;
    else if (strncmp(n_name, norm_query, strlen(norm_query)) == 0) score += 500;

    for (size_t k = 0; k < e->keywords_count; k++) {
        char *n_kw = normalize_text(a, e->keywords[k]);
        if (strcmp(n_kw, norm_query) == 0) {
            score += 400;
            break;
        }
    }

    /* Multi-term AND: every term must match somewhere in name, keywords, title, description, or schema */
    for (size_t t = 0; t < term_count; t++) {
        const char *term = terms[t];
        int tscore = 0;
        if (strstr(n_name, term)) tscore += 100;
        if (strstr(n_title, term)) tscore += 60;
        for (size_t k = 0; k < e->keywords_count; k++) {
            char *n_kw = normalize_text(a, e->keywords[k]);
            if (strstr(n_kw, term)) {
                tscore += 80;
                break;
            }
        }
        if (strstr(n_desc, term)) tscore += 20;
        if (tscore == 0 && e->input_schema_json && strcasestr(e->input_schema_json, term)) {
            tscore += 10;
        }
        if (tscore == 0) return 0;
        score += tscore;
    }
    return score;
}

static size_t decode_cursor_offset(const mcp_config_t *cfg, const char *cursor, const char *gen) {
    if (!cursor || !cursor[0]) return 0;
    yyjson_doc *doc = oauth_verify_token(cfg, cursor);
    if (!doc) return 0;
    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *g = yyjson_obj_get(root, "gen");
    yyjson_val *off = yyjson_obj_get(root, "offset");
    size_t res = 0;
    if (g && yyjson_is_str(g) && strcmp(yyjson_get_str(g), gen) == 0 &&
        off && yyjson_is_uint(off)) {
        res = (size_t)yyjson_get_uint(off);
    }
    yyjson_doc_free(doc);
    return res;
}

static char *encode_cursor(arena_t *a, const mcp_config_t *cfg, const char *gen, size_t offset) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "gen", gen);
    yyjson_mut_obj_add_uint(doc, root, "offset", offset);
    char *tok = oauth_sign_token(a, cfg, doc, 300);
    yyjson_mut_doc_free(doc);
    return tok;
}

char *mcp_search_tools_json(arena_t *a,
                            const mcp_config_t *cfg,
                            const tool_snapshot_t *snap,
                            const oauth_principal_t *principal,
                            yyjson_val *args) {
    const char *query = nullptr;
    const char *toolkit = nullptr;
    const char *detail = "summary";
    const char *cursor = nullptr;
    size_t limit = 3;
    yyjson_val *names_arr = nullptr;

    if (args && yyjson_is_obj(args)) {
        yyjson_val *qv = yyjson_obj_get(args, "query");
        if (qv && yyjson_is_str(qv)) query = yyjson_get_str(qv);
        yyjson_val *tkv = yyjson_obj_get(args, "toolkit");
        if (tkv && yyjson_is_str(tkv) && yyjson_get_str(tkv)[0]) toolkit = yyjson_get_str(tkv);
        yyjson_val *dv = yyjson_obj_get(args, "detail");
        if (dv && yyjson_is_str(dv)) detail = yyjson_get_str(dv);
        yyjson_val *cv = yyjson_obj_get(args, "cursor");
        if (cv && yyjson_is_str(cv)) cursor = yyjson_get_str(cv);
        yyjson_val *lv = yyjson_obj_get(args, "limit");
        if (lv && yyjson_is_uint(lv)) {
            limit = (size_t)yyjson_get_uint(lv);
            if (limit < 1) limit = 1;
            if (limit > 20) limit = 20;
        }
        yyjson_val *nv = yyjson_obj_get(args, "names");
        if (nv && yyjson_is_arr(nv) && yyjson_arr_size(nv) > 0) names_arr = nv;
    }

    bool include_schema = (strcmp(detail, "schema") == 0);
    ranked_tool_t *ranked = arena_calloc(a, snap->count > 0 ? snap->count : 1, sizeof(ranked_tool_t));
    size_t rcount = 0;

    if (names_arr) {
        size_t i, m;
        yyjson_val *nv;
        yyjson_arr_foreach(names_arr, i, m, nv) {
            if (!yyjson_is_str(nv)) continue;
            const tool_entry_t *e = tool_snapshot_find_by_name(snap, yyjson_get_str(nv));
            if (e && principal_can_access_tool(cfg, principal, e)) {
                const char *etk = e->provider_id ? e->provider_id : "builtin";
                if (toolkit && strcasecmp(etk, toolkit) != 0) continue;
                ranked[rcount].entry = e;
                ranked[rcount].score = 1000;
                rcount++;
            }
        }
    } else {
        char *norm_q = normalize_text(a, query ? query : "");
        char *terms[32];
        size_t tcount = 0;
        char *p = norm_q;
        while (*p && tcount < 32) {
            while (*p && isspace((unsigned char)*p)) p++;
            if (!*p) break;
            char *start = p;
            while (*p && !isspace((unsigned char)*p)) p++;
            terms[tcount++] = arena_strndup(a, start, (size_t)(p - start));
        }
        for (size_t i = 0; i < snap->count; i++) {
            const tool_entry_t *e = &snap->entries[i];
            if (!principal_can_access_tool(cfg, principal, e)) continue;
            const char *etk = e->provider_id ? e->provider_id : "builtin";
            if (toolkit && strcasecmp(etk, toolkit) != 0) continue;
            int sc = score_tool(a, e, norm_q, terms, tcount);
            if (sc > 0) {
                ranked[rcount].entry = e;
                ranked[rcount].score = sc;
                rcount++;
            }
        }
        if (rcount > 1) {
            qsort(ranked, rcount, sizeof(ranked_tool_t), cmp_ranked);
        }
    }

    char plane_gen[65];
    tool_snapshot_stats_for_plane(snap, principal ? principal->plane : MCP_PLANE_PUBLIC,
                                  cfg ? cfg->local_listener.include_public_tools : true, plane_gen);

    size_t offset = decode_cursor_offset(cfg, cursor, plane_gen);
    if (offset > rcount) offset = rcount;
    size_t end = offset + limit;
    if (end > rcount) end = rcount;

    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, root);
    yyjson_mut_obj_add_str(out, root, "kind", "search");

    yyjson_mut_val *arr = yyjson_mut_arr(out);
    for (size_t i = offset; i < end; i++) {
        const tool_entry_t *e = ranked[i].entry;
        yyjson_mut_val *item = yyjson_mut_obj(out);
        yyjson_mut_obj_add_str(out, item, "name", e->name);
        yyjson_mut_obj_add_str(out, item, "toolkit", e->provider_id ? e->provider_id : "builtin");
        yyjson_mut_obj_add_str(out, item, "tool_ref", e->tool_ref);
        yyjson_mut_obj_add_str(out, item, "title", e->title);
        yyjson_mut_obj_add_str(out, item, "description", e->description);
        if (include_schema) {
            yyjson_doc *sdoc = yyjson_read(e->input_schema_json, strlen(e->input_schema_json), 0);
            if (sdoc) {
                yyjson_mut_obj_add_val(out, item, "inputSchema",
                                       yyjson_val_mut_copy(out, yyjson_doc_get_root(sdoc)));
                yyjson_doc_free(sdoc);
            }
            if (e->output_schema_json) {
                yyjson_doc *odoc = yyjson_read(e->output_schema_json, strlen(e->output_schema_json), 0);
                if (odoc) {
                    yyjson_mut_obj_add_val(out, item, "outputSchema",
                                           yyjson_val_mut_copy(out, yyjson_doc_get_root(odoc)));
                    yyjson_doc_free(odoc);
                }
            }
        }
        yyjson_mut_arr_append(arr, item);
    }
    yyjson_mut_obj_add_val(out, root, "tools", arr);
    yyjson_mut_obj_add_strcpy(out, root, "view_revision", plane_gen);
    if (end < rcount) {
        char *nc = encode_cursor(a, cfg, plane_gen, end);
        yyjson_mut_obj_add_str(out, root, "next_cursor", nc);
    } else {
        yyjson_mut_obj_add_null(out, root, "next_cursor");
    }

    tool_exec_result_t res = tool_ok_json(a, out);
    yyjson_mut_doc_free(out);
    return res.result_json;
}

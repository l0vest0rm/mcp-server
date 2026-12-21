#include "core/config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
    if (!s) return nullptr;
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (!p) return nullptr;
    memcpy(p, s, n + 1);
    return p;
}

static char *read_file_all(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return nullptr;
    }
    long sz = ftell(f);
    if (sz < 0 || sz > 16 * 1024 * 1024) {
        fclose(f);
        return nullptr;
    }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return nullptr;
    }
    size_t nread = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (nread != (size_t)sz) {
        free(buf);
        return nullptr;
    }
    buf[sz] = '\0';
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static void merge_obj(yyjson_mut_doc *doc, yyjson_mut_val *base, yyjson_val *overlay) {
    if (!yyjson_mut_is_obj(base) || !yyjson_is_obj(overlay)) return;
    yyjson_val *k, *v;
    yyjson_obj_iter it = yyjson_obj_iter_with(overlay);
    while ((k = yyjson_obj_iter_next(&it)) != nullptr) {
        v = yyjson_obj_iter_get_val(k);
        const char *key = yyjson_get_str(k);
        yyjson_mut_val *existing = yyjson_mut_obj_get(base, key);
        if (existing && yyjson_mut_is_obj(existing) && yyjson_is_obj(v)) {
            merge_obj(doc, existing, v);
        } else {
            yyjson_mut_val *copied = yyjson_val_mut_copy(doc, v);
            yyjson_mut_val *kcopy = yyjson_mut_strcpy(doc, key);
            yyjson_mut_obj_replace(base, kcopy, copied);
            if (!existing) {
                yyjson_mut_obj_add(base, kcopy, copied);
            }
        }
    }
}

static const char *get_str_or(yyjson_mut_val *obj, const char *key, const char *def) {
    yyjson_mut_val *v = yyjson_mut_obj_get(obj, key);
    if (v && yyjson_mut_is_str(v)) return yyjson_mut_get_str(v);
    return def;
}

static uint64_t get_u64_or(yyjson_mut_val *obj, const char *key, uint64_t def) {
    yyjson_mut_val *v = yyjson_mut_obj_get(obj, key);
    if (v && yyjson_mut_is_uint(v)) return yyjson_mut_get_uint(v);
    if (v && yyjson_mut_is_sint(v) && yyjson_mut_get_sint(v) >= 0) return (uint64_t)yyjson_mut_get_sint(v);
    return def;
}

static bool get_bool_or(yyjson_mut_val *obj, const char *key, bool def) {
    yyjson_mut_val *v = yyjson_mut_obj_get(obj, key);
    if (v && yyjson_mut_is_bool(v)) return yyjson_mut_get_bool(v);
    return def;
}

bool config_load(const char *config_path, const char *secrets_path, mcp_config_t *out, char *errbuf, size_t errcap) {
    memset(out, 0, sizeof(*out));
    size_t base_len = 0;
    char *base_raw = read_file_all(config_path, &base_len);
    if (!base_raw) {
        snprintf(errbuf, errcap, "failed to read config '%s': %s", config_path, strerror(errno));
        return false;
    }

    yyjson_read_err rerr;
    yyjson_doc *base_doc = yyjson_read_opts(base_raw, base_len, 0, nullptr, &rerr);
    free(base_raw);
    if (!base_doc || !yyjson_is_obj(yyjson_doc_get_root(base_doc))) {
        snprintf(errbuf, errcap, "invalid JSON in config '%s': %s", config_path, rerr.msg ? rerr.msg : "root not object");
        if (base_doc) yyjson_doc_free(base_doc);
        return false;
    }

    yyjson_mut_doc *mdoc = yyjson_doc_mut_copy(base_doc, nullptr);
    yyjson_doc_free(base_doc);
    if (!mdoc) {
        snprintf(errbuf, errcap, "out of memory copying config JSON");
        return false;
    }
    yyjson_mut_val *root = yyjson_mut_doc_get_root(mdoc);

    if (secrets_path && secrets_path[0] != '\0') {
        size_t sec_len = 0;
        char *sec_raw = read_file_all(secrets_path, &sec_len);
        if (!sec_raw) {
            snprintf(errbuf, errcap, "failed to read secrets '%s': %s", secrets_path, strerror(errno));
            yyjson_mut_doc_free(mdoc);
            return false;
        }
        yyjson_doc *sec_doc = yyjson_read_opts(sec_raw, sec_len, 0, nullptr, &rerr);
        free(sec_raw);
        if (!sec_doc || !yyjson_is_obj(yyjson_doc_get_root(sec_doc))) {
            snprintf(errbuf, errcap, "invalid JSON in secrets '%s': %s", secrets_path, rerr.msg ? rerr.msg : "root not object");
            if (sec_doc) yyjson_doc_free(sec_doc);
            yyjson_mut_doc_free(mdoc);
            return false;
        }
        merge_obj(mdoc, root, yyjson_doc_get_root(sec_doc));
        yyjson_doc_free(sec_doc);
    }

    out->raw_doc = mdoc;
    out->listen_host = dup_str(get_str_or(root, "listenHost", "127.0.0.1"));
    out->listen_port = (uint16_t)get_u64_or(root, "listenPort", 8790);

    const char *origin = get_str_or(root, "publicOrigin", "http://127.0.0.1:8790");
    out->public_origin = dup_str(origin);
    size_t olen = strlen(out->public_origin);
    while (olen > 1 && out->public_origin[olen - 1] == '/') {
        out->public_origin[--olen] = '\0';
    }

    out->state_db = dup_str(get_str_or(root, "stateDb", "runtime/mcp.sqlite3"));
    out->oauth_owner_code = dup_str(get_str_or(root, "oauthOwnerCode", ""));
    out->oauth_signing_secret = dup_str(get_str_or(root, "oauthSigningSecret", ""));
    out->local_bearer_token = dup_str(get_str_or(root, "localBearerToken", ""));
    if (!out->oauth_owner_code[0] || !out->oauth_signing_secret[0]) {
        snprintf(errbuf, errcap, "oauthOwnerCode and oauthSigningSecret must be non-empty");
        config_free(out);
        return false;
    }

    const char *bvis = get_str_or(root, "builtinsVisibility", "all");
    out->builtins_visibility = TOOL_VIS_ALL;
    if (!config_parse_visibility(bvis, &out->builtins_visibility)) {
        snprintf(errbuf, errcap, "invalid builtinsVisibility '%s' (expected local|public|all)", bvis);
        config_free(out);
        return false;
    }

    yyjson_mut_val *ll = yyjson_mut_obj_get(root, "localListener");
    if (ll && yyjson_mut_is_obj(ll)) {
        out->local_listener.enabled = get_bool_or(ll, "enabled", false);
        out->local_listener.listen_host = dup_str(get_str_or(ll, "listenHost", "127.0.0.1"));
        out->local_listener.listen_port = (uint16_t)get_u64_or(ll, "listenPort", 8791);
        out->local_listener.auth_mode = dup_str(get_str_or(ll, "authMode", "static_token"));
        out->local_listener.default_profile = dup_str(get_str_or(ll, "defaultProfile", "compact"));
        out->local_listener.include_public_tools = get_bool_or(ll, "includePublicTools", true);
    } else {
        out->local_listener.enabled = false;
        out->local_listener.listen_host = dup_str("127.0.0.1");
        out->local_listener.listen_port = 8791;
        out->local_listener.auth_mode = dup_str("static_token");
        out->local_listener.default_profile = dup_str("compact");
        out->local_listener.include_public_tools = true;
    }

    if (out->local_listener.enabled) {
        if (strcmp(out->local_listener.listen_host, "127.0.0.1") != 0) {
            snprintf(errbuf, errcap, "localListener.listenHost must be '127.0.0.1' (got '%s')",
                     out->local_listener.listen_host);
            config_free(out);
            return false;
        }
        if (strcmp(out->local_listener.auth_mode, "static_token") == 0) {
            if (!out->local_bearer_token[0]) {
                snprintf(errbuf, errcap, "localBearerToken must be non-empty when localListener.authMode is 'static_token'");
                config_free(out);
                return false;
            }
        } else if (strcmp(out->local_listener.auth_mode, "none") != 0) {
            snprintf(errbuf, errcap, "invalid localListener.authMode '%s' (expected static_token|none)",
                     out->local_listener.auth_mode);
            config_free(out);
            return false;
        }
    }

    out->access_token_ttl_seconds = get_u64_or(root, "accessTokenTtlSeconds", 2592000);
    out->session_ttl_seconds = get_u64_or(root, "sessionTtlSeconds", 3600);
    out->audit_ttl_seconds = get_u64_or(root, "auditTtlSeconds", 604800);
    out->modern_protocol_enabled = get_bool_or(root, "modernProtocolEnabled", true);

    yyjson_mut_val *te = yyjson_mut_obj_get(root, "toolExposure");
    if (te && yyjson_mut_is_obj(te)) {
        out->compact_enabled = get_bool_or(te, "compactEnabled", true);
        out->default_profile = dup_str(get_str_or(te, "defaultProfile", "compact"));
        out->discovery_bytes = (size_t)get_u64_or(te, "discoveryBytes", 65536);
    } else {
        out->compact_enabled = true;
        out->default_profile = dup_str("compact");
        out->discovery_bytes = 65536;
    }

    out->max_request_bytes = (size_t)get_u64_or(root, "maxRequestBytes", 1048576);
    out->max_response_bytes = (size_t)get_u64_or(root, "maxResponseBytes", 16777216);
    out->worker_threads = (uint32_t)get_u64_or(root, "workerThreads", 8);
    if (out->worker_threads < 1) out->worker_threads = 1;
    if (out->worker_threads > 64) out->worker_threads = 64;
    out->sse_keepalive_seconds = (uint32_t)get_u64_or(root, "sseKeepaliveSeconds", 15);
    if (out->sse_keepalive_seconds < 1) out->sse_keepalive_seconds = 15;

    yyjson_mut_val *origins = yyjson_mut_obj_get(root, "allowedOrigins");
    if (origins && yyjson_mut_is_arr(origins)) {
        size_t n = yyjson_mut_arr_size(origins);
        if (n > 0) {
            out->allowed_origins = calloc(n, sizeof(char *));
            yyjson_mut_val *item;
            size_t idx, max;
            yyjson_mut_arr_foreach(origins, idx, max, item) {
                if (yyjson_mut_is_str(item)) {
                    out->allowed_origins[out->allowed_origins_count++] = dup_str(yyjson_mut_get_str(item));
                }
            }
        }
    }

    yyjson_mut_val *projects = yyjson_mut_obj_get(root, "projects");
    if (projects && yyjson_mut_is_arr(projects)) {
        size_t n = yyjson_mut_arr_size(projects);
        if (n > 0) {
            out->projects = calloc(n, sizeof(mcp_project_cfg_t));
            yyjson_mut_val *item;
            size_t idx, max;
            yyjson_mut_arr_foreach(projects, idx, max, item) {
                if (!yyjson_mut_is_obj(item)) continue;
                const char *id = get_str_or(item, "id", nullptr);
                const char *path = get_str_or(item, "path", nullptr);
                if (!id || !path) continue;
                mcp_project_cfg_t *p = &out->projects[out->projects_count++];
                p->id = dup_str(id);
                p->path = dup_str(path);
                p->description = dup_str(get_str_or(item, "description", ""));
                p->allow_write = get_bool_or(item, "allowWrite", false);
                p->trusted_execution = get_bool_or(item, "trustedExecution", false);
            }
        }
    }

    yyjson_mut_val *wroots = yyjson_mut_obj_get(root, "workspaceRoots");
    if (wroots && yyjson_mut_is_arr(wroots)) {
        size_t n = yyjson_mut_arr_size(wroots);
        if (n > 0) {
            out->workspace_roots = calloc(n, sizeof(mcp_workspace_root_t));
            yyjson_mut_val *item;
            size_t idx, max;
            yyjson_mut_arr_foreach(wroots, idx, max, item) {
                if (!yyjson_mut_is_obj(item)) continue;
                const char *path = get_str_or(item, "path", nullptr);
                if (!path) continue;
                mcp_workspace_root_t *w = &out->workspace_roots[out->workspace_roots_count++];
                w->path = dup_str(path);
                w->allow_read = get_bool_or(item, "allowRead", true);
                w->allow_write = get_bool_or(item, "allowWrite", false);
            }
        }
    }

    yyjson_mut_val *aliases = yyjson_mut_obj_get(root, "executableAliases");
    if (aliases && yyjson_mut_is_obj(aliases)) {
        size_t n = yyjson_mut_obj_size(aliases);
        if (n > 0) {
            out->exec_aliases = calloc(n, sizeof(mcp_exec_alias_t));
            yyjson_mut_val *k, *v;
            size_t idx, max;
            yyjson_mut_obj_foreach(aliases, idx, max, k, v) {
                if (yyjson_mut_is_str(v)) {
                    mcp_exec_alias_t *ea = &out->exec_aliases[out->exec_aliases_count++];
                    ea->alias = dup_str(yyjson_mut_get_str(k));
                    ea->path = dup_str(yyjson_mut_get_str(v));
                }
            }
        }
    }

    return true;
}

void config_free(mcp_config_t *cfg) {
    if (!cfg) return;
    free(cfg->listen_host);
    free(cfg->public_origin);
    free(cfg->state_db);
    free(cfg->oauth_owner_code);
    free(cfg->oauth_signing_secret);
    free(cfg->local_bearer_token);
    free(cfg->default_profile);
    free(cfg->local_listener.listen_host);
    free(cfg->local_listener.auth_mode);
    free(cfg->local_listener.default_profile);
    for (size_t i = 0; i < cfg->allowed_origins_count; i++) {
        free(cfg->allowed_origins[i]);
    }
    free(cfg->allowed_origins);
    for (size_t i = 0; i < cfg->projects_count; i++) {
        free(cfg->projects[i].id);
        free(cfg->projects[i].path);
        free(cfg->projects[i].description);
    }
    free(cfg->projects);
    for (size_t i = 0; i < cfg->workspace_roots_count; i++) {
        free(cfg->workspace_roots[i].path);
    }
    free(cfg->workspace_roots);
    for (size_t i = 0; i < cfg->exec_aliases_count; i++) {
        free(cfg->exec_aliases[i].alias);
        free(cfg->exec_aliases[i].path);
    }
    free(cfg->exec_aliases);
    if (cfg->raw_doc) {
        yyjson_mut_doc_free(cfg->raw_doc);
    }
    memset(cfg, 0, sizeof(*cfg));
}

bool config_origin_allowed(const mcp_config_t *cfg, const char *origin) {
    if (!origin || origin[0] == '\0') return true;
    if (strcmp(origin, cfg->public_origin) == 0) return true;
    for (size_t i = 0; i < cfg->allowed_origins_count; i++) {
        if (strcmp(origin, cfg->allowed_origins[i]) == 0) return true;
    }
    return false;
}

bool config_parse_visibility(const char *s, tool_visibility_t *out) {
    if (!s || !s[0] || !out) return false;
    if (strcmp(s, "local") == 0) { *out = TOOL_VIS_LOCAL; return true; }
    if (strcmp(s, "public") == 0) { *out = TOOL_VIS_PUBLIC; return true; }
    if (strcmp(s, "all") == 0) { *out = TOOL_VIS_ALL; return true; }
    return false;
}

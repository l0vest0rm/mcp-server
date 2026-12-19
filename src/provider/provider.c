#include "provider/provider.h"
#include "core/log.h"
#include "core/strbuf.h"

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <yyjson.h>

extern char **environ;

typedef struct {
    char *id;
    tool_kind_t kind;
    bool enabled;
    char *url;
    char *bearer_token_file;
    char *command_alias;
    char **args;
    size_t args_count;
    char *tool_name; /* for fileTransform */
    char *description;
    uint64_t startup_timeout_ms;
    uint64_t call_timeout_ms;
    bool preserve_tool_names;
    yyjson_mut_val *tool_discovery_overlay; /* points into cfg->raw_doc */

    /* Runtime state for mcpStdio */
    pthread_mutex_t io_mu;
    pid_t pid;
    int stdin_fd;
    int stdout_fd;
} provider_item_t;

struct provider_manager {
    const mcp_config_t *cfg;
    tool_registry_t *registry;
    register_builtins_fn reg_builtins;
    provider_item_t *items;
    size_t count;

    atomic_bool stopping;
    bool bg_started;
    uint32_t interval_sec;
    pthread_t bg_thread;
};

static char *xstrdup(const char *s) {
    if (!s) return nullptr;
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static const char *find_exec_alias(const mcp_config_t *cfg, const char *alias) {
    if (!cfg || !alias) return nullptr;
    for (size_t i = 0; i < cfg->exec_aliases_count; i++) {
        if (strcmp(cfg->exec_aliases[i].alias, alias) == 0) {
            return cfg->exec_aliases[i].path;
        }
    }
    return nullptr;
}

static bool read_bearer_token(const char *path, char *out, size_t cap) {
    if (!path || !path[0]) return false;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 256) {
        close(fd);
        return false;
    }
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return false;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
        out[--n] = '\0';
    }
    return n > 0;
}

static size_t curl_sb_write(char *ptr, size_t size, size_t nmemb, void *userdata) {
    strbuf_t *sb = (strbuf_t *)userdata;
    size_t total = size * nmemb;
    if (sb->len + total > 16 * 1024 * 1024) return 0;
    sb_append(sb, ptr, total);
    return total;
}

static bool http_mcp_post(const provider_item_t *p, const char *req_json, uint64_t timeout_ms, strbuf_t *resp_out) {
    if (!p->url || strncmp(p->url, "http://127.0.0.1:", 17) != 0) {
        return false;
    }
    char token[256] = {};
    bool has_tok = p->bearer_token_file && read_bearer_token(p->bearer_token_file, token, sizeof(token));

    CURL *curl = curl_easy_init();
    if (!curl) return false;
    curl_easy_setopt(curl, CURLOPT_URL, p->url);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req_json);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(req_json));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_sb_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, resp_out);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 10000));

    struct curl_slist *hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    hdrs = curl_slist_append(hdrs, "MCP-Protocol-Version: 2025-06-18");
    if (has_tok) {
        char auth[320];
        snprintf(auth, sizeof(auth), "Authorization: Bearer %s", token);
        hdrs = curl_slist_append(hdrs, auth);
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return (rc == CURLE_OK && status >= 200 && status < 300);
}

static bool stdio_ensure_started(const mcp_config_t *cfg, provider_item_t *p) {
    if (p->pid > 0 && p->stdin_fd >= 0 && p->stdout_fd >= 0) return true;
    const char *exe = find_exec_alias(cfg, p->command_alias);
    if (!exe) {
        log_error("provider", "stdio provider '%s': unknown executableAlias '%s'",
                  p->id, p->command_alias ? p->command_alias : "");
        return false;
    }

    int in_pipe[2], out_pipe[2];
    if (pipe(in_pipe) != 0) return false;
    if (pipe(out_pipe) != 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        return false;
    }

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in_pipe[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&fa, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, in_pipe[0]);
    posix_spawn_file_actions_addclose(&fa, in_pipe[1]);
    posix_spawn_file_actions_addclose(&fa, out_pipe[0]);
    posix_spawn_file_actions_addclose(&fa, out_pipe[1]);

    char **argv = calloc(p->args_count + 2, sizeof(char *));
    argv[0] = (char *)exe;
    for (size_t i = 0; i < p->args_count; i++) argv[i + 1] = p->args[i];
    argv[p->args_count + 1] = nullptr;

    pid_t pid = 0;
    int rc = posix_spawn(&pid, exe, &fa, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    free(argv);
    close(in_pipe[0]);
    close(out_pipe[1]);
    if (rc != 0) {
        close(in_pipe[1]);
        close(out_pipe[0]);
        return false;
    }

    p->pid = pid;
    p->stdin_fd = in_pipe[1];
    p->stdout_fd = out_pipe[0];
    return true;
}

static bool stdio_rpc(const mcp_config_t *cfg, provider_item_t *p, const char *req_line,
                      uint64_t timeout_ms, strbuf_t *resp_line) {
    pthread_mutex_lock(&p->io_mu);
    if (!stdio_ensure_started(cfg, p)) {
        pthread_mutex_unlock(&p->io_mu);
        return false;
    }

    size_t rlen = strlen(req_line);
    if (write(p->stdin_fd, req_line, rlen) != (ssize_t)rlen || write(p->stdin_fd, "\n", 1) != 1) {
        pthread_mutex_unlock(&p->io_mu);
        return false;
    }

    int deadline_ms = (int)(timeout_ms > 0 ? timeout_ms : 15000);
    char ch;
    while (deadline_ms > 0) {
        struct pollfd pfd = { .fd = p->stdout_fd, .events = POLLIN };
        int pr = poll(&pfd, 1, deadline_ms);
        if (pr <= 0) break;
        ssize_t n = read(p->stdout_fd, &ch, 1);
        if (n <= 0) break;
        if (ch == '\n') {
            pthread_mutex_unlock(&p->io_mu);
            return resp_line->len > 0;
        }
        sb_append_char(resp_line, ch);
    }
    pthread_mutex_unlock(&p->io_mu);
    return false;
}

static void add_discovered_tools(tool_snapshot_t *snap, const provider_item_t *p, yyjson_val *tools_arr) {
    if (!tools_arr || !yyjson_is_arr(tools_arr)) return;
    size_t idx, max;
    yyjson_val *t;
    yyjson_arr_foreach(tools_arr, idx, max, t) {
        if (!yyjson_is_obj(t)) continue;
        yyjson_val *nv = yyjson_obj_get(t, "name");
        yyjson_val *sv = yyjson_obj_get(t, "inputSchema");
        if (!nv || !yyjson_is_str(nv) || !sv || !yyjson_is_obj(sv)) continue;

        const char *up_name = yyjson_get_str(nv);
        char name_buf[256];
        if (p->preserve_tool_names) {
            snprintf(name_buf, sizeof(name_buf), "%s", up_name);
        } else {
            snprintf(name_buf, sizeof(name_buf), "%s_%s", p->id, up_name);
        }

        yyjson_val *tv = yyjson_obj_get(t, "title");
        yyjson_val *dv = yyjson_obj_get(t, "description");
        const char *title = (tv && yyjson_is_str(tv)) ? yyjson_get_str(tv) : name_buf;
        const char *desc = (dv && yyjson_is_str(dv)) ? yyjson_get_str(dv) : "";

        const char *kws[64];
        size_t kw_count = 0;

        /* Apply toolDiscovery overlay if configured */
        if (p->tool_discovery_overlay && yyjson_mut_is_obj(p->tool_discovery_overlay)) {
            yyjson_mut_val *ov = yyjson_mut_obj_get(p->tool_discovery_overlay, up_name);
            if (ov && yyjson_mut_is_obj(ov)) {
                yyjson_mut_val *ot = yyjson_mut_obj_get(ov, "title");
                yyjson_mut_val *od = yyjson_mut_obj_get(ov, "description");
                yyjson_mut_val *okw = yyjson_mut_obj_get(ov, "keywords");
                if (ot && yyjson_mut_is_str(ot)) title = yyjson_mut_get_str(ot);
                if (od && yyjson_mut_is_str(od)) desc = yyjson_mut_get_str(od);
                if (okw && yyjson_mut_is_arr(okw)) {
                    size_t ki, km;
                    yyjson_mut_val *kv;
                    yyjson_mut_arr_foreach(okw, ki, km, kv) {
                        if (yyjson_mut_is_str(kv) && kw_count < 64) {
                            kws[kw_count++] = yyjson_mut_get_str(kv);
                        }
                    }
                }
            }
        }

        char *in_schema = yyjson_val_write(sv, 0, nullptr);
        yyjson_val *ov_out = yyjson_obj_get(t, "outputSchema");
        char *out_schema = (ov_out && yyjson_is_obj(ov_out)) ? yyjson_val_write(ov_out, 0, nullptr) : nullptr;

        tool_snapshot_add(snap, name_buf, title, desc, kws, kw_count,
                          in_schema, out_schema, p->kind, p->id, up_name, nullptr);
        free(in_schema);
        free(out_schema);
    }
}

provider_manager_t *provider_manager_create(const mcp_config_t *cfg,
                                            tool_registry_t *registry,
                                            register_builtins_fn reg_builtins) {
    provider_manager_t *pm = calloc(1, sizeof(provider_manager_t));
    if (!pm) return nullptr;
    pm->cfg = cfg;
    pm->registry = registry;
    pm->reg_builtins = reg_builtins;
    atomic_init(&pm->stopping, false);

    yyjson_mut_val *root = cfg->raw_doc ? yyjson_mut_doc_get_root(cfg->raw_doc) : nullptr;
    yyjson_mut_val *arr = root ? yyjson_mut_obj_get(root, "capabilityProviders") : nullptr;
    if (arr && yyjson_mut_is_arr(arr) && yyjson_mut_arr_size(arr) > 0) {
        size_t n = yyjson_mut_arr_size(arr);
        pm->items = calloc(n, sizeof(provider_item_t));
        size_t idx, max;
        yyjson_mut_val *it;
        yyjson_mut_arr_foreach(arr, idx, max, it) {
            if (!yyjson_mut_is_obj(it)) continue;
            yyjson_mut_val *kv = yyjson_mut_obj_get(it, "kind");
            yyjson_mut_val *idv = yyjson_mut_obj_get(it, "id");
            if (!kv || !yyjson_mut_is_str(kv) || !idv || !yyjson_mut_is_str(idv)) continue;

            provider_item_t *p = &pm->items[pm->count];
            pthread_mutex_init(&p->io_mu, nullptr);
            p->stdin_fd = -1;
            p->stdout_fd = -1;
            p->id = xstrdup(yyjson_mut_get_str(idv));
            yyjson_mut_val *env = yyjson_mut_obj_get(it, "enabled");
            p->enabled = (!env || !yyjson_mut_is_bool(env)) ? true : yyjson_mut_get_bool(env);
            yyjson_mut_val *ptn = yyjson_mut_obj_get(it, "preserveToolNames");
            p->preserve_tool_names = (ptn && yyjson_mut_is_bool(ptn)) ? yyjson_mut_get_bool(ptn) : false;

            const char *ks = yyjson_mut_get_str(kv);
            if (strcmp(ks, "mcpHttp") == 0) p->kind = TOOL_KIND_MCP_HTTP;
            else if (strcmp(ks, "mcpStdio") == 0) p->kind = TOOL_KIND_MCP_STDIO;
            else if (strcmp(ks, "fileTransform") == 0) p->kind = TOOL_KIND_FILE_TRANSFORM;
            else continue;

            yyjson_mut_val *v;
            if ((v = yyjson_mut_obj_get(it, "url")) && yyjson_mut_is_str(v)) p->url = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "bearerTokenFile")) && yyjson_mut_is_str(v)) p->bearer_token_file = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "commandAlias")) && yyjson_mut_is_str(v)) p->command_alias = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "toolName")) && yyjson_mut_is_str(v)) p->tool_name = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "description")) && yyjson_mut_is_str(v)) p->description = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "startupTimeoutMs")) && yyjson_mut_is_uint(v)) p->startup_timeout_ms = yyjson_mut_get_uint(v);
            if ((v = yyjson_mut_obj_get(it, "callTimeoutMs")) && yyjson_mut_is_uint(v)) p->call_timeout_ms = yyjson_mut_get_uint(v);
            if ((v = yyjson_mut_obj_get(it, "toolDiscovery")) && yyjson_mut_is_obj(v)) p->tool_discovery_overlay = v;

            yyjson_mut_val *args_v = yyjson_mut_obj_get(it, "args");
            if (args_v && yyjson_mut_is_arr(args_v) && yyjson_mut_arr_size(args_v) > 0) {
                p->args = calloc(yyjson_mut_arr_size(args_v), sizeof(char *));
                size_t ai, am;
                yyjson_mut_val *av;
                yyjson_mut_arr_foreach(args_v, ai, am, av) {
                    if (yyjson_mut_is_str(av)) p->args[p->args_count++] = xstrdup(yyjson_mut_get_str(av));
                }
            }
            pm->count++;
        }
    }
    return pm;
}

void provider_manager_refresh(provider_manager_t *pm) {
    if (!pm) return;
    tool_snapshot_t *snap = tool_snapshot_new();
    if (!snap) return;

    if (pm->reg_builtins) {
        pm->reg_builtins(snap, pm->cfg);
    }

    for (size_t i = 0; i < pm->count; i++) {
        provider_item_t *p = &pm->items[i];
        if (!p->enabled) continue;

        if (p->kind == TOOL_KIND_MCP_HTTP) {
            strbuf_t resp;
            sb_init(&resp);
            const char *req = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{}}";
            if (http_mcp_post(p, req, p->startup_timeout_ms ? p->startup_timeout_ms : 5000, &resp)) {
                yyjson_doc *doc = yyjson_read(resp.data, resp.len, 0);
                if (doc) {
                    yyjson_val *res = yyjson_obj_get(yyjson_doc_get_root(doc), "result");
                    yyjson_val *tools = res ? yyjson_obj_get(res, "tools") : nullptr;
                    add_discovered_tools(snap, p, tools);
                    yyjson_doc_free(doc);
                }
            } else {
                log_info("provider", "mcpHttp provider '%s' unavailable during refresh", p->id);
            }
            sb_free(&resp);
        } else if (p->kind == TOOL_KIND_MCP_STDIO) {
            strbuf_t init_r, list_r;
            sb_init(&init_r);
            sb_init(&list_r);
            const char *init_req =
                "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"mcpd\",\"version\":\"0.1.0\"}}}";
            if (stdio_rpc(pm->cfg, p, init_req, p->startup_timeout_ms ? p->startup_timeout_ms : 15000, &init_r)) {
                const char *list_req = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}";
                if (stdio_rpc(pm->cfg, p, list_req, 10000, &list_r)) {
                    yyjson_doc *doc = yyjson_read(list_r.data, list_r.len, 0);
                    if (doc) {
                        yyjson_val *res = yyjson_obj_get(yyjson_doc_get_root(doc), "result");
                        yyjson_val *tools = res ? yyjson_obj_get(res, "tools") : nullptr;
                        add_discovered_tools(snap, p, tools);
                        yyjson_doc_free(doc);
                    }
                }
            }
            sb_free(&init_r);
            sb_free(&list_r);
        } else if (p->kind == TOOL_KIND_FILE_TRANSFORM && p->tool_name) {
            const char *schema =
                "{\"type\":\"object\",\"required\":[\"project_id\",\"paths\"],\"properties\":{"
                "\"project_id\":{\"type\":\"string\"},\"paths\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}}}";
            tool_snapshot_add(snap, p->tool_name, p->tool_name,
                              p->description ? p->description : "Transform project files",
                              nullptr, 0, schema, nullptr, TOOL_KIND_FILE_TRANSFORM, p->id, p->tool_name, nullptr);
        }
    }

    tool_registry_swap(pm->registry, snap);
}

static void *bg_refresh_main(void *arg) {
    provider_manager_t *pm = (provider_manager_t *)arg;
    while (!atomic_load(&pm->stopping)) {
        for (uint32_t s = 0; s < pm->interval_sec && !atomic_load(&pm->stopping); s++) {
            sleep(1);
        }
        if (!atomic_load(&pm->stopping)) {
            provider_manager_refresh(pm);
        }
    }
    return nullptr;
}

void provider_manager_start_bg(provider_manager_t *pm, uint32_t interval_sec) {
    if (!pm || pm->bg_started) return;
    pm->interval_sec = interval_sec > 0 ? interval_sec : 30;
    pm->bg_started = (pthread_create(&pm->bg_thread, nullptr, bg_refresh_main, pm) == 0);
}

void provider_manager_destroy(provider_manager_t *pm) {
    if (!pm) return;
    atomic_store(&pm->stopping, true);
    if (pm->bg_started) {
        pthread_join(pm->bg_thread, nullptr);
    }
    for (size_t i = 0; i < pm->count; i++) {
        provider_item_t *p = &pm->items[i];
        if (p->stdin_fd >= 0) close(p->stdin_fd);
        if (p->stdout_fd >= 0) close(p->stdout_fd);
        if (p->pid > 0) {
            kill(p->pid, SIGTERM);
            waitpid(p->pid, nullptr, 0);
        }
        pthread_mutex_destroy(&p->io_mu);
        free(p->id);
        free(p->url);
        free(p->bearer_token_file);
        free(p->command_alias);
        for (size_t a = 0; a < p->args_count; a++) free(p->args[a]);
        free(p->args);
        free(p->tool_name);
        free(p->description);
    }
    free(pm->items);
    free(pm);
}

tool_exec_result_t provider_dispatch(const tool_entry_t *entry, tool_exec_ctx_t *ctx) {
    provider_manager_t *pm = (provider_manager_t *)ctx->provider_mgr;
    if (!pm || !entry->provider_id) {
        return tool_err_json(ctx->arena, "provider_unavailable", "provider manager not initialized");
    }
    provider_item_t *target = nullptr;
    for (size_t i = 0; i < pm->count; i++) {
        if (strcmp(pm->items[i].id, entry->provider_id) == 0) {
            target = &pm->items[i];
            break;
        }
    }
    if (!target || !target->enabled) {
        return tool_err_json(ctx->arena, "provider_disabled", "provider is not enabled");
    }

    yyjson_mut_doc *rpc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *r = yyjson_mut_obj(rpc);
    yyjson_mut_doc_set_root(rpc, r);
    yyjson_mut_obj_add_str(rpc, r, "jsonrpc", "2.0");
    yyjson_mut_obj_add_uint(rpc, r, "id", 1);
    yyjson_mut_obj_add_str(rpc, r, "method", "tools/call");
    yyjson_mut_val *params = yyjson_mut_obj(rpc);
    yyjson_mut_obj_add_str(rpc, params, "name", entry->upstream_name ? entry->upstream_name : entry->name);
    if (ctx->arguments) {
        yyjson_mut_obj_add_val(rpc, params, "arguments", yyjson_val_mut_copy(rpc, ctx->arguments));
    } else {
        yyjson_mut_obj_add_val(rpc, params, "arguments", yyjson_mut_obj(rpc));
    }
    yyjson_mut_obj_add_val(rpc, r, "params", params);
    char *req_json = yyjson_mut_write(rpc, 0, nullptr);
    yyjson_mut_doc_free(rpc);

    strbuf_t resp;
    sb_init(&resp);
    bool ok = false;
    if (target->kind == TOOL_KIND_MCP_HTTP) {
        ok = http_mcp_post(target, req_json, target->call_timeout_ms ? target->call_timeout_ms : 100000, &resp);
    } else if (target->kind == TOOL_KIND_MCP_STDIO) {
        ok = stdio_rpc(ctx->cfg, target, req_json, target->call_timeout_ms ? target->call_timeout_ms : 120000, &resp);
    }
    free(req_json);

    if (!ok) {
        sb_free(&resp);
        return tool_err_json(ctx->arena, "provider_call_failed", "upstream provider call failed or timed out");
    }

    yyjson_doc *rdoc = yyjson_read(resp.data, resp.len, 0);
    sb_free(&resp);
    if (!rdoc) {
        return tool_err_json(ctx->arena, "provider_invalid_json", "upstream provider returned invalid JSON");
    }
    yyjson_val *res_v = yyjson_obj_get(yyjson_doc_get_root(rdoc), "result");
    if (!res_v || !yyjson_is_obj(res_v)) {
        yyjson_doc_free(rdoc);
        return tool_err_json(ctx->arena, "provider_rpc_error", "upstream provider returned RPC error");
    }
    yyjson_val *is_err = yyjson_obj_get(res_v, "isError");
    char *out_json = yyjson_val_write(res_v, 0, nullptr);
    tool_exec_result_t ret = {
        .result_json = arena_strdup(ctx->arena, out_json ? out_json : "{}"),
        .is_error = (is_err && yyjson_is_bool(is_err) && yyjson_get_bool(is_err))
    };
    free(out_json);
    yyjson_doc_free(rdoc);
    return ret;
}

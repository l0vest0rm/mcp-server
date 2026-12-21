#include "provider/provider.h"
#include "core/crypto.h"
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

typedef enum {
    REFRESH_PERIODIC = 0,
    REFRESH_STARTUP = 1,
    REFRESH_LAZY = 2
} provider_refresh_policy_t;

typedef struct {
    char *id;
    tool_kind_t kind;
    tool_visibility_t visibility;
    provider_refresh_policy_t refresh_policy;
    uint64_t idle_timeout_sec;
    bool enabled;
    char *url;
    char *bearer_token_file;
    char *command_alias;
    char **args;
    size_t args_count;
    char **env_kv;
    size_t env_count;
    char *tool_name; /* for fileTransform */
    char *description;
    char *summary;   /* 1-line toolkit summary for L0 index */
    uint64_t startup_timeout_ms;
    uint64_t call_timeout_ms;
    bool preserve_tool_names;
    yyjson_mut_val *tool_discovery_overlay; /* points into cfg->raw_doc */

    /* Runtime state for mcpStdio & cached discovery */
    pthread_mutex_t io_mu;
    pid_t pid;
    int stdin_fd;
    int stdout_fd;
    bool initialized;
    bool discovered_once;
    uint64_t next_rpc_id;
    uint64_t last_used_sec;
    char *cached_tools_json;
    strbuf_t stdout_buf;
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

static void stdio_stop_locked(provider_item_t *p) {
    if (p->stdin_fd >= 0) {
        close(p->stdin_fd);
        p->stdin_fd = -1;
    }
    if (p->stdout_fd >= 0) {
        close(p->stdout_fd);
        p->stdout_fd = -1;
    }
    if (p->pid > 0) {
        kill(p->pid, SIGTERM);
        bool reaped = false;
        for (int i = 0; i < 20; i++) {
            pid_t w = waitpid(p->pid, nullptr, WNOHANG);
            if (w == p->pid || w < 0) {
                reaped = true;
                break;
            }
            usleep(25000);
        }
        if (!reaped) {
            kill(p->pid, SIGKILL);
            waitpid(p->pid, nullptr, 0);
        }
        p->pid = 0;
    }
    p->initialized = false;
    sb_reset(&p->stdout_buf);
}

static bool stdio_read_response_locked(provider_item_t *p, uint64_t expected_id,
                                       uint64_t timeout_ms, strbuf_t *resp_line) {
    uint64_t start_sec = now_unix_sec();
    uint64_t max_sec = (timeout_ms > 0 ? timeout_ms : 15000) / 1000u + 1u;
    int poll_ms = (int)(timeout_ms > 0 ? timeout_ms : 15000);
    if (poll_ms > 1000) poll_ms = 1000;
    char chunk[4096];

    for (;;) {
        sb_reset(resp_line);
        bool got_line = false;
        while (now_unix_sec() - start_sec <= max_sec) {
            if (p->stdout_buf.len > 0) {
                char *nl = memchr(p->stdout_buf.data, '\n', p->stdout_buf.len);
                if (nl) {
                    size_t line_len = (size_t)(nl - p->stdout_buf.data);
                    size_t trim_len = (line_len > 0 && p->stdout_buf.data[line_len - 1] == '\r') ? line_len - 1 : line_len;
                    sb_append(resp_line, p->stdout_buf.data, trim_len);
                    size_t rem = p->stdout_buf.len - (line_len + 1);
                    if (rem > 0) {
                        memmove(p->stdout_buf.data, nl + 1, rem);
                    }
                    p->stdout_buf.len = rem;
                    if (p->stdout_buf.data) p->stdout_buf.data[rem] = '\0';
                    got_line = true;
                    break;
                }
            }
            struct pollfd pfd = { .fd = p->stdout_fd, .events = POLLIN };
            int pr = poll(&pfd, 1, poll_ms);
            if (pr < 0) {
                if (errno == EINTR) continue;
                stdio_stop_locked(p);
                return false;
            }
            if (pr == 0) continue;
            ssize_t n = read(p->stdout_fd, chunk, sizeof(chunk));
            if (n <= 0) {
                stdio_stop_locked(p);
                return false;
            }
            sb_append(&p->stdout_buf, chunk, (size_t)n);
        }
        if (!got_line) return false;
        if (resp_line->len == 0) continue;

        yyjson_doc *doc = yyjson_read(resp_line->data, resp_line->len, 0);
        if (!doc) continue; /* skip non-JSON stdout noise */
        yyjson_val *root = yyjson_doc_get_root(doc);
        yyjson_val *idv = (root && yyjson_is_obj(root)) ? yyjson_obj_get(root, "id") : nullptr;
        bool matched = idv && ((yyjson_is_uint(idv) && yyjson_get_uint(idv) == expected_id) ||
                               (yyjson_is_sint(idv) && yyjson_get_sint(idv) == (int64_t)expected_id));
        yyjson_doc_free(doc);
        if (matched) return true;
        /* Otherwise it was a notification or mismatched message; keep reading */
    }
}

static bool stdio_ensure_started_locked(const mcp_config_t *cfg, provider_item_t *p) {
    if (p->pid > 0 && p->stdin_fd >= 0 && p->stdout_fd >= 0 && p->initialized) return true;
    if (p->pid > 0) stdio_stop_locked(p);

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

    char **child_env = environ;
    char **custom_env = nullptr;
    if (p->env_count > 0) {
        size_t base_cnt = 0;
        while (environ && environ[base_cnt]) base_cnt++;
        custom_env = calloc(base_cnt + p->env_count + 1, sizeof(char *));
        size_t out_cnt = 0;
        for (size_t i = 0; i < base_cnt; i++) {
            const char *eq = strchr(environ[i], '=');
            size_t klen = eq ? (size_t)(eq - environ[i]) : strlen(environ[i]);
            bool overridden = false;
            for (size_t j = 0; j < p->env_count; j++) {
                if (strncmp(p->env_kv[j], environ[i], klen) == 0 && p->env_kv[j][klen] == '=') {
                    overridden = true;
                    break;
                }
            }
            if (!overridden) custom_env[out_cnt++] = environ[i];
        }
        for (size_t j = 0; j < p->env_count; j++) {
            custom_env[out_cnt++] = p->env_kv[j];
        }
        custom_env[out_cnt] = nullptr;
        child_env = custom_env;
    }

    pid_t pid = 0;
    int rc = posix_spawn(&pid, exe, &fa, nullptr, argv, child_env);
    posix_spawn_file_actions_destroy(&fa);
    free(custom_env);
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
    p->initialized = false;

    /* Perform single MCP initialize handshake */
    uint64_t init_id = ++p->next_rpc_id;
    char init_req[512];
    int ilen = snprintf(init_req, sizeof(init_req),
        "{\"jsonrpc\":\"2.0\",\"id\":%llu,\"method\":\"initialize\","
        "\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
        "\"clientInfo\":{\"name\":\"mcpd\",\"version\":\"0.1.0\"}}}\n",
        (unsigned long long)init_id);
    if (ilen <= 0 || write(p->stdin_fd, init_req, (size_t)ilen) != (ssize_t)ilen) {
        stdio_stop_locked(p);
        return false;
    }

    strbuf_t init_resp;
    sb_init(&init_resp);
    bool init_ok = stdio_read_response_locked(p, init_id,
                                              p->startup_timeout_ms ? p->startup_timeout_ms : 15000,
                                              &init_resp);
    sb_free(&init_resp);
    if (!init_ok) {
        stdio_stop_locked(p);
        return false;
    }

    const char *notif = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\",\"params\":{}}\n";
    if (write(p->stdin_fd, notif, strlen(notif)) != (ssize_t)strlen(notif)) {
        stdio_stop_locked(p);
        return false;
    }
    usleep(50000); /* give strict/unbuffered stdio servers time to consume initialized before next RPC */

    p->initialized = true;
    p->last_used_sec = now_unix_sec();
    return true;
}

static bool stdio_rpc(const mcp_config_t *cfg, provider_item_t *p, const char *req_line,
                      uint64_t expected_id, uint64_t timeout_ms, strbuf_t *resp_line) {
    pthread_mutex_lock(&p->io_mu);
    if (!stdio_ensure_started_locked(cfg, p)) {
        pthread_mutex_unlock(&p->io_mu);
        return false;
    }

    size_t rlen = strlen(req_line);
    if (write(p->stdin_fd, req_line, rlen) != (ssize_t)rlen || write(p->stdin_fd, "\n", 1) != 1) {
        stdio_stop_locked(p);
        pthread_mutex_unlock(&p->io_mu);
        return false;
    }

    bool ok = stdio_read_response_locked(p, expected_id, timeout_ms, resp_line);
    if (ok) {
        p->last_used_sec = now_unix_sec();
    }
    pthread_mutex_unlock(&p->io_mu);
    return ok;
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

        tool_snapshot_add_ex(snap, name_buf, title, desc, kws, kw_count,
                             in_schema, out_schema, p->kind, p->visibility,
                             p->id, p->summary ? p->summary : p->description,
                             up_name, nullptr);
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
            sb_init(&p->stdout_buf);
            p->stdin_fd = -1;
            p->stdout_fd = -1;
            p->id = xstrdup(yyjson_mut_get_str(idv));
            yyjson_mut_val *env = yyjson_mut_obj_get(it, "enabled");
            p->enabled = (!env || !yyjson_mut_is_bool(env)) ? true : yyjson_mut_get_bool(env);
            yyjson_mut_val *ptn = yyjson_mut_obj_get(it, "preserveToolNames");
            p->preserve_tool_names = (ptn && yyjson_mut_is_bool(ptn)) ? yyjson_mut_get_bool(ptn) : false;

            const char *ks = yyjson_mut_get_str(kv);
            if (strcmp(ks, "mcpHttp") == 0) {
                p->kind = TOOL_KIND_MCP_HTTP;
                p->refresh_policy = REFRESH_PERIODIC;
            } else if (strcmp(ks, "mcpStdio") == 0) {
                p->kind = TOOL_KIND_MCP_STDIO;
                p->refresh_policy = REFRESH_STARTUP;
            } else if (strcmp(ks, "fileTransform") == 0) {
                p->kind = TOOL_KIND_FILE_TRANSFORM;
                p->refresh_policy = REFRESH_STARTUP;
            } else {
                continue;
            }

            /* Fail-closed visibility default: local-only unless explicitly marked public/all */
            p->visibility = TOOL_VIS_LOCAL;
            yyjson_mut_val *vis_v = yyjson_mut_obj_get(it, "visibility");
            if (vis_v && yyjson_mut_is_str(vis_v)) {
                config_parse_visibility(yyjson_mut_get_str(vis_v), &p->visibility);
            }

            yyjson_mut_val *rp_v = yyjson_mut_obj_get(it, "refreshPolicy");
            if (rp_v && yyjson_mut_is_str(rp_v)) {
                const char *rps = yyjson_mut_get_str(rp_v);
                if (strcmp(rps, "periodic") == 0) p->refresh_policy = REFRESH_PERIODIC;
                else if (strcmp(rps, "startup") == 0) p->refresh_policy = REFRESH_STARTUP;
                else if (strcmp(rps, "lazy") == 0) p->refresh_policy = REFRESH_LAZY;
            }

            yyjson_mut_val *v;
            if ((v = yyjson_mut_obj_get(it, "url")) && yyjson_mut_is_str(v)) p->url = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "bearerTokenFile")) && yyjson_mut_is_str(v)) p->bearer_token_file = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "commandAlias")) && yyjson_mut_is_str(v)) p->command_alias = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "toolName")) && yyjson_mut_is_str(v)) p->tool_name = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "description")) && yyjson_mut_is_str(v)) p->description = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "summary")) && yyjson_mut_is_str(v)) p->summary = xstrdup(yyjson_mut_get_str(v));
            if ((v = yyjson_mut_obj_get(it, "startupTimeoutMs")) && yyjson_mut_is_uint(v)) p->startup_timeout_ms = yyjson_mut_get_uint(v);
            if ((v = yyjson_mut_obj_get(it, "callTimeoutMs")) && yyjson_mut_is_uint(v)) p->call_timeout_ms = yyjson_mut_get_uint(v);
            if ((v = yyjson_mut_obj_get(it, "idleTimeoutSeconds")) && yyjson_mut_is_uint(v)) {
                p->idle_timeout_sec = yyjson_mut_get_uint(v);
            } else if (p->refresh_policy == REFRESH_LAZY) {
                p->idle_timeout_sec = 300;
            }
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

            yyjson_mut_val *env_v = yyjson_mut_obj_get(it, "env");
            if (env_v && yyjson_mut_is_obj(env_v) && yyjson_mut_obj_size(env_v) > 0) {
                p->env_kv = calloc(yyjson_mut_obj_size(env_v), sizeof(char *));
                size_t ei, em;
                yyjson_mut_val *ek, *ev;
                yyjson_mut_obj_foreach(env_v, ei, em, ek, ev) {
                    if (yyjson_mut_is_str(ek) && yyjson_mut_is_str(ev)) {
                        const char *ks2 = yyjson_mut_get_str(ek);
                        const char *vs2 = yyjson_mut_get_str(ev);
                        size_t n2 = strlen(ks2) + strlen(vs2) + 2;
                        char *kv2 = malloc(n2);
                        if (kv2) {
                            snprintf(kv2, n2, "%s=%s", ks2, vs2);
                            p->env_kv[p->env_count++] = kv2;
                        }
                    }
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
            /* Reap idle stdio child if configured */
            pthread_mutex_lock(&p->io_mu);
            uint64_t now = now_unix_sec();
            /* Detect an independently restarted/exited provider without
             * waiting for a client call to fail.  The child is owned by this
             * manager, so WNOHANG is sufficient and avoids probing it. */
            if (p->pid > 0) {
                pid_t exited = waitpid(p->pid, nullptr, WNOHANG);
                if (exited == p->pid) {
                    if (p->stdin_fd >= 0) { close(p->stdin_fd); p->stdin_fd = -1; }
                    if (p->stdout_fd >= 0) { close(p->stdout_fd); p->stdout_fd = -1; }
                    p->pid = 0;
                    p->initialized = false;
                    sb_reset(&p->stdout_buf);
                    free(p->cached_tools_json);
                    p->cached_tools_json = nullptr;
                    p->discovered_once = false;
                    log_info("provider", "stdio provider '%s' exited; refreshing registration", p->id);
                }
            }
            if (p->pid > 0 && p->idle_timeout_sec > 0 &&
                now > p->last_used_sec && (now - p->last_used_sec) >= p->idle_timeout_sec) {
                log_info("provider", "reaping idle stdio provider '%s'", p->id);
                stdio_stop_locked(p);
            }
            bool use_cache = (p->discovered_once && p->cached_tools_json && p->refresh_policy != REFRESH_PERIODIC);
            pthread_mutex_unlock(&p->io_mu);

            if (use_cache) {
                yyjson_doc *cdoc = yyjson_read(p->cached_tools_json, strlen(p->cached_tools_json), 0);
                if (cdoc) {
                    add_discovered_tools(snap, p, yyjson_doc_get_root(cdoc));
                    yyjson_doc_free(cdoc);
                }
            } else {
                strbuf_t list_r;
                sb_init(&list_r);
                uint64_t req_id = 0;
                pthread_mutex_lock(&p->io_mu);
                req_id = ++p->next_rpc_id;
                pthread_mutex_unlock(&p->io_mu);
                char list_req[128];
                snprintf(list_req, sizeof(list_req),
                         "{\"jsonrpc\":\"2.0\",\"id\":%llu,\"method\":\"tools/list\",\"params\":{}}",
                         (unsigned long long)req_id);
                if (stdio_rpc(pm->cfg, p, list_req, req_id, 10000, &list_r)) {
                    yyjson_doc *doc = yyjson_read(list_r.data, list_r.len, 0);
                    if (doc) {
                        yyjson_val *res = yyjson_obj_get(yyjson_doc_get_root(doc), "result");
                        yyjson_val *tools = res ? yyjson_obj_get(res, "tools") : nullptr;
                        if (tools && yyjson_is_arr(tools)) {
                            add_discovered_tools(snap, p, tools);
                            char *cached = yyjson_val_write(tools, 0, nullptr);
                            if (cached) {
                                pthread_mutex_lock(&p->io_mu);
                                free(p->cached_tools_json);
                                p->cached_tools_json = cached;
                                p->discovered_once = true;
                                if (p->refresh_policy == REFRESH_LAZY) {
                                    stdio_stop_locked(p);
                                }
                                pthread_mutex_unlock(&p->io_mu);
                            }
                        }
                        yyjson_doc_free(doc);
                    }
                } else {
                    log_info("provider", "mcpStdio provider '%s' unavailable during refresh", p->id);
                }
                sb_free(&list_r);
            }
        } else if (p->kind == TOOL_KIND_FILE_TRANSFORM && p->tool_name) {
            const char *schema =
                "{\"type\":\"object\",\"required\":[\"project_id\",\"paths\"],\"properties\":{"
                "\"project_id\":{\"type\":\"string\"},\"paths\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}}}";
            tool_snapshot_add_ex(snap, p->tool_name, p->tool_name,
                                 p->description ? p->description : "Transform project files",
                                 nullptr, 0, schema, nullptr, TOOL_KIND_FILE_TRANSFORM, p->visibility,
                                 p->id, p->summary ? p->summary : p->description, p->tool_name, nullptr);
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
        for (size_t e = 0; e < p->env_count; e++) free(p->env_kv[e]);
        free(p->env_kv);
        free(p->tool_name);
        free(p->description);
        free(p->summary);
        free(p->cached_tools_json);
        sb_free(&p->stdout_buf);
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

    uint64_t rpc_id = 1;
    if (target->kind == TOOL_KIND_MCP_STDIO) {
        pthread_mutex_lock(&target->io_mu);
        rpc_id = ++target->next_rpc_id;
        pthread_mutex_unlock(&target->io_mu);
    }

    yyjson_mut_doc *rpc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *r = yyjson_mut_obj(rpc);
    yyjson_mut_doc_set_root(rpc, r);
    yyjson_mut_obj_add_str(rpc, r, "jsonrpc", "2.0");
    yyjson_mut_obj_add_uint(rpc, r, "id", rpc_id);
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
        ok = stdio_rpc(ctx->cfg, target, req_json, rpc_id, target->call_timeout_ms ? target->call_timeout_ms : 120000, &resp);
    }
    free(req_json);

    if (!ok) {
        /* A stdio provider may be restarted independently of mcpd.  Drop the
         * startup discovery cache and refresh the registry immediately so a
         * newly registered tool/schema is visible without restarting mcpd.
         * The failed call is not replayed; the caller can retry safely. */
        if (target->kind == TOOL_KIND_MCP_STDIO) {
            pthread_mutex_lock(&target->io_mu);
            free(target->cached_tools_json);
            target->cached_tools_json = nullptr;
            target->discovered_once = false;
            pthread_mutex_unlock(&target->io_mu);
            provider_manager_refresh(pm);
        }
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

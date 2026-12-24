#include "auth/oauth.h"
#include "build_info.h"
#include "core/config.h"
#include "core/crypto.h"
#include "core/log.h"
#include "exec/builtins.h"
#include "exec/jobs.h"
#include "exec/registry.h"
#include "mcp/kernel.h"
#include "net/server.h"
#include "provider/provider.h"
#include "state/db.h"
#include "templates/templates.h"

#include <curl/curl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    mcp_config_t *cfg;
    mcp_db_t *db;
    tool_registry_t *registry;
    mcp_kernel_t *kernel;
    mcp_plane_t plane;
} app_ctx_t;

static http_server_t *g_server = nullptr;
static http_server_t *g_local_server = nullptr;

static void on_signal([[maybe_unused]] int sig) {
    if (g_server) {
        http_server_stop(g_server);
    }
    if (g_local_server) {
        http_server_stop(g_local_server);
    }
}

static void *local_server_thread_main(void *arg) {
    http_server_run((http_server_t *)arg);
    return nullptr;
}

static void handle_http(http_req_t *req, http_resp_t *resp, void *vctx) {
    app_ctx_t *app = (app_ctx_t *)vctx;

    const char *origin = http_req_header(req, "origin");
    const char *ua = http_req_header(req, "user-agent");
    if (strcmp(req->path, "/healthz") != 0) {
        log_info("http", "plane=%s %s %s ua=%s proto=%s",
                 app->plane == MCP_PLANE_LOCAL ? "local" : "public",
                 req->method, req->path,
                 ua ? ua : "",
                 http_req_header(req, "mcp-protocol-version") ? http_req_header(req, "mcp-protocol-version") : "");
    }
    if (app->plane == MCP_PLANE_PUBLIC && !config_origin_allowed(app->cfg, origin)) {
        log_error("http", "origin_rejected origin=%s", origin ? origin : "");
        http_resp_json(resp, &req->arena, 403, "{\"error\":\"origin_not_allowed\"}");
        return;
    }
    bool templates = strcmp(req->path, "/api/template-root") == 0 ||
                     strcmp(req->path, "/api/templates") == 0 ||
                     strncmp(req->path, "/api/templates/", 15) == 0;
    if (app->plane == MCP_PLANE_LOCAL && origin && origin[0] != '\0' &&
        (!templates || strncmp(origin, "chrome-extension://", 19) != 0)) {
        log_error("http", "local_origin_rejected origin=%s", origin);
        http_resp_json(resp, &req->arena, 403, "{\"error\":\"origin_not_allowed\"}");
        return;
    }

    if (templates) {
        if (app->plane != MCP_PLANE_LOCAL) {
            http_resp_json(resp, &req->arena, 404, "{\"error\":\"not_found\"}");
            return;
        }
        http_resp_set_header(resp, &req->arena, "Cache-Control", "no-store");
        http_resp_set_header(resp, &req->arena, "Access-Control-Allow-Methods", "GET, PUT, POST, DELETE, OPTIONS");
        if (origin) http_resp_set_header(resp, &req->arena, "Access-Control-Allow-Origin", origin);
        http_resp_set_header(resp, &req->arena, "Access-Control-Allow-Headers", "Content-Type, Authorization");
        if (strcmp(req->method, "OPTIONS") == 0) { http_resp_empty(resp, 204); return; }
        oauth_principal_t template_principal;
        if (!oauth_verify_local(app->cfg, req, &template_principal)) {
            http_resp_set_header(resp, &req->arena, "WWW-Authenticate", "Bearer realm=\"mcp-local\"");
            http_resp_json(resp, &req->arena, 401, "{\"error\":\"unauthorized\"}");
            return;
        }
        templates_handle(app->cfg, req, resp);
        return;
    }

    if (strcmp(req->path, "/healthz") == 0 || strcmp(req->path, "/server-health") == 0) {
        tool_snapshot_t *snap = tool_registry_get(app->registry);
        char plane_gen[65];
        size_t visible_cnt = tool_snapshot_stats_for_plane(
            snap, app->plane, app->cfg->local_listener.include_public_tools, plane_gen);
        char *body = arena_sprintf(&req->arena,
            "{\"ok\":true,\"version\":\"%s\",\"mode\":\"single-machine\",\"plane\":\"%s\","
            "\"modernProtocolEnabled\":%s,\"toolCount\":%zu,\"catalogGeneration\":\"%s\"}",
            MCP_VERSION,
            app->plane == MCP_PLANE_LOCAL ? "local" : "public",
            app->cfg->modern_protocol_enabled ? "true" : "false",
            visible_cnt, plane_gen);
        tool_snapshot_release(snap);
        http_resp_json(resp, &req->arena, 200, body);
        return;
    }

    if (app->plane == MCP_PLANE_LOCAL) {
        if (strcmp(req->path, "/mcp") == 0) {
            if (strcmp(req->method, "HEAD") == 0) {
                http_resp_empty(resp, 200);
                return;
            }
            oauth_principal_t principal;
            if (!oauth_verify_local(app->cfg, req, &principal)) {
                http_resp_set_header(resp, &req->arena, "WWW-Authenticate", "Bearer realm=\"mcp-local\"");
                http_resp_json(resp, &req->arena, 401, "{\"error\":\"unauthorized\"}");
                return;
            }
            mcp_handle_http(app->kernel, &principal, req, resp);
            return;
        }
        http_resp_json(resp, &req->arena, 404, "{\"error\":\"not_found\"}");
        return;
    }

    if (strcmp(req->method, "GET") == 0 &&
        (strcmp(req->path, "/.well-known/oauth-protected-resource") == 0 ||
         strcmp(req->path, "/.well-known/oauth-protected-resource/mcp") == 0)) {
        oauth_handle_protected_resource(app->cfg, req, resp);
        return;
    }

    if (strcmp(req->method, "GET") == 0 &&
        (strcmp(req->path, "/.well-known/oauth-authorization-server") == 0 ||
         strcmp(req->path, "/.well-known/oauth-authorization-server/mcp") == 0)) {
        oauth_handle_auth_server_metadata(app->cfg, req, resp);
        return;
    }

    if (strcmp(req->method, "POST") == 0 && strcmp(req->path, "/oauth/register") == 0) {
        oauth_handle_register(app->cfg, app->db, req, resp);
        return;
    }

    if (strcmp(req->path, "/oauth/authorize") == 0) {
        if (strcmp(req->method, "GET") == 0) {
            oauth_handle_authorize_get(app->cfg, app->db, req, resp);
            return;
        }
        if (strcmp(req->method, "POST") == 0) {
            oauth_handle_authorize_post(app->cfg, app->db, req, resp);
            return;
        }
    }

    if (strcmp(req->method, "POST") == 0 && strcmp(req->path, "/oauth/token") == 0) {
        oauth_handle_token(app->cfg, app->db, req, resp);
        return;
    }

    if (strcmp(req->path, "/mcp") == 0) {
        if (strcmp(req->method, "HEAD") == 0) {
            http_resp_empty(resp, 200);
            return;
        }
        oauth_principal_t principal;
        if (!oauth_verify_bearer(app->cfg, req, &principal)) {
            char *hdr = arena_sprintf(&req->arena,
                "Bearer resource_metadata=\"%s/.well-known/oauth-protected-resource/mcp\"",
                app->cfg->public_origin);
            http_resp_set_header(resp, &req->arena, "WWW-Authenticate", hdr);
            http_resp_json(resp, &req->arena, 401, "{\"error\":\"unauthorized\"}");
            return;
        }
        mcp_handle_http(app->kernel, &principal, req, resp);
        return;
    }

    http_resp_json(resp, &req->arena, 404, "{\"error\":\"not_found\"}");
}

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  mcpd serve --config <path> [--secrets <path>]\n");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }
    const char *cmd = argv[1];
    const char *config_path = nullptr;
    const char *secrets_path = nullptr;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--secrets") == 0 && i + 1 < argc) {
            secrets_path = argv[++i];
        } else {
            print_usage();
            return 2;
        }
    }

    if (!config_path) {
        print_usage();
        return 2;
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);

    mcp_config_t cfg;
    char errbuf[512];
    if (!config_load(config_path, secrets_path, &cfg, errbuf, sizeof(errbuf))) {
        log_error("main", "config error: %s", errbuf);
        curl_global_cleanup();
        return 1;
    }

    mcp_db_t db;
    if (!db_open(&db, cfg.state_db, errbuf, sizeof(errbuf))) {
        log_error("main", "db error: %s", errbuf);
        config_free(&cfg);
        curl_global_cleanup();
        return 1;
    }

    if (strcmp(cmd, "serve") != 0) {
        print_usage();
        db_close(&db);
        config_free(&cfg);
        curl_global_cleanup();
        return 2;
    }

    tool_registry_t registry;
    tool_registry_init(&registry);

    job_manager_t *job_mgr = job_manager_create();
    provider_manager_t *pm = provider_manager_create(&cfg, &registry, builtins_register_all);
    provider_manager_refresh(pm);
    provider_manager_start_bg(pm, 30);

    mcp_kernel_t kernel = {
        .cfg = &cfg,
        .db = &db,
        .registry = &registry,
        .provider_mgr = pm,
        .job_mgr = job_mgr,
        .dispatch_fn = provider_dispatch
    };

    app_ctx_t app_public = {
        .cfg = &cfg,
        .db = &db,
        .registry = &registry,
        .kernel = &kernel,
        .plane = MCP_PLANE_PUBLIC
    };
    app_ctx_t app_local = {
        .cfg = &cfg,
        .db = &db,
        .registry = &registry,
        .kernel = &kernel,
        .plane = MCP_PLANE_LOCAL
    };

    http_server_t *srv = http_server_create(
        cfg.listen_host, cfg.listen_port,
        cfg.worker_threads, cfg.max_request_bytes,
        handle_http, &app_public, errbuf, sizeof(errbuf));
    if (!srv) {
        log_error("main", "public server init failed: %s", errbuf);
        provider_manager_destroy(pm);
        job_manager_destroy(job_mgr);
        tool_registry_destroy(&registry);
        db_close(&db);
        config_free(&cfg);
        curl_global_cleanup();
        return 1;
    }

    http_server_t *local_srv = nullptr;
    pthread_t local_th;
    bool local_th_started = false;
    if (cfg.local_listener.enabled) {
        local_srv = http_server_create(
            cfg.local_listener.listen_host, cfg.local_listener.listen_port,
            cfg.worker_threads, cfg.max_request_bytes,
            handle_http, &app_local, errbuf, sizeof(errbuf));
        if (!local_srv) {
            log_error("main", "local server init failed: %s", errbuf);
            http_server_destroy(srv);
            provider_manager_destroy(pm);
            job_manager_destroy(job_mgr);
            tool_registry_destroy(&registry);
            db_close(&db);
            config_free(&cfg);
            curl_global_cleanup();
            return 1;
        }
    }

    g_server = srv;
    g_local_server = local_srv;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    tool_snapshot_t *snap = tool_registry_get(&registry);
    size_t pub_cnt = tool_snapshot_stats_for_plane(snap, MCP_PLANE_PUBLIC, cfg.local_listener.include_public_tools, nullptr);
    size_t loc_cnt = tool_snapshot_stats_for_plane(snap, MCP_PLANE_LOCAL, cfg.local_listener.include_public_tools, nullptr);
    log_info("main", "mcpd public plane listening on %s:%u (publicOrigin=%s, publicTools=%zu)",
             cfg.listen_host, http_server_bound_port(srv), cfg.public_origin, pub_cnt);
    if (local_srv) {
        local_th_started = (pthread_create(&local_th, nullptr, local_server_thread_main, local_srv) == 0);
        log_info("main", "mcpd local plane listening on %s:%u (auth=%s, localTools=%zu)",
                 cfg.local_listener.listen_host, http_server_bound_port(local_srv),
                 cfg.local_listener.auth_mode, loc_cnt);
    }
    tool_snapshot_release(snap);

    http_server_run(srv);

    log_info("main", "shutting down...");
    if (local_srv) {
        http_server_stop(local_srv);
        if (local_th_started) {
            pthread_join(local_th, nullptr);
        }
        http_server_destroy(local_srv);
        g_local_server = nullptr;
    }
    http_server_destroy(srv);
    g_server = nullptr;
    provider_manager_destroy(pm);
    job_manager_destroy(job_mgr);
    tool_registry_destroy(&registry);
    db_close(&db);
    config_free(&cfg);
    curl_global_cleanup();
    return 0;
}

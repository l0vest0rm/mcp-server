#include "auth/oauth.h"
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

#include <curl/curl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    mcp_config_t *cfg;
    mcp_db_t *db;
    tool_registry_t *registry;
    mcp_kernel_t *kernel;
} app_ctx_t;

static http_server_t *g_server = nullptr;

static void on_signal([[maybe_unused]] int sig) {
    if (g_server) {
        http_server_stop(g_server);
    }
}

static void handle_http(http_req_t *req, http_resp_t *resp, void *vctx) {
    app_ctx_t *app = (app_ctx_t *)vctx;

    const char *origin = http_req_header(req, "origin");
    const char *ua = http_req_header(req, "user-agent");
    if (strcmp(req->path, "/healthz") != 0) {
        log_info("http", "%s %s ua=%s proto=%s",
                 req->method, req->path,
                 ua ? ua : "",
                 http_req_header(req, "mcp-protocol-version") ? http_req_header(req, "mcp-protocol-version") : "");
    }
    if (!config_origin_allowed(app->cfg, origin)) {
        log_error("http", "origin_rejected origin=%s", origin ? origin : "");
        http_resp_json(resp, &req->arena, 403, "{\"error\":\"origin_not_allowed\"}");
        return;
    }

    if (strcmp(req->path, "/healthz") == 0 || strcmp(req->path, "/server-health") == 0) {
        tool_snapshot_t *snap = tool_registry_get(app->registry);
        char *body = arena_sprintf(&req->arena,
            "{\"ok\":true,\"version\":\"0.1.0-c\",\"mode\":\"single-machine\","
            "\"modernProtocolEnabled\":%s,\"toolCount\":%zu,\"catalogGeneration\":\"%s\"}",
            app->cfg->modern_protocol_enabled ? "true" : "false",
            snap->count, snap->generation);
        tool_snapshot_release(snap);
        http_resp_json(resp, &req->arena, 200, body);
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
        "  mcpd serve --config <path> [--secrets <path>]\n"
        "  mcpd import-oauth --config <path> [--secrets <path>] --from <legacy-server.sqlite3>\n");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }
    const char *cmd = argv[1];
    const char *config_path = nullptr;
    const char *secrets_path = nullptr;
    const char *import_from = nullptr;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--secrets") == 0 && i + 1 < argc) {
            secrets_path = argv[++i];
        } else if (strcmp(argv[i], "--from") == 0 && i + 1 < argc) {
            import_from = argv[++i];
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

    if (strcmp(cmd, "import-oauth") == 0) {
        if (!import_from) {
            fprintf(stderr, "Missing --from <legacy-server.sqlite3>\n");
            db_close(&db);
            config_free(&cfg);
            curl_global_cleanup();
            return 2;
        }
        int imported = 0;
        if (!db_import_legacy_oauth(&db, import_from, &imported, errbuf, sizeof(errbuf))) {
            log_error("main", "import failed: %s", errbuf);
            db_close(&db);
            config_free(&cfg);
            curl_global_cleanup();
            return 1;
        }
        printf("Imported %d OAuth clients.\n", imported);
        db_close(&db);
        config_free(&cfg);
        curl_global_cleanup();
        return 0;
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

    app_ctx_t app = {
        .cfg = &cfg,
        .db = &db,
        .registry = &registry,
        .kernel = &kernel
    };

    http_server_t *srv = http_server_create(
        cfg.listen_host, cfg.listen_port,
        cfg.worker_threads, cfg.max_request_bytes,
        handle_http, &app, errbuf, sizeof(errbuf));
    if (!srv) {
        log_error("main", "server init failed: %s", errbuf);
        provider_manager_destroy(pm);
        job_manager_destroy(job_mgr);
        tool_registry_destroy(&registry);
        db_close(&db);
        config_free(&cfg);
        curl_global_cleanup();
        return 1;
    }

    g_server = srv;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    tool_snapshot_t *snap = tool_registry_get(&registry);
    log_info("main", "mcpd listening on %s:%u (publicOrigin=%s, tools=%zu)",
             cfg.listen_host, http_server_bound_port(srv), cfg.public_origin, snap->count);
    tool_snapshot_release(snap);

    http_server_run(srv);

    log_info("main", "shutting down...");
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

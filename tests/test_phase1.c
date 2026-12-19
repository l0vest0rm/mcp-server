#include "auth/oauth.h"
#include "core/arena.h"
#include "core/config.h"
#include "core/crypto.h"
#include "core/strbuf.h"
#include "net/server.h"
#include "state/db.h"

#include <assert.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <yyjson.h>

typedef struct {
    mcp_config_t *cfg;
    mcp_db_t *db;
} test_app_t;

static void test_router(http_req_t *req, http_resp_t *resp, void *vctx) {
    test_app_t *app = (test_app_t *)vctx;
    if (strcmp(req->path, "/healthz") == 0) {
        http_resp_json(resp, &req->arena, 200, "{\"ok\":true}");
        return;
    }
    if (strcmp(req->path, "/sse-test") == 0) {
        http_sse_begin(req->fd, resp);
        http_sse_send_comment(req->fd, "keepalive");
        http_sse_send_event(req->fd, "message", "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"ok\":true}}");
        return;
    }
    if (strcmp(req->path, "/.well-known/oauth-protected-resource/mcp") == 0) {
        oauth_handle_protected_resource(app->cfg, req, resp);
        return;
    }
    if (strcmp(req->path, "/.well-known/oauth-authorization-server") == 0) {
        oauth_handle_auth_server_metadata(app->cfg, req, resp);
        return;
    }
    if (strcmp(req->path, "/oauth/register") == 0) {
        oauth_handle_register(app->cfg, app->db, req, resp);
        return;
    }
    if (strcmp(req->path, "/oauth/authorize") == 0) {
        if (strcmp(req->method, "GET") == 0) oauth_handle_authorize_get(app->cfg, app->db, req, resp);
        else oauth_handle_authorize_post(app->cfg, app->db, req, resp);
        return;
    }
    if (strcmp(req->path, "/oauth/token") == 0) {
        oauth_handle_token(app->cfg, app->db, req, resp);
        return;
    }
    if (strcmp(req->path, "/mcp") == 0) {
        oauth_principal_t p;
        if (!oauth_verify_bearer(app->cfg, req, &p)) {
            http_resp_json(resp, &req->arena, 401, "{\"error\":\"unauthorized\"}");
            return;
        }
        char *body = arena_sprintf(&req->arena, "{\"client_id\":\"%s\",\"scoped\":%s}",
                                   p.client_id, p.scoped ? "true" : "false");
        http_resp_json(resp, &req->arena, 200, body);
        return;
    }
    http_resp_json(resp, &req->arena, 404, "{\"error\":\"not_found\"}");
}

static void *server_thread(void *arg) {
    http_server_run((http_server_t *)arg);
    return nullptr;
}

typedef struct {
    strbuf_t body;
    strbuf_t headers;
    long status;
} curl_resp_t;

static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    strbuf_t *sb = (strbuf_t *)userdata;
    sb_append(sb, ptr, size * nmemb);
    return size * nmemb;
}

static void http_call(const char *method, const char *url, const char *body,
                      const char *content_type, const char *auth_header, curl_resp_t *out) {
    memset(out, 0, sizeof(*out));
    sb_init(&out->body);
    sb_init(&out->headers);

    CURL *curl = curl_easy_init();
    assert(curl != nullptr);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out->body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &out->headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);

    struct curl_slist *hdrs = nullptr;
    if (content_type) {
        char buf[128];
        snprintf(buf, sizeof(buf), "Content-Type: %s", content_type);
        hdrs = curl_slist_append(hdrs, buf);
    }
    if (auth_header) {
        char buf[1024];
        snprintf(buf, sizeof(buf), "Authorization: %s", auth_header);
        hdrs = curl_slist_append(hdrs, buf);
    }
    if (hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    }

    CURLcode res = curl_easy_perform(curl);
    assert(res == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out->status);

    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
}

static void test_core(void) {
    arena_t a;
    arena_init(&a, 256);
    char *s = arena_sprintf(&a, "hello-%d", 42);
    assert(strcmp(s, "hello-42") == 0);

    char hex[65];
    crypto_sha256_hex("abc", 3, hex);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    char b64[64];
    size_t blen = crypto_base64url_encode((const uint8_t *)"hello world", 11, b64, sizeof(b64));
    assert(blen == 15 && strcmp(b64, "aGVsbG8gd29ybGQ") == 0);

    uint8_t dec[64];
    size_t dlen = 0;
    assert(crypto_base64url_decode(b64, blen, dec, sizeof(dec), &dlen));
    assert(dlen == 11 && memcmp(dec, "hello world", 11) == 0);

    char uuid[37];
    crypto_uuid_v4(uuid);
    assert(strlen(uuid) == 36 && uuid[14] == '4');

    assert(crypto_const_eq("secret123", "secret123"));
    assert(!crypto_const_eq("secret123", "secret124"));
    assert(!crypto_const_eq("secret123", "secret12"));

    kv_list_t kv;
    const char *qs = "a=1&b=hello+world&c=%2Fmcp%3Ffoo%3Dbar";
    assert(parse_urlencoded(&a, qs, strlen(qs), true, &kv));
    assert(strcmp(kv_get(&kv, "a"), "1") == 0);
    assert(strcmp(kv_get(&kv, "b"), "hello world") == 0);
    assert(strcmp(kv_get(&kv, "c"), "/mcp?foo=bar") == 0);

    arena_destroy(&a);
    printf("[PASS] test_core\n");
}

static void test_http_and_oauth_e2e(void) {
    char tmpdir[] = "/tmp/mcpd-test-XXXXXX";
    assert(mkdtemp(tmpdir) != nullptr);

    char cfg_path[256], sec_path[256], db_path[256], legacy_path[256];
    snprintf(cfg_path, sizeof(cfg_path), "%s/config.json", tmpdir);
    snprintf(sec_path, sizeof(sec_path), "%s/secrets.json", tmpdir);
    snprintf(db_path, sizeof(db_path), "%s/mcp.sqlite3", tmpdir);
    snprintf(legacy_path, sizeof(legacy_path), "%s/legacy.sqlite3", tmpdir);

    FILE *f = fopen(cfg_path, "wb");
    assert(f != nullptr);
    fprintf(f, "{\"listenHost\":\"127.0.0.1\",\"listenPort\":0,\"publicOrigin\":\"https://rs.m2ai.cc\",\"stateDb\":\"%s\"}", db_path);
    fclose(f);

    f = fopen(sec_path, "wb");
    assert(f != nullptr);
    fprintf(f, "{\"oauthOwnerCode\":\"owner-pass-123\",\"oauthSigningSecret\":\"super-signing-secret-key\"}");
    fclose(f);

    mcp_config_t cfg;
    char err[256];
    assert(config_load(cfg_path, sec_path, &cfg, err, sizeof(err)));

    mcp_db_t db;
    assert(db_open(&db, cfg.state_db, err, sizeof(err)));

    /* Create a legacy DB and test import-oauth */
    sqlite3 *ldb = nullptr;
    assert(sqlite3_open(legacy_path, &ldb) == SQLITE_OK);
    assert(sqlite3_exec(ldb,
        "CREATE TABLE oauth_clients(id TEXT PRIMARY KEY, redirect_uris TEXT NOT NULL, secret_hash TEXT, expires_at INTEGER NOT NULL);"
        "INSERT INTO oauth_clients VALUES('legacy-cid','[\"https://chatgpt.com/cb\"]',NULL,9999999999);",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(ldb);

    int imported = 0;
    assert(db_import_legacy_oauth(&db, legacy_path, &imported, err, sizeof(err)));
    assert(imported == 1);

    test_app_t app = { .cfg = &cfg, .db = &db };
    http_server_t *srv = http_server_create("127.0.0.1", 0, 4, 1048576, test_router, &app, err, sizeof(err));
    assert(srv != nullptr);
    uint16_t port = http_server_bound_port(srv);
    assert(port > 0);

    pthread_t th;
    assert(pthread_create(&th, nullptr, server_thread, srv) == 0);

    char url[512];
    curl_resp_t r;

    /* 1. Health */
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/healthz", port);
    http_call("GET", url, nullptr, nullptr, nullptr, &r);
    assert(r.status == 200 && strstr(r.body.data, "\"ok\":true") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* 2. SSE streaming */
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/sse-test", port);
    http_call("GET", url, nullptr, nullptr, nullptr, &r);
    assert(r.status == 200);
    assert(strstr(r.headers.data, "text/event-stream") != nullptr);
    assert(strstr(r.body.data, ": keepalive\n\n") != nullptr);
    assert(strstr(r.body.data, "event: message\ndata: ") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* 3. OAuth metadata */
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/.well-known/oauth-authorization-server", port);
    http_call("GET", url, nullptr, nullptr, nullptr, &r);
    assert(r.status == 200 && strstr(r.body.data, "\"issuer\":\"https://rs.m2ai.cc\"") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* 4. OAuth dynamic client registration */
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/oauth/register", port);
    http_call("POST", url, "{\"redirect_uris\":[\"https://gemini.google.com/cb\"],\"token_endpoint_auth_method\":\"none\"}",
              "application/json", nullptr, &r);
    assert(r.status == 201);
    yyjson_doc *reg_doc = yyjson_read(r.body.data, r.body.len, 0);
    assert(reg_doc != nullptr);
    const char *cid_s = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(reg_doc), "client_id"));
    assert(cid_s != nullptr && strlen(cid_s) == 36);
    char client_id[64];
    snprintf(client_id, sizeof(client_id), "%s", cid_s);
    yyjson_doc_free(reg_doc);
    sb_free(&r.body); sb_free(&r.headers);

    /* 5. PKCE challenge & authorize GET + POST */
    const char *verifier = "test-pkce-verifier-string-1234567890";
    uint8_t dig[32];
    crypto_sha256_raw(verifier, strlen(verifier), dig);
    char challenge[48];
    crypto_base64url_encode(dig, 32, challenge, sizeof(challenge));

    snprintf(url, sizeof(url),
        "http://127.0.0.1:%u/oauth/authorize?client_id=%s&redirect_uri=https%%3A%%2F%%2Fgemini.google.com%%2Fcb"
        "&response_type=code&state=st1&code_challenge=%s&code_challenge_method=S256",
        port, client_id, challenge);
    http_call("GET", url, nullptr, nullptr, nullptr, &r);
    assert(r.status == 200 && strstr(r.body.data, "Owner access code") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    char form_body[1024];
    snprintf(form_body, sizeof(form_body),
        "client_id=%s&redirect_uri=https%%3A%%2F%%2Fgemini.google.com%%2Fcb&resource=https%%3A%%2F%%2Frs.m2ai.cc%%2Fmcp"
        "&state=st1&code_challenge=%s&owner_code=owner-pass-123&mode=all",
        client_id, challenge);
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/oauth/authorize", port);
    http_call("POST", url, form_body, "application/x-www-form-urlencoded", nullptr, &r);
    assert(r.status == 303);
    const char *loc = strcasestr(r.headers.data, "Location: ");
    assert(loc != nullptr);
    const char *code_start = strstr(loc, "code=");
    assert(code_start != nullptr);
    code_start += 5;
    const char *code_end = strchr(code_start, '&');
    assert(code_end != nullptr);
    char auth_code[1024];
    size_t clen = (size_t)(code_end - code_start);
    assert(clen < sizeof(auth_code));
    memcpy(auth_code, code_start, clen);
    auth_code[clen] = '\0';
    sb_free(&r.body); sb_free(&r.headers);

    /* 6. Exchange code for access_token & refresh_token */
    snprintf(form_body, sizeof(form_body),
        "grant_type=authorization_code&code=%s&code_verifier=%s&redirect_uri=https%%3A%%2F%%2Fgemini.google.com%%2Fcb&client_id=%s",
        auth_code, verifier, client_id);
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/oauth/token", port);
    http_call("POST", url, form_body, "application/x-www-form-urlencoded", nullptr, &r);
    assert(r.status == 200);
    yyjson_doc *tok_doc = yyjson_read(r.body.data, r.body.len, 0);
    assert(tok_doc != nullptr);
    const char *at = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(tok_doc), "access_token"));
    const char *rt = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(tok_doc), "refresh_token"));
    assert(at != nullptr && rt != nullptr);
    char bearer[1024], refresh_tok[1024];
    snprintf(bearer, sizeof(bearer), "Bearer %s", at);
    snprintf(refresh_tok, sizeof(refresh_tok), "%s", rt);
    yyjson_doc_free(tok_doc);
    sb_free(&r.body); sb_free(&r.headers);

    /* 7. Replay of same code must be rejected */
    http_call("POST", url, form_body, "application/x-www-form-urlencoded", nullptr, &r);
    assert(r.status == 400);
    sb_free(&r.body); sb_free(&r.headers);

    /* 8. Refresh token works */
    snprintf(form_body, sizeof(form_body), "grant_type=refresh_token&refresh_token=%s&client_id=%s", refresh_tok, client_id);
    http_call("POST", url, form_body, "application/x-www-form-urlencoded", nullptr, &r);
    assert(r.status == 200 && strstr(r.body.data, "\"access_token\"") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* 9. /mcp requires valid Bearer */
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/mcp", port);
    http_call("POST", url, "{}", "application/json", nullptr, &r);
    assert(r.status == 401);
    sb_free(&r.body); sb_free(&r.headers);

    http_call("POST", url, "{}", "application/json", bearer, &r);
    assert(r.status == 200 && strstr(r.body.data, client_id) != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    http_server_stop(srv);
    pthread_join(th, nullptr);
    http_server_destroy(srv);
    db_close(&db);
    config_free(&cfg);

    unlink(cfg_path);
    unlink(sec_path);
    unlink(db_path);
    unlink(legacy_path);
    rmdir(tmpdir);
    printf("[PASS] test_http_and_oauth_e2e\n");
}

int main(void) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    test_core();
    test_http_and_oauth_e2e();
    curl_global_cleanup();
    printf("ALL PHASE 1 TESTS PASSED!\n");
    return 0;
}

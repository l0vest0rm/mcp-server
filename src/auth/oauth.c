#include "auth/oauth.h"
#include "core/crypto.h"
#include "core/log.h"
#include "core/strbuf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static constexpr size_t MAX_REDIRECT_URIS = 10;

static const char *oauth_resource_url(arena_t *a, const mcp_config_t *cfg) {
    return arena_sprintf(a, "%s/mcp", cfg->public_origin);
}

char *oauth_sign_token(arena_t *a, const mcp_config_t *cfg, yyjson_mut_doc *claims_doc, uint64_t ttl_sec) {
    yyjson_mut_val *root = yyjson_mut_doc_get_root(claims_doc);
    yyjson_mut_obj_remove_key(root, "exp");
    yyjson_mut_obj_add_uint(claims_doc, root, "exp", now_unix_sec() + ttl_sec);

    size_t jlen = 0;
    char *json = yyjson_mut_write(claims_doc, 0, &jlen);
    if (!json) return nullptr;

    size_t b64_cap = ((jlen * 4) + 2) / 3 + 2;
    char *payload = arena_alloc(a, b64_cap);
    if (!payload) {
        free(json);
        return nullptr;
    }
    size_t plen = crypto_base64url_encode((const uint8_t *)json, jlen, payload, b64_cap);
    free(json);
    if (plen == 0) return nullptr;

    char mac[48];
    if (!crypto_hmac_sha256_b64url(cfg->oauth_signing_secret, payload, mac)) {
        return nullptr;
    }
    return arena_sprintf(a, "%s.%s", payload, mac);
}

yyjson_doc *oauth_verify_token(const mcp_config_t *cfg, const char *token_str) {
    if (!token_str) return nullptr;
    const char *dot = strchr(token_str, '.');
    if (!dot || dot == token_str || dot[1] == '\0') return nullptr;

    size_t plen = (size_t)(dot - token_str);
    if (plen > 8192) return nullptr;

    char *payload = malloc(plen + 1);
    if (!payload) return nullptr;
    memcpy(payload, token_str, plen);
    payload[plen] = '\0';

    char expected_mac[48];
    bool mac_ok = crypto_hmac_sha256_b64url(cfg->oauth_signing_secret, payload, expected_mac) &&
                  crypto_const_eq(expected_mac, dot + 1);
    if (!mac_ok) {
        free(payload);
        return nullptr;
    }

    size_t dec_cap = (plen * 3) / 4 + 4;
    uint8_t *dec = malloc(dec_cap);
    if (!dec) {
        free(payload);
        return nullptr;
    }
    size_t dec_len = 0;
    bool dec_ok = crypto_base64url_decode(payload, plen, dec, dec_cap, &dec_len);
    free(payload);
    if (!dec_ok) {
        free(dec);
        return nullptr;
    }

    yyjson_doc *doc = yyjson_read((const char *)dec, dec_len, 0);
    free(dec);
    if (!doc) return nullptr;

    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *exp = yyjson_obj_get(root, "exp");
    if (!root || !yyjson_is_obj(root) || !exp || !yyjson_is_uint(exp) ||
        yyjson_get_uint(exp) <= now_unix_sec()) {
        yyjson_doc_free(doc);
        return nullptr;
    }
    return doc;
}

static bool extract_tool_grant(arena_t *a, yyjson_val *root, const char *full_kind, const char *scoped_kind,
                               bool *is_scoped, const char ***out_tools, size_t *out_count) {
    yyjson_val *kind_v = yyjson_obj_get(root, "kind");
    if (!kind_v || !yyjson_is_str(kind_v)) return false;
    const char *kind = yyjson_get_str(kind_v);

    if (strcmp(kind, full_kind) == 0) {
        if (yyjson_obj_get(root, "allowed_tools") != nullptr) return false;
        *is_scoped = false;
        *out_tools = nullptr;
        *out_count = 0;
        return true;
    }
    if (strcmp(kind, scoped_kind) == 0) {
        yyjson_val *arr = yyjson_obj_get(root, "allowed_tools");
        if (!arr || !yyjson_is_arr(arr)) return false;
        size_t n = yyjson_arr_size(arr);
        if (n == 0 || n > 256) return false;
        const char **tools = arena_calloc(a, n, sizeof(const char *));
        if (!tools) return false;
        size_t idx, max;
        yyjson_val *item;
        size_t cnt = 0;
        yyjson_arr_foreach(arr, idx, max, item) {
            if (!yyjson_is_str(item)) return false;
            tools[cnt++] = arena_strdup(a, yyjson_get_str(item));
        }
        *is_scoped = true;
        *out_tools = tools;
        *out_count = cnt;
        return true;
    }
    return false;
}

bool oauth_verify_bearer(const mcp_config_t *cfg, http_req_t *req, oauth_principal_t *out) {
    memset(out, 0, sizeof(*out));
    const char *auth = http_req_header(req, "authorization");
    if (!auth || strncmp(auth, "Bearer ", 7) != 0) return false;

    yyjson_doc *doc = oauth_verify_token(cfg, auth + 7);
    if (!doc) return false;

    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *cid = yyjson_obj_get(root, "client_id");
    yyjson_val *res = yyjson_obj_get(root, "resource");
    const char *expected_res = oauth_resource_url(&req->arena, cfg);

    bool ok = cid && yyjson_is_str(cid) && yyjson_get_str(cid)[0] != '\0' &&
              res && yyjson_is_str(res) && strcmp(yyjson_get_str(res), expected_res) == 0 &&
              extract_tool_grant(&req->arena, root, "access", "scoped_access",
                                 &out->scoped, &out->allowed_tools, &out->allowed_tools_count);
    if (ok) {
        out->client_id = arena_strdup(&req->arena, yyjson_get_str(cid));
        out->plane = MCP_PLANE_PUBLIC;
    }
    yyjson_doc_free(doc);
    return ok && out->client_id != nullptr;
}

bool oauth_verify_local(const mcp_config_t *cfg, http_req_t *req, oauth_principal_t *out) {
    memset(out, 0, sizeof(*out));
    out->plane = MCP_PLANE_LOCAL;
    out->client_id = "local-agent";
    out->scoped = false;

    if (cfg->local_listener.auth_mode && strcmp(cfg->local_listener.auth_mode, "none") == 0) {
        return true;
    }
    if (!cfg->local_bearer_token || !cfg->local_bearer_token[0]) {
        return false;
    }
    const char *auth = http_req_header(req, "authorization");
    if (!auth || strncmp(auth, "Bearer ", 7) != 0) {
        return false;
    }
    return crypto_const_eq(auth + 7, cfg->local_bearer_token);
}

void oauth_handle_protected_resource(const mcp_config_t *cfg, http_req_t *req, http_resp_t *resp) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    const char *res = oauth_resource_url(&req->arena, cfg);
    yyjson_mut_obj_add_str(doc, root, "resource", res);
    yyjson_mut_val *servers = yyjson_mut_arr(doc);
    yyjson_mut_arr_add_str(doc, servers, cfg->public_origin);
    yyjson_mut_obj_add_val(doc, root, "authorization_servers", servers);
    yyjson_mut_val *scopes = yyjson_mut_arr(doc);
    yyjson_mut_arr_add_str(doc, scopes, "mcp:access");
    yyjson_mut_obj_add_val(doc, root, "scopes_supported", scopes);

    char *json = yyjson_mut_write(doc, 0, nullptr);
    http_resp_json(resp, &req->arena, 200, json);
    free(json);
    yyjson_mut_doc_free(doc);
}

void oauth_handle_auth_server_metadata(const mcp_config_t *cfg, http_req_t *req, http_resp_t *resp) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    yyjson_mut_obj_add_str(doc, root, "issuer", cfg->public_origin);
    yyjson_mut_obj_add_str(doc, root, "authorization_endpoint", arena_sprintf(&req->arena, "%s/oauth/authorize", cfg->public_origin));
    yyjson_mut_obj_add_str(doc, root, "token_endpoint", arena_sprintf(&req->arena, "%s/oauth/token", cfg->public_origin));
    yyjson_mut_obj_add_str(doc, root, "registration_endpoint", arena_sprintf(&req->arena, "%s/oauth/register", cfg->public_origin));

    const char *scopes[] = {"mcp:access"};
    const char *resp_types[] = {"code"};
    const char *grant_types[] = {"authorization_code", "refresh_token"};
    const char *auth_methods[] = {"none", "client_secret_basic", "client_secret_post"};
    const char *pkce_methods[] = {"S256"};

    yyjson_mut_obj_add_val(doc, root, "scopes_supported", yyjson_mut_arr_with_str(doc, scopes, 1));
    yyjson_mut_obj_add_val(doc, root, "response_types_supported", yyjson_mut_arr_with_str(doc, resp_types, 1));
    yyjson_mut_obj_add_val(doc, root, "grant_types_supported", yyjson_mut_arr_with_str(doc, grant_types, 2));
    yyjson_mut_obj_add_val(doc, root, "token_endpoint_auth_methods_supported", yyjson_mut_arr_with_str(doc, auth_methods, 3));
    yyjson_mut_obj_add_val(doc, root, "code_challenge_methods_supported", yyjson_mut_arr_with_str(doc, pkce_methods, 1));
    yyjson_mut_obj_add_bool(doc, root, "authorization_response_iss_parameter_supported", true);

    char *json = yyjson_mut_write(doc, 0, nullptr);
    http_resp_json(resp, &req->arena, 200, json);
    free(json);
    yyjson_mut_doc_free(doc);
}

void oauth_handle_register([[maybe_unused]] const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp) {
    yyjson_doc *doc = yyjson_read(req->body, req->body_len, 0);
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc))) {
        if (doc) yyjson_doc_free(doc);
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_client_metadata\"}");
        return;
    }
    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *uris = yyjson_obj_get(root, "redirect_uris");
    size_t uri_count = (uris && yyjson_is_arr(uris)) ? yyjson_arr_size(uris) : 0;
    bool uris_ok = (uri_count > 0 && uri_count <= MAX_REDIRECT_URIS);
    if (uris_ok) {
        size_t idx, max;
        yyjson_val *item;
        yyjson_arr_foreach(uris, idx, max, item) {
            if (!yyjson_is_str(item) || strncmp(yyjson_get_str(item), "https://", 8) != 0) {
                uris_ok = false;
                break;
            }
        }
    }
    if (!uris_ok) {
        yyjson_doc_free(doc);
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_client_metadata\"}");
        return;
    }

    yyjson_val *am_v = yyjson_obj_get(root, "token_endpoint_auth_method");
    const char *auth_method = (am_v && yyjson_is_str(am_v)) ? yyjson_get_str(am_v) : "none";
    if (strcmp(auth_method, "none") != 0 &&
        strcmp(auth_method, "client_secret_basic") != 0 &&
        strcmp(auth_method, "client_secret_post") != 0) {
        yyjson_doc_free(doc);
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_client_metadata\"}");
        return;
    }

    char client_id[37];
    crypto_uuid_v4(client_id);

    char client_secret[65] = {};
    char secret_hash[65] = {};
    bool has_secret = (strcmp(auth_method, "none") != 0);
    if (has_secret) {
        crypto_random_hex(32, client_secret);
        crypto_sha256_hex(client_secret, 64, secret_hash);
    }

    char *uris_json = yyjson_val_write(uris, 0, nullptr);
    uint64_t now = now_unix_sec();
    uint64_t exp = now + 31536000u;
    bool inserted = uris_json && db_oauth_insert_client(db, client_id, uris_json, has_secret ? secret_hash : nullptr, exp);
    free(uris_json);
    if (!inserted) {
        yyjson_doc_free(doc);
        http_resp_json(resp, &req->arena, 500, "{\"error\":\"server_error\"}");
        return;
    }

    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *oroot = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, oroot);
    yyjson_mut_obj_add_strcpy(out, oroot, "client_id", client_id);
    yyjson_mut_obj_add_uint(out, oroot, "client_id_issued_at", now);
    yyjson_mut_obj_add_val(out, oroot, "redirect_uris", yyjson_val_mut_copy(out, uris));
    yyjson_mut_obj_add_strcpy(out, oroot, "token_endpoint_auth_method", auth_method);

    yyjson_val *gt = yyjson_obj_get(root, "grant_types");
    if (gt && yyjson_is_arr(gt)) {
        yyjson_mut_obj_add_val(out, oroot, "grant_types", yyjson_val_mut_copy(out, gt));
    } else {
        const char *def_gt[] = {"authorization_code", "refresh_token"};
        yyjson_mut_obj_add_val(out, oroot, "grant_types", yyjson_mut_arr_with_str(out, def_gt, 2));
    }
    yyjson_val *rt = yyjson_obj_get(root, "response_types");
    if (rt && yyjson_is_arr(rt)) {
        yyjson_mut_obj_add_val(out, oroot, "response_types", yyjson_val_mut_copy(out, rt));
    } else {
        const char *def_rt[] = {"code"};
        yyjson_mut_obj_add_val(out, oroot, "response_types", yyjson_mut_arr_with_str(out, def_rt, 1));
    }
    yyjson_val *sc = yyjson_obj_get(root, "scope");
    yyjson_mut_obj_add_strcpy(out, oroot, "scope", (sc && yyjson_is_str(sc)) ? yyjson_get_str(sc) : "mcp:access");

    yyjson_val *cname = yyjson_obj_get(root, "client_name");
    if (cname && yyjson_is_str(cname)) {
        yyjson_mut_obj_add_strcpy(out, oroot, "client_name", yyjson_get_str(cname));
    }
    if (has_secret) {
        yyjson_mut_obj_add_strcpy(out, oroot, "client_secret", client_secret);
        yyjson_mut_obj_add_uint(out, oroot, "client_secret_expires_at", exp);
    }

    char *resp_json = yyjson_mut_write(out, 0, nullptr);
    http_resp_json(resp, &req->arena, 201, resp_json);
    free(resp_json);
    yyjson_mut_doc_free(out);
    yyjson_doc_free(doc);
}

static bool client_redirect_allowed(mcp_db_t *db, const char *client_id, const char *redirect_uri) {
    if (!client_id || !redirect_uri) return false;
    char uris_buf[4096];
    uint64_t exp = 0;
    if (!db_oauth_get_client(db, client_id, uris_buf, sizeof(uris_buf), nullptr, 0, nullptr, &exp)) {
        return false;
    }
    if (exp <= now_unix_sec()) return false;
    yyjson_doc *doc = yyjson_read(uris_buf, strlen(uris_buf), 0);
    if (!doc) return false;
    yyjson_val *arr = yyjson_doc_get_root(doc);
    bool matched = false;
    if (arr && yyjson_is_arr(arr)) {
        size_t idx, max;
        yyjson_val *item;
        yyjson_arr_foreach(arr, idx, max, item) {
            if (yyjson_is_str(item) && strcmp(yyjson_get_str(item), redirect_uri) == 0) {
                matched = true;
                break;
            }
        }
    }
    yyjson_doc_free(doc);
    return matched;
}

static bool client_secret_valid(mcp_db_t *db, const char *client_id, const char *supplied_secret) {
    char secret_hash[128];
    bool has_secret = false;
    if (!db_oauth_get_client(db, client_id, nullptr, 0, secret_hash, sizeof(secret_hash), &has_secret, nullptr)) {
        return false;
    }
    if (!has_secret) return true;
    if (!supplied_secret || supplied_secret[0] == '\0') return false;
    char actual_hash[65];
    crypto_sha256_hex(supplied_secret, strlen(supplied_secret), actual_hash);
    return crypto_const_eq(actual_hash, secret_hash);
}

static void set_approval_headers(http_resp_t *resp, arena_t *a) {
    http_resp_set_header(resp, a, "Cache-Control", "no-store");
    http_resp_set_header(resp, a, "Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'");
    http_resp_set_header(resp, a, "X-Frame-Options", "DENY");
}

static void append_hidden(strbuf_t *sb, const char *name, const char *val) {
    sb_appendf(sb, "<input type=\"hidden\" name=\"%s\" value=\"", name);
    sb_append_html_escaped(sb, val);
    sb_append_str(sb, "\">");
}

void oauth_handle_authorize_get(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp) {
    kv_list_t q;
    if (!parse_urlencoded(&req->arena, req->query, strlen(req->query), true, &q)) {
        http_resp_html(resp, &req->arena, 400, "Invalid OAuth authorization request.");
        return;
    }
    const char *client_id = kv_get(&q, "client_id");
    const char *redirect_uri = kv_get(&q, "redirect_uri");
    const char *response_type = kv_get(&q, "response_type");
    const char *state = kv_get(&q, "state");
    const char *challenge = kv_get(&q, "code_challenge");
    const char *challenge_method = kv_get(&q, "code_challenge_method");
    const char *expected_res = oauth_resource_url(&req->arena, cfg);
    const char *resource = kv_get(&q, "resource");
    if (!resource || !resource[0]) resource = expected_res;

    if (!client_id || !redirect_uri || !state || !challenge ||
        !response_type || strcmp(response_type, "code") != 0 ||
        !challenge_method || strcmp(challenge_method, "S256") != 0 ||
        strcmp(resource, expected_res) != 0 ||
        !client_redirect_allowed(db, client_id, redirect_uri)) {
        http_resp_html(resp, &req->arena, 400, "Invalid OAuth authorization request.");
        return;
    }

    strbuf_t html;
    sb_init(&html);
    sb_append_str(&html,
        "<!doctype html><meta name=viewport content=\"width=device-width, initial-scale=1\">"
        "<title>Authorize MCP Server</title><main><h1>Authorize MCP Server</h1><p>Client callback: ");
    sb_append_html_escaped(&html, redirect_uri);
    sb_append_str(&html, "</p><form method=post>");
    append_hidden(&html, "client_id", client_id);
    append_hidden(&html, "redirect_uri", redirect_uri);
    append_hidden(&html, "resource", resource);
    append_hidden(&html, "state", state);
    append_hidden(&html, "code_challenge", challenge);
    sb_append_str(&html,
        "<label>Owner access code <input type=password name=owner_code required autofocus></label> "
        "<button name=mode value=all>Allow all (default)</button></form></main>");

    set_approval_headers(resp, &req->arena);
    http_resp_html(resp, &req->arena, 200, html.data);
    sb_free(&html);
}

void oauth_handle_authorize_post(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp) {
    kv_list_t form;
    if (!parse_urlencoded(&req->arena, req->body, req->body_len, true, &form)) {
        http_resp_html(resp, &req->arena, 400, "Authorization denied.");
        return;
    }
    const char *client_id = kv_get(&form, "client_id");
    const char *redirect_uri = kv_get(&form, "redirect_uri");
    const char *resource = kv_get(&form, "resource");
    const char *state = kv_get(&form, "state");
    const char *challenge = kv_get(&form, "code_challenge");
    const char *owner_code = kv_get(&form, "owner_code");
    const char *expected_res = oauth_resource_url(&req->arena, cfg);

    if (!client_id || !redirect_uri || !resource || !state || !challenge || !owner_code ||
        !crypto_const_eq(cfg->oauth_owner_code, owner_code) ||
        strcmp(resource, expected_res) != 0 ||
        !client_redirect_allowed(db, client_id, redirect_uri)) {
        http_resp_html(resp, &req->arena, 400, "Authorization denied.");
        return;
    }

    char nonce[37];
    crypto_uuid_v4(nonce);

    yyjson_mut_doc *cdoc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *croot = yyjson_mut_obj(cdoc);
    yyjson_mut_doc_set_root(cdoc, croot);
    yyjson_mut_obj_add_str(cdoc, croot, "kind", "code");
    yyjson_mut_obj_add_str(cdoc, croot, "client_id", client_id);
    yyjson_mut_obj_add_str(cdoc, croot, "redirect_uri", redirect_uri);
    yyjson_mut_obj_add_str(cdoc, croot, "resource", resource);
    yyjson_mut_obj_add_str(cdoc, croot, "challenge", challenge);
    yyjson_mut_obj_add_strcpy(cdoc, croot, "nonce", nonce);

    char *code = oauth_sign_token(&req->arena, cfg, cdoc, 60);
    yyjson_mut_doc_free(cdoc);
    if (!code) {
        http_resp_html(resp, &req->arena, 500, "Server error.");
        return;
    }

    strbuf_t loc;
    sb_init(&loc);
    sb_append_str(&loc, redirect_uri);
    sb_append_char(&loc, strchr(redirect_uri, '?') ? '&' : '?');
    sb_append_str(&loc, "code=");
    sb_append_url_encoded(&loc, code);
    sb_append_str(&loc, "&state=");
    sb_append_url_encoded(&loc, state);
    sb_append_str(&loc, "&iss=");
    sb_append_url_encoded(&loc, cfg->public_origin);

    http_resp_redirect(resp, &req->arena, loc.data);
    sb_free(&loc);
}

static void parse_basic_auth(arena_t *a, const http_req_t *req, const char **out_id, const char **out_secret) {
    *out_id = nullptr;
    *out_secret = nullptr;
    const char *auth = http_req_header(req, "authorization");
    if (!auth || strncasecmp(auth, "Basic ", 6) != 0) return;
    const char *enc = auth + 6;
    size_t elen = strlen(enc);
    uint8_t dec[1024];
    size_t dlen = 0;
    if (elen > 1200 || !crypto_base64_decode(enc, elen, dec, sizeof(dec) - 1, &dlen)) return;
    dec[dlen] = '\0';
    char *colon = strchr((char *)dec, ':');
    if (!colon || colon == (char *)dec) return;
    *colon = '\0';
    *out_id = arena_strdup(a, (char *)dec);
    *out_secret = arena_strdup(a, colon + 1);
}

void oauth_handle_token(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp) {
    kv_list_t form;
    if (!parse_urlencoded(&req->arena, req->body, req->body_len, true, &form)) {
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_request\"}");
        return;
    }
    const char *grant_type = kv_get(&form, "grant_type");
    if (!grant_type) {
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_request\"}");
        return;
    }

    const char *basic_id = nullptr, *basic_secret = nullptr;
    parse_basic_auth(&req->arena, req, &basic_id, &basic_secret);
    const char *req_client = kv_get(&form, "client_id");
    if (!req_client || !req_client[0]) req_client = basic_id;
    const char *req_secret = kv_get(&form, "client_secret");
    if (!req_secret || !req_secret[0]) req_secret = basic_secret;

    const char *client_id = nullptr;
    bool is_scoped = false;
    const char **allowed_tools = nullptr;
    size_t allowed_tools_count = 0;

    if (strcmp(grant_type, "authorization_code") == 0) {
        const char *code_str = kv_get(&form, "code");
        const char *verifier = kv_get(&form, "code_verifier");
        const char *redirect_uri = kv_get(&form, "redirect_uri");
        if (!code_str || !verifier || !redirect_uri || !req_client) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
        yyjson_doc *cdoc = oauth_verify_token(cfg, code_str);
        if (!cdoc) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
        yyjson_val *croot = yyjson_doc_get_root(cdoc);
        yyjson_val *cid_v = yyjson_obj_get(croot, "client_id");
        yyjson_val *ruri_v = yyjson_obj_get(croot, "redirect_uri");
        yyjson_val *res_v = yyjson_obj_get(croot, "resource");
        yyjson_val *ch_v = yyjson_obj_get(croot, "challenge");

        uint8_t digest[32];
        crypto_sha256_raw(verifier, strlen(verifier), digest);
        char computed_challenge[48];
        crypto_base64url_encode(digest, 32, computed_challenge, sizeof(computed_challenge));

        const char *expected_res = oauth_resource_url(&req->arena, cfg);
        bool ok = cid_v && yyjson_is_str(cid_v) && strcmp(yyjson_get_str(cid_v), req_client) == 0 &&
                  ruri_v && yyjson_is_str(ruri_v) && strcmp(yyjson_get_str(ruri_v), redirect_uri) == 0 &&
                  res_v && yyjson_is_str(res_v) && strcmp(yyjson_get_str(res_v), expected_res) == 0 &&
                  ch_v && yyjson_is_str(ch_v) && crypto_const_eq(computed_challenge, yyjson_get_str(ch_v)) &&
                  extract_tool_grant(&req->arena, croot, "code", "scoped_code", &is_scoped, &allowed_tools, &allowed_tools_count) &&
                  client_secret_valid(db, req_client, req_secret);
        if (ok) {
            client_id = arena_strdup(&req->arena, yyjson_get_str(cid_v));
        }
        yyjson_doc_free(cdoc);
        if (!ok) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }

        char code_hash[65];
        crypto_sha256_hex(code_str, strlen(code_str), code_hash);
        if (!db_oauth_consume_code(db, code_hash, now_unix_sec() + 3600)) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
    } else if (strcmp(grant_type, "refresh_token") == 0) {
        const char *rt_str = kv_get(&form, "refresh_token");
        if (!rt_str) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
        yyjson_doc *rdoc = oauth_verify_token(cfg, rt_str);
        if (!rdoc) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
        yyjson_val *rroot = yyjson_doc_get_root(rdoc);
        yyjson_val *cid_v = yyjson_obj_get(rroot, "client_id");
        bool ok = cid_v && yyjson_is_str(cid_v) &&
                  (!req_client || strcmp(req_client, yyjson_get_str(cid_v)) == 0) &&
                  extract_tool_grant(&req->arena, rroot, "refresh", "scoped_refresh", &is_scoped, &allowed_tools, &allowed_tools_count) &&
                  client_secret_valid(db, yyjson_get_str(cid_v), req_secret);
        if (ok) {
            client_id = arena_strdup(&req->arena, yyjson_get_str(cid_v));
        }
        yyjson_doc_free(rdoc);
        if (!ok) {
            http_resp_json(resp, &req->arena, 400, "{\"error\":\"invalid_grant\"}");
            return;
        }
    } else {
        http_resp_json(resp, &req->arena, 400, "{\"error\":\"unsupported_grant_type\"}");
        return;
    }

    const char *resource = oauth_resource_url(&req->arena, cfg);

    yyjson_mut_doc *adoc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *aroot = yyjson_mut_obj(adoc);
    yyjson_mut_doc_set_root(adoc, aroot);
    yyjson_mut_obj_add_str(adoc, aroot, "kind", is_scoped ? "scoped_access" : "access");
    yyjson_mut_obj_add_str(adoc, aroot, "client_id", client_id);
    yyjson_mut_obj_add_str(adoc, aroot, "resource", resource);
    const char *scopes[] = {"mcp:access"};
    yyjson_mut_obj_add_val(adoc, aroot, "scopes", yyjson_mut_arr_with_str(adoc, scopes, 1));
    if (is_scoped) {
        yyjson_mut_obj_add_val(adoc, aroot, "allowed_tools", yyjson_mut_arr_with_str(adoc, allowed_tools, allowed_tools_count));
    }
    char *access_token = oauth_sign_token(&req->arena, cfg, adoc, cfg->access_token_ttl_seconds);
    yyjson_mut_doc_free(adoc);

    yyjson_mut_doc *rfdoc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *rfroot = yyjson_mut_obj(rfdoc);
    yyjson_mut_doc_set_root(rfdoc, rfroot);
    yyjson_mut_obj_add_str(rfdoc, rfroot, "kind", is_scoped ? "scoped_refresh" : "refresh");
    yyjson_mut_obj_add_str(rfdoc, rfroot, "client_id", client_id);
    if (is_scoped) {
        yyjson_mut_obj_add_val(rfdoc, rfroot, "allowed_tools", yyjson_mut_arr_with_str(rfdoc, allowed_tools, allowed_tools_count));
    }
    char *refresh_token = oauth_sign_token(&req->arena, cfg, rfdoc, 2592000u);
    yyjson_mut_doc_free(rfdoc);

    if (!access_token || !refresh_token) {
        http_resp_json(resp, &req->arena, 500, "{\"error\":\"server_error\"}");
        return;
    }

    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *oroot = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, oroot);
    yyjson_mut_obj_add_str(out, oroot, "access_token", access_token);
    yyjson_mut_obj_add_str(out, oroot, "token_type", "Bearer");
    yyjson_mut_obj_add_uint(out, oroot, "expires_in", cfg->access_token_ttl_seconds);
    yyjson_mut_obj_add_str(out, oroot, "refresh_token", refresh_token);
    yyjson_mut_obj_add_str(out, oroot, "scope", "mcp:access");

    char *resp_json = yyjson_mut_write(out, 0, nullptr);
    http_resp_set_header(resp, &req->arena, "Cache-Control", "no-store");
    http_resp_json(resp, &req->arena, 200, resp_json);
    free(resp_json);
    yyjson_mut_doc_free(out);
}

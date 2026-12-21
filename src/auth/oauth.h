#ifndef MCP_AUTH_OAUTH_H
#define MCP_AUTH_OAUTH_H

#include "core/config.h"
#include "net/http.h"
#include "state/db.h"
#include <stddef.h>
#include <yyjson.h>

typedef struct {
    const char *client_id;
    mcp_plane_t plane;
    bool scoped;
    const char **allowed_tools;
    size_t allowed_tools_count;
} oauth_principal_t;

/* Sign and verify HMAC-SHA256 tokens compatible with original mcp-runtime */
char *oauth_sign_token(arena_t *a, const mcp_config_t *cfg, yyjson_mut_doc *claims_doc, uint64_t ttl_sec);
yyjson_doc *oauth_verify_token(const mcp_config_t *cfg, const char *token_str);

/* Verify Bearer token on public /mcp requests */
bool oauth_verify_bearer(const mcp_config_t *cfg, http_req_t *req, oauth_principal_t *out);

/* Verify local plane authentication (loopback static token or trusted none) */
bool oauth_verify_local(const mcp_config_t *cfg, http_req_t *req, oauth_principal_t *out);

/* HTTP route handlers */
void oauth_handle_protected_resource(const mcp_config_t *cfg, http_req_t *req, http_resp_t *resp);
void oauth_handle_auth_server_metadata(const mcp_config_t *cfg, http_req_t *req, http_resp_t *resp);
void oauth_handle_register(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp);
void oauth_handle_authorize_get(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp);
void oauth_handle_authorize_post(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp);
void oauth_handle_token(const mcp_config_t *cfg, mcp_db_t *db, http_req_t *req, http_resp_t *resp);

#endif

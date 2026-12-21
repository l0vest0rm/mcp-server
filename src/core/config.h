#ifndef MCP_CORE_CONFIG_H
#define MCP_CORE_CONFIG_H

#include <stddef.h>
#include <stdint.h>
#include <yyjson.h>

typedef enum {
    MCP_PLANE_PUBLIC = 0,
    MCP_PLANE_LOCAL = 1
} mcp_plane_t;

typedef enum {
    TOOL_VIS_LOCAL = 0,
    TOOL_VIS_PUBLIC = 1,
    TOOL_VIS_ALL = 2
} tool_visibility_t;

typedef struct {
    bool enabled;
    char *listen_host;
    uint16_t listen_port;
    char *auth_mode; /* "static_token" or "none" */
    char *default_profile; /* "compact" or "native" */
    bool include_public_tools;
} mcp_local_listener_cfg_t;

typedef struct {
    char *id;
    char *path;
    char *description;
    bool allow_write;
    bool trusted_execution;
} mcp_project_cfg_t;

typedef struct {
    char *path;
    bool allow_read;
    bool allow_write;
} mcp_workspace_root_t;

typedef struct {
    char *alias;
    char *path;
} mcp_exec_alias_t;

typedef struct {
    char *listen_host;
    uint16_t listen_port;
    char *public_origin;
    char *state_db;

    char *oauth_owner_code;
    char *oauth_signing_secret;
    char *local_bearer_token;
    uint64_t access_token_ttl_seconds;
    uint64_t session_ttl_seconds;
    uint64_t audit_ttl_seconds;

    bool modern_protocol_enabled;
    bool compact_enabled;
    char *default_profile; /* "compact" or "native" */
    size_t discovery_bytes;
    tool_visibility_t builtins_visibility;
    mcp_local_listener_cfg_t local_listener;

    size_t max_request_bytes;
    size_t max_response_bytes;
    uint32_t worker_threads;
    uint32_t sse_keepalive_seconds;

    char **allowed_origins;
    size_t allowed_origins_count;

    mcp_project_cfg_t *projects;
    size_t projects_count;

    mcp_workspace_root_t *workspace_roots;
    size_t workspace_roots_count;

    mcp_exec_alias_t *exec_aliases;
    size_t exec_aliases_count;

    /* Raw merged JSON doc kept for provider configs and future extensions */
    yyjson_mut_doc *raw_doc;
} mcp_config_t;

bool config_load(const char *config_path, const char *secrets_path, mcp_config_t *out, char *errbuf, size_t errcap);
void config_free(mcp_config_t *cfg);
bool config_origin_allowed(const mcp_config_t *cfg, const char *origin);
bool config_parse_visibility(const char *s, tool_visibility_t *out);

#endif

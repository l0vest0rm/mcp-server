#ifndef MCP_KERNEL_H
#define MCP_KERNEL_H

#include "auth/oauth.h"
#include "core/config.h"
#include "exec/registry.h"
#include "net/http.h"
#include "state/db.h"

typedef tool_exec_result_t (*mcp_dispatch_fn)(const tool_entry_t *entry, tool_exec_ctx_t *ctx);

typedef struct {
    const mcp_config_t *cfg;
    mcp_db_t *db;
    tool_registry_t *registry;
    void *provider_mgr;
    void *job_mgr;
    mcp_dispatch_fn dispatch_fn;
} mcp_kernel_t;

void mcp_handle_http(mcp_kernel_t *k, const oauth_principal_t *principal,
                     http_req_t *req, http_resp_t *resp);

#endif

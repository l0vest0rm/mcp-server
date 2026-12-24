#ifndef MCP_TEMPLATES_H
#define MCP_TEMPLATES_H
#include "core/config.h"
#include "net/http.h"
void templates_handle(const mcp_config_t *cfg, http_req_t *req, http_resp_t *resp);
#endif

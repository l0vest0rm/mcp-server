#ifndef MCP_DISCOVERY_H
#define MCP_DISCOVERY_H

#include "auth/oauth.h"
#include "core/arena.h"
#include "core/config.h"
#include "exec/registry.h"
#include <stdbool.h>
#include <yyjson.h>

/* Executes search_tools against current tool_snapshot_t respecting principal's scoped tool grant */
char *mcp_search_tools_json(arena_t *a,
                            const mcp_config_t *cfg,
                            const tool_snapshot_t *snap,
                            const oauth_principal_t *principal,
                            yyjson_val *args);

bool principal_allows_tool(const oauth_principal_t *p, const char *tool_name);

#endif

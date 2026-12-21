#ifndef MCP_DISCOVERY_H
#define MCP_DISCOVERY_H

#include "auth/oauth.h"
#include "core/arena.h"
#include "core/config.h"
#include "exec/registry.h"
#include <yyjson.h>

/* Executes search_tools against current tool_snapshot_t respecting principal's plane and scoped tool grant */
char *mcp_search_tools_json(arena_t *a,
                            const mcp_config_t *cfg,
                            const tool_snapshot_t *snap,
                            const oauth_principal_t *principal,
                            yyjson_val *args);

/* Builds a concise L0 toolkit summary index strictly filtered to the principal's plane & grant */
char *mcp_build_l0_toolkit_index(arena_t *a,
                                 const mcp_config_t *cfg,
                                 const tool_snapshot_t *snap,
                                 const oauth_principal_t *principal);

bool principal_allows_tool(const oauth_principal_t *p, const char *tool_name);
bool principal_can_access_tool(const mcp_config_t *cfg, const oauth_principal_t *p, const tool_entry_t *e);

#endif

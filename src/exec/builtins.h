#ifndef MCP_EXEC_BUILTINS_H
#define MCP_EXEC_BUILTINS_H

#include "core/config.h"
#include "exec/registry.h"

void builtins_register_all(tool_snapshot_t *snap, const mcp_config_t *cfg);

#endif

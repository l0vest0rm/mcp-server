#ifndef MCP_PROVIDER_H
#define MCP_PROVIDER_H

#include "core/config.h"
#include "exec/registry.h"
#include <stdbool.h>

typedef struct provider_manager provider_manager_t;

typedef void (*register_builtins_fn)(tool_snapshot_t *snap, const mcp_config_t *cfg);

provider_manager_t *provider_manager_create(const mcp_config_t *cfg,
                                            tool_registry_t *registry,
                                            register_builtins_fn reg_builtins);
void provider_manager_refresh(provider_manager_t *pm);
void provider_manager_start_bg(provider_manager_t *pm, uint32_t interval_sec);
void provider_manager_destroy(provider_manager_t *pm);

tool_exec_result_t provider_dispatch(const tool_entry_t *entry, tool_exec_ctx_t *ctx);

#endif

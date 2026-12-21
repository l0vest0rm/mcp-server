#ifndef MCP_EXEC_REGISTRY_H
#define MCP_EXEC_REGISTRY_H

#include "core/arena.h"
#include "core/config.h"
#include "state/db.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <yyjson.h>

typedef enum {
    TOOL_KIND_BUILTIN = 0,
    TOOL_KIND_MCP_HTTP = 1,
    TOOL_KIND_MCP_STDIO = 2,
    TOOL_KIND_FILE_TRANSFORM = 3
} tool_kind_t;

typedef struct tool_exec_ctx {
    arena_t *arena;
    const mcp_config_t *cfg;
    mcp_db_t *db;
    const char *client_id;
    const char *tool_name;
    yyjson_val *arguments;
    void *provider_mgr;
    void *job_mgr;
} tool_exec_ctx_t;

/* Result of a tool invocation: JSON string representing MCP CallToolResult
   {"content":[{"type":"text","text":"..."}],"structuredContent":...,"isError":false} */
typedef struct {
    char *result_json; /* allocated in ctx->arena */
    bool is_error;
} tool_exec_result_t;

typedef tool_exec_result_t (*builtin_tool_fn)(tool_exec_ctx_t *ctx);

typedef struct {
    char *name;
    char *title;
    char *description;
    char **keywords;
    size_t keywords_count;
    char *input_schema_json;
    char *output_schema_json; /* optional */
    char tool_ref[72];        /* "tr_v1_" + 64 hex + NUL */
    tool_kind_t kind;
    tool_visibility_t visibility;
    char *provider_id;        /* NULL for builtin */
    char *toolkit_summary;    /* optional 1-line toolkit summary for L0 index */
    char *upstream_name;      /* NULL for builtin */
    builtin_tool_fn fn;       /* non-NULL for builtin */
} tool_entry_t;

typedef struct {
    atomic_int refcount;
    char generation[65];
    tool_entry_t *entries;
    size_t count;
    size_t cap;
} tool_snapshot_t;

typedef struct {
    pthread_mutex_t mu;
    tool_snapshot_t *current;
} tool_registry_t;

tool_snapshot_t *tool_snapshot_new(void);
void tool_snapshot_retain(tool_snapshot_t *snap);
void tool_snapshot_release(tool_snapshot_t *snap);

bool tool_snapshot_add(tool_snapshot_t *snap,
                       const char *name,
                       const char *title,
                       const char *description,
                       const char *const *keywords,
                       size_t keywords_count,
                       const char *input_schema_json,
                       const char *output_schema_json,
                       tool_kind_t kind,
                       const char *provider_id,
                       const char *upstream_name,
                       builtin_tool_fn fn);
bool tool_snapshot_add_ex(tool_snapshot_t *snap,
                          const char *name,
                          const char *title,
                          const char *description,
                          const char *const *keywords,
                          size_t keywords_count,
                          const char *input_schema_json,
                          const char *output_schema_json,
                          tool_kind_t kind,
                          tool_visibility_t visibility,
                          const char *provider_id,
                          const char *toolkit_summary,
                          const char *upstream_name,
                          builtin_tool_fn fn);
void tool_snapshot_finalize(tool_snapshot_t *snap);

bool tool_visible_on_plane(const tool_entry_t *entry, mcp_plane_t plane, bool local_include_public);
size_t tool_snapshot_stats_for_plane(const tool_snapshot_t *snap, mcp_plane_t plane,
                                     bool local_include_public, char out_gen[65]);

const tool_entry_t *tool_snapshot_find_by_name(const tool_snapshot_t *snap, const char *name);
const tool_entry_t *tool_snapshot_find_by_ref(const tool_snapshot_t *snap, const char *tool_ref);

void tool_registry_init(tool_registry_t *reg);
void tool_registry_destroy(tool_registry_t *reg);
void tool_registry_swap(tool_registry_t *reg, tool_snapshot_t *next);
tool_snapshot_t *tool_registry_get(tool_registry_t *reg);

/* Helper to build standard MCP CallToolResult JSON in ctx->arena */
tool_exec_result_t tool_ok_json(arena_t *a, yyjson_mut_doc *structured_doc);
tool_exec_result_t tool_err_json(arena_t *a, const char *code, const char *message);

#endif

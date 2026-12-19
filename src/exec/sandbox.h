#ifndef MCP_EXEC_SANDBOX_H
#define MCP_EXEC_SANDBOX_H

#include "core/arena.h"
#include "core/config.h"
#include "core/strbuf.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

const mcp_project_cfg_t *sandbox_find_project(const mcp_config_t *cfg, const char *project_id);
const char *sandbox_find_executable(const mcp_config_t *cfg, const char *alias);

/* Resolves rel_or_abs_path safely inside project_id (or workspaceRoots if project_id is NULL).
   Prevents ../ and symlink escapes via realpath(). */
bool sandbox_resolve_path(arena_t *a, const mcp_config_t *cfg,
                          const char *project_id, const char *path_in,
                          bool need_write, bool allow_nonexistent,
                          char **out_abs, char *errbuf, size_t errcap);

/* Runs executable with explicit argv[] (no shell!) in cwd, capturing stdout/stderr up to max_bytes */
bool sandbox_run_capture(const char *exe, char *const argv[], const char *cwd,
                         uint64_t timeout_ms, size_t max_bytes,
                         strbuf_t *out_stdout, strbuf_t *out_stderr, int *out_exit_code);

#endif

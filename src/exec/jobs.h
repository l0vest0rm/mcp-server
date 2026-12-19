#ifndef MCP_EXEC_JOBS_H
#define MCP_EXEC_JOBS_H

#include "core/arena.h"
#include "core/strbuf.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct job_manager job_manager_t;

typedef struct {
    const char *job_id;
    const char *status; /* "running", "completed", "failed", "cancelled" */
    bool finished;
    int exit_code;
    const char *stdout_chunk;
    size_t stdout_next_cursor;
    const char *stderr_chunk;
    size_t stderr_next_cursor;
} job_view_t;

job_manager_t *job_manager_create(void);
void job_manager_destroy(job_manager_t *jm);

bool job_start(job_manager_t *jm, const char *exe, char *const argv[],
               const char *cwd, uint64_t timeout_ms,
               char out_job_id[37]);

bool job_observe(job_manager_t *jm, arena_t *a, const char *job_id,
                 size_t stdout_cursor, size_t stderr_cursor,
                 uint64_t wait_ms, job_view_t *out);

bool job_cancel(job_manager_t *jm, const char *job_id);

#endif

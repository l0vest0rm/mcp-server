#ifndef MCP_NET_HTTP_H
#define MCP_NET_HTTP_H

#include "core/arena.h"
#include "core/strbuf.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HTTP_MAX_HEADERS 64

typedef struct {
    const char *name;
    const char *value;
} http_header_t;

typedef struct {
    arena_t arena;
    int fd;
    char method[16];
    const char *raw_url;
    const char *path;
    const char *query;
    http_header_t headers[HTTP_MAX_HEADERS];
    size_t header_count;
    char *body;
    size_t body_len;
    bool keep_alive;
} http_req_t;

typedef struct {
    int status;
    http_header_t headers[32];
    size_t header_count;
    strbuf_t body;
    bool sse_started;
} http_resp_t;

const char *http_status_text(int status);
const char *http_req_header(const http_req_t *req, const char *name);
bool http_req_accepts_sse(const http_req_t *req);

void http_resp_init(http_resp_t *resp);
void http_resp_free(http_resp_t *resp);
bool http_resp_set_header(http_resp_t *resp, arena_t *a, const char *name, const char *value);
void http_resp_json(http_resp_t *resp, arena_t *a, int status, const char *json_str);
void http_resp_html(http_resp_t *resp, arena_t *a, int status, const char *html_str);
void http_resp_redirect(http_resp_t *resp, arena_t *a, const char *location);
void http_resp_empty(http_resp_t *resp, int status);

/* Low-level blocking write helpers for worker threads */
bool http_write_all(int fd, const void *buf, size_t len);
bool http_send_response(int fd, const http_resp_t *resp, bool keep_alive);

/* SSE helpers */
bool http_sse_begin(int fd, http_resp_t *resp);
bool http_sse_send_comment(int fd, const char *comment);
bool http_sse_send_event(int fd, const char *event_name, const char *data_json);
bool http_fd_peer_closed(int fd);

#endif

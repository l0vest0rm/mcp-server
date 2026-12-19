#ifndef MCP_NET_SERVER_H
#define MCP_NET_SERVER_H

#include "net/http.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef void (*http_handler_fn)(http_req_t *req, http_resp_t *resp, void *ctx);

typedef struct http_server http_server_t;

http_server_t *http_server_create(const char *host, uint16_t port,
                                  uint32_t worker_threads, size_t max_body_bytes,
                                  http_handler_fn handler, void *handler_ctx,
                                  char *errbuf, size_t errcap);

uint16_t http_server_bound_port(const http_server_t *srv);
bool http_server_run(http_server_t *srv);
void http_server_stop(http_server_t *srv);
void http_server_destroy(http_server_t *srv);

#endif

#include "net/http.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

const char *http_status_text(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 302: return "Found";
    case 303: return "See Other";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default:  return "OK";
    }
}

const char *http_req_header(const http_req_t *req, const char *name) {
    if (!req || !name) return nullptr;
    for (size_t i = 0; i < req->header_count; i++) {
        if (strcasecmp(req->headers[i].name, name) == 0) {
            return req->headers[i].value;
        }
    }
    return nullptr;
}

bool http_req_accepts_sse(const http_req_t *req) {
    const char *acc = http_req_header(req, "accept");
    if (!acc) return false;
    return strcasestr(acc, "text/event-stream") != nullptr;
}

void http_resp_init(http_resp_t *resp) {
    memset(resp, 0, sizeof(*resp));
    resp->status = 200;
    sb_init(&resp->body);
}

void http_resp_free(http_resp_t *resp) {
    sb_free(&resp->body);
    memset(resp, 0, sizeof(*resp));
}

bool http_resp_set_header(http_resp_t *resp, arena_t *a, const char *name, const char *value) {
    for (size_t i = 0; i < resp->header_count; i++) {
        if (strcasecmp(resp->headers[i].name, name) == 0) {
            resp->headers[i].value = arena_strdup(a, value);
            return resp->headers[i].value != nullptr;
        }
    }
    if (resp->header_count >= 32) return false;
    const char *n = arena_strdup(a, name);
    const char *v = arena_strdup(a, value);
    if (!n || !v) return false;
    resp->headers[resp->header_count].name = n;
    resp->headers[resp->header_count].value = v;
    resp->header_count++;
    return true;
}

void http_resp_json(http_resp_t *resp, arena_t *a, int status, const char *json_str) {
    resp->status = status;
    http_resp_set_header(resp, a, "Content-Type", "application/json; charset=utf-8");
    sb_reset(&resp->body);
    sb_append_str(&resp->body, json_str ? json_str : "{}");
}

void http_resp_html(http_resp_t *resp, arena_t *a, int status, const char *html_str) {
    resp->status = status;
    http_resp_set_header(resp, a, "Content-Type", "text/html; charset=utf-8");
    sb_reset(&resp->body);
    sb_append_str(&resp->body, html_str ? html_str : "");
}

void http_resp_redirect(http_resp_t *resp, arena_t *a, const char *location) {
    resp->status = 303;
    http_resp_set_header(resp, a, "Location", location);
    sb_reset(&resp->body);
}

void http_resp_empty(http_resp_t *resp, int status) {
    resp->status = status;
    sb_reset(&resp->body);
}

bool http_write_all(int fd, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd pfd = { .fd = fd, .events = POLLOUT };
                int pr = poll(&pfd, 1, 10000);
                if (pr <= 0) return false;
                continue;
            }
            return false;
        }
        if (n == 0) return false;
        sent += (size_t)n;
    }
    return true;
}

bool http_send_response(int fd, const http_resp_t *resp, bool keep_alive) {
    if (resp->sse_started) return true;
    strbuf_t hdr;
    sb_init(&hdr);
    sb_appendf(&hdr, "HTTP/1.1 %d %s\r\n", resp->status, http_status_text(resp->status));
    for (size_t i = 0; i < resp->header_count; i++) {
        sb_appendf(&hdr, "%s: %s\r\n", resp->headers[i].name, resp->headers[i].value);
    }
    sb_appendf(&hdr, "Content-Length: %zu\r\n", resp->body.len);
    sb_appendf(&hdr, "Connection: %s\r\n\r\n", keep_alive ? "keep-alive" : "close");
    bool ok = http_write_all(fd, hdr.data, hdr.len);
    sb_free(&hdr);
    if (ok && resp->body.len > 0) {
        ok = http_write_all(fd, resp->body.data, resp->body.len);
    }
    return ok;
}

bool http_sse_begin(int fd, http_resp_t *resp) {
    if (resp->sse_started) return true;
    strbuf_t hdr;
    sb_init(&hdr);
    sb_appendf(&hdr, "HTTP/1.1 %d %s\r\n", resp->status, http_status_text(resp->status));
    for (size_t i = 0; i < resp->header_count; i++) {
        if (strcasecmp(resp->headers[i].name, "content-type") == 0) continue;
        if (strcasecmp(resp->headers[i].name, "cache-control") == 0) continue;
        sb_appendf(&hdr, "%s: %s\r\n", resp->headers[i].name, resp->headers[i].value);
    }
    sb_append_str(&hdr,
        "Content-Type: text/event-stream; charset=utf-8\r\n"
        "Cache-Control: no-cache, no-transform\r\n"
        "X-Accel-Buffering: no\r\n"
        "Connection: close\r\n\r\n");
    bool ok = http_write_all(fd, hdr.data, hdr.len);
    sb_free(&hdr);
    if (ok) resp->sse_started = true;
    return ok;
}

bool http_sse_send_comment(int fd, const char *comment) {
    strbuf_t sb;
    sb_init(&sb);
    sb_appendf(&sb, ": %s\n\n", comment ? comment : "keepalive");
    bool ok = http_write_all(fd, sb.data, sb.len);
    sb_free(&sb);
    return ok;
}

bool http_sse_send_event(int fd, const char *event_name, const char *data_json) {
    strbuf_t sb;
    sb_init(&sb);
    if (event_name && event_name[0]) {
        sb_appendf(&sb, "event: %s\n", event_name);
    }
    sb_appendf(&sb, "data: %s\n\n", data_json ? data_json : "{}");
    bool ok = http_write_all(fd, sb.data, sb.len);
    sb_free(&sb);
    return ok;
}

bool http_fd_peer_closed(int fd) {
    struct pollfd pfd = { .fd = fd, .events = POLLIN | POLLHUP | POLLERR };
    int rc = poll(&pfd, 1, 0);
    if (rc < 0) return true;
    if (rc == 0) return false;
    if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) return true;
    if (pfd.revents & POLLIN) {
        char tmp;
        ssize_t n = recv(fd, &tmp, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0) return true;
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return true;
    }
    return false;
}

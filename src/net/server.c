#include "net/server.h"
#include "core/log.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <llhttp.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

static constexpr uintptr_t WAKE_IDENT = 1;

typedef struct conn_ctx {
    int fd;
    llhttp_t parser;
    llhttp_settings_t settings;
    http_req_t *req;
    strbuf_t url_buf;
    strbuf_t cur_hdr_name;
    strbuf_t cur_hdr_val;
    strbuf_t body_buf;
    bool in_hdr_val;
    bool message_complete;
    bool too_large;
    bool parse_error;
    size_t max_body_bytes;
} conn_ctx_t;

typedef struct job_node {
    http_req_t *req;
    struct job_node *next;
} job_node_t;

/* Requests currently owned by a worker.  shutdown(2) wakes long-lived SSE
 * handlers during server shutdown so destroy() can join workers reliably. */
typedef struct active_req {
    http_req_t *req;
    struct active_req *next;
} active_req_t;

struct http_server {
    int listen_fd;
    int kq;
    uint16_t bound_port;
    size_t max_body_bytes;
    http_handler_fn handler;
    void *handler_ctx;

    atomic_bool stopping;
    uint32_t worker_count;
    pthread_t *workers;
    pthread_mutex_t queue_mu;
    pthread_cond_t queue_cv;
    job_node_t *queue_head;
    job_node_t *queue_tail;
    active_req_t *active_head;
};

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void flush_header(conn_ctx_t *c) {
    if (c->cur_hdr_name.len > 0 && c->req->header_count < HTTP_MAX_HEADERS) {
        const char *k = arena_strndup(&c->req->arena, c->cur_hdr_name.data, c->cur_hdr_name.len);
        const char *v = arena_strndup(&c->req->arena,
                                      c->cur_hdr_val.data ? c->cur_hdr_val.data : "",
                                      c->cur_hdr_val.len);
        if (k && v) {
            c->req->headers[c->req->header_count].name = k;
            c->req->headers[c->req->header_count].value = v;
            c->req->header_count++;
        }
    }
    sb_reset(&c->cur_hdr_name);
    sb_reset(&c->cur_hdr_val);
    c->in_hdr_val = false;
}

static int on_url(llhttp_t *p, const char *at, size_t len) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    if (c->url_buf.len + len > 8192) {
        c->too_large = true;
        return HPE_USER;
    }
    sb_append(&c->url_buf, at, len);
    return 0;
}

static int on_header_field(llhttp_t *p, const char *at, size_t len) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    if (c->in_hdr_val) {
        flush_header(c);
    }
    if (c->cur_hdr_name.len + len > 4096) return HPE_USER;
    sb_append(&c->cur_hdr_name, at, len);
    return 0;
}

static int on_header_value(llhttp_t *p, const char *at, size_t len) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    c->in_hdr_val = true;
    if (c->cur_hdr_val.len + len > 16384) return HPE_USER;
    sb_append(&c->cur_hdr_val, at, len);
    return 0;
}

static int on_headers_complete(llhttp_t *p) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    flush_header(c);
    const char *m = llhttp_method_name((llhttp_method_t)p->method);
    snprintf(c->req->method, sizeof(c->req->method), "%s", m ? m : "GET");
    c->req->raw_url = arena_strndup(&c->req->arena, c->url_buf.data ? c->url_buf.data : "/", c->url_buf.len);
    const char *q = strchr(c->req->raw_url, '?');
    if (q) {
        c->req->path = arena_strndup(&c->req->arena, c->req->raw_url, (size_t)(q - c->req->raw_url));
        c->req->query = arena_strdup(&c->req->arena, q + 1);
    } else {
        c->req->path = c->req->raw_url;
        c->req->query = "";
    }
    c->req->keep_alive = (llhttp_should_keep_alive(p) != 0);
    return 0;
}

static int on_body(llhttp_t *p, const char *at, size_t len) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    if (c->body_buf.len + len > c->max_body_bytes) {
        c->too_large = true;
        return HPE_USER;
    }
    sb_append(&c->body_buf, at, len);
    return 0;
}

static int on_message_complete(llhttp_t *p) {
    conn_ctx_t *c = (conn_ctx_t *)p->data;
    c->message_complete = true;
    return HPE_PAUSED;
}

static conn_ctx_t *conn_create(int fd, size_t max_body_bytes) {
    conn_ctx_t *c = calloc(1, sizeof(conn_ctx_t));
    if (!c) return nullptr;
    c->fd = fd;
    c->max_body_bytes = max_body_bytes;
    c->req = calloc(1, sizeof(http_req_t));
    if (!c->req) {
        free(c);
        return nullptr;
    }
    arena_init(&c->req->arena, 16384);
    c->req->fd = fd;
    sb_init(&c->url_buf);
    sb_init(&c->cur_hdr_name);
    sb_init(&c->cur_hdr_val);
    sb_init(&c->body_buf);

    llhttp_settings_init(&c->settings);
    c->settings.on_url = on_url;
    c->settings.on_header_field = on_header_field;
    c->settings.on_header_value = on_header_value;
    c->settings.on_headers_complete = on_headers_complete;
    c->settings.on_body = on_body;
    c->settings.on_message_complete = on_message_complete;
    llhttp_init(&c->parser, HTTP_REQUEST, &c->settings);
    c->parser.data = c;
    return c;
}

static void conn_free_keep_req(conn_ctx_t *c, bool free_req_and_fd) {
    if (!c) return;
    sb_free(&c->url_buf);
    sb_free(&c->cur_hdr_name);
    sb_free(&c->cur_hdr_val);
    sb_free(&c->body_buf);
    if (free_req_and_fd) {
        if (c->req) {
            arena_destroy(&c->req->arena);
            free(c->req);
        }
        if (c->fd >= 0) close(c->fd);
    }
    free(c);
}

static void enqueue_request(http_server_t *srv, http_req_t *req) {
    job_node_t *node = malloc(sizeof(job_node_t));
    if (!node) {
        close(req->fd);
        arena_destroy(&req->arena);
        free(req);
        return;
    }
    node->req = req;
    node->next = nullptr;

    pthread_mutex_lock(&srv->queue_mu);
    active_req_t *active = malloc(sizeof(*active));
    if (!active) {
        pthread_mutex_unlock(&srv->queue_mu);
        free(node);
        close(req->fd);
        arena_destroy(&req->arena);
        free(req);
        return;
    }
    active->req = req;
    active->next = srv->active_head;
    srv->active_head = active;
    if (srv->queue_tail) {
        srv->queue_tail->next = node;
    } else {
        srv->queue_head = node;
    }
    srv->queue_tail = node;
    pthread_cond_signal(&srv->queue_cv);
    pthread_mutex_unlock(&srv->queue_mu);
}

static void active_remove(http_server_t *srv, http_req_t *req) {
    pthread_mutex_lock(&srv->queue_mu);
    active_req_t **pp = &srv->active_head;
    while (*pp) {
        if ((*pp)->req == req) {
            active_req_t *victim = *pp;
            *pp = victim->next;
            free(victim);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&srv->queue_mu);
}

static void *worker_main(void *arg) {
    http_server_t *srv = (http_server_t *)arg;
    for (;;) {
        pthread_mutex_lock(&srv->queue_mu);
        while (!srv->queue_head && !atomic_load(&srv->stopping)) {
            pthread_cond_wait(&srv->queue_cv, &srv->queue_mu);
        }
        job_node_t *node = srv->queue_head;
        if (node) {
            srv->queue_head = node->next;
            if (!srv->queue_head) srv->queue_tail = nullptr;
        }
        bool stopping = atomic_load(&srv->stopping);
        pthread_mutex_unlock(&srv->queue_mu);

        if (!node) {
            if (stopping) break;
            continue;
        }

        http_req_t *req = node->req;
        free(node);

        http_resp_t resp;
        http_resp_init(&resp);
        srv->handler(req, &resp, srv->handler_ctx);
        if (!resp.sse_started) {
            /* Always close after response in Phase 1 for simple, rock-solid framing */
            http_send_response(req->fd, &resp, false);
        }
        http_resp_free(&resp);

        close(req->fd);
        active_remove(srv, req);
        arena_destroy(&req->arena);
        free(req);
    }
    return nullptr;
}

http_server_t *http_server_create(const char *host, uint16_t port,
                                  uint32_t worker_threads, size_t max_body_bytes,
                                  http_handler_fn handler, void *handler_ctx,
                                  char *errbuf, size_t errcap) {
    signal(SIGPIPE, SIG_IGN);

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(errbuf, errcap, "socket() failed: %s", strerror(errno));
        return nullptr;
    }
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (!host || host[0] == '\0' || strcmp(host, "0.0.0.0") == 0) {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        snprintf(errbuf, errcap, "invalid listenHost '%s'", host);
        close(fd);
        return nullptr;
    }

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        snprintf(errbuf, errcap, "bind(%s:%u) failed: %s", host ? host : "0.0.0.0", port, strerror(errno));
        close(fd);
        return nullptr;
    }
    if (listen(fd, 128) != 0) {
        snprintf(errbuf, errcap, "listen() failed: %s", strerror(errno));
        close(fd);
        return nullptr;
    }
    set_nonblocking(fd);

    socklen_t alen = sizeof(addr);
    uint16_t bound_port = port;
    if (getsockname(fd, (struct sockaddr *)&addr, &alen) == 0) {
        bound_port = ntohs(addr.sin_port);
    }

    int kq = kqueue();
    if (kq < 0) {
        snprintf(errbuf, errcap, "kqueue() failed: %s", strerror(errno));
        close(fd);
        return nullptr;
    }

    struct kevent evs[2];
    EV_SET(&evs[0], fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
    EV_SET(&evs[1], WAKE_IDENT, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, nullptr);
    if (kevent(kq, evs, 2, nullptr, 0, nullptr) < 0) {
        snprintf(errbuf, errcap, "kevent init failed: %s", strerror(errno));
        close(kq);
        close(fd);
        return nullptr;
    }

    http_server_t *srv = calloc(1, sizeof(http_server_t));
    if (!srv) {
        close(kq);
        close(fd);
        return nullptr;
    }
    srv->listen_fd = fd;
    srv->kq = kq;
    srv->bound_port = bound_port;
    srv->max_body_bytes = max_body_bytes > 0 ? max_body_bytes : 1048576;
    srv->handler = handler;
    srv->handler_ctx = handler_ctx;
    atomic_init(&srv->stopping, false);
    srv->worker_count = worker_threads > 0 ? worker_threads : 4;
    pthread_mutex_init(&srv->queue_mu, nullptr);
    pthread_cond_init(&srv->queue_cv, nullptr);
    srv->workers = calloc(srv->worker_count, sizeof(pthread_t));
    for (uint32_t i = 0; i < srv->worker_count; i++) {
        pthread_create(&srv->workers[i], nullptr, worker_main, srv);
    }
    return srv;
}

uint16_t http_server_bound_port(const http_server_t *srv) {
    return srv ? srv->bound_port : 0;
}

bool http_server_run(http_server_t *srv) {
    struct kevent events[64];
    char rbuf[8192];

    while (!atomic_load(&srv->stopping)) {
        int n = kevent(srv->kq, nullptr, 0, events, 64, nullptr);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_error("net", "kevent wait error: %s", strerror(errno));
            return false;
        }
        for (int i = 0; i < n; i++) {
            struct kevent *ev = &events[i];
            if (ev->filter == EVFILT_USER && ev->ident == WAKE_IDENT) {
                break;
            }
            if ((int)ev->ident == srv->listen_fd) {
                for (;;) {
                    int cfd = accept(srv->listen_fd, nullptr, nullptr);
                    if (cfd < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                        break;
                    }
                    int yes = 1;
                    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
                    setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
                    set_nonblocking(cfd);

                    conn_ctx_t *c = conn_create(cfd, srv->max_body_bytes);
                    if (!c) {
                        close(cfd);
                        continue;
                    }
                    struct kevent cev;
                    EV_SET(&cev, cfd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, c);
                    if (kevent(srv->kq, &cev, 1, nullptr, 0, nullptr) < 0) {
                        conn_free_keep_req(c, true);
                    }
                }
            } else if (ev->filter == EVFILT_READ && ev->udata) {
                conn_ctx_t *c = (conn_ctx_t *)ev->udata;
                bool drop = false;
                for (;;) {
                    ssize_t r = recv(c->fd, rbuf, sizeof(rbuf), 0);
                    if (r > 0) {
                        llhttp_errno_t err = llhttp_execute(&c->parser, rbuf, (size_t)r);
                        if (c->message_complete) {
                            break;
                        }
                        if (err != HPE_OK && err != HPE_PAUSED) {
                            c->parse_error = true;
                            break;
                        }
                    } else if (r == 0) {
                        drop = true;
                        break;
                    } else {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                        drop = true;
                        break;
                    }
                }

                if (c->message_complete) {
                    struct kevent del;
                    EV_SET(&del, c->fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
                    kevent(srv->kq, &del, 1, nullptr, 0, nullptr);

                    http_req_t *req = c->req;
                    if (c->body_buf.len > 0) {
                        req->body = arena_strndup(&req->arena, c->body_buf.data, c->body_buf.len);
                        req->body_len = c->body_buf.len;
                    } else {
                        req->body = "";
                        req->body_len = 0;
                    }
                    conn_free_keep_req(c, false);
                    enqueue_request(srv, req);
                } else if (c->too_large || c->parse_error || drop) {
                    struct kevent del;
                    EV_SET(&del, c->fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
                    kevent(srv->kq, &del, 1, nullptr, 0, nullptr);

                    if (c->too_large) {
                        const char *r413 = "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                        http_write_all(c->fd, r413, strlen(r413));
                    } else if (c->parse_error) {
                        const char *r400 = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                        http_write_all(c->fd, r400, strlen(r400));
                    }
                    conn_free_keep_req(c, true);
                }
            }
        }
    }
    return true;
}

void http_server_stop(http_server_t *srv) {
    if (!srv) return;
    atomic_store(&srv->stopping, true);
    pthread_mutex_lock(&srv->queue_mu);
    for (active_req_t *a = srv->active_head; a; a = a->next) {
        /* Do not close here: the worker still owns the descriptor. */
        shutdown(a->req->fd, SHUT_RDWR);
    }
    pthread_mutex_unlock(&srv->queue_mu);
    struct kevent wake;
    EV_SET(&wake, WAKE_IDENT, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
    kevent(srv->kq, &wake, 1, nullptr, 0, nullptr);
    pthread_mutex_lock(&srv->queue_mu);
    pthread_cond_broadcast(&srv->queue_cv);
    pthread_mutex_unlock(&srv->queue_mu);
}

void http_server_destroy(http_server_t *srv) {
    if (!srv) return;
    http_server_stop(srv);
    for (uint32_t i = 0; i < srv->worker_count; i++) {
        pthread_join(srv->workers[i], nullptr);
    }
    free(srv->workers);

    while (srv->queue_head) {
        job_node_t *n = srv->queue_head;
        srv->queue_head = n->next;
        close(n->req->fd);
        arena_destroy(&n->req->arena);
        free(n->req);
        free(n);
    }
    while (srv->active_head) {
        active_req_t *a = srv->active_head;
        srv->active_head = a->next;
        free(a);
    }
    pthread_mutex_destroy(&srv->queue_mu);
    pthread_cond_destroy(&srv->queue_cv);
    if (srv->kq >= 0) close(srv->kq);
    if (srv->listen_fd >= 0) close(srv->listen_fd);
    free(srv);
}

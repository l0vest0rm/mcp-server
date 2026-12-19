#include "exec/jobs.h"
#include "core/crypto.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static constexpr size_t MAX_JOBS = 128;
static constexpr size_t MAX_JOB_OUTPUT = 512 * 1024;

typedef struct {
    char id[37];
    pid_t pid;
    int out_fd;
    int err_fd;
    uint64_t timeout_ms;
    bool finished;
    bool cancelled;
    int exit_code;
    strbuf_t stdout_buf;
    strbuf_t stderr_buf;
    pthread_t waiter_thread;
    bool thread_started;
    struct job_manager *jm;
} job_item_t;

struct job_manager {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    job_item_t *jobs[MAX_JOBS];
    size_t count;
};

job_manager_t *job_manager_create(void) {
    job_manager_t *jm = calloc(1, sizeof(job_manager_t));
    if (!jm) return nullptr;
    pthread_mutex_init(&jm->mu, nullptr);
    pthread_cond_init(&jm->cv, nullptr);
    return jm;
}

void job_manager_destroy(job_manager_t *jm) {
    if (!jm) return;
    pthread_mutex_lock(&jm->mu);
    for (size_t i = 0; i < jm->count; i++) {
        job_item_t *j = jm->jobs[i];
        if (!j->finished && j->pid > 0) {
            j->cancelled = true;
            kill(j->pid, SIGKILL);
        }
    }
    pthread_mutex_unlock(&jm->mu);

    for (size_t i = 0; i < jm->count; i++) {
        job_item_t *j = jm->jobs[i];
        if (j->thread_started) pthread_join(j->waiter_thread, nullptr);
        sb_free(&j->stdout_buf);
        sb_free(&j->stderr_buf);
        free(j);
    }
    pthread_mutex_destroy(&jm->mu);
    pthread_cond_destroy(&jm->cv);
    free(jm);
}

static void *job_waiter(void *arg) {
    job_item_t *j = (job_item_t *)arg;
    job_manager_t *jm = j->jm;

    fcntl(j->out_fd, F_SETFL, O_NONBLOCK);
    fcntl(j->err_fd, F_SETFL, O_NONBLOCK);
    int fds[2] = { j->out_fd, j->err_fd };
    int open_fds = 2;
    uint64_t start_ms = now_unix_ms();
    char tmp[4096];

    while (open_fds > 0) {
        uint64_t elapsed = now_unix_ms() - start_ms;
        if (j->timeout_ms > 0 && elapsed >= j->timeout_ms) {
            kill(j->pid, SIGKILL);
            break;
        }
        struct pollfd pfds[2];
        int map[2];
        int n = 0;
        for (int i = 0; i < 2; i++) {
            if (fds[i] >= 0) {
                pfds[n].fd = fds[i];
                pfds[n].events = POLLIN;
                map[n] = i;
                n++;
            }
        }
        int pr = poll(pfds, (nfds_t)n, 100);
        if (pr <= 0) continue;
        for (int k = 0; k < n; k++) {
            int idx = map[k];
            if (pfds[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                for (;;) {
                    ssize_t r = read(fds[idx], tmp, sizeof(tmp));
                    if (r > 0) {
                        pthread_mutex_lock(&jm->mu);
                        strbuf_t *dst = (idx == 0) ? &j->stdout_buf : &j->stderr_buf;
                        if (dst->len < MAX_JOB_OUTPUT) {
                            size_t take = (size_t)r;
                            if (dst->len + take > MAX_JOB_OUTPUT) take = MAX_JOB_OUTPUT - dst->len;
                            sb_append(dst, tmp, take);
                        }
                        pthread_cond_broadcast(&jm->cv);
                        pthread_mutex_unlock(&jm->mu);
                    } else if (r == 0) {
                        close(fds[idx]);
                        fds[idx] = -1;
                        open_fds--;
                        break;
                    } else {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                        close(fds[idx]);
                        fds[idx] = -1;
                        open_fds--;
                        break;
                    }
                }
            }
        }
    }
    if (fds[0] >= 0) close(fds[0]);
    if (fds[1] >= 0) close(fds[1]);

    int status = 0;
    waitpid(j->pid, &status, 0);
    int code = -1;
    if (WIFEXITED(status)) code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);

    pthread_mutex_lock(&jm->mu);
    j->exit_code = code;
    j->finished = true;
    pthread_cond_broadcast(&jm->cv);
    pthread_mutex_unlock(&jm->mu);
    return nullptr;
}

bool job_start(job_manager_t *jm, const char *exe, char *const argv[],
               const char *cwd, uint64_t timeout_ms,
               char out_job_id[37]) {
    int out_p[2], err_p[2];
    if (pipe(out_p) != 0) return false;
    if (pipe(err_p) != 0) {
        close(out_p[0]); close(out_p[1]);
        return false;
    }

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (cwd && cwd[0]) posix_spawn_file_actions_addchdir(&fa, cwd);
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, out_p[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&fa, err_p[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&fa, out_p[0]);
    posix_spawn_file_actions_addclose(&fa, out_p[1]);
    posix_spawn_file_actions_addclose(&fa, err_p[0]);
    posix_spawn_file_actions_addclose(&fa, err_p[1]);

    pid_t pid = 0;
    int rc = posix_spawn(&pid, exe, &fa, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(out_p[1]);
    close(err_p[1]);
    if (rc != 0) {
        close(out_p[0]); close(err_p[0]);
        return false;
    }

    job_item_t *j = calloc(1, sizeof(job_item_t));
    crypto_uuid_v4(j->id);
    j->pid = pid;
    j->out_fd = out_p[0];
    j->err_fd = err_p[0];
    j->timeout_ms = timeout_ms > 0 ? timeout_ms : 600000;
    j->jm = jm;
    sb_init(&j->stdout_buf);
    sb_init(&j->stderr_buf);

    pthread_mutex_lock(&jm->mu);
    if (jm->count < MAX_JOBS) {
        jm->jobs[jm->count++] = j;
        j->thread_started = (pthread_create(&j->waiter_thread, nullptr, job_waiter, j) == 0);
    } else {
        pthread_mutex_unlock(&jm->mu);
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        close(j->out_fd);
        close(j->err_fd);
        free(j);
        return false;
    }
    memcpy(out_job_id, j->id, 37);
    pthread_mutex_unlock(&jm->mu);
    return true;
}

bool job_observe(job_manager_t *jm, arena_t *a, const char *job_id,
                 size_t stdout_cursor, size_t stderr_cursor,
                 uint64_t wait_ms, job_view_t *out) {
    if (!jm || !job_id) return false;
    if (wait_ms > 20000) wait_ms = 20000;

    pthread_mutex_lock(&jm->mu);
    job_item_t *target = nullptr;
    for (size_t i = 0; i < jm->count; i++) {
        if (strcmp(jm->jobs[i]->id, job_id) == 0) {
            target = jm->jobs[i];
            break;
        }
    }
    if (!target) {
        pthread_mutex_unlock(&jm->mu);
        return false;
    }

    if (wait_ms > 0 && !target->finished &&
        target->stdout_buf.len <= stdout_cursor &&
        target->stderr_buf.len <= stderr_cursor) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        uint64_t add_ns = wait_ms * 1000000ULL;
        ts.tv_sec += (time_t)(add_ns / 1000000000ULL);
        ts.tv_nsec += (long)(add_ns % 1000000000ULL);
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec += 1;
            ts.tv_nsec -= 1000000000L;
        }
        while (!target->finished &&
               target->stdout_buf.len <= stdout_cursor &&
               target->stderr_buf.len <= stderr_cursor) {
            int rc = pthread_cond_timedwait(&jm->cv, &jm->mu, &ts);
            if (rc == ETIMEDOUT) break;
        }
    }

    out->job_id = arena_strdup(a, target->id);
    out->finished = target->finished;
    out->exit_code = target->exit_code;
    if (!target->finished) out->status = "running";
    else if (target->cancelled) out->status = "cancelled";
    else if (target->exit_code == 0) out->status = "completed";
    else out->status = "failed";

    size_t so_off = stdout_cursor < target->stdout_buf.len ? stdout_cursor : target->stdout_buf.len;
    size_t se_off = stderr_cursor < target->stderr_buf.len ? stderr_cursor : target->stderr_buf.len;
    out->stdout_chunk = arena_strndup(a, target->stdout_buf.data ? target->stdout_buf.data + so_off : "",
                                      target->stdout_buf.len - so_off);
    out->stdout_next_cursor = target->stdout_buf.len;
    out->stderr_chunk = arena_strndup(a, target->stderr_buf.data ? target->stderr_buf.data + se_off : "",
                                      target->stderr_buf.len - se_off);
    out->stderr_next_cursor = target->stderr_buf.len;

    pthread_mutex_unlock(&jm->mu);
    return true;
}

bool job_cancel(job_manager_t *jm, const char *job_id) {
    if (!jm || !job_id) return false;
    pthread_mutex_lock(&jm->mu);
    bool found = false;
    for (size_t i = 0; i < jm->count; i++) {
        if (strcmp(jm->jobs[i]->id, job_id) == 0) {
            job_item_t *j = jm->jobs[i];
            if (!j->finished && j->pid > 0) {
                j->cancelled = true;
                kill(j->pid, SIGTERM);
            }
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&jm->mu);
    return found;
}

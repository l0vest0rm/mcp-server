#include "exec/sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

const mcp_project_cfg_t *sandbox_find_project(const mcp_config_t *cfg, const char *project_id) {
    if (!cfg || !project_id || !project_id[0]) return nullptr;
    for (size_t i = 0; i < cfg->projects_count; i++) {
        if (strcmp(cfg->projects[i].id, project_id) == 0) {
            return &cfg->projects[i];
        }
    }
    return nullptr;
}

const char *sandbox_find_executable(const mcp_config_t *cfg, const char *alias) {
    if (!cfg || !alias || !alias[0]) return nullptr;
    for (size_t i = 0; i < cfg->exec_aliases_count; i++) {
        if (strcmp(cfg->exec_aliases[i].alias, alias) == 0) {
            return cfg->exec_aliases[i].path;
        }
    }
    return nullptr;
}

static bool path_is_within(const char *root_real, const char *target_real) {
    size_t rlen = strlen(root_real);
    if (strncmp(target_real, root_real, rlen) != 0) return false;
    return target_real[rlen] == '\0' || target_real[rlen] == '/' || (rlen == 1 && root_real[0] == '/');
}

static bool resolve_candidate(const char *candidate, bool allow_nonexistent, char out_real[PATH_MAX]) {
    if (realpath(candidate, out_real) != nullptr) {
        return true;
    }
    if (!allow_nonexistent) return false;

    /* For nonexistent target, resolve nearest existing ancestor and append remainder */
    char copy[PATH_MAX];
    snprintf(copy, sizeof(copy), "%s", candidate);
    char *slash = strrchr(copy, '/');
    if (!slash) return false;

    char base_part[PATH_MAX];
    snprintf(base_part, sizeof(base_part), "%s", slash + 1);
    if (base_part[0] == '\0' || strcmp(base_part, ".") == 0 || strcmp(base_part, "..") == 0) {
        return false;
    }
    if (slash == copy) {
        copy[1] = '\0';
    } else {
        *slash = '\0';
    }
    char parent_real[PATH_MAX];
    if (realpath(copy, parent_real) == nullptr) {
        return false;
    }
    if (strlen(parent_real) + 1 + strlen(base_part) >= PATH_MAX) return false;
    snprintf(out_real, PATH_MAX, "%s/%s", parent_real, base_part);
    return true;
}

bool sandbox_resolve_path(arena_t *a, const mcp_config_t *cfg,
                          const char *project_id, const char *path_in,
                          bool need_write, bool allow_nonexistent,
                          char **out_abs, char *errbuf, size_t errcap) {
    if (!path_in) path_in = "";

    if (project_id && project_id[0]) {
        const mcp_project_cfg_t *proj = sandbox_find_project(cfg, project_id);
        if (!proj) {
            snprintf(errbuf, errcap, "unknown project_id '%s'", project_id);
            return false;
        }
        if (need_write && !proj->allow_write) {
            snprintf(errbuf, errcap, "project '%s' does not allow writes", project_id);
            return false;
        }
        char root_real[PATH_MAX];
        if (!realpath(proj->path, root_real)) {
            snprintf(errbuf, errcap, "project root unavailable: %s", proj->path);
            return false;
        }
        char candidate[PATH_MAX];
        if (path_in[0] == '\0' || strcmp(path_in, ".") == 0) {
            snprintf(candidate, sizeof(candidate), "%s", root_real);
        } else if (path_in[0] == '/') {
            snprintf(candidate, sizeof(candidate), "%s", path_in);
        } else {
            snprintf(candidate, sizeof(candidate), "%s/%s", root_real, path_in);
        }
        char target_real[PATH_MAX];
        if (!resolve_candidate(candidate, allow_nonexistent, target_real)) {
            snprintf(errbuf, errcap, "path not found or invalid: %s", path_in);
            return false;
        }
        if (!path_is_within(root_real, target_real)) {
            snprintf(errbuf, errcap, "path escapes project root");
            return false;
        }
        *out_abs = arena_strdup(a, target_real);
        return *out_abs != nullptr;
    }

    /* No project_id: must be an absolute path inside workspaceRoots */
    if (path_in[0] != '/') {
        snprintf(errbuf, errcap, "project_id required for relative path");
        return false;
    }
    char target_real[PATH_MAX];
    if (!resolve_candidate(path_in, allow_nonexistent, target_real)) {
        snprintf(errbuf, errcap, "path not found or invalid: %s", path_in);
        return false;
    }
    for (size_t i = 0; i < cfg->workspace_roots_count; i++) {
        char root_real[PATH_MAX];
        if (!realpath(cfg->workspace_roots[i].path, root_real)) continue;
        if (path_is_within(root_real, target_real)) {
            if (need_write && !cfg->workspace_roots[i].allow_write) {
                snprintf(errbuf, errcap, "workspace root does not allow writes");
                return false;
            }
            if (!need_write && !cfg->workspace_roots[i].allow_read) {
                snprintf(errbuf, errcap, "workspace root does not allow reads");
                return false;
            }
            *out_abs = arena_strdup(a, target_real);
            return *out_abs != nullptr;
        }
    }
    snprintf(errbuf, errcap, "path is outside all registered projects and workspaceRoots");
    return false;
}

bool sandbox_run_capture(const char *exe, char *const argv[], const char *cwd,
                         uint64_t timeout_ms, size_t max_bytes,
                         strbuf_t *out_stdout, strbuf_t *out_stderr, int *out_exit_code) {
    int out_p[2], err_p[2];
    if (pipe(out_p) != 0) return false;
    if (pipe(err_p) != 0) {
        close(out_p[0]); close(out_p[1]);
        return false;
    }

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (cwd && cwd[0]) {
        posix_spawn_file_actions_addchdir(&fa, cwd);
    }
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
        close(out_p[0]);
        close(err_p[0]);
        return false;
    }

    fcntl(out_p[0], F_SETFL, O_NONBLOCK);
    fcntl(err_p[0], F_SETFL, O_NONBLOCK);

    int open_fds = 2;
    int fds[2] = { out_p[0], err_p[0] };
    strbuf_t *bufs[2] = { out_stdout, out_stderr };
    int rem_ms = (int)(timeout_ms > 0 ? timeout_ms : 30000);
    char tmp[4096];

    while (open_fds > 0 && rem_ms > 0) {
        struct pollfd pfds[2];
        int n = 0;
        int map[2];
        for (int i = 0; i < 2; i++) {
            if (fds[i] >= 0) {
                pfds[n].fd = fds[i];
                pfds[n].events = POLLIN;
                map[n] = i;
                n++;
            }
        }
        int pr = poll(pfds, (nfds_t)n, rem_ms < 200 ? rem_ms : 200);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) {
            rem_ms -= 200;
            continue;
        }
        for (int k = 0; k < n; k++) {
            int idx = map[k];
            if (pfds[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                for (;;) {
                    ssize_t r = read(fds[idx], tmp, sizeof(tmp));
                    if (r > 0) {
                        if (bufs[idx] && bufs[idx]->len < max_bytes) {
                            size_t take = (size_t)r;
                            if (bufs[idx]->len + take > max_bytes) take = max_bytes - bufs[idx]->len;
                            sb_append(bufs[idx], tmp, take);
                        }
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
    if (open_fds > 0) {
        kill(pid, SIGKILL);
    }

    int status = 0;
    waitpid(pid, &status, 0);
    if (out_exit_code) {
        if (WIFEXITED(status)) *out_exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) *out_exit_code = 128 + WTERMSIG(status);
        else *out_exit_code = -1;
    }
    return true;
}

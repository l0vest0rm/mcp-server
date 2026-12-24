#include "templates/templates.h"
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static constexpr int dir_flags = O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
static constexpr size_t max_content = 1024 * 1024;
static const char *marker = ".mcpd-templates";
static const char *setting = "template-root.txt";

static void error_json(http_req_t *q, http_resp_t *r, int status, const char *code) {
    http_resp_json(r, &q->arena, status, arena_sprintf(&q->arena, "{\"error\":\"%s\"}", code));
}

static const char *field(http_req_t *q, const char *key, size_t limit) {
    if (!q->body_len) return nullptr;
    yyjson_doc *doc = yyjson_read(q->body, q->body_len, 0);
    if (!doc) return nullptr;
    yyjson_val *v = yyjson_obj_get(yyjson_doc_get_root(doc), key);
    const char *s = yyjson_get_str(v);
    const char *result = s && yyjson_get_len(v) <= limit && strlen(s) == yyjson_get_len(v)
        ? arena_strdup(&q->arena, s) : nullptr;
    yyjson_doc_free(doc);
    return result;
}

static char *read_text(arena_t *a, int dir, const char *file, size_t limit) {
    int fd = openat(dir, file, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return nullptr;
    struct stat st;
    char *data = nullptr;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 && (size_t)st.st_size <= limit) {
        size_t n = (size_t)st.st_size;
        data = arena_alloc(a, n + 1);
        size_t pos = 0;
        while (data && pos < n) {
            ssize_t len = read(fd, data + pos, n - pos);
            if (len < 0 && errno == EINTR) continue;
            if (len <= 0) { data = nullptr; break; }
            pos += (size_t)len;
        }
        if (data) {
            data[n] = 0;
            if (strlen(data) != n) data = nullptr;
        }
    }
    close(fd);
    return data;
}

static bool save_text(int dir, const char *file, const char *text) {
    char tmp[48];
    snprintf(tmp, sizeof(tmp), ".mcpd-%u-%u", arc4random(), arc4random());
    int fd = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    size_t left = strlen(text);
    while (left) {
        ssize_t n = write(fd, text, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        text += n;
        left -= (size_t)n;
    }
    bool ok = left == 0 && fsync(fd) == 0;
    if (close(fd) || !ok || renameat(dir, tmp, dir, file)) {
        unlinkat(dir, tmp, 0);
        return false;
    }
    return true;
}

// Do not expose arbitrary existing Markdown trees through the loopback API.
static bool dedicated_root(int dir, bool initialize) {
    struct stat st;
    if (!fstatat(dir, marker, &st, AT_SYMLINK_NOFOLLOW)) return S_ISREG(st.st_mode);
    if (!initialize || errno != ENOENT) return false;
    int copy = openat(dir, ".", dir_flags);
    if (copy < 0) return false;
    DIR *list = fdopendir(copy);
    if (!list) { close(copy); return false; }
    struct dirent *e;
    errno = 0;
    while ((e = readdir(list))) {
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, ".DS_Store")) break;
    }
    bool empty = !e && !errno;
    closedir(list);
    return empty && save_text(dir, marker, "");
}

static bool valid_part(const char *s) {
    if (!s || !*s || *s == '.' || strlen(s) > 240 || strpbrk(s, "/\\:")) return false;
    for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return false;
    return true;
}

static char *decode(arena_t *a, const char *part) {
    int len = 0;
    char *s = curl_easy_unescape(nullptr, part, 0, &len);
    char *result = s && strlen(s) == (size_t)len && valid_part(s) ? arena_strdup(a, s) : nullptr;
    curl_free(s);
    return result;
}

static bool list_files(int dir, const char *category, yyjson_mut_doc *doc, yyjson_mut_val *items) {
    int copy = openat(dir, ".", dir_flags);
    if (copy < 0) return false;
    DIR *list = fdopendir(copy);
    if (!list) { close(copy); return false; }
    struct dirent *e;
    bool ok = true;
    while ((e = readdir(list))) {
        char *file = e->d_name;
        struct stat st;
        if (*file == '.' || fstatat(dir, file, &st, AT_SYMLINK_NOFOLLOW)) continue;
        if (!category && S_ISDIR(st.st_mode) && valid_part(file)) {
            int sub = openat(dir, file, dir_flags);
            if (sub < 0) continue;
            ok = list_files(sub, file, doc, items);
            close(sub);
            if (!ok) break;
        } else if (S_ISREG(st.st_mode) && st.st_nlink == 1) {
            size_t n = strlen(file);
            if (n <= 3 || strcmp(file + n - 3, ".md")) continue;
            char name[NAME_MAX + 1];
            memcpy(name, file, n - 3);
            name[n - 3] = 0;
            if (!valid_part(name)) continue;
            yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc, items);
            yyjson_mut_obj_add_strcpy(doc, item, "category", category ? category : "");
            yyjson_mut_obj_add_strcpy(doc, item, "name", name);
            yyjson_mut_obj_add_strcpy(doc, item, "file", file);
        }
    }
    closedir(list);
    return ok;
}

static int files(http_req_t *q, int root, yyjson_mut_doc *doc, yyjson_mut_val *out) {
    const char *path = q->path + strlen("/api/templates");
    if (*path == '/') path++;
    bool get = !strcmp(q->method, "GET");
    if (!*path && get) {
        return list_files(root, nullptr, doc, yyjson_mut_obj_add_arr(doc, out, "templates")) ? 200 : 500;
    }
    bool save = !strcmp(q->method, "PUT") || !strcmp(q->method, "POST");
    bool remove = !strcmp(q->method, "DELETE");
    if (!get && !save && !remove) return 405;
    const char *slash = strchr(path, '/');
    char *category = slash ? decode(&q->arena, arena_strndup(&q->arena, path, slash - path)) : nullptr;
    char *name = decode(&q->arena, slash ? slash + 1 : path);
    if (!name || (slash && !category)) return 400;
    char *file = arena_sprintf(&q->arena, "%s.md", name);
    const char *content = save ? field(q, "content", max_content) : nullptr;
    if (save && !content) return 400;
    int dir = root;
    if (category) {
        if (save && mkdirat(root, category, 0700) && errno != EEXIST) return 500;
        dir = openat(root, category, dir_flags);
        if (dir < 0) return errno == ENOENT ? 404 : 403;
    }
    struct stat st;
    int status = 200;
    int rc = fstatat(dir, file, &st, AT_SYMLINK_NOFOLLOW);
    if (rc && errno != ENOENT) status = 500;
    else if (!rc && (!S_ISREG(st.st_mode) || st.st_nlink != 1)) status = 403;
    else if (rc && !save) status = 404;
    else if (get) {
        char *text = read_text(&q->arena, dir, file, max_content);
        if (!text) status = 500;
        else {
            yyjson_mut_obj_add_str(doc, out, "name", name);
            yyjson_mut_obj_add_str(doc, out, "category", category ? category : "");
            yyjson_mut_obj_add_str(doc, out, "content", text);
        }
    } else if (remove) {
        if (unlinkat(dir, file, 0)) status = 500;
        else yyjson_mut_obj_add_bool(doc, out, "deleted", true);
    } else if (!save_text(dir, file, content)) status = 500;
    else yyjson_mut_obj_add_bool(doc, out, "saved", true);
    if (category) close(dir);
    return status;
}

void templates_handle(const mcp_config_t *cfg, http_req_t *q, http_resp_t *r) {
    arena_t *a = &q->arena;
    bool settings = !strcmp(q->path, "/api/template-root");
    bool update = settings && !strcmp(q->method, "PUT");
    if (settings && !update && strcmp(q->method, "GET")) { error_json(q, r, 405, "method_not_allowed"); return; }
    char *path = arena_strdup(a, cfg->state_db);
    char *slash = strrchr(path, '/');
    if (slash) slash[1] = 0;
    char state[PATH_MAX];
    if (!realpath(slash ? path : ".", state)) { error_json(q, r, 500, "state_unavailable"); return; }
    const char *def = arena_sprintf(a, "%s/templates", state);
    const char *pref = arena_sprintf(a, "%s/%s", state, setting);
    const char *custom = "";
    struct stat st;
    if (update) {
        custom = field(q, "root", PATH_MAX - 1);
        if (!custom || (*custom && (*custom != '/' || strpbrk(custom, "\r\n"))))
            { error_json(q, r, 400, "absolute_path_required"); return; }
    } else if (!lstat(pref, &st)) {
        custom = read_text(a, AT_FDCWD, pref, PATH_MAX - 1);
        if (!custom || (*custom && *custom != '/')) { error_json(q, r, 500, "invalid_root_setting"); return; }
    } else if (errno != ENOENT) { error_json(q, r, 500, "invalid_root_setting"); return; }

    const char *root = *custom ? custom : def;
    int dir = -1;
    if (!settings || update) {
        if ((update || !*custom) && mkdir(root, 0700) && errno != EEXIST)
            { error_json(q, r, 400, "cannot_create_root"); return; }
        dir = open(root, dir_flags);
        if (dir < 0 || faccessat(dir, ".", R_OK | W_OK | X_OK, 0)) {
            if (dir >= 0) close(dir);
            error_json(q, r, 403, "root_unavailable");
            return;
        }
        if (*custom && strcmp(root, def) && !dedicated_root(dir, update)) {
            close(dir);
            error_json(q, r, 403, "dedicated_root_required");
            return;
        }
        if (update) {
            int parent = open(state, dir_flags);
            bool ok = parent >= 0 && save_text(parent, setting, custom);
            if (parent >= 0) close(parent);
            if (!ok) { close(dir); error_json(q, r, 500, "setting_write_failed"); return; }
        }
    }
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *out = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, out);
    int status = 200;
    if (settings) {
        yyjson_mut_obj_add_str(doc, out, "root", root);
        yyjson_mut_obj_add_str(doc, out, "defaultRoot", def);
    } else status = files(q, dir, doc, out);
    if (dir >= 0) close(dir);
    char *json = yyjson_mut_write(doc, 0, nullptr);
    yyjson_mut_doc_free(doc);
    if (!json || status != 200) error_json(q, r, json ? status : 500, "template_operation_failed");
    else http_resp_json(r, a, 200, json);
    free(json);
}

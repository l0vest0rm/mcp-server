#include "exec/builtins.h"
#include "core/crypto.h"
#include "core/strbuf.h"
#include "exec/jobs.h"
#include "exec/sandbox.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *read_entire_file(const char *path, size_t max_bytes, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return nullptr; }
    long sz = ftell(f);
    if (sz < 0 || (size_t)sz > max_bytes) { fclose(f); return nullptr; }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return nullptr; }
    size_t nr = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[nr] = '\0';
    if (out_len) *out_len = nr;
    return buf;
}

static bool write_entire_file_atomic(const char *path, const char *data, size_t len) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s.mcpd-tmp.%u", path, (unsigned)arc4random());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w <= 0) { close(fd); unlink(tmp); return false; }
        off += (size_t)w;
    }
    fsync(fd);
    close(fd);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

static const char *arg_str(yyjson_val *obj, const char *key) {
    if (!obj || !yyjson_is_obj(obj)) return nullptr;
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_str(v)) ? yyjson_get_str(v) : nullptr;
}

static uint64_t arg_u64(yyjson_val *obj, const char *key, uint64_t def) {
    if (!obj || !yyjson_is_obj(obj)) return def;
    yyjson_val *v = yyjson_obj_get(obj, key);
    if (v && yyjson_is_uint(v)) return yyjson_get_uint(v);
    if (v && yyjson_is_sint(v) && yyjson_get_sint(v) >= 0) return (uint64_t)yyjson_get_sint(v);
    return def;
}

static bool arg_bool(yyjson_val *obj, const char *key, bool def) {
    if (!obj || !yyjson_is_obj(obj)) return def;
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_bool(v)) ? yyjson_get_bool(v) : def;
}

/* 1. list_projects */
static tool_exec_result_t fn_list_projects(tool_exec_ctx_t *ctx) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    for (size_t i = 0; i < ctx->cfg->projects_count; i++) {
        const mcp_project_cfg_t *p = &ctx->cfg->projects[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, o, "id", p->id);
        yyjson_mut_obj_add_str(doc, o, "path", p->path);
        if (p->description && p->description[0]) {
            yyjson_mut_obj_add_str(doc, o, "description", p->description);
        }
        yyjson_mut_obj_add_bool(doc, o, "allowWrite", p->allow_write);
        yyjson_mut_obj_add_bool(doc, o, "trustedExecution", p->trusted_execution);
        yyjson_mut_arr_append(arr, o);
    }
    yyjson_mut_obj_add_val(doc, root, "projects", arr);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 2. project_overview */
static tool_exec_result_t fn_project_overview(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const mcp_project_cfg_t *proj = sandbox_find_project(ctx->cfg, pid);
    if (!proj) return tool_err_json(ctx->arena, "project_not_found", "unknown project_id");

    const char *git_exe = sandbox_find_executable(ctx->cfg, "git");
    if (!git_exe) git_exe = "/usr/bin/git";

    strbuf_t out, err;
    sb_init(&out); sb_init(&err);
    int code = -1;
    char *argv[] = { (char *)git_exe, "status", "--short", "--branch", nullptr };
    bool ran = sandbox_run_capture(git_exe, argv, proj->path, 15000, 128 * 1024, &out, &err, &code);

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "project_id", proj->id);
    yyjson_mut_obj_add_str(doc, root, "path", proj->path);
    yyjson_mut_obj_add_bool(doc, root, "is_git", ran && code == 0);
    yyjson_mut_obj_add_strcpy(doc, root, "status", out.data ? out.data : "");
    if (err.len > 0) yyjson_mut_obj_add_strcpy(doc, root, "stderr", err.data);
    sb_free(&out); sb_free(&err);

    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 3. git */
static tool_exec_result_t fn_git(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const mcp_project_cfg_t *proj = sandbox_find_project(ctx->cfg, pid);
    if (!proj) return tool_err_json(ctx->arena, "project_not_found", "unknown project_id");

    const char *subcmd = arg_str(ctx->arguments, "subcommand");
    if (!subcmd || !subcmd[0]) return tool_err_json(ctx->arena, "invalid_arguments", "subcommand is required");

    const char *git_exe = sandbox_find_executable(ctx->cfg, "git");
    if (!git_exe) git_exe = "/usr/bin/git";

    yyjson_val *args_arr = yyjson_obj_get(ctx->arguments, "args");
    size_t extra = (args_arr && yyjson_is_arr(args_arr)) ? yyjson_arr_size(args_arr) : 0;
    if (extra > 64) return tool_err_json(ctx->arena, "invalid_arguments", "too many git args");

    char *argv[70];
    size_t argc = 0;
    argv[argc++] = (char *)git_exe;
    argv[argc++] = (char *)subcmd;
    if (extra > 0) {
        size_t i, m;
        yyjson_val *it;
        yyjson_arr_foreach(args_arr, i, m, it) {
            if (yyjson_is_str(it)) argv[argc++] = (char *)yyjson_get_str(it);
        }
    }
    argv[argc] = nullptr;

    strbuf_t out, err;
    sb_init(&out); sb_init(&err);
    int code = -1;
    bool ran = sandbox_run_capture(git_exe, argv, proj->path, 30000, 1024 * 1024, &out, &err, &code);
    if (!ran) {
        sb_free(&out); sb_free(&err);
        return tool_err_json(ctx->arena, "git_spawn_failed", "failed to execute git");
    }

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_int(doc, root, "exit_code", code);
    yyjson_mut_obj_add_strcpy(doc, root, "stdout", out.data ? out.data : "");
    yyjson_mut_obj_add_strcpy(doc, root, "stderr", err.data ? err.data : "");
    sb_free(&out); sb_free(&err);

    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 4. list_files */
static void walk_dir(const char *root_dir, const char *cur_dir, int depth, int max_depth,
                     size_t max_entries, yyjson_mut_doc *doc, yyjson_mut_val *arr, size_t *count) {
    if (depth > max_depth || *count >= max_entries) return;
    DIR *d = opendir(cur_dir);
    if (!d) return;
    size_t rlen = strlen(root_dir);
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && *count < max_entries) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0 ||
            strcmp(ent->d_name, ".git") == 0 || strcmp(ent->d_name, "node_modules") == 0 ||
            strcmp(ent->d_name, "target") == 0) {
            continue;
        }
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", cur_dir, ent->d_name);
        struct stat st;
        if (lstat(full, &st) != 0) continue;

        const char *rel = full + rlen;
        if (*rel == '/') rel++;

        yyjson_mut_val *o = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_strcpy(doc, o, "path", rel);
        yyjson_mut_obj_add_str(doc, o, "type", S_ISDIR(st.st_mode) ? "dir" : "file");
        yyjson_mut_obj_add_uint(doc, o, "size", (uint64_t)st.st_size);
        yyjson_mut_arr_append(arr, o);
        (*count)++;

        if (S_ISDIR(st.st_mode) && depth < max_depth) {
            walk_dir(root_dir, full, depth + 1, max_depth, max_entries, doc, arr, count);
        }
    }
    closedir(d);
}

static tool_exec_result_t fn_list_files(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const char *sub = arg_str(ctx->arguments, "path");
    int max_depth = (int)arg_u64(ctx->arguments, "max_depth", 3);
    if (max_depth > 12) max_depth = 12;
    size_t max_entries = (size_t)arg_u64(ctx->arguments, "max_entries", 200);
    if (max_entries > 2000) max_entries = 2000;

    char *abs_dir = nullptr;
    char err[256];
    if (!sandbox_resolve_path(ctx->arena, ctx->cfg, pid, sub ? sub : ".", false, false, &abs_dir, err, sizeof(err))) {
        return tool_err_json(ctx->arena, "path_denied", err);
    }

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t count = 0;
    walk_dir(abs_dir, abs_dir, 0, max_depth, max_entries, doc, arr, &count);
    yyjson_mut_obj_add_val(doc, root, "entries", arr);
    yyjson_mut_obj_add_uint(doc, root, "count", count);

    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 5. read_files */
static void read_one_file(tool_exec_ctx_t *ctx, const char *pid, const char *path,
                          size_t start_line, size_t end_line,
                          yyjson_mut_doc *doc, yyjson_mut_val *arr) {
    yyjson_mut_val *item = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_strcpy(doc, item, "path", path ? path : "");

    char *abs_path = nullptr;
    char err[256];
    if (!sandbox_resolve_path(ctx->arena, ctx->cfg, pid, path, false, false, &abs_path, err, sizeof(err))) {
        yyjson_mut_obj_add_strcpy(doc, item, "error", err);
        yyjson_mut_arr_append(arr, item);
        return;
    }

    size_t len = 0;
    char *raw = read_entire_file(abs_path, 4 * 1024 * 1024, &len);
    if (!raw) {
        yyjson_mut_obj_add_str(doc, item, "error", "failed to read file or file too large");
        yyjson_mut_arr_append(arr, item);
        return;
    }

    char sha[65];
    crypto_sha256_hex(raw, len, sha);
    yyjson_mut_obj_add_strcpy(doc, item, "sha256", sha);
    yyjson_mut_obj_add_uint(doc, item, "bytes", len);

    if (start_line > 0 || end_line > 0) {
        strbuf_t slice;
        sb_init(&slice);
        size_t line_no = 1;
        const char *p = raw;
        const char *end = raw + len;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            const char *line_end = nl ? nl + 1 : end;
            if ((start_line == 0 || line_no >= start_line) && (end_line == 0 || line_no <= end_line)) {
                sb_append(&slice, p, (size_t)(line_end - p));
            }
            line_no++;
            p = line_end;
        }
        yyjson_mut_obj_add_strcpy(doc, item, "content", slice.data ? slice.data : "");
        sb_free(&slice);
    } else {
        yyjson_mut_obj_add_strncpy(doc, item, "content", raw, len);
    }

    free(raw);
    yyjson_mut_arr_append(arr, item);
}

static tool_exec_result_t fn_read_files(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *arr = yyjson_mut_arr(doc);

    yyjson_val *files = yyjson_obj_get(ctx->arguments, "files");
    if (files && yyjson_is_arr(files)) {
        size_t i, m;
        yyjson_val *it;
        yyjson_arr_foreach(files, i, m, it) {
            if (yyjson_is_str(it)) {
                read_one_file(ctx, pid, yyjson_get_str(it), 0, 0, doc, arr);
            } else if (yyjson_is_obj(it)) {
                read_one_file(ctx, pid, arg_str(it, "path"),
                              (size_t)arg_u64(it, "start_line", 0),
                              (size_t)arg_u64(it, "end_line", 0), doc, arr);
            }
        }
    } else if (arg_str(ctx->arguments, "path")) {
        read_one_file(ctx, pid, arg_str(ctx->arguments, "path"),
                      (size_t)arg_u64(ctx->arguments, "start_line", 0),
                      (size_t)arg_u64(ctx->arguments, "end_line", 0), doc, arr);
    }

    yyjson_mut_obj_add_val(doc, root, "files", arr);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 6. search_text (supports single query or queries[] array, literal or PCRE2 regex) */
typedef struct {
    const char *root_dir;
    const char *query;
    bool literal;
    bool case_sensitive;
    pcre2_code *re;
    size_t max_results;
    size_t matches;
    yyjson_mut_doc *doc;
    yyjson_mut_val *arr;
} search_ctx_t;

static void search_file(search_ctx_t *sc, const char *full_path) {
    if (sc->matches >= sc->max_results) return;
    size_t len = 0;
    char *raw = read_entire_file(full_path, 2 * 1024 * 1024, &len);
    if (!raw) return;

    const char *rel = full_path + strlen(sc->root_dir);
    if (*rel == '/') rel++;

    pcre2_match_data *md = sc->re ? pcre2_match_data_create_from_pattern(sc->re, nullptr) : nullptr;
    size_t line_no = 1;
    const char *p = raw;
    const char *end = raw + len;
    while (p < end && sc->matches < sc->max_results) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t llen = nl ? (size_t)(nl - p) : (size_t)(end - p);
        bool hit = false;
        if (sc->literal) {
            char *line_copy = malloc(llen + 1);
            if (line_copy) {
                memcpy(line_copy, p, llen);
                line_copy[llen] = '\0';
                hit = sc->case_sensitive ? (strstr(line_copy, sc->query) != nullptr)
                                         : (strcasestr(line_copy, sc->query) != nullptr);
                free(line_copy);
            }
        } else if (sc->re && md) {
            hit = (pcre2_match(sc->re, (PCRE2_SPTR)p, llen, 0, 0, md, nullptr) >= 0);
        }
        if (hit) {
            yyjson_mut_val *m = yyjson_mut_obj(sc->doc);
            yyjson_mut_obj_add_strcpy(sc->doc, m, "path", rel);
            yyjson_mut_obj_add_uint(sc->doc, m, "line", line_no);
            yyjson_mut_obj_add_strncpy(sc->doc, m, "text", p, llen > 512 ? 512 : llen);
            yyjson_mut_arr_append(sc->arr, m);
            sc->matches++;
        }
        line_no++;
        p = nl ? nl + 1 : end;
    }
    if (md) pcre2_match_data_free(md);
    free(raw);
}

static void search_walk(search_ctx_t *sc, const char *dir, int depth) {
    if (depth > 12 || sc->matches >= sc->max_results) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && sc->matches < sc->max_results) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0 ||
            strcmp(ent->d_name, ".git") == 0 || strcmp(ent->d_name, "node_modules") == 0 ||
            strcmp(ent->d_name, "target") == 0 || strcmp(ent->d_name, "build") == 0) {
            continue;
        }
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) search_walk(sc, full, depth + 1);
        else if (S_ISREG(st.st_mode)) search_file(sc, full);
    }
    closedir(d);
}

static yyjson_mut_val *run_single_search(const char *root_dir, const char *query,
                                         bool literal, bool case_sensitive, size_t max_results,
                                         yyjson_mut_doc *doc) {
    search_ctx_t sc = {
        .root_dir = root_dir,
        .query = query,
        .literal = literal,
        .case_sensitive = case_sensitive,
        .re = nullptr,
        .max_results = max_results,
        .matches = 0,
        .doc = doc,
        .arr = yyjson_mut_arr(doc)
    };
    if (!literal) {
        int ec = 0; PCRE2_SIZE eo = 0;
        uint32_t opts = PCRE2_UTF | (case_sensitive ? 0 : PCRE2_CASELESS);
        sc.re = pcre2_compile((PCRE2_SPTR)query, PCRE2_ZERO_TERMINATED, opts, &ec, &eo, nullptr);
    }
    struct stat st;
    if (stat(root_dir, &st) == 0 && S_ISREG(st.st_mode)) {
        search_file(&sc, root_dir);
    } else {
        search_walk(&sc, root_dir, 0);
    }
    if (sc.re) pcre2_code_free(sc.re);
    return sc.arr;
}

static tool_exec_result_t fn_search_text(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const char *sub = arg_str(ctx->arguments, "path");
    bool literal = arg_bool(ctx->arguments, "literal", true);
    bool case_sensitive = arg_bool(ctx->arguments, "case_sensitive", true);
    size_t max_results = (size_t)arg_u64(ctx->arguments, "max_results", 50);
    if (max_results > 500) max_results = 500;

    char *abs_dir = nullptr;
    char err[256];
    if (!sandbox_resolve_path(ctx->arena, ctx->cfg, pid, sub ? sub : ".", false, false, &abs_dir, err, sizeof(err))) {
        return tool_err_json(ctx->arena, "path_denied", err);
    }

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    const char *q = arg_str(ctx->arguments, "query");
    yyjson_val *qs = yyjson_obj_get(ctx->arguments, "queries");
    if (q) {
        yyjson_mut_val *matches = run_single_search(abs_dir, q, literal, case_sensitive, max_results, doc);
        yyjson_mut_obj_add_val(doc, root, "matches", matches);
        yyjson_mut_obj_add_null(doc, root, "next_cursor");
    } else if (qs && yyjson_is_arr(qs)) {
        yyjson_mut_val *results = yyjson_mut_arr(doc);
        size_t i, m;
        yyjson_val *qv;
        yyjson_arr_foreach(qs, i, m, qv) {
            if (!yyjson_is_str(qv)) continue;
            yyjson_mut_val *entry = yyjson_mut_obj(doc);
            yyjson_mut_obj_add_str(doc, entry, "query", yyjson_get_str(qv));
            yyjson_mut_obj_add_val(doc, entry, "matches",
                run_single_search(abs_dir, yyjson_get_str(qv), literal, case_sensitive, max_results, doc));
            yyjson_mut_arr_append(results, entry);
        }
        yyjson_mut_obj_add_val(doc, root, "results", results);
    } else {
        yyjson_mut_doc_free(doc);
        return tool_err_json(ctx->arena, "invalid_arguments", "query or queries is required");
    }

    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 7. write_file */
static tool_exec_result_t fn_write_file(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const char *path = arg_str(ctx->arguments, "path");
    const char *content = arg_str(ctx->arguments, "content");
    const char *expected_sha = arg_str(ctx->arguments, "expected_sha256");
    if (!path || !content) return tool_err_json(ctx->arena, "invalid_arguments", "path and content required");

    char *abs_path = nullptr;
    char err[256];
    if (!sandbox_resolve_path(ctx->arena, ctx->cfg, pid, path, true, true, &abs_path, err, sizeof(err))) {
        return tool_err_json(ctx->arena, "path_denied", err);
    }

    if (expected_sha && expected_sha[0]) {
        size_t old_len = 0;
        char *old = read_entire_file(abs_path, 4 * 1024 * 1024, &old_len);
        if (!old) return tool_err_json(ctx->arena, "cas_mismatch", "expected_sha256 provided but file missing");
        char cur_sha[65];
        crypto_sha256_hex(old, old_len, cur_sha);
        free(old);
        if (!crypto_const_eq(cur_sha, expected_sha)) {
            return tool_err_json(ctx->arena, "cas_mismatch", "file SHA-256 changed; re-read before writing");
        }
    }

    size_t clen = strlen(content);
    if (!write_entire_file_atomic(abs_path, content, clen)) {
        return tool_err_json(ctx->arena, "write_failed", "failed to write file");
    }
    char new_sha[65];
    crypto_sha256_hex(content, clen, new_sha);

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "path", path);
    yyjson_mut_obj_add_strcpy(doc, root, "sha256", new_sha);
    yyjson_mut_obj_add_uint(doc, root, "bytes", clen);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 8. apply_file_edits (CAS + single old_text/new_text OR edits[]) */
static bool replace_unique(strbuf_t *text, const char *old_t, const char *new_t) {
    size_t olen = strlen(old_t);
    if (olen == 0 || !text->data) return false;
    char *first = strstr(text->data, old_t);
    if (!first) return false;
    if (strstr(first + olen, old_t) != nullptr) return false; /* must be unique */

    strbuf_t next;
    sb_init(&next);
    sb_append(&next, text->data, (size_t)(first - text->data));
    sb_append_str(&next, new_t);
    sb_append_str(&next, first + olen);
    sb_free(text);
    *text = next;
    return true;
}

static tool_exec_result_t fn_apply_file_edits(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    const char *path = arg_str(ctx->arguments, "path");
    const char *expected_sha = arg_str(ctx->arguments, "expected_sha256");
    if (!path || !expected_sha) return tool_err_json(ctx->arena, "invalid_arguments", "path and expected_sha256 required");

    char *abs_path = nullptr;
    char err[256];
    if (!sandbox_resolve_path(ctx->arena, ctx->cfg, pid, path, true, false, &abs_path, err, sizeof(err))) {
        return tool_err_json(ctx->arena, "path_denied", err);
    }

    size_t len = 0;
    char *raw = read_entire_file(abs_path, 4 * 1024 * 1024, &len);
    if (!raw) return tool_err_json(ctx->arena, "read_failed", "cannot read target file");
    char cur_sha[65];
    crypto_sha256_hex(raw, len, cur_sha);
    if (!crypto_const_eq(cur_sha, expected_sha)) {
        free(raw);
        return tool_err_json(ctx->arena, "cas_mismatch", "expected_sha256 mismatch");
    }

    strbuf_t buf;
    sb_init(&buf);
    sb_append(&buf, raw, len);
    free(raw);

    const char *old_t = arg_str(ctx->arguments, "old_text");
    const char *new_t = arg_str(ctx->arguments, "new_text");
    yyjson_val *edits = yyjson_obj_get(ctx->arguments, "edits");
    bool ok = false;
    if (old_t && new_t) {
        ok = replace_unique(&buf, old_t, new_t);
    } else if (edits && yyjson_is_arr(edits)) {
        ok = true;
        size_t i, m;
        yyjson_val *ed;
        yyjson_arr_foreach(edits, i, m, ed) {
            const char *ot = arg_str(ed, "old_text");
            const char *nt = arg_str(ed, "new_text");
            if (!ot || !nt || !replace_unique(&buf, ot, nt)) {
                ok = false;
                break;
            }
        }
    }
    if (!ok) {
        sb_free(&buf);
        return tool_err_json(ctx->arena, "edit_failed", "old_text not found or not unique");
    }

    if (!write_entire_file_atomic(abs_path, buf.data, buf.len)) {
        sb_free(&buf);
        return tool_err_json(ctx->arena, "write_failed", "atomic write failed");
    }
    char new_sha[65];
    crypto_sha256_hex(buf.data, buf.len, new_sha);
    size_t new_len = buf.len;
    sb_free(&buf);

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "path", path);
    yyjson_mut_obj_add_strcpy(doc, root, "sha256", new_sha);
    yyjson_mut_obj_add_uint(doc, root, "bytes", new_len);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 9. apply_file_batch */
static tool_exec_result_t fn_apply_file_batch(tool_exec_ctx_t *ctx) {
    const char *pid = arg_str(ctx->arguments, "project_id");
    yyjson_val *ops = yyjson_obj_get(ctx->arguments, "operations");
    if (!ops || !yyjson_is_arr(ops)) {
        return tool_err_json(ctx->arena, "invalid_arguments", "operations array required");
    }

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *results = yyjson_mut_arr(doc);

    size_t i, m;
    yyjson_val *op;
    yyjson_arr_foreach(ops, i, m, op) {
        const char *kind = arg_str(op, "op");
        const char *path = arg_str(op, "path");
        yyjson_mut_val *res = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, res, "op", kind ? kind : "");
        yyjson_mut_obj_add_str(doc, res, "path", path ? path : "");

        char *abs = nullptr;
        char err[256];
        if (!kind || !path ||
            !sandbox_resolve_path(ctx->arena, ctx->cfg, pid, path, true, true, &abs, err, sizeof(err))) {
            yyjson_mut_obj_add_bool(doc, res, "ok", false);
            yyjson_mut_obj_add_strcpy(doc, res, "error", err);
        } else if (strcmp(kind, "write") == 0) {
            const char *content = arg_str(op, "content");
            bool ok = content && write_entire_file_atomic(abs, content, strlen(content));
            yyjson_mut_obj_add_bool(doc, res, "ok", ok);
        } else if (strcmp(kind, "delete") == 0) {
            yyjson_mut_obj_add_bool(doc, res, "ok", unlink(abs) == 0);
        } else if (strcmp(kind, "move") == 0) {
            const char *dest = arg_str(op, "destination");
            char *abs_dst = nullptr;
            bool ok = dest &&
                sandbox_resolve_path(ctx->arena, ctx->cfg, pid, dest, true, true, &abs_dst, err, sizeof(err)) &&
                rename(abs, abs_dst) == 0;
            yyjson_mut_obj_add_bool(doc, res, "ok", ok);
        } else {
            yyjson_mut_obj_add_bool(doc, res, "ok", false);
            yyjson_mut_obj_add_str(doc, res, "error", "unsupported op");
        }
        yyjson_mut_arr_append(results, res);
    }

    yyjson_mut_obj_add_val(doc, root, "results", results);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 10. list_executables */
static tool_exec_result_t fn_list_executables(tool_exec_ctx_t *ctx) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    for (size_t i = 0; i < ctx->cfg->exec_aliases_count; i++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, o, "alias", ctx->cfg->exec_aliases[i].alias);
        yyjson_mut_obj_add_str(doc, o, "path", ctx->cfg->exec_aliases[i].path);
        yyjson_mut_arr_append(arr, o);
    }
    yyjson_mut_obj_add_val(doc, root, "executables", arr);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 11. run_process */
static yyjson_mut_val *start_one_command(tool_exec_ctx_t *ctx, yyjson_val *cmd,
                                         uint64_t wait_ms, yyjson_mut_doc *doc) {
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    const char *pid = arg_str(cmd, "project_id");
    const char *alias = arg_str(cmd, "executable");
    const mcp_project_cfg_t *proj = sandbox_find_project(ctx->cfg, pid);
    const char *exe = sandbox_find_executable(ctx->cfg, alias);
    if (!proj || !proj->trusted_execution) {
        yyjson_mut_obj_add_str(doc, o, "error", "project not found or trustedExecution disabled");
        return o;
    }
    if (!exe) {
        yyjson_mut_obj_add_str(doc, o, "error", "unknown executable alias");
        return o;
    }

    yyjson_val *args_arr = yyjson_obj_get(cmd, "args");
    size_t extra = (args_arr && yyjson_is_arr(args_arr)) ? yyjson_arr_size(args_arr) : 0;
    if (extra > 128) {
        yyjson_mut_obj_add_str(doc, o, "error", "too many args");
        return o;
    }
    char *argv[132];
    size_t argc = 0;
    argv[argc++] = (char *)exe;
    if (extra > 0) {
        size_t i, m;
        yyjson_val *it;
        yyjson_arr_foreach(args_arr, i, m, it) {
            if (yyjson_is_str(it)) argv[argc++] = (char *)yyjson_get_str(it);
        }
    }
    argv[argc] = nullptr;

    uint64_t timeout_ms = arg_u64(cmd, "timeout_ms", 600000);
    char job_id[37];
    if (!job_start((job_manager_t *)ctx->job_mgr, exe, argv, proj->path, timeout_ms, job_id)) {
        yyjson_mut_obj_add_str(doc, o, "error", "failed to spawn process");
        return o;
    }

    job_view_t view;
    if (job_observe((job_manager_t *)ctx->job_mgr, ctx->arena, job_id, 0, 0, wait_ms, &view)) {
        yyjson_mut_obj_add_str(doc, o, "job_id", view.job_id);
        yyjson_mut_obj_add_str(doc, o, "status", view.status);
        if (view.finished) yyjson_mut_obj_add_int(doc, o, "exit_code", view.exit_code);
        yyjson_mut_obj_add_str(doc, o, "stdout", view.stdout_chunk);
        yyjson_mut_obj_add_uint(doc, o, "stdout_cursor", view.stdout_next_cursor);
        yyjson_mut_obj_add_str(doc, o, "stderr", view.stderr_chunk);
        yyjson_mut_obj_add_uint(doc, o, "stderr_cursor", view.stderr_next_cursor);
    }
    return o;
}

static tool_exec_result_t fn_run_process(tool_exec_ctx_t *ctx) {
    uint64_t wait_ms = arg_u64(ctx->arguments, "wait_ms", 5000);
    yyjson_val *cmds = yyjson_obj_get(ctx->arguments, "commands");
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    if (cmds && yyjson_is_arr(cmds)) {
        yyjson_mut_val *root = yyjson_mut_obj(doc);
        yyjson_mut_doc_set_root(doc, root);
        yyjson_mut_val *results = yyjson_mut_arr(doc);
        size_t i, m;
        yyjson_val *c;
        yyjson_arr_foreach(cmds, i, m, c) {
            yyjson_mut_arr_append(results, start_one_command(ctx, c, wait_ms, doc));
        }
        yyjson_mut_obj_add_val(doc, root, "jobs", results);
    } else {
        yyjson_mut_doc_set_root(doc, start_one_command(ctx, ctx->arguments, wait_ms, doc));
    }
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 12. observe_job */
static tool_exec_result_t fn_observe_job(tool_exec_ctx_t *ctx) {
    uint64_t wait_ms = arg_u64(ctx->arguments, "wait_ms", 0);
    const char *jid = arg_str(ctx->arguments, "job_id");
    yyjson_val *jobs = yyjson_obj_get(ctx->arguments, "jobs");
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);

    if (jid) {
        job_view_t v;
        if (!job_observe((job_manager_t *)ctx->job_mgr, ctx->arena, jid,
                         (size_t)arg_u64(ctx->arguments, "stdout_cursor", 0),
                         (size_t)arg_u64(ctx->arguments, "stderr_cursor", 0),
                         wait_ms, &v)) {
            yyjson_mut_doc_free(doc);
            return tool_err_json(ctx->arena, "job_not_found", "unknown job_id");
        }
        yyjson_mut_val *root = yyjson_mut_obj(doc);
        yyjson_mut_doc_set_root(doc, root);
        yyjson_mut_obj_add_str(doc, root, "job_id", v.job_id);
        yyjson_mut_obj_add_str(doc, root, "status", v.status);
        if (v.finished) yyjson_mut_obj_add_int(doc, root, "exit_code", v.exit_code);
        yyjson_mut_obj_add_str(doc, root, "stdout", v.stdout_chunk);
        yyjson_mut_obj_add_uint(doc, root, "stdout_cursor", v.stdout_next_cursor);
        yyjson_mut_obj_add_str(doc, root, "stderr", v.stderr_chunk);
        yyjson_mut_obj_add_uint(doc, root, "stderr_cursor", v.stderr_next_cursor);
    } else if (jobs && yyjson_is_arr(jobs)) {
        yyjson_mut_val *root = yyjson_mut_obj(doc);
        yyjson_mut_doc_set_root(doc, root);
        yyjson_mut_val *arr = yyjson_mut_arr(doc);
        size_t i, m;
        yyjson_val *it;
        yyjson_arr_foreach(jobs, i, m, it) {
            const char *id = yyjson_is_str(it) ? yyjson_get_str(it) : arg_str(it, "job_id");
            job_view_t v;
            yyjson_mut_val *o = yyjson_mut_obj(doc);
            if (id && job_observe((job_manager_t *)ctx->job_mgr, ctx->arena, id,
                                  (size_t)arg_u64(it, "stdout_cursor", 0),
                                  (size_t)arg_u64(it, "stderr_cursor", 0),
                                  wait_ms, &v)) {
                yyjson_mut_obj_add_str(doc, o, "job_id", v.job_id);
                yyjson_mut_obj_add_str(doc, o, "status", v.status);
                if (v.finished) yyjson_mut_obj_add_int(doc, o, "exit_code", v.exit_code);
                yyjson_mut_obj_add_str(doc, o, "stdout", v.stdout_chunk);
                yyjson_mut_obj_add_uint(doc, o, "stdout_cursor", v.stdout_next_cursor);
                yyjson_mut_obj_add_str(doc, o, "stderr", v.stderr_chunk);
                yyjson_mut_obj_add_uint(doc, o, "stderr_cursor", v.stderr_next_cursor);
            } else {
                yyjson_mut_obj_add_str(doc, o, "error", "job_not_found");
            }
            yyjson_mut_arr_append(arr, o);
        }
        yyjson_mut_obj_add_val(doc, root, "jobs", arr);
    } else {
        yyjson_mut_doc_free(doc);
        return tool_err_json(ctx->arena, "invalid_arguments", "job_id or jobs required");
    }

    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 13. cancel_job */
static tool_exec_result_t fn_cancel_job(tool_exec_ctx_t *ctx) {
    const char *jid = arg_str(ctx->arguments, "job_id");
    if (!jid || !job_cancel((job_manager_t *)ctx->job_mgr, jid)) {
        return tool_err_json(ctx->arena, "job_not_found", "unknown job_id");
    }
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "job_id", jid);
    yyjson_mut_obj_add_bool(doc, root, "cancelled", true);
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

/* 14. get_operation */
static tool_exec_result_t fn_get_operation(tool_exec_ctx_t *ctx) {
    const char *op_id = arg_str(ctx->arguments, "operation_id");
    if (!op_id || !op_id[0]) {
        return tool_err_json(ctx->arena, "invalid_arguments", "operation_id required");
    }
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "operation_id", op_id);
    yyjson_mut_obj_add_str(doc, root, "status", "not_found");
    tool_exec_result_t r = tool_ok_json(ctx->arena, doc);
    yyjson_mut_doc_free(doc);
    return r;
}

void builtins_register_all(tool_snapshot_t *snap, [[maybe_unused]] const mcp_config_t *cfg) {
    const char *kw_proj[] = {"projects", "workspace", "repositories", "项目列表", "工作区"};
    tool_snapshot_add(snap, "list_projects", "List registered projects",
        "List all registered local projects with IDs, paths, descriptions and write/exec permissions.",
        kw_proj, 5, "{\"type\":\"object\",\"properties\":{}}", nullptr,
        TOOL_KIND_BUILTIN, nullptr, nullptr, fn_list_projects);

    const char *kw_ov[] = {"git status", "branch", "project overview", "仓库状态", "项目概览"};
    tool_snapshot_add(snap, "project_overview", "Project Git status overview",
        "Inspect Git branch and working tree status for a registered project.",
        kw_ov, 5, "{\"type\":\"object\",\"required\":[\"project_id\"],\"properties\":{\"project_id\":{\"type\":\"string\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_project_overview);

    const char *kw_git[] = {"git", "diff", "log", "commit", "branch", "版本控制"};
    tool_snapshot_add(snap, "git", "Run native Git subcommand",
        "Run a Git subcommand with explicit argv array in a registered project (no shell).",
        kw_git, 6, "{\"type\":\"object\",\"required\":[\"project_id\",\"subcommand\"],\"properties\":{"
        "\"project_id\":{\"type\":\"string\"},\"subcommand\":{\"type\":\"string\"},"
        "\"args\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_git);

    const char *kw_ls[] = {"list files", "directory", "tree", "列出文件", "目录"};
    tool_snapshot_add(snap, "list_files", "List files in a project",
        "List files and directories under a registered project or workspace root.",
        kw_ls, 5, "{\"type\":\"object\",\"properties\":{\"project_id\":{\"type\":\"string\"},"
        "\"path\":{\"type\":\"string\"},\"max_depth\":{\"type\":\"integer\"},\"max_entries\":{\"type\":\"integer\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_list_files);

    const char *kw_rd[] = {"read file", "view file", "cat", "读取文件", "查看代码"};
    tool_snapshot_add(snap, "read_files", "Read files with SHA-256",
        "Read one or more files with optional line ranges and SHA-256 digests.",
        kw_rd, 5, "{\"type\":\"object\",\"properties\":{\"project_id\":{\"type\":\"string\"},"
        "\"path\":{\"type\":\"string\"},\"start_line\":{\"type\":\"integer\"},\"end_line\":{\"type\":\"integer\"},"
        "\"files\":{\"type\":\"array\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_read_files);

    const char *kw_sr[] = {"search", "grep", "find text", "regex", "搜索文本", "查找代码"};
    tool_snapshot_add(snap, "search_text", "Search file contents",
        "Search a project with query or queries[]. Defaults to literal case-sensitive; set literal=false for PCRE2 regex.",
        kw_sr, 6, "{\"type\":\"object\",\"properties\":{\"project_id\":{\"type\":\"string\"},"
        "\"path\":{\"type\":\"string\"},\"query\":{\"type\":\"string\"},\"queries\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"
        "\"literal\":{\"type\":\"boolean\"},\"case_sensitive\":{\"type\":\"boolean\"},\"max_results\":{\"type\":\"integer\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_search_text);

    const char *kw_wr[] = {"write file", "create file", "save", "写入文件", "创建文件"};
    tool_snapshot_add(snap, "write_file", "Write or overwrite a file",
        "Write full file contents atomically with optional expected_sha256 CAS check.",
        kw_wr, 5, "{\"type\":\"object\",\"required\":[\"path\",\"content\"],\"properties\":{"
        "\"project_id\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"},\"content\":{\"type\":\"string\"},"
        "\"expected_sha256\":{\"type\":\"string\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_write_file);

    const char *kw_ed[] = {"edit file", "replace text", "patch", "修改文件", "替换文本"};
    tool_snapshot_add(snap, "apply_file_edits", "Replace exact text in one file",
        "Read SHA-256 with read_files first. Supply old_text+new_text or edits[] for atomic CAS replacements.",
        kw_ed, 5, "{\"type\":\"object\",\"required\":[\"path\",\"expected_sha256\"],\"properties\":{"
        "\"project_id\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"},\"expected_sha256\":{\"type\":\"string\"},"
        "\"old_text\":{\"type\":\"string\"},\"new_text\":{\"type\":\"string\"},\"edits\":{\"type\":\"array\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_apply_file_edits);

    const char *kw_bt[] = {"batch file", "delete file", "move file", "rename", "批量文件", "删除文件", "移动文件"};
    tool_snapshot_add(snap, "apply_file_batch", "Batch write, delete or move files",
        "Apply multiple write, delete or move operations in a registered project.",
        kw_bt, 7, "{\"type\":\"object\",\"required\":[\"operations\"],\"properties\":{"
        "\"project_id\":{\"type\":\"string\"},\"operations\":{\"type\":\"array\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_apply_file_batch);

    const char *kw_ex[] = {"executables", "commands", "aliases", "可执行命令"};
    tool_snapshot_add(snap, "list_executables", "List allowed executable aliases",
        "List configured executable aliases allowed for run_process.",
        kw_ex, 4, "{\"type\":\"object\",\"properties\":{}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_list_executables);

    const char *kw_rp[] = {"run process", "execute command", "shell", "运行命令", "执行进程"};
    tool_snapshot_add(snap, "run_process", "Execute one or more commands",
        "Run an allowed executable alias in a project (or commands[] batch) without an implicit shell.",
        kw_rp, 5, "{\"type\":\"object\",\"properties\":{\"project_id\":{\"type\":\"string\"},"
        "\"executable\":{\"type\":\"string\"},\"args\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"
        "\"wait_ms\":{\"type\":\"integer\"},\"timeout_ms\":{\"type\":\"integer\"},\"commands\":{\"type\":\"array\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_run_process);

    const char *kw_ob[] = {"observe job", "job output", "process status", "查看任务", "进程输出"};
    tool_snapshot_add(snap, "observe_job", "Read process status and incremental output",
        "Read status, exit_code and incremental stdout/stderr for job_id or jobs[].",
        kw_ob, 5, "{\"type\":\"object\",\"properties\":{\"job_id\":{\"type\":\"string\"},"
        "\"jobs\":{\"type\":\"array\"},\"stdout_cursor\":{\"type\":\"integer\"},\"stderr_cursor\":{\"type\":\"integer\"},"
        "\"wait_ms\":{\"type\":\"integer\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_observe_job);

    const char *kw_cn[] = {"cancel job", "kill process", "stop", "取消任务", "终止进程"};
    tool_snapshot_add(snap, "cancel_job", "Cancel a running job",
        "Send SIGTERM to a running process job.",
        kw_cn, 5, "{\"type\":\"object\",\"required\":[\"job_id\"],\"properties\":{\"job_id\":{\"type\":\"string\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_cancel_job);

    const char *kw_op[] = {"operation receipt", "idempotency", "操作回执"};
    tool_snapshot_add(snap, "get_operation", "Read operation receipt",
        "Read durable receipt for a previously submitted operation_id.",
        kw_op, 3, "{\"type\":\"object\",\"required\":[\"operation_id\"],\"properties\":{\"operation_id\":{\"type\":\"string\"}}}",
        nullptr, TOOL_KIND_BUILTIN, nullptr, nullptr, fn_get_operation);
}

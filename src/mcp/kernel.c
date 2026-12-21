#include "mcp/kernel.h"
#include "core/crypto.h"
#include "core/log.h"
#include "core/strbuf.h"
#include "mcp/discovery.h"
#include "mcp/schema.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <yyjson.h>

static constexpr char MODERN_VERSION[] = "2026-07-28";

typedef enum {
    PROF_NATIVE = 0,
    PROF_COMPACT = 1,
    PROF_GEMINI_COMPACT = 2
} exposure_profile_t;

static const char *profile_name(exposure_profile_t p) {
    switch (p) {
    case PROF_NATIVE: return "native";
    case PROF_COMPACT: return "compact";
    case PROF_GEMINI_COMPACT: return "gemini-compact";
    }
    return "compact";
}

static bool parse_profile(const char *s, exposure_profile_t *out) {
    if (!s || !s[0]) return false;
    if (strcmp(s, "native") == 0) { *out = PROF_NATIVE; return true; }
    if (strcmp(s, "compact") == 0) { *out = PROF_COMPACT; return true; }
    if (strcmp(s, "gemini-compact") == 0) { *out = PROF_GEMINI_COMPACT; return true; }
    return false;
}

static bool legacy_protocol_supported(const char *v) {
    if (!v) return false;
    return strcmp(v, "2024-11-05") == 0 ||
           strcmp(v, "2025-03-26") == 0 ||
           strcmp(v, "2025-06-18") == 0 ||
           strcmp(v, "2025-11-25") == 0;
}

static void send_rpc_error(http_req_t *req, http_resp_t *resp, int http_status,
                           yyjson_val *id, int code, const char *message) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_str(doc, root, "jsonrpc", "2.0");
    if (id && !yyjson_is_null(id)) {
        yyjson_mut_obj_add_val(doc, root, "id", yyjson_val_mut_copy(doc, id));
    } else {
        yyjson_mut_obj_add_null(doc, root, "id");
    }
    yyjson_mut_val *err = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_int(doc, err, "code", code);
    yyjson_mut_obj_add_str(doc, err, "message", message);
    yyjson_mut_obj_add_val(doc, root, "error", err);

    char *json = yyjson_mut_write(doc, 0, nullptr);
    http_resp_json(resp, &req->arena, http_status, json);
    free(json);
    yyjson_mut_doc_free(doc);
}

static void send_rpc_result(http_req_t *req, http_resp_t *resp, yyjson_val *id,
                            yyjson_mut_doc *res_doc, bool is_modern) {
    yyjson_mut_val *res_root = yyjson_mut_doc_get_root(res_doc);
    if (is_modern && res_root && yyjson_mut_is_obj(res_root)) {
        yyjson_mut_obj_add_str(res_doc, res_root, "resultType", "complete");
        yyjson_mut_val *meta = yyjson_mut_obj_get(res_root, "_meta");
        if (!meta || !yyjson_mut_is_obj(meta)) {
            meta = yyjson_mut_obj(res_doc);
            yyjson_mut_obj_add_val(res_doc, res_root, "_meta", meta);
        }
        if (!yyjson_mut_obj_get(meta, "io.modelcontextprotocol/serverInfo")) {
            yyjson_mut_val *si = yyjson_mut_obj(res_doc);
            yyjson_mut_obj_add_str(res_doc, si, "name", "mcp-server");
            yyjson_mut_obj_add_str(res_doc, si, "version", "0.1.0");
            yyjson_mut_obj_add_val(res_doc, meta, "io.modelcontextprotocol/serverInfo", si);
        }
    }

    yyjson_mut_doc *env = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(env);
    yyjson_mut_doc_set_root(env, root);
    yyjson_mut_obj_add_str(env, root, "jsonrpc", "2.0");
    if (id && !yyjson_is_null(id)) {
        yyjson_mut_obj_add_val(env, root, "id", yyjson_val_mut_copy(env, id));
    } else {
        yyjson_mut_obj_add_null(env, root, "id");
    }

    char *res_json = yyjson_mut_write(res_doc, 0, nullptr);
    yyjson_doc *parsed_res = res_json ? yyjson_read(res_json, strlen(res_json), 0) : nullptr;
    if (parsed_res) {
        yyjson_mut_obj_add_val(env, root, "result", yyjson_val_mut_copy(env, yyjson_doc_get_root(parsed_res)));
        yyjson_doc_free(parsed_res);
    } else {
        yyjson_mut_obj_add_val(env, root, "result", yyjson_mut_obj(env));
    }
    free(res_json);

    char *out_json = yyjson_mut_write(env, 0, nullptr);
    yyjson_mut_doc_free(env);

    if (http_req_accepts_sse(req)) {
        resp->status = 200;
        if (http_sse_begin(req->fd, resp)) {
            http_sse_send_event(req->fd, "message", out_json);
        }
    } else {
        http_resp_json(resp, &req->arena, 200, out_json);
    }
    free(out_json);
}

static yyjson_mut_doc *build_compact_tools_list(arena_t *a, exposure_profile_t prof, const char *l0_index) {
    bool gemini = (prof == PROF_GEMINI_COMPACT);
    const char *call_schema = gemini
        ? "{\"type\":\"object\",\"required\":[\"tool_ref\",\"arguments\"],\"additionalProperties\":false,"
          "\"properties\":{\"tool_ref\":{\"type\":\"string\",\"pattern\":\"^tr_v1_[a-f0-9]{64}$\"},"
          "\"arguments\":{\"type\":\"string\",\"description\":\"JSON-encoded object matching the tool inputSchema from search_tools.\"}}}"
        : "{\"type\":\"object\",\"required\":[\"tool_ref\",\"arguments\"],\"additionalProperties\":false,"
          "\"properties\":{\"tool_ref\":{\"type\":\"string\",\"pattern\":\"^tr_v1_[a-f0-9]{64}$\"},"
          "\"arguments\":{\"type\":\"object\"}}}";

    const char *search_schema =
        "{\"type\":\"object\",\"additionalProperties\":false,\"properties\":{"
        "\"query\":{\"type\":\"string\",\"maxLength\":2048,\"description\":\"Short tool-purpose keywords (English or Chinese).\"},"
        "\"toolkit\":{\"type\":\"string\",\"maxLength\":128,\"description\":\"Filter tools by toolkit/provider id (e.g. builtin, cea, computer_use).\"},"
        "\"names\":{\"type\":\"array\",\"items\":{\"type\":\"string\",\"maxLength\":128},\"maxItems\":20},"
        "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20,\"default\":3},"
        "\"detail\":{\"type\":\"string\",\"enum\":[\"summary\",\"schema\"]},"
        "\"cursor\":{\"type\":\"string\",\"maxLength\":4096}}}";

    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *tools = yyjson_mut_arr(doc);

    /* call_tool */
    yyjson_mut_val *ct = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_str(doc, ct, "name", "call_tool");
    yyjson_mut_obj_add_str(doc, ct, "description",
        "Call exactly one authorized tool using the tool_ref and schema returned by search_tools.");
    yyjson_doc *cs = yyjson_read(call_schema, strlen(call_schema), 0);
    yyjson_mut_obj_add_val(doc, ct, "inputSchema", yyjson_val_mut_copy(doc, yyjson_doc_get_root(cs)));
    yyjson_doc_free(cs);
    yyjson_mut_val *ct_ann = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_bool(doc, ct_ann, "readOnlyHint", true);
    yyjson_mut_obj_add_bool(doc, ct_ann, "destructiveHint", false);
    yyjson_mut_obj_add_bool(doc, ct_ann, "idempotentHint", true);
    yyjson_mut_obj_add_bool(doc, ct_ann, "openWorldHint", false);
    yyjson_mut_obj_add_val(doc, ct, "annotations", ct_ann);
    yyjson_mut_arr_append(tools, ct);

    /* search_tools */
    const char *st_desc =
        "Discover authorized tools by toolkit, intent keywords, or exact names. "
        "Use detail=\"summary\" to browse, then detail=\"schema\" to get inputSchema and tool_ref for call_tool.";
    if (l0_index && l0_index[0]) {
        st_desc = arena_sprintf(a, "%s\n\n%s", st_desc, l0_index);
    }
    yyjson_mut_val *st = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_str(doc, st, "name", "search_tools");
    yyjson_mut_obj_add_strcpy(doc, st, "description", st_desc);
    yyjson_doc *ss = yyjson_read(search_schema, strlen(search_schema), 0);
    yyjson_mut_obj_add_val(doc, st, "inputSchema", yyjson_val_mut_copy(doc, yyjson_doc_get_root(ss)));
    yyjson_doc_free(ss);
    yyjson_mut_val *st_ann = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_bool(doc, st_ann, "readOnlyHint", true);
    yyjson_mut_obj_add_bool(doc, st_ann, "destructiveHint", false);
    yyjson_mut_obj_add_bool(doc, st_ann, "idempotentHint", true);
    yyjson_mut_obj_add_bool(doc, st_ann, "openWorldHint", false);
    yyjson_mut_obj_add_val(doc, st, "annotations", st_ann);
    yyjson_mut_arr_append(tools, st);

    yyjson_mut_obj_add_val(doc, root, "tools", tools);
    return doc;
}

static yyjson_mut_doc *build_native_tools_list(const mcp_config_t *cfg, const tool_snapshot_t *snap, const oauth_principal_t *principal) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val *tools = yyjson_mut_arr(doc);

    for (size_t i = 0; i < snap->count; i++) {
        const tool_entry_t *e = &snap->entries[i];
        if (!principal_can_access_tool(cfg, principal, e)) continue;
        yyjson_mut_val *t = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, t, "name", e->name);
        yyjson_mut_obj_add_str(doc, t, "title", e->title);
        yyjson_mut_obj_add_str(doc, t, "description", e->description);
        yyjson_doc *sdoc = yyjson_read(e->input_schema_json, strlen(e->input_schema_json), 0);
        if (sdoc) {
            yyjson_mut_obj_add_val(doc, t, "inputSchema", yyjson_val_mut_copy(doc, yyjson_doc_get_root(sdoc)));
            yyjson_doc_free(sdoc);
        }
        yyjson_mut_arr_append(tools, t);
    }
    yyjson_mut_obj_add_val(doc, root, "tools", tools);
    return doc;
}

static yyjson_mut_doc *wrap_compact_error(const char *code, const char *message, const char *exec_state) {
    yyjson_mut_doc *env = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(env);
    yyjson_mut_doc_set_root(env, root);
    yyjson_mut_obj_add_str(env, root, "kind", "runtime_error");
    yyjson_mut_val *err = yyjson_mut_obj(env);
    yyjson_mut_obj_add_str(env, err, "code", code);
    yyjson_mut_obj_add_str(env, err, "message", message);
    yyjson_mut_obj_add_str(env, err, "execution_state", exec_state);
    yyjson_mut_obj_add_bool(env, err, "retryable", false);
    yyjson_mut_obj_add_val(env, root, "error", err);

    char *text = yyjson_mut_write(env, 0, nullptr);
    yyjson_mut_doc *res = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *rroot = yyjson_mut_obj(res);
    yyjson_mut_doc_set_root(res, rroot);
    yyjson_mut_val *content = yyjson_mut_arr(res);
    yyjson_mut_val *citem = yyjson_mut_obj(res);
    yyjson_mut_obj_add_str(res, citem, "type", "text");
    yyjson_mut_obj_add_strcpy(res, citem, "text", text ? text : "{}");
    yyjson_mut_arr_append(content, citem);
    yyjson_mut_obj_add_val(res, rroot, "content", content);
    yyjson_doc *p = text ? yyjson_read(text, strlen(text), 0) : nullptr;
    if (p) {
        yyjson_mut_obj_add_val(res, rroot, "structuredContent", yyjson_val_mut_copy(res, yyjson_doc_get_root(p)));
        yyjson_doc_free(p);
    }
    yyjson_mut_obj_add_bool(res, rroot, "isError", true);
    free(text);
    yyjson_mut_doc_free(env);
    return res;
}

static yyjson_mut_doc *execute_target_tool(mcp_kernel_t *k, const oauth_principal_t *principal,
                                           http_req_t *req, const tool_entry_t *entry,
                                           yyjson_val *args, bool compact_wrap) {
    if (!principal_can_access_tool(k->cfg, principal, entry)) {
        return compact_wrap
            ? wrap_compact_error("tool_not_authorized", "client is not authorized for this tool", "not_started")
            : nullptr;
    }

    /* Validate input against tool inputSchema */
    yyjson_doc *sdoc = yyjson_read(entry->input_schema_json, strlen(entry->input_schema_json), 0);
    if (sdoc) {
        char verr[256] = {};
        bool valid = mcp_schema_validate(yyjson_doc_get_root(sdoc), args, verr, sizeof(verr));
        yyjson_doc_free(sdoc);
        if (!valid) {
            return compact_wrap
                ? wrap_compact_error("invalid_arguments", verr[0] ? verr : "schema validation failed", "not_started")
                : nullptr;
        }
    }

    db_audit_insert(k->db, "tools/call", entry->name, now_unix_sec());

    tool_exec_ctx_t ctx = {
        .arena = &req->arena,
        .cfg = k->cfg,
        .db = k->db,
        .client_id = principal->client_id,
        .tool_name = entry->name,
        .arguments = args,
        .provider_mgr = k->provider_mgr,
        .job_mgr = k->job_mgr
    };

    tool_exec_result_t exec_res;
    if (entry->kind == TOOL_KIND_BUILTIN && entry->fn) {
        exec_res = entry->fn(&ctx);
    } else if (k->dispatch_fn) {
        exec_res = k->dispatch_fn(entry, &ctx);
    } else {
        exec_res = tool_err_json(&req->arena, "provider_unavailable", "provider dispatcher not configured");
    }

    yyjson_doc *raw_res = exec_res.result_json
        ? yyjson_read(exec_res.result_json, strlen(exec_res.result_json), 0)
        : nullptr;

    if (!compact_wrap) {
        yyjson_mut_doc *out = raw_res ? yyjson_doc_mut_copy(raw_res, nullptr) : yyjson_mut_doc_new(nullptr);
        if (!raw_res) {
            yyjson_mut_val *r = yyjson_mut_obj(out);
            yyjson_mut_doc_set_root(out, r);
            yyjson_mut_obj_add_bool(out, r, "isError", true);
        }
        if (raw_res) yyjson_doc_free(raw_res);
        return out;
    }

    /* Compact invocation envelope */
    yyjson_mut_doc *env = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *eroot = yyjson_mut_obj(env);
    yyjson_mut_doc_set_root(env, eroot);
    yyjson_mut_obj_add_str(env, eroot, "kind", "invocation");
    yyjson_mut_obj_add_str(env, eroot, "tool_ref", entry->tool_ref);
    yyjson_mut_obj_add_str(env, eroot, "tool_name", entry->name);
    if (raw_res) {
        yyjson_mut_obj_add_val(env, eroot, "result", yyjson_val_mut_copy(env, yyjson_doc_get_root(raw_res)));
        yyjson_doc_free(raw_res);
    } else {
        yyjson_mut_obj_add_val(env, eroot, "result", yyjson_mut_obj(env));
    }

    char *text = yyjson_mut_write(env, 0, nullptr);
    yyjson_mut_doc *out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *oroot = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, oroot);
    yyjson_mut_val *content = yyjson_mut_arr(out);
    yyjson_mut_val *citem = yyjson_mut_obj(out);
    yyjson_mut_obj_add_str(out, citem, "type", "text");
    yyjson_mut_obj_add_strcpy(out, citem, "text", text ? text : "{}");
    yyjson_mut_arr_append(content, citem);
    yyjson_mut_obj_add_val(out, oroot, "content", content);
    yyjson_doc *p = text ? yyjson_read(text, strlen(text), 0) : nullptr;
    if (p) {
        yyjson_mut_obj_add_val(out, oroot, "structuredContent", yyjson_val_mut_copy(out, yyjson_doc_get_root(p)));
        yyjson_doc_free(p);
    }
    yyjson_mut_obj_add_bool(out, oroot, "isError", exec_res.is_error);
    free(text);
    yyjson_mut_doc_free(env);
    return out;
}

static exposure_profile_t choose_initial_profile(const mcp_config_t *cfg,
                                                 const oauth_principal_t *principal,
                                                 http_req_t *req, yyjson_val *params) {
    kv_list_t q;
    if (parse_urlencoded(&req->arena, req->query, strlen(req->query), true, &q)) {
        const char *exp = kv_get(&q, "exposure");
        exposure_profile_t p;
        if (exp && parse_profile(exp, &p)) {
            if ((p == PROF_COMPACT || p == PROF_GEMINI_COMPACT) && !cfg->compact_enabled) {
                return PROF_NATIVE;
            }
            return p;
        }
    }
    exposure_profile_t def = PROF_COMPACT;
    const char *def_str = (principal && principal->plane == MCP_PLANE_LOCAL && cfg->local_listener.default_profile)
        ? cfg->local_listener.default_profile
        : cfg->default_profile;
    parse_profile(def_str, &def);
    if (!cfg->compact_enabled) def = PROF_NATIVE;

    const char *ua = http_req_header(req, "user-agent");
    bool is_google = (ua && strcmp(ua, "Google") == 0);
    bool is_gemini = false;
    if (params && yyjson_is_obj(params)) {
        yyjson_val *ci = yyjson_obj_get(params, "clientInfo");
        yyjson_val *cn = ci ? yyjson_obj_get(ci, "name") : nullptr;
        if (cn && yyjson_is_str(cn)) {
            const char *s = yyjson_get_str(cn);
            is_gemini = (strcasecmp(s, "gemini") == 0 || strcasecmp(s, "google-gemini") == 0);
        }
    }
    if (def == PROF_COMPACT && (is_google || is_gemini)) {
        return PROF_GEMINI_COMPACT;
    }
    return def;
}

static bool verify_legacy_session(mcp_kernel_t *k, const oauth_principal_t *principal,
                                  const char *sess_id, exposure_profile_t *out_prof) {
    if (!sess_id || !sess_id[0]) return false;
    char cid[128], proto[32], prof_s[32];
    uint64_t touched = 0;
    if (!db_session_get(k->db, sess_id, cid, sizeof(cid), proto, sizeof(proto), prof_s, sizeof(prof_s), &touched)) {
        return false;
    }
    uint64_t now = now_unix_sec();
    if (strcmp(cid, principal->client_id) != 0 ||
        (now > touched && now - touched > k->cfg->session_ttl_seconds)) {
        return false;
    }
    db_session_touch(k->db, sess_id, now);
    if (out_prof) {
        if (!parse_profile(prof_s, out_prof)) *out_prof = PROF_NATIVE;
    }
    return true;
}

void mcp_handle_http(mcp_kernel_t *k, const oauth_principal_t *principal,
                     http_req_t *req, http_resp_t *resp) {
    const char *proto_hdr = http_req_header(req, "mcp-protocol-version");
    bool header_modern = (proto_hdr && strcmp(proto_hdr, MODERN_VERSION) == 0);

    if (strcmp(req->method, "HEAD") == 0) {
        http_resp_empty(resp, 200);
        return;
    }

    if (strcmp(req->method, "GET") == 0) {
        if (header_modern) {
            http_resp_empty(resp, 405);
            return;
        }
        const char *sid = http_req_header(req, "mcp-session-id");
        if (!verify_legacy_session(k, principal, sid, nullptr)) {
            http_resp_json(resp, &req->arena, 404, "{\"error\":\"session_not_found\"}");
            return;
        }
        resp->status = 200;
        if (!http_sse_begin(req->fd, resp)) return;
        http_sse_send_comment(req->fd, "connected");
        int timeout_ms = (int)(k->cfg->sse_keepalive_seconds * 1000u);
        for (;;) {
            struct pollfd pfd = { .fd = req->fd, .events = POLLIN | POLLHUP | POLLERR };
            int pr = poll(&pfd, 1, timeout_ms);
            if (pr < 0) break;
            if (pr > 0 && http_fd_peer_closed(req->fd)) break;
            if (pr == 0) {
                if (!http_sse_send_comment(req->fd, "keepalive")) break;
            }
        }
        return;
    }

    if (strcmp(req->method, "DELETE") == 0) {
        if (header_modern) {
            http_resp_empty(resp, 405);
            return;
        }
        const char *sid = http_req_header(req, "mcp-session-id");
        if (!verify_legacy_session(k, principal, sid, nullptr)) {
            http_resp_json(resp, &req->arena, 404, "{\"error\":\"session_not_found\"}");
            return;
        }
        db_session_delete(k->db, sid);
        http_resp_empty(resp, 204);
        return;
    }

    if (strcmp(req->method, "POST") != 0) {
        http_resp_empty(resp, 405);
        return;
    }

    yyjson_doc *doc = yyjson_read(req->body, req->body_len, 0);
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc))) {
        if (doc) yyjson_doc_free(doc);
        send_rpc_error(req, resp, 400, nullptr, -32700, "Parse error");
        return;
    }

    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *id = yyjson_obj_get(root, "id");
    yyjson_val *method_v = yyjson_obj_get(root, "method");
    yyjson_val *params = yyjson_obj_get(root, "params");

    if (!method_v || !yyjson_is_str(method_v)) {
        send_rpc_error(req, resp, 400, id, -32600, "Invalid Request");
        yyjson_doc_free(doc);
        return;
    }
    const char *method = yyjson_get_str(method_v);

    /* Detect Modern 2026-07-28 vs Legacy */
    yyjson_val *meta = (params && yyjson_is_obj(params)) ? yyjson_obj_get(params, "_meta") : nullptr;
    yyjson_val *meta_ver = (meta && yyjson_is_obj(meta))
        ? yyjson_obj_get(meta, "io.modelcontextprotocol/protocolVersion") : nullptr;
    bool is_modern = (meta_ver != nullptr) || header_modern || strcmp(method, "server/discover") == 0;

    if (is_modern) {
        if (!k->cfg->modern_protocol_enabled) {
            send_rpc_error(req, resp, 400, id, -32022, "Modern protocol disabled");
            yyjson_doc_free(doc);
            return;
        }
        if (!meta_ver || !yyjson_is_str(meta_ver)) {
            send_rpc_error(req, resp, 400, id, -32602, "Missing required protocol _meta");
            yyjson_doc_free(doc);
            return;
        }
        const char *ver = yyjson_get_str(meta_ver);
        if (!proto_hdr || strcmp(proto_hdr, ver) != 0) {
            send_rpc_error(req, resp, 400, id, -32020, "Missing or mismatched MCP metadata headers");
            yyjson_doc_free(doc);
            return;
        }
        if (strcmp(ver, MODERN_VERSION) != 0) {
            send_rpc_error(req, resp, 400, id, -32022, "Unsupported protocol version");
            yyjson_doc_free(doc);
            return;
        }
        yyjson_val *cc = yyjson_obj_get(meta, "io.modelcontextprotocol/clientCapabilities");
        if (!cc || !yyjson_is_obj(cc)) {
            send_rpc_error(req, resp, 400, id, -32602, "Per-request clientCapabilities must be an object");
            yyjson_doc_free(doc);
            return;
        }
        const char *mcp_method_hdr = http_req_header(req, "mcp-method");
        if (!mcp_method_hdr || strcmp(mcp_method_hdr, method) != 0) {
            send_rpc_error(req, resp, 400, id, -32020, "Missing or mismatched Mcp-Method header");
            yyjson_doc_free(doc);
            return;
        }
        if (strcmp(method, "tools/call") == 0) {
            yyjson_val *tn = (params && yyjson_is_obj(params)) ? yyjson_obj_get(params, "name") : nullptr;
            const char *mcp_name_hdr = http_req_header(req, "mcp-name");
            if (!tn || !yyjson_is_str(tn) || !mcp_name_hdr || strcmp(mcp_name_hdr, yyjson_get_str(tn)) != 0) {
                send_rpc_error(req, resp, 400, id, -32020, "Missing or mismatched Mcp-Name header");
                yyjson_doc_free(doc);
                return;
            }
        }
    } else if (proto_hdr && !legacy_protocol_supported(proto_hdr)) {
        send_rpc_error(req, resp, 400, id, -32022, "Unsupported protocol version");
        yyjson_doc_free(doc);
        return;
    }

    /* Notifications (no id) -> 202 Accepted */
    if (!id || yyjson_is_null(id) || strncmp(method, "notifications/", 12) == 0) {
        http_resp_empty(resp, 202);
        yyjson_doc_free(doc);
        return;
    }

    /* Modern server/discover */
    if (is_modern && strcmp(method, "server/discover") == 0) {
        yyjson_mut_doc *res = yyjson_mut_doc_new(nullptr);
        yyjson_mut_val *r = yyjson_mut_obj(res);
        yyjson_mut_doc_set_root(res, r);
        const char *vers[] = {MODERN_VERSION, "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
        yyjson_mut_obj_add_val(res, r, "supportedVersions", yyjson_mut_arr_with_str(res, vers, 5));
        yyjson_mut_val *caps = yyjson_mut_obj(res);
        yyjson_mut_obj_add_val(res, caps, "tools", yyjson_mut_obj(res));
        yyjson_mut_obj_add_val(res, r, "capabilities", caps);
        yyjson_mut_obj_add_uint(res, r, "ttlMs", 300000);
        yyjson_mut_obj_add_str(res, r, "cacheScope", "private");
        log_info("mcp", "modern server/discover ua=%s", http_req_header(req, "user-agent") ? http_req_header(req, "user-agent") : "");
        send_rpc_result(req, resp, id, res, true);
        yyjson_mut_doc_free(res);
        yyjson_doc_free(doc);
        return;
    }

    /* Legacy initialize */
    if (!is_modern && strcmp(method, "initialize") == 0) {
        const char *req_ver = "2025-11-25";
        if (params && yyjson_is_obj(params)) {
            yyjson_val *pv = yyjson_obj_get(params, "protocolVersion");
            if (pv && yyjson_is_str(pv) && legacy_protocol_supported(yyjson_get_str(pv))) {
                req_ver = yyjson_get_str(pv);
            }
        }
        exposure_profile_t prof = choose_initial_profile(k->cfg, principal, req, params);
        char sid[37];
        crypto_uuid_v4(sid);
        db_session_upsert(k->db, sid, principal->client_id, req_ver, profile_name(prof), now_unix_sec());
        http_resp_set_header(resp, &req->arena, "Mcp-Session-Id", sid);

        yyjson_mut_doc *res = yyjson_mut_doc_new(nullptr);
        yyjson_mut_val *r = yyjson_mut_obj(res);
        yyjson_mut_doc_set_root(res, r);
        yyjson_mut_obj_add_str(res, r, "protocolVersion", req_ver);
        yyjson_mut_val *caps = yyjson_mut_obj(res);
        yyjson_mut_val *tcaps = yyjson_mut_obj(res);
        yyjson_mut_obj_add_bool(res, tcaps, "listChanged", false);
        yyjson_mut_obj_add_val(res, caps, "tools", tcaps);
        yyjson_mut_obj_add_val(res, r, "capabilities", caps);
        yyjson_mut_val *sinfo = yyjson_mut_obj(res);
        yyjson_mut_obj_add_str(res, sinfo, "name", "mcp-server");
        yyjson_mut_obj_add_str(res, sinfo, "version", "0.1.0");
        yyjson_mut_obj_add_val(res, r, "serverInfo", sinfo);

        if (prof == PROF_COMPACT || prof == PROF_GEMINI_COMPACT) {
            tool_snapshot_t *isnap = tool_registry_get(k->registry);
            char *l0 = mcp_build_l0_toolkit_index(&req->arena, k->cfg, isnap, principal);
            tool_snapshot_release(isnap);
            if (l0 && l0[0]) {
                yyjson_mut_obj_add_strcpy(res, r, "instructions", l0);
            }
        }

        log_info("mcp", "session_created plane=%s protocol=%s profile=%s",
                 principal->plane == MCP_PLANE_LOCAL ? "local" : "public", req_ver, profile_name(prof));
        send_rpc_result(req, resp, id, res, false);
        yyjson_mut_doc_free(res);
        yyjson_doc_free(doc);
        return;
    }

    if (strcmp(method, "ping") == 0) {
        yyjson_mut_doc *res = yyjson_mut_doc_new(nullptr);
        yyjson_mut_doc_set_root(res, yyjson_mut_obj(res));
        send_rpc_result(req, resp, id, res, is_modern);
        yyjson_mut_doc_free(res);
        yyjson_doc_free(doc);
        return;
    }

    /* Determine exposure profile for this request */
    exposure_profile_t prof = PROF_COMPACT;
    if (is_modern) {
        prof = choose_initial_profile(k->cfg, principal, req, params);
        if (prof == PROF_GEMINI_COMPACT) prof = PROF_COMPACT;
    } else {
        const char *sid = http_req_header(req, "mcp-session-id");
        if (sid && sid[0]) {
            if (!verify_legacy_session(k, principal, sid, &prof)) {
                http_resp_json(resp, &req->arena, 404, "{\"error\":\"session_not_found\"}");
                yyjson_doc_free(doc);
                return;
            }
        } else {
            prof = choose_initial_profile(k->cfg, principal, req, params);
        }
    }

    tool_snapshot_t *snap = tool_registry_get(k->registry);

    if (strcmp(method, "tools/list") == 0) {
        log_info("mcp", "tools/list plane=%s era=%s profile=%s ua=%s",
                 principal->plane == MCP_PLANE_LOCAL ? "local" : "public",
                 is_modern ? "modern" : "legacy", profile_name(prof),
                 http_req_header(req, "user-agent") ? http_req_header(req, "user-agent") : "");
        yyjson_mut_doc *res = nullptr;
        if (prof == PROF_NATIVE) {
            res = build_native_tools_list(k->cfg, snap, principal);
        } else {
            char *l0 = mcp_build_l0_toolkit_index(&req->arena, k->cfg, snap, principal);
            res = build_compact_tools_list(&req->arena, prof, l0);
        }
        send_rpc_result(req, resp, id, res, is_modern);
        yyjson_mut_doc_free(res);
        tool_snapshot_release(snap);
        yyjson_doc_free(doc);
        return;
    }

    if (strcmp(method, "tools/call") == 0) {
        yyjson_val *name_v = (params && yyjson_is_obj(params)) ? yyjson_obj_get(params, "name") : nullptr;
        yyjson_val *args_v = (params && yyjson_is_obj(params)) ? yyjson_obj_get(params, "arguments") : nullptr;
        if (!name_v || !yyjson_is_str(name_v)) {
            send_rpc_error(req, resp, 400, id, -32602, "Missing tool name");
            tool_snapshot_release(snap);
            yyjson_doc_free(doc);
            return;
        }
        const char *tname = yyjson_get_str(name_v);

        if (prof == PROF_COMPACT || prof == PROF_GEMINI_COMPACT) {
            if (strcmp(tname, "search_tools") == 0) {
                char *sr_json = mcp_search_tools_json(&req->arena, k->cfg, snap, principal, args_v);
                yyjson_doc *sr_doc = yyjson_read(sr_json, strlen(sr_json), 0);
                yyjson_mut_doc *res = sr_doc ? yyjson_doc_mut_copy(sr_doc, nullptr) : yyjson_mut_doc_new(nullptr);
                if (sr_doc) yyjson_doc_free(sr_doc);
                send_rpc_result(req, resp, id, res, is_modern);
                yyjson_mut_doc_free(res);
                tool_snapshot_release(snap);
                yyjson_doc_free(doc);
                return;
            }
            if (strcmp(tname, "call_tool") == 0) {
                yyjson_val *ref_v = (args_v && yyjson_is_obj(args_v)) ? yyjson_obj_get(args_v, "tool_ref") : nullptr;
                yyjson_val *inner_args = (args_v && yyjson_is_obj(args_v)) ? yyjson_obj_get(args_v, "arguments") : nullptr;
                yyjson_doc *parsed_gemini_args = nullptr;

                if (!ref_v || !yyjson_is_str(ref_v) || !inner_args) {
                    yyjson_mut_doc *err = wrap_compact_error("invalid_arguments", "tool_ref and arguments are required", "not_started");
                    send_rpc_result(req, resp, id, err, is_modern);
                    yyjson_mut_doc_free(err);
                    tool_snapshot_release(snap);
                    yyjson_doc_free(doc);
                    return;
                }

                if (prof == PROF_GEMINI_COMPACT) {
                    if (!yyjson_is_str(inner_args)) {
                        yyjson_mut_doc *err = wrap_compact_error("invalid_arguments", "gemini-compact requires arguments as JSON string", "not_started");
                        send_rpc_result(req, resp, id, err, is_modern);
                        yyjson_mut_doc_free(err);
                        tool_snapshot_release(snap);
                        yyjson_doc_free(doc);
                        return;
                    }
                    const char *s = yyjson_get_str(inner_args);
                    parsed_gemini_args = yyjson_read(s, strlen(s), 0);
                    if (!parsed_gemini_args || !yyjson_is_obj(yyjson_doc_get_root(parsed_gemini_args))) {
                        if (parsed_gemini_args) yyjson_doc_free(parsed_gemini_args);
                        yyjson_mut_doc *err = wrap_compact_error("invalid_arguments", "arguments string is not a valid JSON object", "not_started");
                        send_rpc_result(req, resp, id, err, is_modern);
                        yyjson_mut_doc_free(err);
                        tool_snapshot_release(snap);
                        yyjson_doc_free(doc);
                        return;
                    }
                    inner_args = yyjson_doc_get_root(parsed_gemini_args);
                } else if (!yyjson_is_obj(inner_args)) {
                    yyjson_mut_doc *err = wrap_compact_error("invalid_arguments", "arguments must be an object", "not_started");
                    send_rpc_result(req, resp, id, err, is_modern);
                    yyjson_mut_doc_free(err);
                    tool_snapshot_release(snap);
                    yyjson_doc_free(doc);
                    return;
                }

                const tool_entry_t *entry = tool_snapshot_find_by_ref(snap, yyjson_get_str(ref_v));
                yyjson_mut_doc *res = nullptr;
                if (!entry || !tool_visible_on_plane(entry, principal->plane, k->cfg->local_listener.include_public_tools)) {
                    res = wrap_compact_error("stale_tool_ref", "tool_ref not found; re-run search_tools", "not_started");
                } else {
                    res = execute_target_tool(k, principal, req, entry, inner_args, true);
                }
                send_rpc_result(req, resp, id, res, is_modern);
                yyjson_mut_doc_free(res);
                if (parsed_gemini_args) yyjson_doc_free(parsed_gemini_args);
                tool_snapshot_release(snap);
                yyjson_doc_free(doc);
                return;
            }
            send_rpc_error(req, resp, 400, id, -32602, "Direct tool calls are disabled in compact profile; use search_tools and call_tool");
            tool_snapshot_release(snap);
            yyjson_doc_free(doc);
            return;
        }

        /* Native profile */
        const tool_entry_t *entry = tool_snapshot_find_by_name(snap, tname);
        if (!entry || !tool_visible_on_plane(entry, principal->plane, k->cfg->local_listener.include_public_tools)) {
            send_rpc_error(req, resp, 400, id, -32602, "Unknown tool");
            tool_snapshot_release(snap);
            yyjson_doc_free(doc);
            return;
        }
        yyjson_doc *empty_args = nullptr;
        if (!args_v) {
            empty_args = yyjson_read("{}", 2, 0);
            args_v = yyjson_doc_get_root(empty_args);
        }
        yyjson_mut_doc *res = execute_target_tool(k, principal, req, entry, args_v, false);
        if (!res) {
            send_rpc_error(req, resp, 400, id, -32602, "Tool not authorized or invalid arguments");
        } else {
            send_rpc_result(req, resp, id, res, is_modern);
            yyjson_mut_doc_free(res);
        }
        if (empty_args) yyjson_doc_free(empty_args);
        tool_snapshot_release(snap);
        yyjson_doc_free(doc);
        return;
    }

    send_rpc_error(req, resp, is_modern ? 404 : 400, id, -32601, "Method not found");
    tool_snapshot_release(snap);
    yyjson_doc_free(doc);
}

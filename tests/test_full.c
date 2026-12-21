#include "auth/oauth.h"
#include "core/config.h"
#include "core/crypto.h"
#include "core/strbuf.h"
#include "exec/builtins.h"
#include "exec/jobs.h"
#include "exec/registry.h"
#include "mcp/kernel.h"
#include "net/server.h"
#include "provider/provider.h"
#include "state/db.h"

#include <assert.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <yyjson.h>

/* Mock mcpHttp upstream server (simulates trade-research) */
static void mock_provider_handler(http_req_t *req, http_resp_t *resp, [[maybe_unused]] void *ctx) {
    const char *auth = http_req_header(req, "authorization");
    if (!auth || strcmp(auth, "Bearer 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") != 0) {
        http_resp_json(resp, &req->arena, 401, "{\"error\":\"bad_token\"}");
        return;
    }
    yyjson_doc *doc = yyjson_read(req->body, req->body_len, 0);
    assert(doc != nullptr);
    const char *method = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(doc), "method"));
    if (strcmp(method, "tools/list") == 0) {
        http_resp_json(resp, &req->arena, 200,
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"tools\":[{"
            "\"name\":\"trade_search_securities\","
            "\"description\":\"Search A-share and US securities\","
            "\"inputSchema\":{\"type\":\"object\",\"required\":[\"query\"],\"properties\":{\"query\":{\"type\":\"string\"}}}"
            "}]}}");
    } else if (strcmp(method, "tools/call") == 0) {
        http_resp_json(resp, &req->arena, 200,
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"AAPL: Apple Inc.\"}],\"isError\":false}}");
    } else {
        http_resp_json(resp, &req->arena, 404, "{}");
    }
    yyjson_doc_free(doc);
}

typedef struct {
    mcp_config_t *cfg;
    mcp_kernel_t *kernel;
    mcp_plane_t plane;
} full_app_t;

static void full_router(http_req_t *req, http_resp_t *resp, void *vctx) {
    full_app_t *app = (full_app_t *)vctx;
    if (strcmp(req->path, "/mcp") == 0) {
        oauth_principal_t p;
        bool authed = (app->plane == MCP_PLANE_LOCAL)
            ? oauth_verify_local(app->cfg, req, &p)
            : oauth_verify_bearer(app->cfg, req, &p);
        if (!authed) {
            http_resp_json(resp, &req->arena, 401, "{\"error\":\"unauthorized\"}");
            return;
        }
        mcp_handle_http(app->kernel, &p, req, resp);
        return;
    }
    http_resp_json(resp, &req->arena, 404, "{}");
}

static void *srv_thread(void *arg) {
    http_server_run((http_server_t *)arg);
    return nullptr;
}

typedef struct {
    strbuf_t body;
    strbuf_t headers;
    long status;
} resp_t;

static size_t wcb(char *p, size_t s, size_t n, void *u) {
    sb_append((strbuf_t *)u, p, s * n);
    return s * n;
}

static void call_http(const char *method, const char *url, const char *body,
                      const char *const *extra_headers, resp_t *out) {
    memset(out, 0, sizeof(*out));
    sb_init(&out->body);
    sb_init(&out->headers);

    CURL *c = curl_easy_init();
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, wcb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out->body);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, wcb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &out->headers);

    struct curl_slist *h = nullptr;
    h = curl_slist_append(h, "Content-Type: application/json");
    if (extra_headers) {
        for (int i = 0; extra_headers[i]; i++) h = curl_slist_append(h, extra_headers[i]);
    }
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    if (body) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    }
    CURLcode rc = curl_easy_perform(c);
    assert(rc == CURLE_OK);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out->status);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
}

int main(void) {
    curl_global_init(CURL_GLOBAL_DEFAULT);

    char tmpdir[] = "/tmp/mcpd-full-XXXXXX";
    assert(mkdtemp(tmpdir) != nullptr);

    char proj_dir[256], tok_path[256], cfg_path[256], sec_path[256], db_path[256], cea_script[256];
    snprintf(proj_dir, sizeof(proj_dir), "%s/proj", tmpdir);
    assert(mkdir(proj_dir, 0755) == 0);
    snprintf(tok_path, sizeof(tok_path), "%s/provider.token", tmpdir);
    snprintf(cfg_path, sizeof(cfg_path), "%s/config.json", tmpdir);
    snprintf(sec_path, sizeof(sec_path), "%s/secrets.json", tmpdir);
    snprintf(db_path, sizeof(db_path), "%s/mcp.sqlite3", tmpdir);
    snprintf(cea_script, sizeof(cea_script), "%s/mock_cea.py", tmpdir);

    FILE *f = fopen(cea_script, "wb");
    fprintf(f,
        "#!/usr/bin/env python3\n"
        "import json, sys\n"
        "for line in sys.stdin:\n"
        "    line = line.strip()\n"
        "    if not line:\n"
        "        continue\n"
        "    req = json.loads(line)\n"
        "    rid = req.get('id')\n"
        "    m = req.get('method')\n"
        "    if m == 'initialize':\n"
        "        print(json.dumps({'jsonrpc':'2.0','id':rid,'result':{'protocolVersion':'2025-06-18','capabilities':{'tools':{}},'serverInfo':{'name':'cea','version':'1.0'}}}), flush=True)\n"
        "    elif m == 'notifications/initialized':\n"
        "        continue\n"
        "    elif m == 'tools/list':\n"
        "        print(json.dumps({'jsonrpc':'2.0','id':rid,'result':{'tools':[{'name':'analyze','description':'Analyze local binary with CEA','inputSchema':{'type':'object','required':['target'],'properties':{'target':{'type':'string'}}}}]}}), flush=True)\n"
        "    elif m == 'tools/call':\n"
        "        t = req.get('params',{}).get('arguments',{}).get('target','')\n"
        "        print(json.dumps({'jsonrpc':'2.0','id':rid,'result':{'content':[{'type':'text','text':'CEA analyzed ' + t}],'isError':False}}), flush=True)\n");
    fclose(f);
    chmod(cea_script, 0755);

    f = fopen(tok_path, "wb");
    fprintf(f, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n");
    fclose(f);
    chmod(tok_path, 0600);

    /* Start mock mcpHttp provider */
    char err[256];
    http_server_t *prov_srv = http_server_create("127.0.0.1", 0, 2, 1048576, mock_provider_handler, nullptr, err, sizeof(err));
    assert(prov_srv != nullptr);
    uint16_t prov_port = http_server_bound_port(prov_srv);
    pthread_t prov_th;
    assert(pthread_create(&prov_th, nullptr, srv_thread, prov_srv) == 0);

    f = fopen(cfg_path, "wb");
    fprintf(f,
        "{"
        "\"listenHost\":\"127.0.0.1\",\"listenPort\":0,"
        "\"publicOrigin\":\"https://rs.m2ai.cc\","
        "\"stateDb\":\"%s\","
        "\"modernProtocolEnabled\":true,"
        "\"toolExposure\":{\"defaultProfile\":\"compact\",\"compactEnabled\":true},"
        "\"localListener\":{\"enabled\":true,\"listenHost\":\"127.0.0.1\",\"listenPort\":0,\"authMode\":\"static_token\",\"defaultProfile\":\"compact\",\"includePublicTools\":true},"
        "\"projects\":[{\"id\":\"demo\",\"path\":\"%s\",\"description\":\"Demo Project\",\"allowWrite\":true,\"trustedExecution\":true}],"
        "\"executableAliases\":{\"echo\":\"/bin/echo\",\"cea-mock\":\"%s\"},"
        "\"capabilityProviders\":["
        "{\"kind\":\"mcpHttp\",\"id\":\"trade-research\",\"visibility\":\"all\",\"summary\":\"A-share and US securities research\",\"enabled\":true,"
        "\"url\":\"http://127.0.0.1:%u/mcp/research\",\"bearerTokenFile\":\"%s\",\"preserveToolNames\":true},"
        "{\"kind\":\"mcpStdio\",\"id\":\"cea\",\"summary\":\"CEA local engineering toolkit\",\"refreshPolicy\":\"lazy\",\"enabled\":true,"
        "\"commandAlias\":\"cea-mock\",\"args\":[]}"
        "]"
        "}",
        db_path, proj_dir, cea_script, prov_port, tok_path);
    fclose(f);

    f = fopen(sec_path, "wb");
    fprintf(f, "{\"oauthOwnerCode\":\"code1\",\"oauthSigningSecret\":\"signing-secret-xyz\",\"localBearerToken\":\"local-secret-token-999\"}");
    fclose(f);

    mcp_config_t cfg;
    assert(config_load(cfg_path, sec_path, &cfg, err, sizeof(err)));
    mcp_db_t db;
    assert(db_open(&db, cfg.state_db, err, sizeof(err)));

    tool_registry_t reg;
    tool_registry_init(&reg);
    job_manager_t *jm = job_manager_create();
    provider_manager_t *pm = provider_manager_create(&cfg, &reg, builtins_register_all);
    provider_manager_refresh(pm);

    tool_snapshot_t *snap = tool_registry_get(&reg);
    /* 14 built-in tools + 1 discovered mcpHttp tool + 1 local-only mcpStdio tool = 16 total */
    assert(snap->count == 16);
    assert(tool_snapshot_stats_for_plane(snap, MCP_PLANE_PUBLIC, true, nullptr) == 15);
    assert(tool_snapshot_stats_for_plane(snap, MCP_PLANE_LOCAL, true, nullptr) == 16);
    const tool_entry_t *e_list_proj = tool_snapshot_find_by_name(snap, "list_projects");
    const tool_entry_t *e_write = tool_snapshot_find_by_name(snap, "write_file");
    const tool_entry_t *e_read = tool_snapshot_find_by_name(snap, "read_files");
    const tool_entry_t *e_edit = tool_snapshot_find_by_name(snap, "apply_file_edits");
    const tool_entry_t *e_search = tool_snapshot_find_by_name(snap, "search_text");
    const tool_entry_t *e_run = tool_snapshot_find_by_name(snap, "run_process");
    const tool_entry_t *e_trade = tool_snapshot_find_by_name(snap, "trade_search_securities");
    const tool_entry_t *e_cea = tool_snapshot_find_by_name(snap, "cea_analyze");
    assert(e_list_proj && e_write && e_read && e_edit && e_search && e_run && e_trade && e_cea);
    assert(e_cea->visibility == TOOL_VIS_LOCAL);

    char ref_proj[72], ref_write[72], ref_read[72], ref_edit[72], ref_search[72], ref_run[72], ref_trade[72], ref_cea[72];
    snprintf(ref_proj, sizeof(ref_proj), "%s", e_list_proj->tool_ref);
    snprintf(ref_write, sizeof(ref_write), "%s", e_write->tool_ref);
    snprintf(ref_read, sizeof(ref_read), "%s", e_read->tool_ref);
    snprintf(ref_edit, sizeof(ref_edit), "%s", e_edit->tool_ref);
    snprintf(ref_search, sizeof(ref_search), "%s", e_search->tool_ref);
    snprintf(ref_run, sizeof(ref_run), "%s", e_run->tool_ref);
    snprintf(ref_trade, sizeof(ref_trade), "%s", e_trade->tool_ref);
    snprintf(ref_cea, sizeof(ref_cea), "%s", e_cea->tool_ref);
    tool_snapshot_release(snap);

    mcp_kernel_t kernel = {
        .cfg = &cfg, .db = &db, .registry = &reg,
        .provider_mgr = pm, .job_mgr = jm, .dispatch_fn = provider_dispatch
    };
    full_app_t app_pub = { .cfg = &cfg, .kernel = &kernel, .plane = MCP_PLANE_PUBLIC };
    full_app_t app_loc = { .cfg = &cfg, .kernel = &kernel, .plane = MCP_PLANE_LOCAL };
    http_server_t *srv = http_server_create("127.0.0.1", 0, 4, 1048576, full_router, &app_pub, err, sizeof(err));
    assert(srv != nullptr);
    uint16_t port = http_server_bound_port(srv);
    pthread_t th;
    assert(pthread_create(&th, nullptr, srv_thread, srv) == 0);

    http_server_t *loc_srv = http_server_create("127.0.0.1", 0, 2, 1048576, full_router, &app_loc, err, sizeof(err));
    assert(loc_srv != nullptr);
    uint16_t loc_port = http_server_bound_port(loc_srv);
    pthread_t loc_th;
    assert(pthread_create(&loc_th, nullptr, srv_thread, loc_srv) == 0);

    /* Sign a valid access token */
    arena_t a;
    arena_init(&a, 4096);
    yyjson_mut_doc *tdoc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *troot = yyjson_mut_obj(tdoc);
    yyjson_mut_doc_set_root(tdoc, troot);
    yyjson_mut_obj_add_str(tdoc, troot, "kind", "access");
    yyjson_mut_obj_add_str(tdoc, troot, "client_id", "test-client-1");
    yyjson_mut_obj_add_str(tdoc, troot, "resource", "https://rs.m2ai.cc/mcp");
    char *tok = oauth_sign_token(&a, &cfg, tdoc, 3600);
    yyjson_mut_doc_free(tdoc);
    char auth_hdr[1024];
    snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", tok);

    char url[256];
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/mcp", port);
    resp_t r;

    /* === TEST 1: Gemini Legacy 2025-11-25 + gemini-compact + SSE === */
    const char *gemini_init_hdrs[] = { auth_hdr, "User-Agent: Google", "Accept: application/json, text/event-stream", nullptr };
    call_http("POST", url,
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\",\"clientInfo\":{\"name\":\"gemini\"}}}",
        gemini_init_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.headers.data, "text/event-stream") != nullptr);
    const char *sid_hdr = strcasestr(r.headers.data, "Mcp-Session-Id: ");
    assert(sid_hdr != nullptr);
    char sid[64];
    sscanf(sid_hdr + 16, "%63[^\r\n]", sid);
    char sess_hdr[128];
    snprintf(sess_hdr, sizeof(sess_hdr), "Mcp-Session-Id: %s", sid);
    sb_free(&r.body); sb_free(&r.headers);

    /* Gemini tools/list should return gemini-compact (arguments type: string) */
    const char *gemini_hdrs[] = { auth_hdr, "User-Agent: Google", sess_hdr, nullptr };
    call_http("POST", url, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}", gemini_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "\"arguments\":{\"type\":\"string\"") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Gemini search_tools with Chinese keyword */
    call_http("POST", url,
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"search_tools\",\"arguments\":{\"query\":\"项目列表\",\"detail\":\"schema\"}}}",
        gemini_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "list_projects") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Gemini call_tool with string arguments */
    char body_buf[1024];
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":\"{}\"}}}",
        ref_proj);
    call_http("POST", url, body_buf, gemini_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "Demo Project") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Gemini DELETE /mcp closes session */
    call_http("DELETE", url, nullptr, gemini_hdrs, &r);
    assert(r.status == 204);
    sb_free(&r.body); sb_free(&r.headers);
    printf("[PASS] Gemini Legacy 2025-11-25 + gemini-compact + SSE\n");

    /* === TEST 2: ChatGPT Modern 2026-07-28 (stateless) + File/Process/Provider tools === */
    const char *mod_disc_hdrs[] = {
        auth_hdr, "User-Agent: openai-mcp/1.0.0",
        "MCP-Protocol-Version: 2026-07-28", "Mcp-Method: server/discover", nullptr
    };
    call_http("POST", url,
        "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"server/discover\",\"params\":{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}}}}",
        mod_disc_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "\"resultType\":\"complete\"") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Modern DELETE must return 405 */
    call_http("DELETE", url, nullptr, mod_disc_hdrs, &r);
    assert(r.status == 405);
    sb_free(&r.body); sb_free(&r.headers);

    /* Modern call_tool -> write_file */
    const char *mod_call_hdrs[] = {
        auth_hdr, "User-Agent: openai-mcp/1.0.0",
        "MCP-Protocol-Version: 2026-07-28", "Mcp-Method: tools/call", "Mcp-Name: call_tool", nullptr
    };
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{"
        "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}},"
        "\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"project_id\":\"demo\",\"path\":\"hello.txt\",\"content\":\"hello c23 world\\n\"}}}}",
        ref_write);
    call_http("POST", url, body_buf, mod_call_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "hello.txt") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Path traversal escape to existing file outside root must be denied */
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{"
        "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}},"
        "\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"project_id\":\"demo\",\"path\":\"/etc/hosts\"}}}}",
        ref_read);
    call_http("POST", url, body_buf, mod_call_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "escapes project root") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Search text + run_process + mcpHttp provider call */
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{"
        "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}},"
        "\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"project_id\":\"demo\",\"query\":\"c23\"}}}}",
        ref_search);
    call_http("POST", url, body_buf, mod_call_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "hello c23 world") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{"
        "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}},"
        "\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"project_id\":\"demo\",\"executable\":\"echo\",\"args\":[\"ok-from-job\"],\"wait_ms\":5000}}}}",
        ref_run);
    call_http("POST", url, body_buf, mod_call_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "ok-from-job") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"tools/call\",\"params\":{"
        "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}},"
        "\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"query\":\"AAPL\"}}}}",
        ref_trade);
    call_http("POST", url, body_buf, mod_call_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "Apple Inc.") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);
    printf("[PASS] ChatGPT Modern 2026-07-28 + Builtin Tools + Sandbox + mcpHttp Provider\n");

    /* === TEST 3: Dual-Plane Isolation (Public Plane CANNOT see/call local CEA tool) === */
    const char *pub_hdrs[] = { auth_hdr, nullptr };
    /* Public tools/list compact must NOT mention 'cea' in L0 index */
    call_http("POST", url, "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"tools/list\",\"params\":{}}", pub_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "trade-research") != nullptr);
    assert(strstr(r.body.data, "CEA local") == nullptr && strstr(r.body.data, "- cea") == nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Public search_tools by toolkit="cea" and by exact name="cea_analyze" must return empty */
    call_http("POST", url,
        "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"tools/call\",\"params\":{\"name\":\"search_tools\",\"arguments\":{\"toolkit\":\"cea\"}}}",
        pub_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "cea_analyze") == nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    call_http("POST", url,
        "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"tools/call\",\"params\":{\"name\":\"search_tools\",\"arguments\":{\"names\":[\"cea_analyze\"],\"detail\":\"schema\"}}}",
        pub_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "cea_analyze") == nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Public call_tool with guessed local tool_ref must return stale_tool_ref (hiding existence) */
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"tools/call\",\"params\":{\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"target\":\"bin1\"}}}}",
        ref_cea);
    call_http("POST", url, body_buf, pub_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "stale_tool_ref") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* Public native tools/list & tools/call must also hide cea_analyze */
    char pub_native_url[256];
    snprintf(pub_native_url, sizeof(pub_native_url), "http://127.0.0.1:%u/mcp?exposure=native", port);
    call_http("POST", pub_native_url, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":\"tools/list\",\"params\":{}}", pub_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "cea_analyze") == nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    call_http("POST", pub_native_url,
        "{\"jsonrpc\":\"2.0\",\"id\":25,\"method\":\"tools/call\",\"params\":{\"name\":\"cea_analyze\",\"arguments\":{\"target\":\"bin1\"}}}",
        pub_hdrs, &r);
    assert(r.status == 400 && strstr(r.body.data, "Unknown tool") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);
    printf("[PASS] Public Plane Isolation (Local CEA tool completely hidden & uncallable)\n");

    /* === TEST 4: Local Plane Auth + Progressive Disclosure (L0 -> L1 -> L2 -> L3) + Lazy Stdio === */
    char loc_url[256];
    snprintf(loc_url, sizeof(loc_url), "http://127.0.0.1:%u/mcp", loc_port);

    /* Missing / wrong static token -> 401 */
    const char *bad_loc_hdrs[] = { "Authorization: Bearer wrong-token", nullptr };
    call_http("POST", loc_url, "{\"jsonrpc\":\"2.0\",\"id\":30,\"method\":\"tools/list\",\"params\":{}}", bad_loc_hdrs, &r);
    assert(r.status == 401);
    sb_free(&r.body); sb_free(&r.headers);

    /* L0: Local initialize returns instructions with CEA toolkit summary */
    const char *loc_hdrs[] = { "Authorization: Bearer local-secret-token-999", nullptr };
    call_http("POST", loc_url,
        "{\"jsonrpc\":\"2.0\",\"id\":31,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\",\"clientInfo\":{\"name\":\"codex\"}}}",
        loc_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "CEA local engineering toolkit") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* L0: Local tools/list exposes ONLY compact meta-tools with L0 toolkit index */
    call_http("POST", loc_url, "{\"jsonrpc\":\"2.0\",\"id\":32,\"method\":\"tools/list\",\"params\":{}}", loc_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "\"name\":\"search_tools\"") != nullptr);
    assert(strstr(r.body.data, "\"name\":\"call_tool\"") != nullptr);
    assert(strstr(r.body.data, "CEA local engineering toolkit") != nullptr);
    assert(strstr(r.body.data, "\"name\":\"cea_analyze\"") == nullptr); /* NOT directly exposed! */
    sb_free(&r.body); sb_free(&r.headers);

    /* L1: Local search_tools(toolkit="cea", detail="summary") -> summary without inputSchema */
    call_http("POST", loc_url,
        "{\"jsonrpc\":\"2.0\",\"id\":33,\"method\":\"tools/call\",\"params\":{\"name\":\"search_tools\",\"arguments\":{\"toolkit\":\"cea\",\"detail\":\"summary\"}}}",
        loc_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "cea_analyze") != nullptr);
    assert(strstr(r.body.data, "inputSchema") == nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* L2: Local search_tools(names=["cea_analyze"], detail="schema") -> includes inputSchema */
    call_http("POST", loc_url,
        "{\"jsonrpc\":\"2.0\",\"id\":34,\"method\":\"tools/call\",\"params\":{\"name\":\"search_tools\",\"arguments\":{\"names\":[\"cea_analyze\"],\"detail\":\"schema\"}}}",
        loc_hdrs, &r);
    assert(r.status == 200);
    assert(strstr(r.body.data, "cea_analyze") != nullptr);
    assert(strstr(r.body.data, "inputSchema") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);

    /* L3: Local call_tool transparently respawns lazy mcpStdio provider and executes */
    snprintf(body_buf, sizeof(body_buf),
        "{\"jsonrpc\":\"2.0\",\"id\":35,\"method\":\"tools/call\",\"params\":{\"name\":\"call_tool\",\"arguments\":{\"tool_ref\":\"%s\",\"arguments\":{\"target\":\"firmware.bin\"}}}}",
        ref_cea);
    call_http("POST", loc_url, body_buf, loc_hdrs, &r);
    assert(r.status == 200 && strstr(r.body.data, "CEA analyzed firmware.bin") != nullptr);
    sb_free(&r.body); sb_free(&r.headers);
    printf("[PASS] Local Plane Progressive Disclosure (L0->L1->L2->L3) + Lazy mcpStdio\n");

    arena_destroy(&a);
    http_server_stop(loc_srv);
    pthread_join(loc_th, nullptr);
    http_server_destroy(loc_srv);

    http_server_stop(srv);
    pthread_join(th, nullptr);
    http_server_destroy(srv);

    http_server_stop(prov_srv);
    pthread_join(prov_th, nullptr);
    http_server_destroy(prov_srv);

    provider_manager_destroy(pm);
    job_manager_destroy(jm);
    tool_registry_destroy(&reg);
    db_close(&db);
    config_free(&cfg);
    curl_global_cleanup();

    char fpath[512];
    snprintf(fpath, sizeof(fpath), "%s/hello.txt", proj_dir);
    unlink(fpath);
    rmdir(proj_dir);
    unlink(cea_script);
    unlink(tok_path);
    unlink(cfg_path);
    unlink(sec_path);
    unlink(db_path);
    rmdir(tmpdir);
    printf("ALL FULL-STACK E2E TESTS PASSED!\n");
    return 0;
}

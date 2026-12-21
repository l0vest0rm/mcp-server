# mcp-server 架构设计（纯 C23 单机版）

## 1. 目标与边界

`mcp-server`（二进制 `mcpd`）是专为单机 macOS 设计的纯 C23 单进程 MCP Server，通过 **Tailscale + VPS 极简 Nginx 反代** 对外提供 HTTPS 服务（`https://rs.m2ai.cc`），支持 ChatGPT 网页版、Codex 与 Gemini 网页版。

与原分布式 `mcp-runtime` 相比，彻底移除 WSS Tunnel、`/control/v1`、动态 Runner 注册、多 Runner 协调与跨机归属，将控制面与执行面合二为一。

## 2. 协议与兼容性（基于生产日志）

- **OAuth 2.1**：
  - `GET /.well-known/oauth-protected-resource`（及 `/mcp` 变体）
  - `GET /.well-known/oauth-authorization-server`（及 `/mcp` 变体）
  - `POST /oauth/register`（Dynamic Client Registration，支持 `none` / `client_secret_basic` / `client_secret_post`）
  - `GET/POST /oauth/authorize` + `POST /oauth/authorize/tools`（Owner Access Code + 可选工具勾选）
  - `POST /oauth/token`（`authorization_code` + PKCE `S256`、`refresh_token`）
  - Token 格式与原 `mcp-runtime` 100% 兼容：`base64url(json).base64url(HMAC-SHA256(secret, payload))`，支持 `mcpd import-oauth` 直接导入旧 `server.sqlite3` 免重登。
- **Dual-Era MCP**：
  - **Legacy `2024-11-05` ~ `2025-11-25`**（Gemini 网页版 `User-Agent: Google`）：持久化 `Mcp-Session-Id`（绑定 `client_id` + `exposure_profile`）、`POST /mcp`、`GET /mcp` SSE 保活、`DELETE /mcp`、`HEAD /mcp`。
  - **Modern `2026-07-28`**（ChatGPT `openai-mcp/1.0.0` / Codex）：无状态 `POST /mcp`，`server/discover`、`tools/list`、`tools/call`，校验 `_meta` 与镜像头，返回 `resultType: "complete"`。
- **Streamable HTTP & SSE**：
  - 根据 `Accept: text/event-stream` 返回 SSE 或 JSON；
  - 长调用每 15 秒发送 `: keepalive\n\n`，客户端断开连接时触发取消标志。
- **Tool Exposure**：
  - 默认 `compact`（`search_tools` / `call_tool`）；
  - Legacy 初始化检测到 `User-Agent: Google` 或 `clientInfo.name=gemini/google-gemini` 时自动选用 `gemini-compact`（`call_tool.arguments` 为 JSON 字符串，省略 `outputSchema`）；
  - 保留 `?exposure=native` 回退路径。

## 3. 技术栈（macOS 原生优先）

- 编译器：`clang -std=c23 -Wall -Wextra -Werror`（测试默认开启 `-fsanitize=address,undefined`）
- 网络：`kqueue` 主事件循环 + 固定 `pthread` Worker Pool + `llhttp`（HTTP/1.1 解析）
- JSON：`yyjson`
- 数据库：`sqlite3`（WAL 模式，单库 `mcp.sqlite3`）
- 加密：`CommonCrypto`（SHA-256 / HMAC-SHA256）+ `arc4random_buf` + `timingsafe_bcmp`
- HTTP Provider：`libcurl`
- 正则：`pcre2`

## 4. 模块划分

- `src/core/`：Arena 内存池、动态字符串、Crypto/Base64URL、日志、配置解析
- `src/state/`：统一 SQLite 状态库（OAuth、Session、Job、Operation、Audit）与旧库导入
- `src/net/`：`kqueue` 反应器、`llhttp` HTTP/1.1 解析、Streamable HTTP + SSE 15s 保活
- `src/auth/`：OAuth 2.1 全流程
- `src/mcp/`：Dual-Era Kernel、Exposure、词法检索与轻量子集 JSON Schema 校验
- `src/exec/`：统一工具注册表、路径沙箱、14 个精简内置工具与 Operation 幂等回执
- `src/provider/`：`mcpHttp`（周期热发现）、`mcpStdio`、`fileTransform`；stdio provider 由后台线程检测子进程退出并自动清除缓存、重新注册工具；调用失败也会立即触发同样的恢复，无需重启 mcpd

## 5. 分阶段里程碑

1. **Phase 1**：底座（Arena/Crypto/Config/SQLite）+ `kqueue` HTTP/SSE + OAuth 2.1 + 旧 OAuth 导入 + ASan/UBSan 测试
2. **Phase 2**：Dual-Era MCP Kernel + Exposure（`compact`/`gemini-compact`/`native`）+ `search_tools` + `mcpHttp` Provider
3. **Phase 3**：14 个精简内置工具 + `mcpStdio` / `fileTransform` Provider + Operation 回执
4. **Phase 4**：Tailscale + VPS Nginx 切流与全链路回归验收

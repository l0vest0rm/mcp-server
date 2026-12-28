# mcp-server 架构设计（纯 C23 单机版）

## 目标与平台

`mcpd` 是一个单进程 MCP 统一服务，提供两个隔离的 HTTP 平面：

- **本机平面**：默认 `127.0.0.1:8791`，静态 Bearer token 认证，供本机 MCP 客户端和自动化工具调用文件读写、搜索、进程及本机 Provider。
- **外部平面**：默认 `127.0.0.1:8790`，OAuth 2.1 认证。通过 HTTPS 反向代理或 Tailscale 暴露后，ChatGPT、Gemini、Codex 等客户端可使用同一 `/mcp` 服务。

当前实际验证环境是 Apple Silicon macOS 27.0.1（Apple clang 21 + Command Line Tools）。Windows 尚未真实验证；代码依赖 `kqueue`、CommonCrypto 等 macOS API。

## 协议支持

- OAuth 2.1：Protected Resource、Authorization Server Metadata、Dynamic Client Registration、PKCE `S256`、授权码和刷新令牌。
- MCP Streamable HTTP 与 SSE：支持 `2024-11-05` 至 `2025-11-25` 的 Gemini 会话模式，以及 ChatGPT/Codex 的现代无状态模式。
- 根据客户端自动选择 `compact`、`gemini-compact` 或 `native` 工具暴露；支持 `search_tools`、`call_tool` 和 `mcpHttp`/`mcpStdio` Provider。

## 模块

- `src/core/`：配置、Arena、字符串、日志、密码学
- `src/state/`：SQLite OAuth、Session、Job、Operation、Audit 状态
- `src/net/`：`kqueue` HTTP/1.1、Streamable HTTP、SSE
- `src/auth/`：OAuth 2.1
- `src/mcp/`：协议和工具暴露
- `src/exec/`：工具注册、路径沙箱、内置文件/进程工具
- `src/provider/`：HTTP、stdio 和 fileTransform Provider
- `src/templates/`：本机 Markdown Prompt 模板管理接口
- `extension/`：配套 Chrome Prompt Helper 扩展（确认增强、模板管理与定时自动发送）

## 编译

需要 macOS Command Line Tools 和 Homebrew 依赖（`brew install llhttp yyjson pcre2`，`sqlite3` 与 `curl` 通常随系统 SDK 提供）。执行 `./scripts/install.sh` 可自动编译并创建可运行配置；也可分别执行 `make test` 和 `make release`。

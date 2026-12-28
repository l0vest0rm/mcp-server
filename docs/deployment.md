# 部署指南

> 返回项目主页：[README.md](../README.md) · 架构说明：[architecture.md](./architecture.md) · Chrome 扩展：[extension/README.md](../extension/README.md)

## 1. 前置依赖（Apple Silicon macOS）

需要安装 Xcode Command Line Tools 及 Homebrew 编译依赖：

```bash
brew install llhttp yyjson pcre2
```

> 说明：`sqlite3` 与 `curl` 通常随 macOS SDK 提供；代码依赖 `kqueue`、CommonCrypto 等 macOS API，Windows / Linux 暂不支持。

## 2. 一键编译安装

在仓库根目录运行：

```bash
./scripts/install.sh
```

脚本会执行 `make release`，创建 `~/.local/share/mcp-server/{bin,config,state,logs}`，自动生成随机密钥写入 `config/secrets.json`（`oauthOwnerCode`、`oauthSigningSecret`、`localBearerToken`，权限 `0600`），写入默认包含 `$HOME` 工作目录的 `config/config.json`（权限 `0600`），并启动后台服务 `mcpd`。**已有 `config.json` 和 `secrets.json` 不会被覆盖**，升级或重装不会丢失配置与状态。

常用管理命令：

```bash
~/.local/share/mcp-server/mcp-server status        # 查看进程与 Tailscale Funnel 状态
~/.local/share/mcp-server/mcp-server owner-code -c # 复制 OAuth Owner Code
~/.local/share/mcp-server/mcp-server logs          # 查看 ~/.local/share/mcp-server/logs/mcpd.log
~/.local/share/mcp-server/mcp-server restart       # 修改配置后重启
```

关键目录与文件：

- 二进制文件：`~/.local/share/mcp-server/bin/mcpd`
- 主配置文件：`~/.local/share/mcp-server/config/config.json`
- 密钥文件：`~/.local/share/mcp-server/config/secrets.json`（启动时深度合并覆盖 `config.json`）
- 状态数据库：`~/.local/share/mcp-server/state/mcp.sqlite3`
- 运行日志：`~/.local/share/mcp-server/logs/mcpd.log`

## 3. 外部客户端接入（ChatGPT / Gemini / Codex）

外部平面默认仅监听 `127.0.0.1:8790`，通过 HTTPS 暴露后供云端客户端经 OAuth 2.1 + PKCE 接入。

### 方式 A：Tailscale Funnel（推荐，免买服务器）

```bash
tailscale funnel --bg 8790
```

记录 Tailscale 分配的地址（形如 `https://your-mac.tailXXXX.ts.net`）。

### 方式 B：Nginx 反向代理

确保关闭 SSE 缓冲（`proxy_buffering off`）并调大读超时，否则长连接 SSE 或耗时工具调用会被中途掐断：

```nginx
location / {
    proxy_pass http://127.0.0.1:8790;
    proxy_http_version 1.1;
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
    proxy_set_header X-Forwarded-Proto $scheme;
    proxy_buffering off;
    proxy_cache off;
    proxy_read_timeout 3600s;
    chunked_transfer_encoding on;
}
```

### 更新 `publicOrigin` 并重启

将命令末尾的域名替换为你的实际 HTTPS 域名（脚本会自动去掉末尾多余的 `/` 并保留 `0600` 权限与 UTF-8 格式）：

```bash
python3 -c 'import json, pathlib, sys; p = pathlib.Path("~/.local/share/mcp-server/config/config.json").expanduser(); d = json.loads(p.read_text("utf-8")); d["publicOrigin"] = sys.argv[1].rstrip("/"); p.write_text(json.dumps(d, indent=2, ensure_ascii=False) + "\n", "utf-8")' 'https://your-mac.tailXXXX.ts.net'
~/.local/share/mcp-server/mcp-server restart
```

### 在客户端完成 OAuth 2.1 授权

先复制 Owner Code：

```bash
~/.local/share/mcp-server/mcp-server owner-code -c
```

- **ChatGPT（网页版 & 手机 App）**：在网页端打开 **Settings → Apps & Connectors**（或启用 Developer Mode 后的 MCP / Connector 设置），新增远程 MCP，填入 `https://<你的域名>/mcp`，认证方式选 OAuth。客户端会自动读取 `/.well-known/oauth-protected-resource/mcp`、执行动态客户端注册并跳转到授权页，粘贴 Owner Code 确认即可。网页端绑定后，手机 App 会同步使用。
- **Gemini（网页版 / 手机 App / Gemini CLI）**：在客户端 MCP / Connector 设置中填入 `https://<你的域名>/mcp` 并完成 OAuth 2.1 跳转授权（粘贴 Owner Code）。`mcpd` 会自动识别 Gemini 客户端并切换到 `gemini-compact` 模式。

## 4. 本机 MCP 与扩展接入（Claude Code / Codex / Cursor / Chrome 扩展）

- **本机端点**：`http://127.0.0.1:8791/mcp`（由 `config.json` 中 `localListener` 控制，仅允许绑定 `127.0.0.1`，默认 `authMode: "static_token"`）。
- **认证方式**：从 `~/.local/share/mcp-server/config/secrets.json` 读取 `localBearerToken`，在客户端请求头中配置 `Authorization: Bearer <localBearerToken>`。
- **Chrome 扩展（MCP Prompt Helper）**：支持 ChatGPT、Gemini 和豆包（Doubao）网页端，通过本机 `127.0.0.1:8791/api/templates` 管理本地 Markdown 模板与定时发送任务。加载与配置方法见 [extension/README.md](../extension/README.md)。

### 收窄目录权限、白名单命令与聚合上游 MCP

直接编辑 `~/.local/share/mcp-server/config/config.json` 后执行 `~/.local/share/mcp-server/mcp-server restart`：

- `workspaceRoots` / `projects`：控制允许读写与搜索的目录边界（文件操作统一经 `realpath` 校验）。
- `executableAliases`：配置 `run_process` 允许调用的别名到绝对路径映射（`install.sh` 默认写入 `python3`、`bash`、`git`）。
- `capabilityProviders`：可挂载 `mcpHttp`（防 SSRF 仅允许 `127.0.0.1`）、`mcpStdio`（支持 `refreshPolicy: "lazy"` 与 `idleTimeoutSeconds` 空闲自动回收）及 `fileTransform` Provider；外部 Provider 默认 `visibility: "local"`（失效关闭），如需对云端可见需显式改为 `public` 或 `all`。

## 5. 常见排障与延伸工具

- **OAuth 授权失败或 `resource` 不匹配**：确认 `config.json` 的 `publicOrigin` 与客户端实际访问的 `https://<域名>` 完全一致且末尾不带 `/`，改完后记得重启 `mcpd`。
- **SSE 连接断开 / 长工具调用 504**：确认反代已关闭 `proxy_buffering`，并调大 `proxy_read_timeout`。
- **外部客户端遇到地区限制、OAuth 报错或 API 中转异常**：
  - 用 [Ping4U 零后端 IP 纯净度检测](https://ping4u.cc/ip?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy) 5 秒排查出口与分流一致性；
  - 遇到 `403` / `429` / OAuth 异常等报错原串，到 [Ping4U AI 报错码速查大全](https://ping4u.cc/errors?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy) 粘贴日志检索排查步骤；
  - 若希望在手机上直接查看和接管 Mac 本机的 Claude Code / Codex / OpenCode 会话与终端，可搭配同团队的 [Ping4U 客户端](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy)。

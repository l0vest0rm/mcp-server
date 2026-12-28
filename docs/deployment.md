# 部署指南

## 1. 前置依赖（macOS）

需要安装 Xcode Command Line Tools 及 Homebrew 编译依赖：

```bash
brew install llhttp yyjson pcre2
```

> 说明：`sqlite3` 与 `curl` 通常随 macOS SDK 提供；代码依赖 `kqueue`、CommonCrypto 等 macOS API，Windows / Linux 尚未真实验证，不建议直接用于生产。

## 2. 一键安装（推荐）

在仓库根目录运行：

```bash
./scripts/install.sh
```

脚本会执行 `make release`，创建 `~/.local/share/mcp-server/{bin,config,state,logs}`，自动生成随机的 OAuth 签名密钥、Owner Code 和本机 Bearer Token，写入默认工作目录配置并启动 `mcpd`。**已有 `config.json` 和 `secrets.json` 不会被覆盖**，因此重装或升级不会丢失状态。

```bash
~/.local/share/mcp-server/mcp-server status
~/.local/share/mcp-server/mcp-server logs
~/.local/share/mcp-server/mcp-server restart
```

## 3. 本机 MCP 接入

本机端点为 `http://127.0.0.1:8791/mcp`。从 `~/.local/share/mcp-server/config/secrets.json` 读取 `localBearerToken`，在客户端配置 `Authorization: Bearer <token>` 即可调用。

默认配置已包含 `$HOME` 工作目录，文件读写与搜索开箱可用；如需收窄目录权限、增加多项目（`projects`）或开放 `run_process` 命令白名单（`executableAliases`），直接编辑 `~/.local/share/mcp-server/config/config.json` 后重启服务即可。

## 4. 外部客户端接入（ChatGPT / Gemini / Codex）

外部端点默认监听 `127.0.0.1:8790`，需通过 HTTPS 反向代理或 Tailscale Funnel 暴露，并将 `config.json` 中的 `publicOrigin` 修改为你的实际 HTTPS 域名（例如 `https://mcp.example.com`），然后重启 `mcpd`。

### 方式 A：Tailscale Funnel（最简单，免买服务器）

```bash
tailscale funnel --bg 8790
```

将 Tailscale 分配的 `https://<你的机器名>.ts.net` 填入 `config.json` 的 `publicOrigin` 并重启。

### 方式 B：Nginx 反向代理示例

确保关闭 SSE 缓冲（`proxy_buffering off`）并设置较长的读超时，否则长连接 SSE 或耗时工具调用会被中途掐断：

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

### 完成 OAuth 2.1 授权

在 ChatGPT / Gemini / Codex 客户端填写 `https://<你的域名>/mcp`，客户端会自动读取 `/.well-known/oauth-protected-resource/mcp` 完成动态客户端注册并跳转到授权页；获取 Owner Code：

```bash
~/.local/share/mcp-server/mcp-server owner-code --copy
```

## 5. 常见排障与延伸工具

- **OAuth 授权失败或 `resource` 不匹配**：检查 `config.json` 的 `publicOrigin` 是否与外部访问的 `https://<域名>` 完全一致（末尾不要带 `/`）。
- **SSE 连接断开 / 长工具调用 504**：确认反代已关闭 `proxy_buffering`，并调大 `proxy_read_timeout`。
- **外部客户端遇到地区限制、OAuth 报错或 API 中转异常**：
  - 可用 [Ping4U 零后端 IP 纯净度检测](https://ping4u.cc/ip?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy) 5 秒排查出口与分流一致性；
  - 遇到 `403` / `429` / OAuth 异常等报错原串，可到 [Ping4U AI 报错码速查大全](https://ping4u.cc/errors?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy) 粘贴日志检索排查步骤；
  - 若希望在手机上直接查看和接管 Mac 本机的 Claude Code / Codex / OpenCode 会话与终端，可搭配同团队的 [Ping4U 客户端](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=docs-deploy)。

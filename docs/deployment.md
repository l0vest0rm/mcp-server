# 部署指南

## 一键安装（推荐）

在仓库根目录运行：

```bash
./scripts/install.sh
```

脚本执行 `make release`，创建 `~/.local/share/mcp-server/{bin,config,state,logs}`，生成随机的 OAuth 签名密钥、Owner code 和本机 Bearer token，写入默认工作目录配置，然后启动 `mcpd`。已有配置和密钥不会被覆盖，因此无需编辑示例配置文件，也不会丢失已有状态。

```bash
~/.local/share/mcp-server/mcp-server status
~/.local/share/mcp-server/mcp-server logs
```

## 本机 MCP

本机端点是 `http://127.0.0.1:8791/mcp`。从 `secrets.json` 读取 `localBearerToken`，在客户端配置 Bearer token 即可调用。默认配置包含 `$HOME` 工作目录，文件读写和搜索工具开箱可用；需要额外目录或命令时再编辑 `config.json`。

## ChatGPT、Gemini、Codex 等外部客户端

外部端点是 `http://127.0.0.1:8790/mcp`，必须放在 HTTPS 反向代理或 Tailscale 后面，例如将公网域名的 `/mcp` 反代到 macOS 的 `8790`，并保持 SSE 的 `proxy_buffering off` 和足够长的读超时。把 `https://<域名>/mcp` 填入客户端后，客户端会通过 OAuth 发现文档注册并授权；Owner code 可用：

```bash
~/.local/share/mcp-server/mcp-server owner-code
```

外部调用和本机调用共享同一工具注册表，但认证、监听地址和可见性相互隔离。Windows 尚未真实验证，不应作为生产部署平台。

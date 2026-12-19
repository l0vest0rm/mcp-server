# mcp-server (`mcpd`)

纯 C17 单机版 macOS MCP Server，通过 **Tailscale + VPS 极简 Nginx 反代** 为 ChatGPT 网页版、Codex 和 Gemini 网页版提供统一 MCP 服务。

- 架构设计：[docs/architecture.md](docs/architecture.md)
- Tailscale + VPS Nginx 部署与切流指南：[docs/deployment.md](docs/deployment.md)

## 快速构建与测试

```bash
make test      # Debug + ASan/UBSan 全量单元与 E2E 测试
make release   # 构建 Release 二进制 bin/mcpd
```

## 运行

```bash
# 导入原 mcp-runtime VPS 的 OAuth 客户端（免重登）
./bin/mcpd import-oauth \
  --config ~/.local/share/mcp-server/config/config.json \
  --secrets ~/.local/share/mcp-server/config/secrets.json \
  --from /path/to/old-server.sqlite3

# 启动服务
./bin/mcpd serve \
  --config ~/.local/share/mcp-server/config/config.json \
  --secrets ~/.local/share/mcp-server/config/secrets.json
```

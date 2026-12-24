# mcp-server (`mcpd`)

纯 C23 单机 MCP 统一服务：同一个进程同时提供本机 MCP（默认 `127.0.0.1:8791`）和供 ChatGPT、Gemini、Codex 等外部客户端使用的 MCP HTTP 端点（默认 `127.0.0.1:8790`）。本机端点可提供文件读写、搜索、进程和已配置 Provider；外部端点使用 OAuth 2.1。

## 平台支持

- 当前实际构建和端到端验证环境：Apple Silicon macOS **27.0.1**（Apple clang 21，Xcode Command Line Tools）。
- Windows 尚未进行真实环境验证，不承诺可用；项目使用 `kqueue`、CommonCrypto 等 macOS API。

## 一键编译安装（无需修改配置）

在仓库根目录执行：

```bash
./scripts/install.sh
```

脚本会运行 `make release`，安装到 `~/.local/share/mcp-server/`，自动生成随机密钥、SQLite 状态库配置和本机工作目录，并启动服务。它不会覆盖已有的 `config.json` 或 `secrets.json`。之后可用 `~/.local/share/mcp-server/mcp-server status` 查看状态，`start|stop|restart|logs` 管理服务。

## 手动构建

```bash
make test      # Debug + ASan/UBSan 单元与 E2E 测试
make release   # 生成 bin/mcpd
```

## 客户端连接

- 本机 MCP：`http://127.0.0.1:8791/mcp`，使用安装时生成的 `localBearerToken`。
- 外部 ChatGPT/Gemini/Codex：将 `8790` 通过 HTTPS 反向代理或 Tailscale 暴露，客户端地址为 `https://<你的域名>/mcp`，按 OAuth 发现文档完成授权。

更多协议说明见 [docs/architecture.md](docs/architecture.md)，部署示例见 [docs/deployment.md](docs/deployment.md)。

## Chrome Prompt Helper

Chrome 加载已解压的 [extension/](extension/README.md)，在扩展设置里指定一个模板根目录。默认使用 `stateDb` 同级的 `templates/`，每个分类是一个子目录，模板是其中的 Markdown 文件。

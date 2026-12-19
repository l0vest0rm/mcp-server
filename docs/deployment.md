# 部署与切流指南（Tailscale + VPS 极简反代 + macOS `mcpd`）

## 1. 构建与本地目录准备

```bash
cd /Volumes/pssd/repo/mcp-server
make test      # ASan + UBSan 全量单元与 E2E 测试
make release   # 生成 bin/mcpd
```

创建常驻运行目录：

```bash
mkdir -p ~/.local/share/mcp-server/{bin,config,state,logs}
chmod 700 ~/.local/share/mcp-server/config
cp bin/mcpd ~/.local/share/mcp-server/bin/mcpd
```

## 2. 迁移配置与旧 OAuth 状态（免 ChatGPT / Gemini 重新登录）

1. 将 `config/config.example.json` 复制到 `~/.local/share/mcp-server/config/config.json`：
   - `listenHost` 设为本机 Tailscale IP（如 `100.x.y.z`，或 `0.0.0.0` 配合防火墙）
   - `listenPort` 设为 `8790`
   - `publicOrigin` 保持 `https://rs.m2ai.cc`
   - 将原 `mcp-runtime` 的 `projects`、`workspaceRoots`、`executableAliases`、`capabilityProviders` 拷贝进去
2. 将原 VPS 的 `oauthOwnerCode` 和 `oauthSigningSecret` 填入 `~/.local/share/mcp-server/config/secrets.json` 并设权限 `chmod 600`。
3. 从原 VPS 备份 `server.sqlite3` 并导入已有 OAuth 客户端：

```bash
~/.local/share/mcp-server/bin/mcpd import-oauth \
  --config ~/.local/share/mcp-server/config/config.json \
  --secrets ~/.local/share/mcp-server/config/secrets.json \
  --from /path/to/old-server.sqlite3
```

## 3. 启动本机 `mcpd`

```bash
~/.local/share/mcp-server/bin/mcpd serve \
  --config ~/.local/share/mcp-server/config/config.json \
  --secrets ~/.local/share/mcp-server/config/secrets.json
```

验证本机健康：

```bash
curl -s http://<mac-tailscale-ip>:8790/healthz
```

## 4. Tailscale + VPS Nginx 极简反代

1. 在 macOS 和 VPS (`jp1`) 均登录 Tailscale，并在 Tailscale 后台对两台机器开启 **Disable key expiry**。
2. 编辑 VPS 上的 `/etc/nginx/sites-enabled/rs.m2ai.cc.conf`：
   - 删除 `location = /tunnel`
   - 将 `proxy_pass http://127.0.0.1:8790;` 改为 `proxy_pass http://<mac-tailscale-ip>:8790;`
   - 保留 `proxy_buffering off;`、`proxy_read_timeout 1800s;` 及原有 TLS 证书配置
3. 重载 Nginx 并停用原 VPS 上的 `mcp-runtime-server.service`：

```bash
sudo nginx -t && sudo systemctl reload nginx
sudo systemctl disable --now mcp-runtime-server.service
```

4. 验收：
   - `curl -s https://rs.m2ai.cc/healthz` 返回 `"mode":"single-machine"`
   - ChatGPT 网页版（Modern `2026-07-28`）与 Gemini 网页版（Legacy `2025-11-25` + `gemini-compact`）直接复用既有 OAuth 连接即可正常调用。

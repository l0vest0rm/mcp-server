# mcp-server (`mcpd`)

> [中文](./README.md) | **English**

**Actually use the ChatGPT & Gemini web/mobile quota you already pay for—let them safely work directly on your Mac.**

[![Platform](https://img.shields.io/badge/platform-macOS%20(Apple%20Silicon)-black)]()
[![Language](https://img.shields.io/badge/language-C23-blue)]()
[![License](https://img.shields.io/badge/license-MIT-green)](./LICENSE)

---

## Sound Familiar?

You're paying \$20–\$250/month for **Gemini Pro / Ultra** or **ChatGPT Plus / Pro**, yet whenever you actually need to code, organize notes, or run tasks, you're burning paid API credits or hitting Claude Code / Codex 5-hour limits.

Meanwhile, your web and mobile ChatGPT/Gemini quota sits underused—because it's trapped in a cloud chatbox that can't read your Mac's files, inspect Git, or run local tools without endless copy-pasting.

## What You Can Do Right After Installing

1. **Turn ChatGPT & Gemini (web and phone apps) into real local workers**  
   Connect them securely to your Mac so they can browse your repos and Obsidian notes, search across files, inspect Git diffs, make safe edits, and run allowlisted scripts—putting your existing web subscription quota to real work.
2. **Mount dozens of tools without bloating context or breaking Gemini**  
   Connecting 50+ MCP tools normally dumps tens of kilobytes of schemas into every chat, making models slower and dumber (and often breaking Gemini). `mcpd` exposes only 2 lightweight entry points by default and loads tool schemas on demand—saving tokens and working smoothly with Gemini out of the box.
3. **Let web AI run scheduled tasks automatically**  
   Includes a ready-to-use [Chrome extension](./extension/README.md): save reusable local Markdown prompt templates, or schedule recurring runs by weekday and time (auto-filling `{{date}}` / `{{time}}`) so your web AI automatically handles daily briefs or checks while you're away.
4. **Safe enough for your daily-driver Mac**  
   You choose exactly which folders it can touch; edits verify file hashes so stale writes never clobber your work; commands only run executables you explicitly allowlist. All inside one tiny native C23 process—no pile of background Node.js or Python runtimes.

---

## Up and Running in 30 Seconds

Supports **Apple Silicon macOS** (requires Xcode Command Line Tools and Homebrew).

```bash
brew install llhttp yyjson pcre2
./scripts/install.sh
```

This compiles `bin/mcpd`, installs it to `~/.local/share/mcp-server/`, generates random secrets and a default `$HOME` workspace (without overwriting existing config), and starts the background daemon.

```bash
~/.local/share/mcp-server/mcp-server status        # Check daemon & Tailscale Funnel status
~/.local/share/mcp-server/mcp-server owner-code -c # Copy authorization code for ChatGPT / Gemini
~/.local/share/mcp-server/mcp-server logs          # Tail logs
~/.local/share/mcp-server/mcp-server restart       # Restart after editing config
```

### Connect Your Clients

- **ChatGPT / Gemini (web & mobile)**: Expose `127.0.0.1:8790` over HTTPS with `tailscale funnel --bg 8790` or Nginx/Caddy, put your `https://<domain>` into `publicOrigin` in `~/.local/share/mcp-server/config/config.json`, restart, and add `https://<domain>/mcp` in your client.
- **Local agents (Claude Code, Codex, Cursor)**: Point to `http://127.0.0.1:8791/mcp` using `localBearerToken` from `~/.local/share/mcp-server/config/secrets.json`.

See [docs/deployment.md](./docs/deployment.md) for reverse proxy templates and troubleshooting, and [extension/README.md](./extension/README.md) for the Chrome Prompt Helper.

---

## Under the Hood (For Developers)

~8,000 lines of pure **C23** built directly on macOS `kqueue`, `llhttp`, `yyjson`, `pcre2`, SQLite (WAL), and CommonCrypto (Windows/Linux are not currently supported):

```mermaid
flowchart LR
    Ext["ChatGPT / Gemini / Codex<br/>(HTTPS Reverse Proxy / Tailscale Funnel)"] -->|"OAuth 2.1 + PKCE<br/>127.0.0.1:8790"| Pub["Public Plane"]
    Loc["Local Agents / CLI / Chrome Extension"] -->|"Static Bearer Token<br/>127.0.0.1:8791"| Local["Local Plane"]

    Pub --> Kernel["MCP Kernel<br/>Streamable HTTP & SSE<br/>compact / gemini-compact / native"]
    Local --> Kernel
    Local --> Tpl["Local Templates API<br/>/api/templates"]

    Kernel --> Reg["Tool Registry<br/>Atomic-Refcounted Snapshots + Plane Visibility"]
    Reg --> Builtin["14 Built-in Tools<br/>realpath sandbox / SHA-256 CAS / posix_spawn"]
    Reg --> HttpP["mcpHttp Providers<br/>(127.0.0.1-only anti-SSRF)"]
    Reg --> StdioP["mcpStdio Providers<br/>(lazy startup & idle auto-reap)"]
    Kernel --> DB[("SQLite WAL<br/>OAuth / Sessions / Jobs / Audit")]
```

- **Dual-plane isolation & OAuth 2.1**: Public plane (`:8790`) implements OAuth 2.1 discovery, `/oauth/register` DCR, PKCE `S256`, Owner Code approval, and optional per-tool `scoped_access` tokens; local plane (`:8791`) enforces static Bearer auth and rejects browser `Origin` headers. Per-tool visibility (`public`, `local`, `all`).
- **Compact discovery (`compact` / `gemini-compact`)**: Exposes only `search_tools` + `call_tool` with an L0 toolkit index at `initialize`, returning `tool_ref` (`tr_v1_<sha256>`) and schemas on demand; auto-switches Gemini clients to JSON-stringified arguments. Supports `?exposure=native` when full expansion is preferred.
- **Sandboxing & protocol coverage**: `realpath` containment, `expected_sha256` CAS file edits, shell-free `posix_spawn` execution, dual-era MCP (`2024-11-05`–`2025-11-25` stateful SSE + `2026-07-28` stateless `server/discover`), plus localhost-only `mcpHttp` and `lazy`/idle-reaped `mcpStdio` provider aggregation.

Run Debug + ASan/UBSan tests with `make test`.

---

## Related Tools

`mcpd` was extracted from our Mac remote AI workflow. If you also want to monitor and control your Mac's local Coding Agents (Claude Code, Codex, OpenCode) and real terminal sessions from your phone over encrypted peer connections, check out **[Ping4U](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=readme-en)**.

- [ai-split-tunnel-and-antiban-kit](https://github.com/l0vest0rm/ai-split-tunnel-and-antiban-kit) — Split-tunnel rules & AI error code reference
- [ai-api-relay-benchmark](https://github.com/l0vest0rm/ai-api-relay-benchmark) — Local API relay verification & Prompt Caching benchmark

---

## License

[MIT](./LICENSE)

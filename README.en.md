# mcp-server (`mcpd`)

> [中文](./README.md) | **English**
>
> Part of **[Ping4U AI Labs](https://ping4u.cc/lab?utm_source=github&utm_medium=mcp-server&utm_campaign=readme-top)**: use **`mcpd`** to let cloud **Gemini / ChatGPT** (web & mobile) safely work on your Mac; if you also want to monitor and drive local **Claude Code / Codex / OpenCode** sessions and real terminals from your phone over encrypted peer connections, see **[Ping4U](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=readme-top)**.

**Let your paid Gemini web & mobile apps (plus ChatGPT & Codex) safely work directly on your Mac—finally putting your Gemini web subscription quota to real work.**

[![Platform](https://img.shields.io/badge/platform-macOS%20(Apple%20Silicon)-black)]()
[![Language](https://img.shields.io/badge/language-C23-blue)]()
[![License](https://img.shields.io/badge/license-MIT-green)](./LICENSE)

![mcpd workflow overview](./docs/assets/hero-workflow.svg)

---

## What You Can Do Right After Installing

1. **Put your Gemini web & mobile subscription quota to real local work (with ChatGPT & Codex supported too)**  
   While ChatGPT's web quota is now shared with Codex, **Gemini Pro / Ultra** web and mobile quotas are still trapped inside a browser chatbox that cannot see local files—pushing real work onto paid API credits or Claude Code / Codex limits. With `mcpd`, Gemini (as well as ChatGPT) web and phone apps connect straight to your Mac to browse repos, search Obsidian / Markdown notes, check Git diffs, edit files safely, and run allowlisted scripts without copy-pasting.
2. **Mount dozens of tools without bloating context or breaking Gemini**  
   Connecting 40–50 MCP tools normally dumps thousands of tokens of tool definitions into every turn, slowing models down and often breaking Gemini on nested schemas. `mcpd` exposes only 2 lightweight entry points by default and loads tool schemas on demand—cutting a 50-tool listing by **~89%–96%** and keeping Gemini reliable out of the box.
3. **Built-in Chrome extension: local prompt templates + scheduled web runs**  
   Includes a ready-to-use [Chrome extension](./extension/README.md) (currently supporting **ChatGPT, Gemini, and Doubao**): save categorized local Markdown templates for one-click insertion, or schedule recurring runs by weekday and local time that open a fresh chat and auto-fill date/time variables (e.g., daily briefs or routine checks). Chrome and `mcpd` simply need to stay running with the site logged in.
4. **Safe enough for your daily-driver Mac, without a pile of Node / Python processes**  
   You choose exactly which folders it can access and which commands it can run, and file edits verify nothing changed underneath so stale writes never clobber your work. Everything runs inside one lean native background process instead of multiple persistent Node.js or Python runtimes.

---

## Connect Gemini & ChatGPT in 3 Steps (Plus Local Clients)

Supports **Apple Silicon macOS** (requires Xcode Command Line Tools and Homebrew).

### Step 1: Install dependencies & start the daemon

```bash
brew install llhttp yyjson pcre2
./scripts/install.sh
```

This compiles `bin/mcpd`, installs it to `~/.local/share/mcp-server/`, generates random secrets in `config/secrets.json` plus a default `$HOME` workspace config, and starts the background service. Re-running never overwrites existing `config.json` or `secrets.json`.

### Step 2: Expose HTTPS & set `publicOrigin`

Expose `127.0.0.1:8790` over HTTPS with Tailscale Funnel (or see [docs/deployment.md](./docs/deployment.md) for an Nginx reverse-proxy template):

```bash
tailscale funnel --bg 8790
```

Replace the domain at the end of the command below with your HTTPS origin (for example `https://your-mac.tailXXXX.ts.net`), update `publicOrigin` in `config.json`, and restart:

```bash
python3 -c 'import json, pathlib, sys; p = pathlib.Path("~/.local/share/mcp-server/config/config.json").expanduser(); d = json.loads(p.read_text("utf-8")); d["publicOrigin"] = sys.argv[1].rstrip("/"); p.write_text(json.dumps(d, indent=2, ensure_ascii=False) + "\n", "utf-8")' 'https://your-mac.tailXXXX.ts.net'
~/.local/share/mcp-server/mcp-server restart
```

### Step 3: Connect your clients

Copy your generated Owner Code first:

```bash
~/.local/share/mcp-server/mcp-server owner-code -c
```

- **Gemini (web, mobile & Gemini CLI)**: Add `https://<your-domain>/mcp` in Gemini's MCP / Connector settings and complete the redirect approval with your Owner Code. `mcpd` automatically detects Gemini clients and switches to its compatible mode.
- **ChatGPT (web & mobile)**: In ChatGPT web, open **Settings → Apps & Connectors** (or MCP / Connector settings with Developer Mode enabled), add a remote MCP server pointing to `https://<your-domain>/mcp` with OAuth, and paste the Owner Code on the `mcpd` approval page. Once linked on the web, the connector syncs to the ChatGPT mobile app.
- **Local agents (Claude Code, Codex, Cursor)**: No HTTPS proxy required. Point directly to `http://127.0.0.1:8791/mcp` with `Authorization: Bearer <localBearerToken>` (from `~/.local/share/mcp-server/config/secrets.json`).

Day-to-day CLI commands:

```bash
~/.local/share/mcp-server/mcp-server status        # Check daemon & Tailscale Funnel status
~/.local/share/mcp-server/mcp-server owner-code -c # Copy OAuth Owner Code
~/.local/share/mcp-server/mcp-server logs          # Tail logs
~/.local/share/mcp-server/mcp-server restart       # Restart after config edits
```

See [docs/deployment.md](./docs/deployment.md) for reverse-proxy templates, workspace scoping, and troubleshooting, and [extension/README.md](./extension/README.md) for the Chrome Prompt Helper.

---

## Measured Comparison: Why 50 Tools Still Take Only 2 Entry Points

Traditional setups dump every tool's full parameter schema into context on every turn; `mcpd` exposes only `search_tools` and `call_tool` by default (auto-switching Gemini clients to `gemini-compact`) and fetches individual tool definitions on demand.

![mcpd compact mode payload comparison](./docs/assets/compact-comparison.svg)

Measured serialized JSON sizes for `tools/list` (`yyjson` compact output; token estimates at `~4 bytes/token`):

| Dimension | Traditional Native Exposure | `mcpd` Compact Mode | Delta |
| :--- | :--- | :--- | :--- |
| **14 built-in tools (exact measured)** | `4,452 B` (`~1,113 tokens`) | `1,518 B` (`~380 tokens`)<br/>`gemini-compact`: `1,603 B` (`~401 tokens`) | **-65.9%** (~2.9× smaller) |
| **40 tools** (14 built-ins + upstream) | `~12.7 KB` (`~3,175 tokens`, built-in density `316 B`/tool)<br/>`~24–32 KB` (`~6,000–8,000 tokens`, typical upstream `600–800 B`/tool) | Fixed 2 meta-tools (~55–85 B per added toolkit in L0 index) | **-87% to -95%** |
| **50 tools** (14 built-ins + 3 upstream toolkits) | `~15.9 KB` (`~3,968 tokens`, built-in density)<br/>`~30–40 KB` (`~7,500–10,000 tokens`, typical upstream) | `~1,690 B` (`~422 tokens`) | **-89% to -96%** |
| **Runtime footprint** | Multiple persistent Node.js / Python processes | Single native C23 binary (`7,709` LOC, zero script runtime); upstream `mcpStdio` supports `lazy` startup & idle auto-reap | On-demand |

---

## Technical Details (For Developers)

**7,709 lines** of pure **C23** across 37 `.c`/`.h` files (`-Wall -Wextra -Werror -Wpedantic`, zero warnings), built directly on macOS `kqueue`, `llhttp`, `yyjson`, `pcre2`, SQLite (WAL), and CommonCrypto (Windows and Linux are not currently supported):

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

- **Dual-plane isolation & OAuth 2.1**: Public plane (`:8790`) implements OAuth 2.1 Protected Resource / Authorization Server discovery, `/oauth/register` DCR, PKCE `S256`, Owner Code approval, and optional per-tool `scoped_access` tokens. Local plane (`:8791`) binds strictly to `127.0.0.1`, enforces static Bearer auth by default, and restricts template API CORS to `chrome-extension://`. Tools and providers carry independent `public` / `local` / `all` visibility (external providers fail closed to `visibility: "local"`).
- **Compact discovery (`compact` / `gemini-compact`)**: Exposes only `search_tools` + `call_tool` with an L0 toolkit index; `search_tools` defaults to `detail="summary"`, `limit=3` and returns `detail="schema"` + `tool_ref` (`tr_v1_<sha256>`) on demand for `call_tool`. Auto-switches Gemini clients to JSON-stringified arguments, with `?exposure=native` available when full expansion is preferred.
- **Sandboxing, dual-era MCP & extension mechanics**: File ops enforce `realpath` containment against `projects` / `workspaceRoots` to prevent traversal and symlink escapes; edits support `expected_sha256` CAS optimistic locking; `run_process` and `git` use shell-free `posix_spawn` restricted to `executableAliases`. A single `/mcp` endpoint serves both stateful SSE (`2024-11-05`–`2025-11-25`) and modern stateless (`2026-07-28`) clients, aggregating localhost-only `mcpHttp` (anti-SSRF), `lazy`/idle-reaped `mcpStdio` (`idleTimeoutSeconds`), and `fileTransform` providers. The Manifest V3 Chrome extension syncs templates over `127.0.0.1:8791/api/templates*` (with a local rewrite-prefix dialog, zero external LLM API calls, and 20-item draft history) and runs scheduled jobs via `chrome.alarms`, verifying blank chat state, login, and template SHA-256 before sending and skipping if delayed by more than 5 minutes.

<details>
<summary>14 built-in tools & local build/test commands</summary>

| Category | Tools | Purpose |
| :--- | :--- | :--- |
| Projects & Git | `list_projects`, `project_overview`, `git` | List registered repos, inspect workspace overview, run shell-free Git subcommands |
| Files & Search | `list_files`, `read_files`, `search_text` | List directories, read line ranges with SHA-256 digests, PCRE2 regex/literal search |
| Safe Edits | `write_file`, `apply_file_edits`, `apply_file_batch` | Atomic writes, targeted edits, and batch edits guarded by `expected_sha256` CAS |
| Processes & Jobs | `list_executables`, `run_process`, `observe_job`, `cancel_job`, `get_operation` | Allowlisted `posix_spawn` execution, incremental job output, cancellation, and operation inspection |

```bash
make test      # Debug + ASan/UBSan unit & E2E tests
make release   # Optimized bin/mcpd build
```

Module breakdown: [docs/architecture.md](./docs/architecture.md).

</details>

---

## Related Tools

`mcpd` is part of our Mac remote AI toolkit:

- **[Ping4U AI Labs](https://ping4u.cc/lab?utm_source=github&utm_medium=mcp-server&utm_campaign=readme-en)** — Showcase of all Ping4U first-party open-source tools (PingTodo, `mcpd`, split-tunnel & relay kits) and zero-backend web diagnostics.
- **[Ping4U](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=readme-en)** — Native macOS + iOS/Android client to monitor and control local **Claude Code / Codex / OpenCode** sessions and real Mac terminals from your phone over encrypted peer connections.
- **[ai-split-tunnel-and-antiban-kit](https://github.com/l0vest0rm/ai-split-tunnel-and-antiban-kit)** — Split-tunnel rules (Clash / Surge / Sing-box) and terminal IP guard.
- **[ai-api-relay-benchmark](https://github.com/l0vest0rm/ai-api-relay-benchmark)** — Local 4-way API relay verification script (model echo, Prompt Caching hit check, error diagnostics) & 10 client configs.
- Web utilities: [IP Purity Check](https://ping4u.cc/ip?utm_source=github&utm_medium=mcp-server&utm_campaign=readme) · [AI Error Reference (55+ codes)](https://ping4u.cc/errors?utm_source=github&utm_medium=mcp-server&utm_campaign=readme) · [API Relay Benchmark](https://ping4u.cc/api-transit?utm_source=github&utm_medium=mcp-server&utm_campaign=readme)

---

## License

[MIT](./LICENSE)

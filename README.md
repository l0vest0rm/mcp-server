# mcp-server (`mcpd`)

> **中文** | [English](./README.en.md)

**把你花钱买的 ChatGPT / Gemini 网页端和手机 App 额度彻底吃尽——让它们直接安全操作你的 Mac。**

[![Platform](https://img.shields.io/badge/platform-macOS%20(Apple%20Silicon)-black)]()
[![Language](https://img.shields.io/badge/language-C23-blue)]()
[![License](https://img.shields.io/badge/license-MIT-green)](./LICENSE)

---

## 你是不是也有这个痛点？

花着 \$20 到 \$250 一个月订了 **Gemini Pro / Ultra**、**ChatGPT Plus / Pro**，结果真正写代码、理笔记、跑任务时，还是在烧贵的 API 或狂撞 Claude Code / Codex 的 5 小时限额。

网页版和手机 App 里明明躺着大把用不完的额度，却因为**看不到你电脑上的文件、改不了代码、跑不了本地命令**，只能拿来聊聊天，或者累死累活地手动复制粘贴。

## 装完它，你能直接干什么？

1. **把 Gemini / ChatGPT 网页端和手机 App 变成你的本地干活主力，彻底吃尽订阅额度**  
   直接让网页版和手机端的 ChatGPT / Gemini 连上你的 Mac：翻整个代码仓库、搜本地 Obsidian / Markdown 笔记、查 Git 变更、直接改文件、跑你允许的本地脚本。以前必须烧 API 或切终端才能干的活，现在直接白嫖你已经付过钱的网页端额度。
2. **挂再多工具也不会把 AI 搞变傻、不会把上下文撑爆**  
   很多人给 AI 挂了一堆 MCP 后，发现对话还没开始，上下文先被工具说明塞满，模型又慢又笨，Gemini 还动不动报错罢工。装上它之后，不管你电脑上挂了十几个还是上百个工具，喂给模型的永远只有 2 个轻量入口，用到哪个再查哪个——省额度、不降智，Gemini 也能稳稳跑。
3. **自带「网页版 AI 定时打工」扩展，到点自动帮你跑任务**  
   附带一个开箱即用的 [Chrome 扩展](./extension/README.md)：不仅能把常用提示词存成本地 Markdown 模板一键调用，还能**定好星期和时间**——比如每天早上 9 点自动打开网页版 AI 新建对话，自动填好当天的日期和时间变量发出任务（写日报、查资料、跑固定分析），人不在电脑前也能把额度榨干。
4. **放心长期开在自己的主力 Mac 上，不怕 AI 乱删乱改**  
   你划定哪几个文件夹，它就只能碰哪几个文件夹；改文件前会自动核对内容有没有变动，防止把你刚写的覆盖掉；执行命令只放行你明确允许的那几个程序。一个纯 C23 原生小进程常驻后台，不养一堆吃内存的 Node.js / Python 进程。

---

## 30 秒装完跑起来

目前支持 **Apple Silicon macOS**（需要 Xcode Command Line Tools 和 Homebrew）。

### 1. 一键编译安装

```bash
brew install llhttp yyjson pcre2
./scripts/install.sh
```

脚本会自动编译并把服务装到 `~/.local/share/mcp-server/`，首次运行自动生成密钥和默认 `$HOME` 工作目录（重装不会覆盖你的配置），装完直接启动。

日常只用记这 4 条命令：

```bash
~/.local/share/mcp-server/mcp-server status        # 看运行状态
~/.local/share/mcp-server/mcp-server owner-code -c # 复制授权码（连 ChatGPT / Gemini 时粘贴）
~/.local/share/mcp-server/mcp-server logs          # 看日志
~/.local/share/mcp-server/mcp-server restart       # 改完配置重启
```

### 2. 连上你的 ChatGPT / Gemini / 本机工具

- **连 ChatGPT / Gemini（网页版 & 手机 App）**：  
  用 Tailscale Funnel 一条命令暴露 HTTPS（`tailscale funnel --bg 8790`），或者用 Nginx / Caddy 反代到 `127.0.0.1:8790`。把生成的 `https://<你的域名>` 填进 `~/.local/share/mcp-server/config/config.json` 的 `publicOrigin` 并重启。然后在 ChatGPT / Gemini 的 MCP 设置里填入 `https://<你的域名>/mcp`，按提示粘贴上面的授权码即可。
- **连本机 Claude Code / Codex / Cursor**：  
  直接填 `http://127.0.0.1:8791/mcp`，Token 在 `~/.local/share/mcp-server/config/secrets.json` 的 `localBearerToken` 里。

详细反代配置（含 Nginx 模板）、多目录权限与排障见：[部署指南 (`docs/deployment.md`)](./docs/deployment.md) · [Chrome 定时发送扩展 (`extension/README.md`)](./extension/README.md)

---

## 给开发者看的技术实现

如果你关心底层是怎么做到**既省上下文、又敢把主力 Mac 暴露给外部 AI**的，下面是约 8,000 行纯 **C23** 代码的核心设计（基于 macOS `kqueue`、`llhttp`、`yyjson`、`pcre2`、SQLite WAL 和 CommonCrypto，Windows / Linux 暂不支持）：

```mermaid
flowchart LR
    Ext["ChatGPT / Gemini / Codex<br/>(HTTPS 反代 / Tailscale Funnel)"] -->|"OAuth 2.1 + PKCE<br/>127.0.0.1:8790"| Pub["Public Plane"]
    Loc["本机 Agent / CLI / Chrome 扩展"] -->|"Static Bearer Token<br/>127.0.0.1:8791"| Local["Local Plane"]

    Pub --> Kernel["MCP Kernel<br/>Streamable HTTP & SSE<br/>compact / gemini-compact / native"]
    Local --> Kernel
    Local --> Tpl["Local Templates API<br/>/api/templates"]

    Kernel --> Reg["Tool Registry<br/>原子引用计数快照 + 平面可见性"]
    Reg --> Builtin["14 个内置工具<br/>realpath 沙箱 / SHA-256 CAS / posix_spawn"]
    Reg --> HttpP["mcpHttp Providers<br/>(仅限本机 127.0.0.1)"]
    Reg --> StdioP["mcpStdio Providers<br/>(支持 lazy 懒启动与空闲回收)"]
    Kernel --> DB[("SQLite WAL<br/>OAuth / Session / Jobs / Audit")]
```

- **双平面隔离与 OAuth 2.1**：外部平面（`:8790`）完整实现 OAuth 2.1 发现文档、`/oauth/register` 动态客户端注册、PKCE `S256`、Owner Code 确认页及可选的按工具白名单签发（`scoped_access`）；本机平面（`:8791`）使用静态 Bearer Token 且拒绝浏览器 `Origin` 跨域请求。每个工具可独立配置 `public` / `local` / `all` 可见性。
- **`compact` / `gemini-compact` 工具发现**：默认只向模型暴露 `search_tools` 和 `call_tool`，在 `initialize` 注入 L0 工具包索引，按需返回 `tool_ref`（`tr_v1_<sha256>`）与 Schema；自动识别 Gemini 客户端并切换为 JSON 字符串参数绕开嵌套对象 Schema 校验限制。也可通过 `?exposure=native` 切回全量展开。
- **沙箱边界与协议兼容**：文件操作经 `realpath` 校验防穿越与软链逃逸；编辑支持 `expected_sha256` CAS 乐观锁；`run_process` 与 `git` 走白名单 `posix_spawn` 无隐式 Shell。同一 `/mcp` 端点同时兼容 `2024-11-05` ~ `2025-11-25` 有状态 SSE 会话与 `2026-07-28` 现代无状态模式，并支持聚合本机 `mcpHttp`（防 SSRF 仅限 `127.0.0.1`）和懒启动/空闲自动回收的 `mcpStdio` Provider。

<details>
<summary>查看内置的 14 个工具 & 本地测试命令</summary>

| 分类 | 工具名 | 说明 |
| :--- | :--- | :--- |
| 项目与 Git | `list_projects`、`project_overview`、`git` | 查看已注册项目、仓库状态、无 Shell 执行 Git 子命令 |
| 文件与搜索 | `list_files`、`read_files`、`search_text` | 列目录、按行读文件并返回 SHA-256、PCRE2 正则/字面搜索 |
| 安全编辑 | `write_file`、`apply_file_edits`、`apply_file_batch` | 支持 `expected_sha256` CAS 乐观锁的原子写、替换与批量操作 |
| 进程与任务 | `list_executables`、`run_process`、`observe_job`、`cancel_job`、`get_operation` | 白名单可执行文件调用、增量读取异步输出、终止任务 |

```bash
make test      # Debug + ASan/UBSan 单元与 E2E 测试
make release   # 编译优化版 bin/mcpd
```

更多模块与协议细节见 [架构说明 (`docs/architecture.md`)](./docs/architecture.md)。

</details>

---

## 延伸：把 Mac 变成你的随身 AI 主机

- 想让**网页版 / 手机 App 的 ChatGPT、Gemini** 直接操作你的 Mac、把订阅额度吃尽 → 用这个仓库的 **`mcpd`**。
- 想出门在外直接用**手机查看和接管 Mac 上的 Claude Code / Codex / OpenCode 会话和真实终端** → 试试同团队做的 **[Ping4U](https://ping4u.cc/ping4u/?utm_source=github&utm_medium=mcp-server&utm_campaign=readme)**（原生 macOS + iOS/Android 客户端，端到端加密直连本机）。

如果你也在折腾海外 AI 订阅、防封分流或 API 中转站，顺手收藏下面几个免费工具和开源仓库：

| 工具 / 仓库 | 解决什么问题 | 链接 |
| :--- | :--- | :--- |
| **Ping4U IP 纯净度检测** | 5 秒测清 ChatGPT / Claude / IPv6 / WebRTC / DNS 六路出口是否一致 | [ping4u.cc/ip](https://ping4u.cc/ip?utm_source=github&utm_medium=mcp-server&utm_campaign=readme) |
| **Ping4U AI 报错速查** | 55+ 条 OAuth / 403 / 429 / 限流 / 断流报错，粘原文直接看解法 | [ping4u.cc/errors](https://ping4u.cc/errors?utm_source=github&utm_medium=mcp-server&utm_campaign=readme) |
| **Ping4U API 中转实测榜** | 对比多家中转站的真实分组倍率、Prompt Caching 命中率与开票支持 | [ping4u.cc/api-transit](https://ping4u.cc/api-transit?utm_source=github&utm_medium=mcp-server&utm_campaign=readme) |
| **ai-split-tunnel-and-antiban-kit** | Clash / Surge / Sing-box 双层精准 AI 分流规则与终端 IP 守卫 | [GitHub](https://github.com/l0vest0rm/ai-split-tunnel-and-antiban-kit) |
| **ai-api-relay-benchmark** | 本地 API 中转站四维验真脚本与 10 大客户端配置模板 | [GitHub](https://github.com/l0vest0rm/ai-api-relay-benchmark) |

---

## License

[MIT](./LICENSE)

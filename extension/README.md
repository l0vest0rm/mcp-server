# MCP Prompt Helper

在 Chrome 的“加载已解压的扩展程序”中选择此目录。先启动 mcpd，并在扩展设置中填写本机地址和（若启用认证）localBearerToken。交互层移植自 `input-helper/web-helper` 的 `ConfirmDialog`：点击悬浮在对话输入框左上方的“增强”按钮后，会显示原文/待发送内容、增强、恢复原文、历史记录、按分类选择模板、保存当前内容为模板、插入到光标和发送/取消操作。

## 保存位置

- 扩展弹窗 → 设置 → 模板根目录。留空使用 `stateDb` 旁边的 `templates/`。例如分类「写作」、名称「润色」对应 `<根目录>/写作/润色.md`。旧的根目录文件仍可读取，不按连字符猜测分类。
- 填写本机绝对路径，父目录须存在。首次使用新目录或空目录时，mcpd 会创建隐藏标记 `.mcpd-templates`。若已有分类文件，确认这是模板专用目录后，可手动在根目录创建同名空文件再选择，避免意外开放其他 Markdown 文档。
- 保存后 mcpd 将根目录记录在 `stateDb` 旁的 `template-root.txt`；所有连接该服务的客户端共用。切换不搬移文件，已打开的弹窗需刷新。外接盘断开时不会自动改存默认目录。
- 本机接口：`GET /api/template-root` 查询，`PUT /api/template-root` 提交 `{"root":"/绝对路径"}`（空字符串恢复默认）。`GET /api/templates` 列表，`GET/PUT/DELETE /api/templates/:category/:name` 读写删除，路径段分别 URL 编码。只对可信本机客户端开放，建议启用 static_token。

修改内容脚本后在本目录执行 `npm run build`。在仓库根目录执行 `make release && node tests/templates.mjs` 可用临时目录测试读写。

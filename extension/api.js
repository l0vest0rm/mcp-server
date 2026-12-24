export async function connection() {
  const local = await chrome.storage.local.get('connection');
  return local.connection || chrome.storage.sync.get({base: 'http://127.0.0.1:8791', token: ''});
}

export async function api(path, body, config) {
  const {base, token} = config || await connection();
  if (!/^http:\/\/(127\.0\.0\.1|localhost):\d{1,5}$/.test(base)) {
    throw Error('请填写本机 HTTP 地址和端口');
  }
  const headers = {};
  if (token) headers.Authorization = 'Bearer ' + token;
  if (body) headers['Content-Type'] = 'application/json';
  const response = await fetch(base + '/api/' + path, {
    headers, method: body ? 'PUT' : 'GET', body: JSON.stringify(body),
    redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(10000),
  });
  const data = await response.json();
  if (!response.ok) {
    const messages = {
      unauthorized: '请检查 Bearer Token',
      not_found: '请更新并重启 mcpd',
      absolute_path_required: '请填写绝对路径',
      dedicated_root_required: '请使用空目录或已标记的模板根目录（.mcpd-templates）',
      cannot_create_root: '无法创建目录，请检查上级目录和写权限',
      root_unavailable: '模板根目录不可用，请检查路径和权限',
      template_operation_failed: '模板读写失败，请检查分类和名称',
    };
    throw Error(messages[data.error] || data.error || '请求失败');
  }
  return data;
}

function pathFor(category, name) {
  const parts = category ? [category, name] : [name];
  for (const part of parts) {
    if (!part || part.startsWith('.') || /[\\/:]/.test(part)) throw Error('分类或名称无效');
  }
  return 'templates/' + parts.map(encodeURIComponent).join('/');
}

export async function templates(save) {
  if (save) {
    if (!save.category) throw Error('请填写分类');
    await api(pathFor(save.category, save.name), {content: save.content});
  }
  const {templates} = await api('templates');
  const result = [];
  for (const {category, name} of templates) {
    const id = pathFor(category, name);
    const {content} = await api(id);
    result.push({id, category: category || '旧版（根目录）', name, content});
  }
  return result;
}

import {api, connection} from './api.js';

const $ = id => document.getElementById(id);
const config = await connection();
$('base').value = config.base;
$('token').value = config.token;
let edited = false;
$('root').oninput = () => { edited = true; };
$('reset').onclick = () => {
  $('root').value = '';
  edited = true;
  $('status').textContent = '保存后恢复默认目录';
};

async function update(save) {
  const next = {base: $('base').value.trim().replace(/\/$/, ''), token: $('token').value.trim()};
  // Saving connection details alone must not reset an unread or remote setting.
  const change = save && edited;
  const body = change ? {root: $('root').value.trim()} : undefined;
  $('status').textContent = save ? '正在保存…' : '正在读取…';
  const controls = document.querySelector('form').querySelectorAll('input, button');
  controls.forEach(el => el.disabled = true);
  try {
    const data = await api('template-root', body, next);
    if (save) {
      await chrome.storage.local.set({connection: next});
      document.dispatchEvent(new Event('connectionSaved'));
    }
    $('current').textContent = '当前目录：' + data.root;
    $('root').placeholder = data.defaultRoot;
    $('root').value = data.root === data.defaultRoot ? '' : data.root;
    edited = false;
    $('status').textContent = save ? '已保存' : '';
  } catch (err) {
    $('status').textContent = err.message + '。请检查 mcpd 连接，重新读取以确认当前目录。';
  } finally {
    controls.forEach(el => el.disabled = false);
  }
}
$('read').onclick = () => update(false);
document.querySelector('form').onsubmit = event => { event.preventDefault(); update(true); };
update(false);

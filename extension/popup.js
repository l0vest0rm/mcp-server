import {templates} from './api.js';
const $ = id => document.getElementById(id);
let items = [];
async function load(save) {
  $('status').textContent = '';
  $('save').disabled = true;
  try {
    items = await templates(save);
    $('list').replaceChildren(...items.map(t => new Option(t.category + ' / ' + t.name, t.id)));
    $('list').selectedIndex = -1;
    if (save) $('status').textContent = '模板已保存';
  } catch (err) {
    $('status').textContent = err.message;
  } finally {
    $('save').disabled = false;
  }
}
$('refresh').onclick = () => load();
$('options').onclick = () => chrome.runtime.openOptionsPage();
$('save').onclick = () => load({
  category: $('category').value.trim(), name: $('name').value.trim(), content: $('content').value,
});
$('list').onchange = () => {
  const item = items[$('list').selectedIndex];
  if (!item) return;
  $('category').value = item.category;
  $('name').value = item.name;
  $('content').value = item.content;
};
load();

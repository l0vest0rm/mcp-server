import { templates } from './api.js';
import { sites, variables, automatic, render, fingerprint, nextRun } from './schedule.js';

const $ = (id) => document.getElementById(id);
const form = $('schedule');
const weekdays = [1, 2, 3, 4, 5, 6, 0];
const dayName = (i) => '周' + '日一二三四五六'[i];
const fields = new Map();
const choices = new Map();
let items = [];
let editing;
const selected = () => items.find((t) => t.id === $('template').value);
const values = () => Array.from(fields, ([k, input]) => [k, input.value]);
function report(error) {
  $('notice').textContent = error.message;
}

for (const [id, site] of Object.entries(sites)) $('site').add(new Option(site.name, id));
for (const day of weekdays) {
  const input = document.createElement('input');
  input.type = 'checkbox';
  input.defaultChecked = true;
  choices.set(day, input);
  const label = document.createElement('label');
  label.append(input, dayName(day));
  $('days').append(label);
}

function preview() {
  try {
    $('preview').textContent = selected() ? render(selected().content, values(), new Date()) : '';
  } catch (e) {
    $('preview').textContent = e.message;
  }
}
function parameters(saved = []) {
  fields.clear();
  $('params').replaceChildren();
  const params = new Map(saved);
  const now = new Date();
  for (const key of variables(selected()?.content || '')) {
    const label = document.createElement('label');
    label.textContent = key;
    const auto = automatic(key, now);
    if (auto) {
      label.append(' · 自动，例如 ' + auto, document.createElement('br'));
    } else {
      const input = document.createElement('input');
      input.required = true;
      input.value = params.get(key) || '';
      fields.set(key, input);
      label.append(input);
    }
    $('params').append(label);
  }
  preview();
}
async function reload() {
  const id = $('template').value;
  const saved = values();
  $('apply').disabled = $('reload').disabled = true;
  try {
    items = await templates();
    $('template').replaceChildren(
      new Option('请选择模板', ''),
      ...items.map((t) => new Option(t.category + ' / ' + t.name, t.id)),
    );
    $('template').value = id;
    parameters(saved);
    $('notice').textContent = items.length ? '' : '请先保存模板';
    $('apply').disabled = false;
  } catch (e) {
    report(e);
  } finally {
    $('reload').disabled = false;
  }
}
function edit(key, plan) {
  editing = key;
  form.reset();
  $('heading').textContent = key ? '编辑计划' : '新建计划';
  if (plan) {
    $('template').value = plan.template;
    for (const id of ['site', 'model', 'effort', 'time']) $(id).value = plan[id];
    $('enabled').checked = plan.enabled;
    for (const [day, input] of choices) input.checked = plan.days.includes(day);
  }
  parameters(plan?.values);
  $('notice').textContent = plan && !selected() ? '原模板不可用，请刷新或重新选择' : '';
}
async function change(operation, key, plan) {
  const result = await chrome.runtime.sendMessage({ action: 'changePlan', operation, key, plan });
  if (result.error) throw Error(result.error);
  if (editing === key) edit();
  $('notice').textContent = '计划已更新';
}
function button(text, fn) {
  const el = document.createElement('button');
  el.textContent = text;
  el.onclick = async () => {
    el.disabled = true;
    try {
      await fn();
    } catch (e) {
      report(e);
    } finally {
      el.disabled = false;
    }
  };
  return el;
}
async function list() {
  const data = await chrome.storage.local.get(null);
  $('plans').replaceChildren();
  for (const [key, plan] of Object.entries(data)) {
    if (!key.startsWith('plan:')) continue;
    const article = document.createElement('article');
    const info = document.createElement('p');
    info.textContent =
      plan.days.map(dayName).join(' ') +
      ' ' +
      plan.time +
      (plan.enabled ? ' ｜下次：' + new Date(plan.next).toLocaleString() : ' ｜已暂停');
    if (plan.last)
      info.append(
        document.createElement('br'),
        '上次：' + new Date(plan.last).toLocaleString() + ' · ' + plan.status,
      );
    article.append(
      [plan.label, sites[plan.site].name, plan.model, plan.effort].filter(Boolean).join(' · '),
      info,
      button('编辑', () => edit(key, plan)),
      button(plan.enabled ? '暂停' : '启用', () => change('toggle', key)),
      button('删除', () => confirm('删除计划「' + plan.label + '」？') && change('remove', key)),
    );
    $('plans').append(article);
  }
}
form.onsubmit = async (event) => {
  event.preventDefault();
  $('apply').disabled = true;
  try {
    const t = selected();
    if (!t) throw Error('请选择模板');
    const plan = {
      template: t.id,
      label: t.category + ' / ' + t.name,
      values: values(),
      site: $('site').value,
      model: $('model').value.trim(),
      effort: $('effort').value.trim(),
      days: weekdays.filter((day) => choices.get(day).checked),
      time: $('time').value,
      enabled: $('enabled').checked,
    };
    nextRun(plan, Date.now());
    render(t.content, plan.values, new Date());
    plan.hash = await fingerprint(t.content);
    await change('save', editing, plan);
  } catch (e) {
    report(e);
  } finally {
    $('apply').disabled = false;
  }
};
form.oninput = preview;
$('cancel').onclick = () => edit();
$('reload').onclick = reload;
$('template').onchange = () => parameters();
document.addEventListener('connectionSaved', reload);
chrome.storage.onChanged.addListener((changes, area) => {
  if (area === 'local' && Object.keys(changes).some((k) => k.startsWith('plan:'))) list();
});
list();
reload();

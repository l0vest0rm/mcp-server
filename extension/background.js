import { sites, render, fingerprint, nextRun } from './schedule.js';
import { api, templates } from './api.js';

// Only the extension context contacts loopback; page scripts never supply URLs.
chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (sender.id !== chrome.runtime.id || message.action !== 'promptTemplates') return;
  templates(message.save).then(
    (items) => reply({ items }),
    (error) => reply({ error: error.message }),
  );
  return true;
});

const prefix = 'plan:';
const locked = (fn) => navigator.locks.request('prompt-plans', fn);
const read = async (key) => (await chrome.storage.local.get(key))[key];
async function save(key, plan) {
  if (plan.enabled) await chrome.alarms.create(key, { when: plan.next });
  else await chrome.alarms.clear(key);
  await chrome.storage.local.set({ [key]: plan });
}

// Each edit invalidates pending work, even when only the parameters changed.
async function change({ key, plan, operation }) {
  if (key && !key.startsWith(prefix)) throw Error('计划无效');
  const old = key && (await read(key));
  if (key && !old) throw Error('计划已删除，请刷新');
  if (operation === 'remove') {
    await chrome.alarms.clear(key);
    await chrome.storage.local.remove(key);
    return;
  }
  if (operation === 'toggle') plan = { ...old, enabled: !old.enabled };
  if (!Object.hasOwn(sites, plan.site) || !plan.template.startsWith('templates/')) throw Error('计划无效');
  plan.revision = crypto.randomUUID();
  plan.next = plan.enabled ? nextRun(plan, Date.now()) : null;
  await save(key || prefix + crypto.randomUUID(), plan);
}

chrome.runtime.onMessage.addListener((msg, sender, reply) => {
  if (
    sender.id !== chrome.runtime.id ||
    sender.url !== chrome.runtime.getURL('options.html') ||
    msg.action !== 'changePlan'
  )
    return;
  locked(() => change(msg)).then(
    () => reply({ ok: true }),
    (e) => reply({ error: e.message }),
  );
  return true;
});

async function execute(key, plan) {
  const { content } = await api(plan.template);
  if ((await fingerprint(content)) !== plan.hash) throw Error('模板已变更，请编辑计划并重新确认');
  const prompt = render(content, plan.values, new Date());
  if ((await read(key))?.revision !== plan.revision) throw Error('计划已更新');
  const { id } = await chrome.tabs.create({ url: sites[plan.site].url, active: true });
  const deadline = Date.now() + 60000;
  // Retry only readiness probes. A lost response after dispatch must never cause a resend.
  while (Date.now() < deadline) {
    await new Promise((resolve) => setTimeout(resolve, 500));
    const ready = await chrome.tabs
      .sendMessage(id, { action: 'planReady' }, { frameId: 0 })
      .catch(() => null);
    if (!ready) {
      await chrome.tabs.get(id);
      continue;
    }
    if ((await read(key))?.revision !== plan.revision) throw Error('计划已更新');
    const result = await chrome.tabs
      .sendMessage(
        id,
        {
          action: 'runPlan',
          site: plan.site,
          model: plan.model,
          effort: plan.effort,
          prompt,
          deadline,
          key,
          revision: plan.revision,
        },
        { frameId: 0 },
      )
      .catch(() => null);
    return result?.status || '发送结果未知，请检查新标签页';
  }
  throw Error('页面加载超时，请检查登录状态');
}

async function fire({ name: key, scheduledTime }) {
  if (!key.startsWith(prefix)) return;
  const plan = await locked(async () => {
    const current = await read(key);
    if (!current?.enabled || current.next !== scheduledTime) return;
    const now = Date.now();
    const late = now - scheduledTime > 5 * 60000;
    const claimed = {
      ...current,
      next: nextRun(current, Math.max(now, scheduledTime)),
      last: now,
      status: late ? '错过超过 5 分钟，已跳过' : '执行中，若中断请核对页面',
    };
    await save(key, claimed);
    if (!late) return claimed;
  });
  if (!plan) return;
  let status;
  try {
    status = await execute(key, plan);
  } catch (e) {
    status = e.message;
  }
  await locked(async () => {
    const current = await read(key);
    if (current?.revision === plan.revision && current.last === plan.last)
      await chrome.storage.local.set({ [key]: { ...current, status } });
  });
}
chrome.alarms.onAlarm.addListener(fire);

async function restore() {
  const overdue = [];
  await locked(async () => {
    for (const [key, plan] of Object.entries(await chrome.storage.local.get(null))) {
      if (key.startsWith(prefix) && plan.enabled) {
        if (plan.next <= Date.now()) {
          overdue.push({ name: key, scheduledTime: plan.next });
          continue;
        }
        const alarm = await chrome.alarms.get(key);
        if (alarm?.scheduledTime !== plan.next) await chrome.alarms.create(key, { when: plan.next });
      }
    }
  });
  await Promise.all(overdue.map(fire));
}
chrome.runtime.onStartup.addListener(restore);
chrome.runtime.onInstalled.addListener(restore);

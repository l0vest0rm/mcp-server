import assert from 'node:assert/strict';
import { variables, render, fingerprint, nextRun, sites } from '../extension/schedule.js';

const now = new Date(2026, 0, 2, 8, 5, 6);
const content = '{{ 股票名称 }} {{日期}} {{time}} {{股票名称}} {{星期}}';
const values = [['股票名称', '测试$&']];
assert.deepEqual(variables(content), ['股票名称', '日期', 'time', '星期']);
assert.equal(render(content, values, now), '测试$& 2026-01-02 08:05:06 测试$& 星期五');
assert.equal(render('{{datetime}}', [], now), '2026-01-02 08:05:06');
assert.throws(() => render(content, [], now), /股票名称/);
assert.throws(() => render(content, [['股票名称', '{{time}}']], now), /占位符/);
assert.throws(() => render('{{ }}', [], now), /占位符/);
assert.throws(() => nextRun({ days: [], time: '09:00' }, +now));
assert.equal(nextRun({ days: [5], time: '08:05' }, +now), +new Date(2026, 0, 9, 8, 5));
assert.equal(nextRun({ days: [1, 2, 3, 4, 5], time: '08:06' }, +now), +new Date(2026, 0, 2, 8, 6));

const store = { connection: { base: 'http://localhost:8791' } };
const alarms = new Map();
const opened = [],
  dispatched = [];
const event = () => ({
  addListener(fn) {
    this.listener = fn;
  },
});
const sender = { id: 'ext', url: 'ext/options.html' };
globalThis.chrome = {
  storage: {
    local: {
      get: async (key) => (key ? { [key]: store[key] } : { ...store }),
      set: async (items) => Object.assign(store, items),
      remove: async (key) => delete store[key],
    },
  },
  runtime: {
    id: sender.id,
    getURL: (path) => 'ext/' + path,
    onMessage: event(),
    onStartup: event(),
    onInstalled: event(),
  },
  alarms: {
    onAlarm: event(),
    get: async (key) => alarms.get(key),
    create: async (name, { when }) => alarms.set(name, { name, scheduledTime: when }),
    clear: async (name) => alarms.delete(name),
  },
  tabs: {
    create: async ({ url }) => ({ id: opened.push(url) }),
    sendMessage: async (id, msg) => {
      if (msg.action === 'planReady') return true;
      dispatched.push(msg);
      throw Error('lost reply');
    },
  },
};
let body = content;
globalThis.fetch = async (url) => {
  assert.equal(url, 'http://localhost:8791/api/templates/a/b');
  return Response.json({ content: body });
};
await import('../extension/background.js');
const change = (operation, key, plan) =>
  new Promise((resolve) =>
    chrome.runtime.onMessage.listener({ action: 'changePlan', operation, key, plan }, sender, resolve),
  );
Date.now = () => +now;
const plan = {
  template: 'templates/a/b',
  site: 'gemini',
  model: 'Pro',
  effort: '高',
  hash: await fingerprint(content),
  values,
  enabled: true,
  days: [5],
  time: '08:06',
};
assert.deepEqual(await change('save', undefined, plan), { ok: true });
const [alarm] = alarms.values();
const key = alarm.name;
const fire = chrome.alarms.onAlarm.listener;
Date.now = () => alarm.scheduledTime;
await Promise.all([fire(alarm), fire(alarm)]);
assert.deepEqual(opened, [sites.gemini.url]);
assert.equal(dispatched.length, 1);
assert.equal(dispatched[0].model, 'Pro');
assert.equal(dispatched[0].effort, '高');
assert.equal(dispatched[0].prompt, render(content, values, new Date()));
assert.match(store[key].status, /未知/);
const second = alarms.get(key);
assert.equal(second.scheduledTime, +new Date(2026, 0, 9, 8, 6));
body = 'different template';
Date.now = () => second.scheduledTime;
await fire(second);
assert.match(store[key].status, /变更/);
const third = alarms.get(key);
Date.now = () => third.scheduledTime + 360000;
alarms.clear();
await chrome.runtime.onStartup.listener();
assert.match(store[key].status, /跳过/);
assert.equal(alarms.size, 1);
assert.equal(opened.length, 1);
await change('toggle', key);
assert.equal(alarms.size, 0);
await change('toggle', key);
alarms.clear();
await chrome.runtime.onInstalled.listener();
assert.equal(alarms.size, 1);
await change('remove', key);
assert.equal(alarms.size, 0);
assert.equal(store[key], undefined);
console.log('Schedule tests passed');

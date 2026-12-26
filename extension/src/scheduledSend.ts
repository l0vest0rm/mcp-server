import { findInputElement } from './siteDetector';
import { sites } from '../schedule.js';

const adapters = {
  chatgpt: {
    input: ['#prompt-textarea', '[data-testid="prompt-textarea"]'],
    model:
      '[data-testid="model-switcher-dropdown-button"], button[aria-label*="model" i], button[aria-label*="模型"]',
    effort:
      'button[data-testid*="thinking"], button[aria-label*="thinking" i], button[aria-label*="思考"], button[aria-label*="推理"], button[aria-label*="reasoning" i]',
    send: 'button[data-testid="send-button"], button#composer-submit-button',
  },
  gemini: {
    input: ['rich-textarea [contenteditable="true"]', '.ql-editor[contenteditable="true"]'],
    model:
      'button[data-test-id*="mode-switch"], button[data-test-id*="model-selector"], button.input-area-switch, bard-mode-switcher button, model-selector button, button[aria-label*="model" i], button[aria-label*="模型"]',
    effort: 'button[data-test-id*="thinking"], button[aria-label*="思考"]',
    send: 'button.send-button, button[aria-label="Send message"], button[aria-label="发送消息"]',
  },
  doubao: {
    input: [
      'textarea[data-testid="chat_input_input"]',
      '[data-testid="chat_input"] textarea',
      'textarea[placeholder*="豆包"]',
      '[data-slate-editor="true"]',
    ],
    model:
      '[data-testid*="model_select"], [data-testid*="model-switch"], [data-testid*="model_switch"], button[aria-label*="模型"]',
    effort:
      '[data-testid*="deep_think"], [data-testid*="deepthink"], [data-testid*="thinking"], button[aria-label*="思考"]',
    send: '[data-testid="chat_input_send_button"], [data-testid="send_button"], button[aria-label="发送"]',
  },
};

type Run = {
  site: keyof typeof adapters;
  model: string;
  effort: string;
  prompt: string;
  key: string;
  revision: string;
  deadline: number;
};
const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));
const normalize = (s: string) => s.replace(/\s+/g, ' ').trim().toLowerCase();
const names = (el: HTMLElement) =>
  [el.innerText, el.getAttribute('aria-label'), el.title].filter(Boolean).map((s) => normalize(s!));
const visible = (selector: string) =>
  Array.from(document.querySelectorAll<HTMLElement>(selector)).filter(
    (el) =>
      el.offsetWidth &&
      el.offsetHeight &&
      getComputedStyle(el).visibility !== 'hidden' &&
      !el.closest('[hidden],[inert],[aria-hidden=true],[data-web-helper-owned]') &&
      !el.matches(':disabled,[aria-disabled=true]'),
  );
function unique(items: HTMLElement[]) {
  return items.length === 1 ? items[0] : undefined;
}
function matches(el: HTMLElement, wanted: string) {
  return (
    names(el).includes(wanted) ||
    Array.from(el.querySelectorAll<HTMLElement>('span,strong,div')).some(
      (child) => child.offsetWidth && normalize(child.innerText || '') === wanted,
    )
  );
}

async function run(job: Run, setInput: (el: HTMLElement, value: string) => void) {
  const site = adapters[job.site];
  const url = new URL(sites[job.site].url);
  function check() {
    if (Date.now() > job.deadline) throw Error('执行超时');
    const path = location.pathname.replace(/\/$/, '');
    const blank =
      path === url.pathname.replace(/\/$/, '') ||
      (job.site === 'gemini' && /^\/u\/\d+\/app$/.test(path)) ||
      (job.site === 'doubao' && path === '/chat/new');
    if (
      location.origin !== url.origin ||
      !blank ||
      location.search ||
      location.hash ||
      visible('[data-message-author-role], user-query, [data-testid="message_content"]').length
    )
      throw Error('不是空白新会话，已停止');
    if (
      visible('button, a[href*="login"], a[href*="accounts.google.com"]').some((el) =>
        names(el).some((n) => /^(登录|登入|log in|sign in|登录或注册)$/.test(n)),
      )
    )
      throw Error('请先登录');
  }
  async function wait<T>(get: () => T | null | undefined, error: string, ms = 6000): Promise<T> {
    const end = Date.now() + ms;
    do {
      check();
      const result = get();
      if (result) return result;
      await sleep(200);
    } while (Date.now() < end);
    throw Error(error);
  }
  const editor = () => findInputElement(site.input);
  await wait(editor, '找不到对话输入框，请检查登录状态', 25000);
  await sleep(800);
  const confirmations: Array<() => boolean> = [];
  for (const kind of ['model', 'effort'] as const) {
    if (!job[kind]) continue;
    const wanted = normalize(job[kind]);
    const error = '无法确认' + (kind === 'model' ? '模型' : '推理档位') + '：' + job[kind];
    const trigger = () =>
      unique(visible(site[kind])) ||
      unique(
        visible('button,[role="button"]').filter((el) =>
          names(el).some((n) =>
            (kind === 'model'
              ? /^(chatgpt|gemini|豆包|切换模型|选择模型|select model)( |$)/
              : /^(深度思考|思考时间|思考时长|推理强度|thinking time|reasoning effort|standard|extended|heavy|light|标准|扩展)( |$)/
            ).test(n),
          ),
        ),
      );
    const toggle = (el: HTMLElement) =>
      el.matches('[aria-pressed],[aria-checked],[data-state=on],[data-state=off]');
    const selected = () => {
      const el = trigger();
      if (!el || !matches(el, wanted)) return false;
      // A fixed switch label alone does not establish that the switch is on.
      if (kind === 'effort' && wanted === '深度思考' && !toggle(el)) return false;
      return !el.matches('[aria-pressed=false],[aria-checked=false],[data-state=off]');
    };
    const control = await wait(trigger, error);
    if (!selected()) {
      if (
        (toggle(control) && !matches(control, wanted)) ||
        (kind === 'effort' && wanted === '深度思考' && !toggle(control))
      )
        throw Error(error);
      control.click();
      if (!toggle(control)) {
        const option = await wait(
          () =>
            unique(
              visible(
                '[role=option],[role^=menuitem],[role=menu] button,[role=listbox] button,[data-testid^="model-switcher-"]:not([data-testid*="dropdown-button"]),.semi-select-option,.semi-dropdown-item',
              ).filter((el) => el !== control && matches(el, wanted)),
            ),
          error,
        );
        option.click();
      }
      await wait(selected, error);
    }
    confirmations.push(selected);
  }
  function verify() {
    check();
    if (!confirmations.every((test) => test())) throw Error('模型或档位已改变');
  }
  verify();
  const input = editor();
  function read(el: HTMLElement) {
    if (el instanceof HTMLTextAreaElement) return el.value;
    // ProseMirror / Quill render paragraphs with an extra visual line break.
    const blocks = Array.from(el.children);
    if (
      blocks.length &&
      blocks.length === el.childNodes.length &&
      blocks.every((block) => block.tagName === 'P')
    )
      return blocks.map((block) => (block.textContent ? (block as HTMLElement).innerText : '')).join('\n');
    return el.innerText;
  }
  if (!input || read(input).trim()) throw Error('输入框不可用或已有草稿');
  input.focus();
  if (input instanceof HTMLTextAreaElement) setInput(input, job.prompt);
  else if (!document.execCommand('insertText', false, job.prompt)) throw Error('编辑器拒绝写入');
  await sleep(400);
  const send = await wait(() => unique(visible(site.send)), '发送按钮不可用');
  const current = (await chrome.storage.local.get(job.key))[job.key];
  if (!current?.enabled || current.revision !== job.revision) throw Error('计划已暂停或变更');
  verify();
  const plain = (s: string) =>
    s
      .replace(/\r\n/g, '\n')
      .replace(/\u00a0/g, ' ')
      .trim();
  if (editor() !== input || plain(read(input)) !== plain(job.prompt) || unique(visible(site.send)) !== send)
    throw Error('输入内容或发送按钮变化，未发送');
  send.click();
  for (let i = 0; i < 25; i++) {
    await sleep(200);
    const el = editor();
    if (el && !read(el).trim()) return '已点击发送，输入框已清空';
  }
  return '已点击发送，结果待核对';
}

export function listenForPlans(setInput: (el: HTMLElement, value: string) => void) {
  let used = false;
  chrome.runtime.onMessage.addListener((msg, sender, reply) => {
    if (sender.id !== chrome.runtime.id || sender.tab || used) return;
    if (msg.action === 'planReady') {
      reply(true);
      return;
    }
    if (msg.action !== 'runPlan') return;
    used = true;
    run(msg, setInput).then(
      (status) => reply({ status }),
      (e) => reply({ status: e.message }),
    );
    return true;
  });
}

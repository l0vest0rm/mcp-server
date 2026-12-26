import { listenForPlans } from './scheduledSend';
import { ActionButton } from './actionButton';
import { findInputElement } from './siteDetector';
import { ConfirmDialog, PromptTemplate } from './confirmDialog';

type Target = HTMLTextAreaElement | HTMLElement;
const dialog = new ConfirmDialog({
  onConfirm: (content) => { const target = findInput(); if (!target) return false; setInput(target, content); return true; },
  onCancel: () => undefined,
  onLoadPromptTemplates: () => requestTemplates(),
  onSavePromptTemplate: requestTemplates,
});
let history: {id:string;originalContent:string;enhancedContent:string;timestamp:number}[] = [];
function findInput(): Target | null {
  return findInputElement([
    '#prompt-textarea', '[data-testid="prompt-textarea"]', 'form textarea',
    'textarea', '[contenteditable="true"]', '[contenteditable="plaintext-only"]',
    '[contenteditable=""]', '[role="textbox"]:not(input)',
  ]);
}
function readInput(el: Target): string { return el instanceof HTMLTextAreaElement ? el.value : el.innerText; }
function setInput(el: Target, value: string): void { el.focus(); if (el instanceof HTMLTextAreaElement) { const setter=Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype,'value')?.set; setter?.call(el,value); } else el.innerText=value; el.dispatchEvent(new InputEvent('input',{bubbles:true,inputType:'insertText',data:value})); }
async function requestTemplates(save?: PromptTemplate): Promise<PromptTemplate[]> {
  const result = await chrome.runtime.sendMessage({action: 'promptTemplates', save});
  if (result.error) throw new Error(result.error);
  return result.items;
}

let targetInput: HTMLElement | null = null;
const actionButton = new ActionButton({
  onRecallMemory() {
    if (!targetInput?.isConnected) return;
    const original = readInput(targetInput);
    dialog.show(original, `请优化并改写以下 Prompt，保留原意，补充清晰的目标、上下文、约束和输出格式：\n\n${original}`, history);
    history.unshift({ id: crypto.randomUUID(), originalContent: original, enhancedContent: original, timestamp: Date.now() });
    history.length = Math.min(history.length, 20);
  },
});

function tryFindInput(): void {
  const input = findInput();
  if (input === targetInput) {
    actionButton.positionButtons();
    return;
  }
  actionButton.detach();
  targetInput = input;
  if (input) actionButton.attach(input);
}

// Rebind on SPA navigation and follow layout changes without observing our own writes.
let pending = false;
function scheduleUpdate(): void {
  if (pending) return;
  pending = true;
  requestAnimationFrame(() => {
    pending = false;
    tryFindInput();
  });
}

new MutationObserver(records => {
  if (records.some(record => !(record.target instanceof Element && record.target.closest('[data-web-helper-owned]')))) {
    scheduleUpdate();
  }
}).observe(document.body, {
  childList: true, subtree: true, characterData: true,
  attributeFilter: ['class', 'style', 'hidden', 'aria-hidden', 'contenteditable', 'disabled', 'readonly'],
});
window.addEventListener('resize', scheduleUpdate);
document.addEventListener('transitionend', scheduleUpdate, true);
tryFindInput();

listenForPlans(setInput);

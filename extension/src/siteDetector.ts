// Input detection and scoring adapted from web-helper/src/inputInterceptor/siteDetector.ts.
const WEB_HELPER_OWNED_SELECTOR = [
  '[data-web-helper-owned="true"]',
  '[data-web-helper-surface]',
  '[data-web-helper-dialog]',
  '[data-web-helper-overlay]',
].join(', ');

export function findInputElement(
  selectors: string[]
): HTMLElement | null {
  const candidates: Array<{ element: HTMLElement; selector: string }> = [];

  for (const selector of selectors) {
    const elements = Array.from(document.querySelectorAll(selector));
    for (const element of elements) {
      if (
        element instanceof HTMLElement &&
        !element.matches(':disabled, [readonly], [role="searchbox"]') &&
        !element.closest('[hidden], [aria-hidden="true"], [inert], [role="search"]') &&
        isVisible(element) &&
        !isWebHelperOwnedElement(element)
      ) {
        candidates.push({ element, selector });
      }
    }
  }

  if (candidates.length === 0) {
    return null;
  }

  const ranked = candidates
    .filter(({ element }, index, list) =>
      list.findIndex((item) => item.element === element) === index
    )
    .sort((a, b) => scoreInputCandidate(b.element, b.selector) - scoreInputCandidate(a.element, a.selector));

  return ranked[0]?.element ?? null;
}

function isEditableElement(element: HTMLElement): boolean {
  const contenteditable = element.getAttribute('contenteditable');
  if (contenteditable !== null) {
    return contenteditable === 'true' ||
      contenteditable === 'plaintext-only' ||
      contenteditable === '';
  }
  return element.getAttribute('role') === 'textbox' ||
    element.getAttribute('role') === 'searchbox';
}

function isWebHelperOwnedElement(element: HTMLElement): boolean {
  if (element.matches(WEB_HELPER_OWNED_SELECTOR)) {
    return true;
  }
  return Boolean(element.closest(WEB_HELPER_OWNED_SELECTOR));
}

function isVisible(element: HTMLElement): boolean {
  const style = window.getComputedStyle(element);
  return (
    style.display !== 'none' &&
    style.visibility !== 'hidden' &&
    style.opacity !== '0' &&
    element.offsetWidth > 0 &&
    element.offsetHeight > 0
  );
}

function scoreInputCandidate(element: HTMLElement, selector: string): number {
  let score = 0;
  const rect = element.getBoundingClientRect();
  const text = [
    element.id,
    element.className,
    element.getAttribute('name') || '',
    element.getAttribute('placeholder') || '',
    element.getAttribute('aria-label') || '',
    element.getAttribute('data-testid') || '',
    selector,
  ]
    .join(' ')
    .toLowerCase();

  if (isWebHelperOwnedElement(element)) {
    return Number.NEGATIVE_INFINITY;
  }

  if (element.closest('rich-textarea, input-area-v2, [data-testid="chat_input"], [data-testid="chat-input"]')) {
    score += 480;
  }
  if (element === document.activeElement) {
    score += 200;
  }

  if (element.matches('#prompt-textarea, [data-testid="prompt-textarea"]')) {
    score += 520;
  }
  if (text.includes('prompt-textarea')) {
    score += 180;
  }
  if (text.includes('data-testid') && text.includes('prompt')) {
    score += 160;
  }
  if (text.includes('composer')) {
    score += 120;
  }
  if (text.includes('message')) {
    score += 90;
  }
  if (text.includes('chat')) {
    score += 40;
  }
  if (text.includes('search')) {
    score -= 160;
  }
  if (text.includes('title')) {
    score -= 80;
  }
  if (/(web-helper|上下文召回|待发送内容|原始内容|模板|增强|recall)/.test(text)) {
    score -= 1200;
  }

  if (element.matches('textarea')) {
    score += 80;
  }
  if (isEditableElement(element)) {
    score += 70;
  }
  if (element.closest('form')) {
    score += 60;
  }
  if (element.closest('[data-testid*="composer"], [class*="composer"], footer')) {
    score += 80;
  }
  if (element.closest('form')?.querySelector('button[type="submit"], [data-testid="send-button"]')) {
    score += 80;
  }

  if (rect.width >= 300) {
    score += 30;
  }
  if (rect.height >= 24) {
    score += 20;
  }

  const viewportHeight = window.innerHeight || document.documentElement.clientHeight || 0;
  if (viewportHeight > 0) {
    const verticalCenter = rect.top + rect.height / 2;
    const normalizedDistanceToBottom = Math.max(0, viewportHeight - verticalCenter) / viewportHeight;
    score += Math.round((1 - normalizedDistanceToBottom) * 60);
    if (verticalCenter >= viewportHeight * 0.45) {
      score += 50;
    }
  }

  return score;
}


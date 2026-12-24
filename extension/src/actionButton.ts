// Action Buttons - Floating buttons above chat input

export interface ActionButtonCallbacks {
  onRecallMemory: () => void;
}

export class ActionButton {
  private container: HTMLDivElement | null = null;
  private recallMemoryButton: HTMLButtonElement | null = null;
  private targetElement: HTMLElement | null = null;
  private callbacks: ActionButtonCallbacks;
  private isAttached: boolean = false;
  private observer: ResizeObserver | null = null;
  private boundPositionButton = () => this.positionButtons();

  constructor(callbacks: ActionButtonCallbacks) {
    this.callbacks = callbacks;
  }

  attach(targetElement: HTMLElement): void {
    this.targetElement = targetElement;
    this.createButtons();
    this.positionButtons();
    this.startPositionObserver();
    this.isAttached = true;
  }

  detach(): void {
    this.stopPositionObserver();
    if (this.container) {
      this.container.remove();
      this.container = null;
    }
    this.recallMemoryButton = null;
    this.targetElement = null;
    this.isAttached = false;
  }

  private createButtons(): void {
    if (this.container) {
      return;
    }

    this.container = document.createElement('div');
    this.container.dataset.mcpPromptHelper = 'true';
    this.container.setAttribute('data-web-helper-owned', 'true');
    this.container.setAttribute('data-web-helper-surface', 'action-button');
    this.container.style.cssText = `
      position: fixed;
      z-index: 2147483647;
      display: flex;
      gap: 8px;
      align-items: center;
    `;

    this.recallMemoryButton = this.createButton(
      '增强',
      'linear-gradient(135deg, #667eea 0%, #764ba2 100%)',
      '0 4px 12px rgba(102, 126, 234, 0.4)',
      () => this.callbacks.onRecallMemory()
    );
    this.container.appendChild(this.recallMemoryButton);

    document.body.appendChild(this.container);
  }

  private createButton(
    label: string,
    background: string,
    boxShadow: string,
    onClick: () => void
  ): HTMLButtonElement {
    const button = document.createElement('button');
    button.setAttribute('data-web-helper-action', 'enhance');
    button.textContent = label;
    button.style.cssText = `
      background: ${background};
      color: white;
      border: none;
      border-radius: 20px;
      padding: 8px 16px;
      font-size: 13px;
      font-weight: 500;
      cursor: pointer;
      box-shadow: ${boxShadow};
      transition: all 0.2s ease;
      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
      white-space: nowrap;
    `;

    button.addEventListener('mouseenter', () => {
      if (!button.disabled) {
        button.style.transform = 'translateY(-2px)';
      }
    });

    button.addEventListener('mouseleave', () => {
      button.style.transform = 'translateY(0)';
    });

    button.addEventListener('click', (event) => {
      event.preventDefault();
      event.stopPropagation();
      onClick();
    });

    return button;
  }

  // Viewport coordinates keep the original offsets even with a positioned body.
  positionButtons(): void {
    if (!this.container || !this.targetElement) return;
    const rect = this.targetElement.getBoundingClientRect();
    this.container.style.left = `${rect.left + 8}px`;
    this.container.style.top = `${rect.top - 44}px`;
  }

  private startPositionObserver(): void {
    this.stopPositionObserver();
    this.observer = new ResizeObserver(this.boundPositionButton);
    if (this.targetElement) this.observer.observe(this.targetElement);

    window.addEventListener('resize', this.boundPositionButton);
    window.addEventListener('scroll', this.boundPositionButton, true);
  }

  private stopPositionObserver(): void {
    if (this.observer) {
      this.observer.disconnect();
      this.observer = null;
    }

    window.removeEventListener('resize', this.boundPositionButton);
    window.removeEventListener('scroll', this.boundPositionButton, true);
  }

  isActive(): boolean {
    return this.isAttached;
  }

  showLoading(): void {
    if (this.recallMemoryButton) {
      this.recallMemoryButton.textContent = '⏳ 处理中...';
      this.recallMemoryButton.disabled = true;
      this.recallMemoryButton.style.opacity = '0.7';
    }
  }

  hideLoading(): void {
    if (this.recallMemoryButton) {
      this.recallMemoryButton.textContent = '增强';
      this.recallMemoryButton.disabled = false;
      this.recallMemoryButton.style.opacity = '1';
    }
  }
}

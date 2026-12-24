// Confirm Dialog - Shows memory-context-injected content for confirmation

export interface InputRecord {
  id: string;
  originalContent: string;
  enhancedContent: string;
  timestamp: number;
}

export interface PromptTemplate {
  id: string;
  category: string;
  name: string;
  content: string;
  updatedAt: number;
}

export interface ConfirmDialogCallbacks {
  onConfirm: (content: string) => boolean | void;
  onCancel: () => void;
  onRecallMemory?: (content: string) => Promise<string>;
  onRecallStock?: (content: string) => Promise<string>;
  onRecallPortfolio?: (content: string) => Promise<string>;
  onLoadPromptTemplates?: () => Promise<PromptTemplate[]>;
  onSavePromptTemplate?: (template: PromptTemplate) => Promise<PromptTemplate[]>;
}

export class ConfirmDialog {
  private overlay: HTMLDivElement | null = null;
  private dialog: HTMLDivElement | null = null;
  private textarea: HTMLTextAreaElement | null = null;
  private statusElement: HTMLSpanElement | null = null;
  private originalBox: HTMLDivElement | null = null;
  private historyContainer: HTMLDivElement | null = null;
  private recallMemoryBtn: HTMLButtonElement | null = null;
  private stockRecallSelect: HTMLSelectElement | null = null;
  private templateCategoryInput: HTMLInputElement | null = null;
  private templateNameInput: HTMLInputElement | null = null;
  private templateCategorySelect: HTMLSelectElement | null = null;
  private templateNameSelect: HTMLSelectElement | null = null;
  private templateStatusElement: HTMLDivElement | null = null;
  private saveTemplateBtn: HTMLButtonElement | null = null;
  private insertTemplateBtn: HTMLButtonElement | null = null;
  private boundKeyDownHandler: (e: KeyboardEvent) => void;
  private callbacks: ConfirmDialogCallbacks;
  private originalContent: string = '';
  private historyRecords: InputRecord[] = [];
  private promptTemplates: PromptTemplate[] = [];
  private promptTemplatesLoadPromise: Promise<void> | null = null;
  private promptTemplateSaveInFlight = false;

  constructor(callbacks: ConfirmDialogCallbacks) {
    this.callbacks = callbacks;
    this.boundKeyDownHandler = this.handleKeyDown.bind(this);
  }

  show(originalContent: string, enhancedContent: string, historyRecords: InputRecord[] = [] ): void {
    this.originalContent = originalContent;
    this.historyRecords = historyRecords;
    this.createDialog();
    if (this.textarea) {
      this.textarea.value = enhancedContent;
    }
    this.updateOriginalBox();
    this.updateHistoryList();
  }

  hide(): void {
    if (this.overlay) {
      document.removeEventListener('keydown', this.boundKeyDownHandler);
      this.overlay.remove();
      this.overlay = null;
      this.dialog = null;
      this.textarea = null;
      this.statusElement = null;
      this.templateCategoryInput = null;
      this.templateNameInput = null;
      this.templateCategorySelect = null;
      this.templateNameSelect = null;
      this.templateStatusElement = null;
      this.saveTemplateBtn = null;
      this.insertTemplateBtn = null;
    }
  }

  private createDialog(): void {
    if (this.overlay) return;

    this.overlay = document.createElement('div');
    this.overlay.setAttribute('data-web-helper-owned', 'true');
    this.overlay.setAttribute('data-web-helper-surface', 'overlay');
    this.overlay.setAttribute('data-web-helper-dialog', 'confirm');
    this.overlay.style.cssText = `
      position: fixed;
      top: 0;
      left: 0;
      right: 0;
      bottom: 0;
      background: rgba(0, 0, 0, 0.5);
      z-index: 2147483647;
      display: flex;
      align-items: center;
      justify-content: center;
      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
    `;

    this.dialog = document.createElement('div');
    this.dialog.setAttribute('data-web-helper-owned', 'true');
    this.dialog.setAttribute('data-web-helper-surface', 'dialog');
    this.dialog.setAttribute('data-web-helper-dialog', 'confirm');
    this.dialog.style.cssText = `
      background: white;
      border-radius: 16px;
      box-shadow: 0 20px 60px rgba(0, 0, 0, 0.3);
      width: 95%;
      max-width: 1100px;
      max-height: 94vh;
      display: flex;
      flex-direction: column;
      overflow: hidden;
    `;

    const header = document.createElement('div');
    header.style.cssText = `
      padding: 20px 24px;
      border-bottom: 1px solid #e9ecef;
      display: flex;
      justify-content: space-between;
      align-items: center;
    `;
    header.innerHTML = `
      <div>
        <h2 style="margin: 0; font-size: 20px; font-weight: 600; color: #212529;">上下文召回</h2>
        <p style="margin: 4px 0 0; font-size: 13px; color: #6c757d;">可先增强内容、插入模板，再确认发送</p>
      </div>
    `;

    const closeBtn = document.createElement('button');
    closeBtn.innerHTML = '×';
    closeBtn.style.cssText = `
      width: 32px;
      height: 32px;
      border: none;
      background: #f8f9fa;
      border-radius: 50%;
      font-size: 20px;
      color: #6c757d;
      cursor: pointer;
      display: flex;
      align-items: center;
      justify-content: center;
      line-height: 1;
      padding: 0;
    `;
    closeBtn.addEventListener('mouseenter', () => {
      closeBtn.style.background = '#e9ecef';
    });
    closeBtn.addEventListener('mouseleave', () => {
      closeBtn.style.background = '#f8f9fa';
    });
    closeBtn.addEventListener('click', () => this.handleCancel());
    header.appendChild(closeBtn);

    this.dialog.appendChild(header);

    const content = document.createElement('div');
    content.style.cssText = `
      padding: 20px 24px;
      flex: 1;
      overflow-y: auto;
      display: flex;
      gap: 16px;
      min-height: 0;
    `;

    const leftCol = document.createElement('div');
    leftCol.style.cssText = `
      flex: 1;
      display: flex;
      flex-direction: column;
      gap: 16px;
      min-width: 0;
    `;

    const originalLabel = document.createElement('div');
    originalLabel.style.cssText = `
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `;
    originalLabel.textContent = '原始内容';
    leftCol.appendChild(originalLabel);

    this.originalBox = document.createElement('div');
    this.originalBox.style.cssText = `
      background: #f8f9fa;
      border-radius: 8px;
      padding: 12px;
      font-size: 14px;
      color: #495057;
      margin-bottom: 4px;
      line-height: 1.6;
      white-space: pre-wrap;
      word-break: break-word;
      min-height: 110px;
      max-height: 180px;
      overflow-y: auto;
    `;
    this.originalBox.textContent = this.originalContent || '(无)';
    leftCol.appendChild(this.originalBox);

    const enhancedLabel = document.createElement('div');
    enhancedLabel.style.cssText = `
      font-size: 12px;
      font-weight: 500;
      color: #667eea;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `;
    enhancedLabel.textContent = '待发送内容（可编辑）';
    leftCol.appendChild(enhancedLabel);

    this.textarea = document.createElement('textarea');
    this.textarea.setAttribute('data-web-helper-owned', 'true');
    this.textarea.setAttribute('data-web-helper-surface', 'input');
    this.textarea.setAttribute('data-web-helper-dialog', 'confirm');
    this.textarea.style.cssText = `
      width: 100%;
      min-height: min(52vh, 520px);
      height: min(52vh, 520px);
      padding: 12px;
      border: 2px solid #e9ecef;
      border-radius: 8px;
      font-size: 14px;
      line-height: 1.6;
      resize: vertical;
      box-sizing: border-box;
      font-family: inherit;
    `;
    this.textarea.addEventListener('focus', () => {
      if (this.textarea) {
        this.textarea.style.borderColor = '#667eea';
      }
    });
    this.textarea.addEventListener('blur', () => {
      if (this.textarea) {
        this.textarea.style.borderColor = '#e9ecef';
      }
    });
    leftCol.appendChild(this.textarea);

    content.appendChild(leftCol);

    const rightCol = document.createElement('div');
    rightCol.style.cssText = `
      width: 260px;
      flex-shrink: 0;
      display: flex;
      flex-direction: column;
      gap: 12px;
    `;

    const templateLabel = document.createElement('div');
    templateLabel.style.cssText = `
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `;
    templateLabel.textContent = 'Prompt 模板';
    rightCol.appendChild(templateLabel);

    rightCol.appendChild(this.createTemplatePanel());

    const historyLabel = document.createElement('div');
    historyLabel.style.cssText = `
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `;
    historyLabel.textContent = '历史记录';
    rightCol.appendChild(historyLabel);

    this.historyContainer = document.createElement('div');
    this.historyContainer.style.cssText = `
      background: #f8f9fa;
      border-radius: 8px;
      padding: 8px;
      max-height: 520px;
      overflow-y: auto;
      display: flex;
      flex-direction: column;
      gap: 6px;
    `;
    rightCol.appendChild(this.historyContainer);

    content.appendChild(rightCol);

    this.dialog.appendChild(content);

    const footer = document.createElement('div');
    footer.style.cssText = `
      padding: 16px 24px;
      border-top: 1px solid #e9ecef;
      display: flex;
      align-items: center;
      gap: 12px;
    `;

    this.statusElement = document.createElement('span');
    this.statusElement.style.cssText = `
      flex: 1;
      font-size: 13px;
      color: #6c757d;
      min-height: 18px;
      line-height: 1.4;
      word-break: break-word;
    `;
    footer.appendChild(this.statusElement);

    const revertBtn = document.createElement('button');
    revertBtn.textContent = '恢复原文';
    revertBtn.style.cssText = `
      padding: 10px 16px;
      font-size: 14px;
      border: 1px solid #dee2e6;
      background: white;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `;
    revertBtn.addEventListener('mouseenter', () => {
      revertBtn.style.background = '#f8f9fa';
    });
    revertBtn.addEventListener('mouseleave', () => {
      revertBtn.style.background = 'white';
    });
    revertBtn.addEventListener('click', () => {
      if (this.textarea) {
        this.textarea.value = this.originalContent;
      }
    });
    footer.appendChild(revertBtn);

    this.recallMemoryBtn = document.createElement('button');
    this.recallMemoryBtn.textContent = '增强';
    this.recallMemoryBtn.style.cssText = `
      padding: 10px 16px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #10b981 0%, #059669 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
      transition: all 0.2s ease;
    `;
    this.recallMemoryBtn.addEventListener('mouseenter', () => {
      if (this.recallMemoryBtn && !this.recallMemoryBtn.disabled) {
        this.recallMemoryBtn.style.transform = 'translateY(-1px)';
        this.recallMemoryBtn.style.boxShadow = '0 4px 12px rgba(16, 185, 129, 0.4)';
      }
    });
    this.recallMemoryBtn.addEventListener('mouseleave', () => {
      if (this.recallMemoryBtn) {
        this.recallMemoryBtn.style.transform = 'translateY(0)';
        this.recallMemoryBtn.style.boxShadow = 'none';
      }
    });
    this.recallMemoryBtn.addEventListener('click', () => this.handleRecallMemoryClick());
    footer.appendChild(this.recallMemoryBtn);

    this.stockRecallSelect = document.createElement('select');
    this.stockRecallSelect.setAttribute('data-web-helper-action', 'recall-select');
    this.stockRecallSelect.style.cssText = `
      padding: 10px 12px;
      font-size: 14px;
      border: 1px solid #d1d5db;
      background: white;
      color: #374151;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `;
    this.stockRecallSelect.innerHTML = `
      <option value="">召回...</option>
      <option value="stock">股票增强</option>
      <option value="portfolio">股票持仓</option>
    `;
    this.stockRecallSelect.addEventListener('change', () => {
      const value = this.stockRecallSelect?.value || '';
      if (value === 'stock') {
        void this.handleRecallStockClick();
        return;
      }
      if (value === 'portfolio') {
        void this.handleRecallPortfolioClick();
      }
    });
    footer.appendChild(this.stockRecallSelect);

    const cancelBtn = document.createElement('button');
    cancelBtn.textContent = '取消';
    cancelBtn.style.cssText = `
      padding: 10px 20px;
      font-size: 14px;
      border: none;
      background: #f8f9fa;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `;
    cancelBtn.addEventListener('mouseenter', () => {
      cancelBtn.style.background = '#e9ecef';
    });
    cancelBtn.addEventListener('mouseleave', () => {
      cancelBtn.style.background = '#f8f9fa';
    });
    cancelBtn.addEventListener('click', () => this.handleCancel());
    footer.appendChild(cancelBtn);

    const confirmBtn = document.createElement('button');
    confirmBtn.textContent = '发送';
    confirmBtn.style.cssText = `
      padding: 10px 24px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 600;
    `;
    confirmBtn.addEventListener('mouseenter', () => {
      confirmBtn.style.transform = 'translateY(-1px)';
      confirmBtn.style.boxShadow = '0 4px 12px rgba(102, 126, 234, 0.4)';
    });
    confirmBtn.addEventListener('mouseleave', () => {
      confirmBtn.style.transform = 'translateY(0)';
      confirmBtn.style.boxShadow = 'none';
    });
    confirmBtn.addEventListener('click', () => this.handleConfirm());
    footer.appendChild(confirmBtn);

    this.dialog.appendChild(footer);
    this.overlay.appendChild(this.dialog);
    document.body.appendChild(this.overlay);
    void this.loadPromptTemplates();

    document.addEventListener('keydown', this.boundKeyDownHandler, true);

    setTimeout(() => {
      this.textarea?.focus();
    }, 50);
  }

  private createTemplatePanel(): HTMLDivElement {
    const panel = document.createElement('div');
    panel.style.cssText = `
      background: #f8f9fa;
      border-radius: 8px;
      padding: 10px;
      display: flex;
      flex-direction: column;
      gap: 8px;
      border: 1px solid #e9ecef;
    `;

    this.templateCategoryInput = this.createTemplateInput('分类');
    this.templateNameInput = this.createTemplateInput('名称');
    panel.appendChild(this.templateCategoryInput);
    panel.appendChild(this.templateNameInput);

    this.saveTemplateBtn = this.createTemplateButton('保存当前为模板', '#2563eb', 'white');
    this.saveTemplateBtn.addEventListener('click', () => void this.handleSaveTemplate());
    panel.appendChild(this.saveTemplateBtn);

    this.templateStatusElement = document.createElement('div');
    this.templateStatusElement.style.cssText = `
      min-height: 16px;
      font-size: 12px;
      line-height: 1.35;
      color: #6b7280;
      word-break: break-word;
    `;
    panel.appendChild(this.templateStatusElement);

    const divider = document.createElement('div');
    divider.style.cssText = 'height: 1px; background: #e5e7eb; margin: 2px 0;';
    panel.appendChild(divider);

    this.templateCategorySelect = this.createTemplateSelect('选择分类');
    this.templateNameSelect = this.createTemplateSelect('选择模板');
    this.templateCategorySelect.addEventListener('change', () => {
      this.renderTemplateNameOptions();
      this.syncTemplateInputsFromSelection();
    });
    this.templateNameSelect.addEventListener('change', () => this.syncTemplateInputsFromSelection());
    panel.appendChild(this.templateCategorySelect);
    panel.appendChild(this.templateNameSelect);

    this.insertTemplateBtn = this.createTemplateButton('插入到光标', '#ffffff', '#374151');
    this.insertTemplateBtn.style.border = '1px solid #d1d5db';
    this.insertTemplateBtn.addEventListener('click', () => void this.handleInsertTemplate());
    panel.appendChild(this.insertTemplateBtn);

    const hint = document.createElement('div');
    hint.style.cssText = 'font-size: 11px; color: #6b7280; line-height: 1.5;';
    hint.textContent = '模板变量使用 {{var}}，发送前必须替换完。';
    panel.appendChild(hint);

    return panel;
  }

  private createTemplateInput(placeholder: string): HTMLInputElement {
    const input = document.createElement('input');
    input.placeholder = placeholder;
    input.style.cssText = `
      width: 100%;
      box-sizing: border-box;
      padding: 8px 10px;
      border: 1px solid #d1d5db;
      border-radius: 6px;
      font-size: 13px;
      background: white;
    `;
    return input;
  }

  private createTemplateSelect(label: string): HTMLSelectElement {
    const select = document.createElement('select');
    select.style.cssText = `
      width: 100%;
      box-sizing: border-box;
      padding: 8px 10px;
      border: 1px solid #d1d5db;
      border-radius: 6px;
      font-size: 13px;
      background: white;
      color: #374151;
    `;
    select.innerHTML = `<option value="">${this.escapeHtml(label)}</option>`;
    return select;
  }

  private createTemplateButton(label: string, background: string, color: string): HTMLButtonElement {
    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = label;
    button.style.cssText = `
      width: 100%;
      padding: 8px 10px;
      border: none;
      border-radius: 6px;
      background: ${background};
      color: ${color};
      cursor: pointer;
      font-size: 13px;
      font-weight: 600;
    `;
    return button;
  }

  private async loadPromptTemplates(): Promise<void> {
    if (this.promptTemplatesLoadPromise) {
      return this.promptTemplatesLoadPromise;
    }
    this.promptTemplatesLoadPromise = this.readPromptTemplates();
    try {
      await this.promptTemplatesLoadPromise;
    } finally {
      this.promptTemplatesLoadPromise = null;
    }
  }

  private async readPromptTemplates(): Promise<void> {
    if (!this.callbacks.onLoadPromptTemplates) {
      this.promptTemplates = [];
      this.renderTemplateCategoryOptions();
      return;
    }
    try {
      const templates = await this.callbacks.onLoadPromptTemplates();
      this.promptTemplates = Array.isArray(templates)
        ? templates
            .map((item) => this.normalizePromptTemplate(item))
            .filter((item): item is PromptTemplate => Boolean(item))
            .sort((a, b) => a.category.localeCompare(b.category) || a.name.localeCompare(b.name))
        : [];
      this.renderTemplateCategoryOptions();
    } catch (error) {
      console.error('[ConfirmDialog] Load prompt templates error:', error);
      this.updateStatus('模板加载失败: ' + (error as Error).message);
    }
  }

  private normalizePromptTemplate(value: unknown): PromptTemplate | null {
    if (!value || typeof value !== 'object') {
      return null;
    }
    const raw = value as Partial<PromptTemplate>;
    const category = String(raw.category || '').trim();
    const name = String(raw.name || '').trim();
    const content = String(raw.content || '');
    if (!category || !name || !content.trim()) {
      return null;
    }
    return {
      id: String(raw.id || crypto.randomUUID()),
      category,
      name,
      content,
      updatedAt: Number(raw.updatedAt || 0) || Date.now(),
    };
  }

  private async handleSaveTemplate(): Promise<void> {
    if (this.promptTemplateSaveInFlight) {
      this.updateTemplateStatus('模板正在保存中...', 'info');
      return;
    }

    const category = this.templateCategoryInput?.value.trim() || '';
    const name = this.templateNameInput?.value.trim() || '';
    const content = this.textarea?.value || '';

    if (!category || !name) {
      this.updateTemplateStatus('请填写模板分类和名称', 'error');
      this.updateStatus('请填写模板分类和名称');
      return;
    }
    if (!content.trim()) {
      this.updateTemplateStatus('当前内容为空，不能保存模板', 'error');
      this.updateStatus('当前内容为空，不能保存模板');
      return;
    }

    this.promptTemplateSaveInFlight = true;
    this.setTemplateControlsDisabled(true);
    this.updateTemplateStatus('模板保存中...', 'info');
    this.updateStatus('模板保存中...');

    try {
      await this.loadPromptTemplates();

      const selectedTemplate = this.getSelectedPromptTemplate();
      const existingIndex = this.promptTemplates.findIndex(
        (item) => item.category === category && item.name === name
      );
      const next: PromptTemplate = {
        id: selectedTemplate?.id || (existingIndex >= 0 ? this.promptTemplates[existingIndex].id : crypto.randomUUID()),
        category,
        name,
        content,
        updatedAt: Date.now(),
      };

      if (!this.callbacks.onSavePromptTemplate) {
        throw new Error('模板保存接口不可用');
      }
      const savedTemplates = await this.callbacks.onSavePromptTemplate(next);
      this.promptTemplates = Array.isArray(savedTemplates)
        ? savedTemplates
            .map((item) => this.normalizePromptTemplate(item))
            .filter((item): item is PromptTemplate => Boolean(item))
            .sort((a, b) => a.category.localeCompare(b.category) || a.name.localeCompare(b.name))
        : this.promptTemplates;
      this.renderTemplateCategoryOptions(category);
      this.renderTemplateNameOptions(name);
      const message = selectedTemplate || existingIndex >= 0 ? '模板已更新' : '模板已保存';
      this.updateTemplateStatus(message, 'success');
      this.updateStatus(message);
    } catch (error) {
      console.error('[ConfirmDialog] Save prompt template error:', error);
      const message = '模板保存失败: ' + (error as Error).message;
      this.updateTemplateStatus(message, 'error');
      this.updateStatus(message);
    } finally {
      this.promptTemplateSaveInFlight = false;
      this.setTemplateControlsDisabled(false);
    }
  }

  private setTemplateControlsDisabled(disabled: boolean): void {
    if (this.templateCategoryInput) {
      this.templateCategoryInput.disabled = disabled;
    }
    if (this.templateNameInput) {
      this.templateNameInput.disabled = disabled;
    }
    if (this.saveTemplateBtn) {
      this.saveTemplateBtn.disabled = disabled;
      this.saveTemplateBtn.textContent = disabled ? '保存中...' : '保存当前为模板';
      this.saveTemplateBtn.style.opacity = disabled ? '0.75' : '1';
      this.saveTemplateBtn.style.cursor = disabled ? 'not-allowed' : 'pointer';
    }
  }

  private updateTemplateStatus(message: string, tone: 'info' | 'success' | 'error'): void {
    if (!this.templateStatusElement) {
      return;
    }
    const colors = {
      info: '#6b7280',
      success: '#047857',
      error: '#b91c1c',
    };
    this.templateStatusElement.textContent = message;
    this.templateStatusElement.style.color = colors[tone];
  }

  private renderTemplateCategoryOptions(selectedCategory = ''): void {
    if (!this.templateCategorySelect) {
      return;
    }
    const previous = selectedCategory || this.templateCategorySelect.value;
    const categories = Array.from(new Set(this.promptTemplates.map((item) => item.category))).sort();
    this.templateCategorySelect.innerHTML = '<option value="">选择分类</option>';
    for (const category of categories) {
      const option = document.createElement('option');
      option.value = category;
      option.textContent = category;
      this.templateCategorySelect.appendChild(option);
    }
    if (previous && categories.includes(previous)) {
      this.templateCategorySelect.value = previous;
    }
    this.renderTemplateNameOptions();
  }

  private renderTemplateNameOptions(selectedName = ''): void {
    if (!this.templateNameSelect) {
      return;
    }
    const category = this.templateCategorySelect?.value || '';
    const previous = selectedName || this.templateNameSelect.value;
    const templates = this.promptTemplates.filter((item) => item.category === category);
    this.templateNameSelect.innerHTML = '<option value="">选择模板</option>';
    for (const template of templates) {
      const option = document.createElement('option');
      option.value = template.id;
      option.textContent = template.name;
      this.templateNameSelect.appendChild(option);
    }
    const selected = templates.find((item) => item.name === previous || item.id === previous);
    if (selected) {
      this.templateNameSelect.value = selected.id;
    }
  }

  private getSelectedPromptTemplate(): PromptTemplate | null {
    const templateID = this.templateNameSelect?.value || '';
    if (!templateID) {
      return null;
    }
    return this.promptTemplates.find((item) => item.id === templateID) || null;
  }

  private syncTemplateInputsFromSelection(): void {
    const selected = this.getSelectedPromptTemplate();
    if (!selected) {
      const category = this.templateCategorySelect?.value || '';
      if (this.templateCategoryInput && category) {
        this.templateCategoryInput.value = category;
      }
      return;
    }
    if (this.templateCategoryInput) {
      this.templateCategoryInput.value = selected.category;
    }
    if (this.templateNameInput) {
      this.templateNameInput.value = selected.name;
    }
    this.updateTemplateStatus(`已选择模板：${selected.category} / ${selected.name}`, 'info');
  }

  private async handleInsertTemplate(): Promise<void> {
    await this.loadPromptTemplates();

    const template = this.getSelectedPromptTemplate();
    if (!template) {
      this.updateStatus('请选择要插入的模板');
      return;
    }
    this.syncTemplateInputsFromSelection();
    this.insertTextAtCursor(template.content);
    this.updateStatus(`已插入模板：${template.category} / ${template.name}`);
  }

  private insertTextAtCursor(text: string): void {
    if (!this.textarea) {
      return;
    }
    const start = this.textarea.selectionStart ?? this.textarea.value.length;
    const end = this.textarea.selectionEnd ?? start;
    const before = this.textarea.value.slice(0, start);
    const after = this.textarea.value.slice(end);
    this.textarea.value = before + text + after;
    const nextCursor = start + text.length;
    this.textarea.focus();
    this.textarea.setSelectionRange(nextCursor, nextCursor);
  }

  private findUnresolvedTemplateVariables(content: string): string[] {
    const variables = new Set<string>();
    const pattern = /\{\{\s*([^{}\s][^{}]*?)\s*\}\}/g;
    let match: RegExpExecArray | null;
    while ((match = pattern.exec(content)) !== null) {
      variables.add(match[1]);
    }
    return Array.from(variables);
  }

  private findFirstUnresolvedTemplateVariableRange(content: string): { start: number; end: number } | null {
    const match = /\{\{\s*([^{}\s][^{}]*?)\s*\}\}/.exec(content);
    if (!match) {
      return null;
    }
    return {
      start: match.index,
      end: match.index + match[0].length,
    };
  }

  private escapeHtml(value: string): string {
    return value
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  private updateOriginalBox(): void {
    if (this.originalBox) {
      this.originalBox.textContent = this.originalContent || '(无)';
    }
  }

  private updateHistoryList(): void {
    if (!this.historyContainer) return;
    this.historyContainer.innerHTML = '';

    if (this.historyRecords.length === 0) {
      const empty = document.createElement('div');
      empty.style.cssText = `
        color: #adb5bd;
        font-size: 13px;
        padding: 12px 8px;
        text-align: center;
      `;
      empty.textContent = '暂无历史记录';
      this.historyContainer.appendChild(empty);
      return;
    }

    for (const record of this.historyRecords.slice(0, 20)) {
      const item = document.createElement('div');
      item.style.cssText = `
        background: white;
        border-radius: 6px;
        padding: 10px;
        cursor: pointer;
        transition: all 0.15s ease;
        border: 1px solid #e9ecef;
      `;

      const date = new Date(record.timestamp);
      const timeStr = `${date.getMonth() + 1}/${date.getDate()} ${date.getHours().toString().padStart(2, '0')}:${date.getMinutes().toString().padStart(2, '0')}`;

      const preview = (record.enhancedContent || record.originalContent || '').substring(0, 50);

      item.innerHTML = `
        <div style="font-size: 11px; color: #adb5bd; margin-bottom: 4px;">${timeStr}</div>
        <div style="font-size: 13px; color: #495057; white-space: nowrap; overflow: hidden; text-overflow: ellipsis;">${preview || '(空)'}</div>
      `;

      item.addEventListener('mouseenter', () => {
        item.style.borderColor = '#667eea';
        item.style.boxShadow = '0 2px 6px rgba(102, 126, 234, 0.15)';
      });

      item.addEventListener('mouseleave', () => {
        item.style.borderColor = '#e9ecef';
        item.style.boxShadow = 'none';
      });

      item.addEventListener('click', () => {
        if (this.textarea) {
          this.textarea.value = record.enhancedContent || record.originalContent || '';
        }
        this.originalContent = record.originalContent || '';
        this.updateOriginalBox();
      });

      this.historyContainer.appendChild(item);
    }
  }

  private handleKeyDown(e: KeyboardEvent): void {
    // Handle Escape - keyCode 27 for compatibility with sabotaged events
    if (e.key === 'Escape' || e.keyCode === 27) {
      e.preventDefault();
      this.handleCancel();
      return;
    }

    // Handle Enter - check multiple ways for compatibility
    // Some scripts (like ia_security_v2.js) set e.key to undefined but e.keyCode still works
    const isEnter = e.key === 'Enter' || e.keyCode === 13 || e.code === 'Enter' || e.which === 13;
    const isComposing = e.isComposing || e.keyCode === 229 || e.which === 229;

    if (!isComposing && isEnter && !e.shiftKey && !e.ctrlKey && !e.metaKey && !e.altKey) {
      e.preventDefault();
      this.handleConfirm();
    }
  }

  private handleConfirm(): void {
    const content = this.textarea?.value || '';
    const unresolvedVariables = this.findUnresolvedTemplateVariables(content);
    if (unresolvedVariables.length > 0) {
      this.updateStatus(`请先替换变量：${unresolvedVariables.map((item) => `{{${item}}}`).join('、')}`);
      if (this.textarea) {
        const range = this.findFirstUnresolvedTemplateVariableRange(content);
        this.textarea.focus();
        if (range) {
          this.textarea.setSelectionRange(range.start, range.end);
          this.textarea.scrollTop = this.textarea.scrollHeight * (range.start / Math.max(content.length, 1));
        }
      }
      return;
    }
    document.removeEventListener('keydown', this.boundKeyDownHandler);
    if (content.trim()) {
      const handled = this.callbacks.onConfirm(content);
      if (handled === false) {
        this.updateStatus('内容没有成功写入页面输入框，请刷新页面后重试');
        this.textarea?.focus();
        return;
      }
    }
    this.hide();
  }

  private setRecallControlsDisabled(disabled: boolean): void {
    if (this.recallMemoryBtn) {
      this.recallMemoryBtn.disabled = disabled;
      this.recallMemoryBtn.style.opacity = disabled ? '0.7' : '1';
    }
    if (this.stockRecallSelect) {
      this.stockRecallSelect.disabled = disabled;
      this.stockRecallSelect.style.opacity = disabled ? '0.7' : '1';
    }
  }

  private async handleRecallMemoryClick(): Promise<void> {
    const currentContent = this.textarea?.value || '';
    if (!currentContent.trim()) {
      this.updateStatus('请先输入内容');
      return;
    }

    if (!this.callbacks.onRecallMemory) {
      this.updateStatus('记忆召回功能不可用');
      return;
    }

    this.setRecallControlsDisabled(true);
    if (this.recallMemoryBtn) {
      this.recallMemoryBtn.textContent = '⏳ 召回中...';
    }

    try {
      const enhanced = await this.callbacks.onRecallMemory(currentContent);
      if (this.textarea) {
        this.textarea.value = enhanced;
      }
      this.updateStatus('记忆召回完成');
    } catch (error) {
      console.error('[ConfirmDialog] Recall memory error:', error);
      this.updateStatus('记忆召回失败: ' + (error as Error).message);
    } finally {
      this.setRecallControlsDisabled(false);
      if (this.recallMemoryBtn) {
        this.recallMemoryBtn.textContent = '增强';
      }
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
    }
  }

  private async handleRecallStockClick(): Promise<void> {
    const currentContent = this.textarea?.value || '';
    if (!currentContent.trim()) {
      this.updateStatus('请先输入内容');
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
      return;
    }

    if (!this.callbacks.onRecallStock) {
      this.updateStatus('股票增强召回功能不可用');
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
      return;
    }

    this.setRecallControlsDisabled(true);
    this.updateStatus('股票增强召回中...');
    try {
      const enhanced = await this.callbacks.onRecallStock(currentContent);
      if (this.textarea) {
        this.textarea.value = enhanced;
      }
      this.updateStatus('股票增强召回完成');
    } catch (error) {
      console.error('[ConfirmDialog] Recall stock error:', error);
      this.updateStatus('股票增强召回失败: ' + (error as Error).message);
    } finally {
      this.setRecallControlsDisabled(false);
      if (this.recallMemoryBtn) {
        this.recallMemoryBtn.textContent = '增强';
      }
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
    }
  }

  private async handleRecallPortfolioClick(): Promise<void> {
    const currentContent = this.textarea?.value || '';
    if (!currentContent.trim()) {
      this.updateStatus('请先输入内容');
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
      return;
    }

    if (!this.callbacks.onRecallPortfolio) {
      this.updateStatus('股票持仓召回功能不可用');
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
      return;
    }

    this.setRecallControlsDisabled(true);
    this.updateStatus('股票持仓召回中...');
    try {
      const enhanced = await this.callbacks.onRecallPortfolio(currentContent);
      if (this.textarea) {
        this.textarea.value = enhanced;
      }
      this.updateStatus('股票持仓召回完成');
    } catch (error) {
      console.error('[ConfirmDialog] Recall portfolio error:', error);
      this.updateStatus('股票持仓召回失败: ' + (error as Error).message);
    } finally {
      this.setRecallControlsDisabled(false);
      if (this.recallMemoryBtn) {
        this.recallMemoryBtn.textContent = '增强';
      }
      if (this.stockRecallSelect) {
        this.stockRecallSelect.value = '';
      }
    }
  }

  private handleCancel(): void {
    document.removeEventListener('keydown', this.boundKeyDownHandler);
    this.callbacks.onCancel();
    this.hide();
  }

  updateStatus(message: string): void {
    if (this.statusElement) {
      this.statusElement.textContent = message;
      this.statusElement.style.color = /失败|不可用|未配置|超时|未匹配/.test(message) ? '#dc2626' : '#6c757d';
    }
  }

  isActive(): boolean {
    return this.overlay !== null;
  }
}

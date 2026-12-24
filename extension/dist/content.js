(function(){"use strict";class B{constructor(t){this.container=null,this.recallMemoryButton=null,this.targetElement=null,this.isAttached=!1,this.observer=null,this.boundPositionButton=()=>this.positionButtons(),this.callbacks=t}attach(t){this.targetElement=t,this.createButtons(),this.positionButtons(),this.startPositionObserver(),this.isAttached=!0}detach(){this.stopPositionObserver(),this.container&&(this.container.remove(),this.container=null),this.recallMemoryButton=null,this.targetElement=null,this.isAttached=!1}createButtons(){this.container||(this.container=document.createElement("div"),this.container.dataset.mcpPromptHelper="true",this.container.setAttribute("data-web-helper-owned","true"),this.container.setAttribute("data-web-helper-surface","action-button"),this.container.style.cssText=`
      position: fixed;
      z-index: 2147483647;
      display: flex;
      gap: 8px;
      align-items: center;
    `,this.recallMemoryButton=this.createButton("增强","linear-gradient(135deg, #667eea 0%, #764ba2 100%)","0 4px 12px rgba(102, 126, 234, 0.4)",()=>this.callbacks.onRecallMemory()),this.container.appendChild(this.recallMemoryButton),document.body.appendChild(this.container))}createButton(t,e,a,i){const s=document.createElement("button");return s.setAttribute("data-web-helper-action","enhance"),s.textContent=t,s.style.cssText=`
      background: ${e};
      color: white;
      border: none;
      border-radius: 20px;
      padding: 8px 16px;
      font-size: 13px;
      font-weight: 500;
      cursor: pointer;
      box-shadow: ${a};
      transition: all 0.2s ease;
      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
      white-space: nowrap;
    `,s.addEventListener("mouseenter",()=>{s.disabled||(s.style.transform="translateY(-2px)")}),s.addEventListener("mouseleave",()=>{s.style.transform="translateY(0)"}),s.addEventListener("click",o=>{o.preventDefault(),o.stopPropagation(),i()}),s}positionButtons(){if(!this.container||!this.targetElement)return;const t=this.targetElement.getBoundingClientRect();this.container.style.left=`${t.left+8}px`,this.container.style.top=`${t.top-44}px`}startPositionObserver(){this.stopPositionObserver(),this.observer=new ResizeObserver(this.boundPositionButton),this.targetElement&&this.observer.observe(this.targetElement),window.addEventListener("resize",this.boundPositionButton),window.addEventListener("scroll",this.boundPositionButton,!0)}stopPositionObserver(){this.observer&&(this.observer.disconnect(),this.observer=null),window.removeEventListener("resize",this.boundPositionButton),window.removeEventListener("scroll",this.boundPositionButton,!0)}isActive(){return this.isAttached}showLoading(){this.recallMemoryButton&&(this.recallMemoryButton.textContent="⏳ 处理中...",this.recallMemoryButton.disabled=!0,this.recallMemoryButton.style.opacity="0.7")}hideLoading(){this.recallMemoryButton&&(this.recallMemoryButton.textContent="增强",this.recallMemoryButton.disabled=!1,this.recallMemoryButton.style.opacity="1")}}const v=['[data-web-helper-owned="true"]',"[data-web-helper-surface]","[data-web-helper-dialog]","[data-web-helper-overlay]"].join(", ");function L(n){var a;const t=[];for(const i of n){const s=Array.from(document.querySelectorAll(i));for(const o of s)o instanceof HTMLElement&&!o.matches(':disabled, [readonly], [role="searchbox"]')&&!o.closest('[hidden], [aria-hidden="true"], [inert], [role="search"]')&&R(o)&&!C(o)&&t.push({element:o,selector:i})}return t.length===0?null:((a=t.filter(({element:i},s,o)=>o.findIndex(r=>r.element===i)===s).sort((i,s)=>T(s.element,s.selector)-T(i.element,i.selector))[0])==null?void 0:a.element)??null}function M(n){const t=n.getAttribute("contenteditable");return t!==null?t==="true"||t==="plaintext-only"||t==="":n.getAttribute("role")==="textbox"||n.getAttribute("role")==="searchbox"}function C(n){return n.matches(v)?!0:!!n.closest(v)}function R(n){const t=window.getComputedStyle(n);return t.display!=="none"&&t.visibility!=="hidden"&&t.opacity!=="0"&&n.offsetWidth>0&&n.offsetHeight>0}function T(n,t){var o;let e=0;const a=n.getBoundingClientRect(),i=[n.id,n.className,n.getAttribute("name")||"",n.getAttribute("placeholder")||"",n.getAttribute("aria-label")||"",n.getAttribute("data-testid")||"",t].join(" ").toLowerCase();if(C(n))return Number.NEGATIVE_INFINITY;n.closest('rich-textarea, input-area-v2, [data-testid="chat_input"], [data-testid="chat-input"]')&&(e+=480),n===document.activeElement&&(e+=200),n.matches('#prompt-textarea, [data-testid="prompt-textarea"]')&&(e+=520),i.includes("prompt-textarea")&&(e+=180),i.includes("data-testid")&&i.includes("prompt")&&(e+=160),i.includes("composer")&&(e+=120),i.includes("message")&&(e+=90),i.includes("chat")&&(e+=40),i.includes("search")&&(e-=160),i.includes("title")&&(e-=80),/(web-helper|上下文召回|待发送内容|原始内容|模板|增强|recall)/.test(i)&&(e-=1200),n.matches("textarea")&&(e+=80),M(n)&&(e+=70),n.closest("form")&&(e+=60),n.closest('[data-testid*="composer"], [class*="composer"], footer')&&(e+=80),(o=n.closest("form"))!=null&&o.querySelector('button[type="submit"], [data-testid="send-button"]')&&(e+=80),a.width>=300&&(e+=30),a.height>=24&&(e+=20);const s=window.innerHeight||document.documentElement.clientHeight||0;if(s>0){const r=a.top+a.height/2,c=Math.max(0,s-r)/s;e+=Math.round((1-c)*60),r>=s*.45&&(e+=50)}return e}class I{constructor(t){this.overlay=null,this.dialog=null,this.textarea=null,this.statusElement=null,this.originalBox=null,this.historyContainer=null,this.recallMemoryBtn=null,this.stockRecallSelect=null,this.templateCategoryInput=null,this.templateNameInput=null,this.templateCategorySelect=null,this.templateNameSelect=null,this.templateStatusElement=null,this.saveTemplateBtn=null,this.insertTemplateBtn=null,this.originalContent="",this.historyRecords=[],this.promptTemplates=[],this.promptTemplatesLoadPromise=null,this.promptTemplateSaveInFlight=!1,this.callbacks=t,this.boundKeyDownHandler=this.handleKeyDown.bind(this)}show(t,e,a=[]){this.originalContent=t,this.historyRecords=a,this.createDialog(),this.textarea&&(this.textarea.value=e),this.updateOriginalBox(),this.updateHistoryList()}hide(){this.overlay&&(document.removeEventListener("keydown",this.boundKeyDownHandler),this.overlay.remove(),this.overlay=null,this.dialog=null,this.textarea=null,this.statusElement=null,this.templateCategoryInput=null,this.templateNameInput=null,this.templateCategorySelect=null,this.templateNameSelect=null,this.templateStatusElement=null,this.saveTemplateBtn=null,this.insertTemplateBtn=null)}createDialog(){if(this.overlay)return;this.overlay=document.createElement("div"),this.overlay.setAttribute("data-web-helper-owned","true"),this.overlay.setAttribute("data-web-helper-surface","overlay"),this.overlay.setAttribute("data-web-helper-dialog","confirm"),this.overlay.style.cssText=`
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
    `,this.dialog=document.createElement("div"),this.dialog.setAttribute("data-web-helper-owned","true"),this.dialog.setAttribute("data-web-helper-surface","dialog"),this.dialog.setAttribute("data-web-helper-dialog","confirm"),this.dialog.style.cssText=`
      background: white;
      border-radius: 16px;
      box-shadow: 0 20px 60px rgba(0, 0, 0, 0.3);
      width: 95%;
      max-width: 1100px;
      max-height: 94vh;
      display: flex;
      flex-direction: column;
      overflow: hidden;
    `;const t=document.createElement("div");t.style.cssText=`
      padding: 20px 24px;
      border-bottom: 1px solid #e9ecef;
      display: flex;
      justify-content: space-between;
      align-items: center;
    `,t.innerHTML=`
      <div>
        <h2 style="margin: 0; font-size: 20px; font-weight: 600; color: #212529;">上下文召回</h2>
        <p style="margin: 4px 0 0; font-size: 13px; color: #6c757d;">可先增强内容、插入模板，再确认发送</p>
      </div>
    `;const e=document.createElement("button");e.innerHTML="×",e.style.cssText=`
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
    `,e.addEventListener("mouseenter",()=>{e.style.background="#e9ecef"}),e.addEventListener("mouseleave",()=>{e.style.background="#f8f9fa"}),e.addEventListener("click",()=>this.handleCancel()),t.appendChild(e),this.dialog.appendChild(t);const a=document.createElement("div");a.style.cssText=`
      padding: 20px 24px;
      flex: 1;
      overflow-y: auto;
      display: flex;
      gap: 16px;
      min-height: 0;
    `;const i=document.createElement("div");i.style.cssText=`
      flex: 1;
      display: flex;
      flex-direction: column;
      gap: 16px;
      min-width: 0;
    `;const s=document.createElement("div");s.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,s.textContent="原始内容",i.appendChild(s),this.originalBox=document.createElement("div"),this.originalBox.style.cssText=`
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
    `,this.originalBox.textContent=this.originalContent||"(无)",i.appendChild(this.originalBox);const o=document.createElement("div");o.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #667eea;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,o.textContent="待发送内容（可编辑）",i.appendChild(o),this.textarea=document.createElement("textarea"),this.textarea.setAttribute("data-web-helper-owned","true"),this.textarea.setAttribute("data-web-helper-surface","input"),this.textarea.setAttribute("data-web-helper-dialog","confirm"),this.textarea.style.cssText=`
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
    `,this.textarea.addEventListener("focus",()=>{this.textarea&&(this.textarea.style.borderColor="#667eea")}),this.textarea.addEventListener("blur",()=>{this.textarea&&(this.textarea.style.borderColor="#e9ecef")}),i.appendChild(this.textarea),a.appendChild(i);const r=document.createElement("div");r.style.cssText=`
      width: 260px;
      flex-shrink: 0;
      display: flex;
      flex-direction: column;
      gap: 12px;
    `;const c=document.createElement("div");c.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,c.textContent="Prompt 模板",r.appendChild(c),r.appendChild(this.createTemplatePanel());const m=document.createElement("div");m.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,m.textContent="历史记录",r.appendChild(m),this.historyContainer=document.createElement("div"),this.historyContainer.style.cssText=`
      background: #f8f9fa;
      border-radius: 8px;
      padding: 8px;
      max-height: 520px;
      overflow-y: auto;
      display: flex;
      flex-direction: column;
      gap: 6px;
    `,r.appendChild(this.historyContainer),a.appendChild(r),this.dialog.appendChild(a);const p=document.createElement("div");p.style.cssText=`
      padding: 16px 24px;
      border-top: 1px solid #e9ecef;
      display: flex;
      align-items: center;
      gap: 12px;
    `,this.statusElement=document.createElement("span"),this.statusElement.style.cssText=`
      flex: 1;
      font-size: 13px;
      color: #6c757d;
      min-height: 18px;
      line-height: 1.4;
      word-break: break-word;
    `,p.appendChild(this.statusElement);const h=document.createElement("button");h.textContent="恢复原文",h.style.cssText=`
      padding: 10px 16px;
      font-size: 14px;
      border: 1px solid #dee2e6;
      background: white;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `,h.addEventListener("mouseenter",()=>{h.style.background="#f8f9fa"}),h.addEventListener("mouseleave",()=>{h.style.background="white"}),h.addEventListener("click",()=>{this.textarea&&(this.textarea.value=this.originalContent)}),p.appendChild(h),this.recallMemoryBtn=document.createElement("button"),this.recallMemoryBtn.textContent="增强",this.recallMemoryBtn.style.cssText=`
      padding: 10px 16px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #10b981 0%, #059669 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
      transition: all 0.2s ease;
    `,this.recallMemoryBtn.addEventListener("mouseenter",()=>{this.recallMemoryBtn&&!this.recallMemoryBtn.disabled&&(this.recallMemoryBtn.style.transform="translateY(-1px)",this.recallMemoryBtn.style.boxShadow="0 4px 12px rgba(16, 185, 129, 0.4)")}),this.recallMemoryBtn.addEventListener("mouseleave",()=>{this.recallMemoryBtn&&(this.recallMemoryBtn.style.transform="translateY(0)",this.recallMemoryBtn.style.boxShadow="none")}),this.recallMemoryBtn.addEventListener("click",()=>this.handleRecallMemoryClick()),p.appendChild(this.recallMemoryBtn),this.stockRecallSelect=document.createElement("select"),this.stockRecallSelect.setAttribute("data-web-helper-action","recall-select"),this.stockRecallSelect.style.cssText=`
      padding: 10px 12px;
      font-size: 14px;
      border: 1px solid #d1d5db;
      background: white;
      color: #374151;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `,this.stockRecallSelect.innerHTML=`
      <option value="">召回...</option>
      <option value="stock">股票增强</option>
      <option value="portfolio">股票持仓</option>
    `,this.stockRecallSelect.addEventListener("change",()=>{var k;const f=((k=this.stockRecallSelect)==null?void 0:k.value)||"";if(f==="stock"){this.handleRecallStockClick();return}f==="portfolio"&&this.handleRecallPortfolioClick()}),p.appendChild(this.stockRecallSelect);const l=document.createElement("button");l.textContent="取消",l.style.cssText=`
      padding: 10px 20px;
      font-size: 14px;
      border: none;
      background: #f8f9fa;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `,l.addEventListener("mouseenter",()=>{l.style.background="#e9ecef"}),l.addEventListener("mouseleave",()=>{l.style.background="#f8f9fa"}),l.addEventListener("click",()=>this.handleCancel()),p.appendChild(l);const d=document.createElement("button");d.textContent="发送",d.style.cssText=`
      padding: 10px 24px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 600;
    `,d.addEventListener("mouseenter",()=>{d.style.transform="translateY(-1px)",d.style.boxShadow="0 4px 12px rgba(102, 126, 234, 0.4)"}),d.addEventListener("mouseleave",()=>{d.style.transform="translateY(0)",d.style.boxShadow="none"}),d.addEventListener("click",()=>this.handleConfirm()),p.appendChild(d),this.dialog.appendChild(p),this.overlay.appendChild(this.dialog),document.body.appendChild(this.overlay),this.loadPromptTemplates(),document.addEventListener("keydown",this.boundKeyDownHandler,!0),setTimeout(()=>{var f;(f=this.textarea)==null||f.focus()},50)}createTemplatePanel(){const t=document.createElement("div");t.style.cssText=`
      background: #f8f9fa;
      border-radius: 8px;
      padding: 10px;
      display: flex;
      flex-direction: column;
      gap: 8px;
      border: 1px solid #e9ecef;
    `,this.templateCategoryInput=this.createTemplateInput("分类"),this.templateNameInput=this.createTemplateInput("名称"),t.appendChild(this.templateCategoryInput),t.appendChild(this.templateNameInput),this.saveTemplateBtn=this.createTemplateButton("保存当前为模板","#2563eb","white"),this.saveTemplateBtn.addEventListener("click",()=>void this.handleSaveTemplate()),t.appendChild(this.saveTemplateBtn),this.templateStatusElement=document.createElement("div"),this.templateStatusElement.style.cssText=`
      min-height: 16px;
      font-size: 12px;
      line-height: 1.35;
      color: #6b7280;
      word-break: break-word;
    `,t.appendChild(this.templateStatusElement);const e=document.createElement("div");e.style.cssText="height: 1px; background: #e5e7eb; margin: 2px 0;",t.appendChild(e),this.templateCategorySelect=this.createTemplateSelect("选择分类"),this.templateNameSelect=this.createTemplateSelect("选择模板"),this.templateCategorySelect.addEventListener("change",()=>{this.renderTemplateNameOptions(),this.syncTemplateInputsFromSelection()}),this.templateNameSelect.addEventListener("change",()=>this.syncTemplateInputsFromSelection()),t.appendChild(this.templateCategorySelect),t.appendChild(this.templateNameSelect),this.insertTemplateBtn=this.createTemplateButton("插入到光标","#ffffff","#374151"),this.insertTemplateBtn.style.border="1px solid #d1d5db",this.insertTemplateBtn.addEventListener("click",()=>void this.handleInsertTemplate()),t.appendChild(this.insertTemplateBtn);const a=document.createElement("div");return a.style.cssText="font-size: 11px; color: #6b7280; line-height: 1.5;",a.textContent="模板变量使用 {{var}}，发送前必须替换完。",t.appendChild(a),t}createTemplateInput(t){const e=document.createElement("input");return e.placeholder=t,e.style.cssText=`
      width: 100%;
      box-sizing: border-box;
      padding: 8px 10px;
      border: 1px solid #d1d5db;
      border-radius: 6px;
      font-size: 13px;
      background: white;
    `,e}createTemplateSelect(t){const e=document.createElement("select");return e.style.cssText=`
      width: 100%;
      box-sizing: border-box;
      padding: 8px 10px;
      border: 1px solid #d1d5db;
      border-radius: 6px;
      font-size: 13px;
      background: white;
      color: #374151;
    `,e.innerHTML=`<option value="">${this.escapeHtml(t)}</option>`,e}createTemplateButton(t,e,a){const i=document.createElement("button");return i.type="button",i.textContent=t,i.style.cssText=`
      width: 100%;
      padding: 8px 10px;
      border: none;
      border-radius: 6px;
      background: ${e};
      color: ${a};
      cursor: pointer;
      font-size: 13px;
      font-weight: 600;
    `,i}async loadPromptTemplates(){if(this.promptTemplatesLoadPromise)return this.promptTemplatesLoadPromise;this.promptTemplatesLoadPromise=this.readPromptTemplates();try{await this.promptTemplatesLoadPromise}finally{this.promptTemplatesLoadPromise=null}}async readPromptTemplates(){if(!this.callbacks.onLoadPromptTemplates){this.promptTemplates=[],this.renderTemplateCategoryOptions();return}try{const t=await this.callbacks.onLoadPromptTemplates();this.promptTemplates=Array.isArray(t)?t.map(e=>this.normalizePromptTemplate(e)).filter(e=>!!e).sort((e,a)=>e.category.localeCompare(a.category)||e.name.localeCompare(a.name)):[],this.renderTemplateCategoryOptions()}catch(t){console.error("[ConfirmDialog] Load prompt templates error:",t),this.updateStatus("模板加载失败: "+t.message)}}normalizePromptTemplate(t){if(!t||typeof t!="object")return null;const e=t,a=String(e.category||"").trim(),i=String(e.name||"").trim(),s=String(e.content||"");return!a||!i||!s.trim()?null:{id:String(e.id||crypto.randomUUID()),category:a,name:i,content:s,updatedAt:Number(e.updatedAt||0)||Date.now()}}async handleSaveTemplate(){var i,s,o;if(this.promptTemplateSaveInFlight){this.updateTemplateStatus("模板正在保存中...","info");return}const t=((i=this.templateCategoryInput)==null?void 0:i.value.trim())||"",e=((s=this.templateNameInput)==null?void 0:s.value.trim())||"",a=((o=this.textarea)==null?void 0:o.value)||"";if(!t||!e){this.updateTemplateStatus("请填写模板分类和名称","error"),this.updateStatus("请填写模板分类和名称");return}if(!a.trim()){this.updateTemplateStatus("当前内容为空，不能保存模板","error"),this.updateStatus("当前内容为空，不能保存模板");return}this.promptTemplateSaveInFlight=!0,this.setTemplateControlsDisabled(!0),this.updateTemplateStatus("模板保存中...","info"),this.updateStatus("模板保存中...");try{await this.loadPromptTemplates();const r=this.getSelectedPromptTemplate(),c=this.promptTemplates.findIndex(l=>l.category===t&&l.name===e),m={id:(r==null?void 0:r.id)||(c>=0?this.promptTemplates[c].id:crypto.randomUUID()),category:t,name:e,content:a,updatedAt:Date.now()};if(!this.callbacks.onSavePromptTemplate)throw new Error("模板保存接口不可用");const p=await this.callbacks.onSavePromptTemplate(m);this.promptTemplates=Array.isArray(p)?p.map(l=>this.normalizePromptTemplate(l)).filter(l=>!!l).sort((l,d)=>l.category.localeCompare(d.category)||l.name.localeCompare(d.name)):this.promptTemplates,this.renderTemplateCategoryOptions(t),this.renderTemplateNameOptions(e);const h=r||c>=0?"模板已更新":"模板已保存";this.updateTemplateStatus(h,"success"),this.updateStatus(h)}catch(r){console.error("[ConfirmDialog] Save prompt template error:",r);const c="模板保存失败: "+r.message;this.updateTemplateStatus(c,"error"),this.updateStatus(c)}finally{this.promptTemplateSaveInFlight=!1,this.setTemplateControlsDisabled(!1)}}setTemplateControlsDisabled(t){this.templateCategoryInput&&(this.templateCategoryInput.disabled=t),this.templateNameInput&&(this.templateNameInput.disabled=t),this.saveTemplateBtn&&(this.saveTemplateBtn.disabled=t,this.saveTemplateBtn.textContent=t?"保存中...":"保存当前为模板",this.saveTemplateBtn.style.opacity=t?"0.75":"1",this.saveTemplateBtn.style.cursor=t?"not-allowed":"pointer")}updateTemplateStatus(t,e){if(!this.templateStatusElement)return;const a={info:"#6b7280",success:"#047857",error:"#b91c1c"};this.templateStatusElement.textContent=t,this.templateStatusElement.style.color=a[e]}renderTemplateCategoryOptions(t=""){if(!this.templateCategorySelect)return;const e=t||this.templateCategorySelect.value,a=Array.from(new Set(this.promptTemplates.map(i=>i.category))).sort();this.templateCategorySelect.innerHTML='<option value="">选择分类</option>';for(const i of a){const s=document.createElement("option");s.value=i,s.textContent=i,this.templateCategorySelect.appendChild(s)}e&&a.includes(e)&&(this.templateCategorySelect.value=e),this.renderTemplateNameOptions()}renderTemplateNameOptions(t=""){var o;if(!this.templateNameSelect)return;const e=((o=this.templateCategorySelect)==null?void 0:o.value)||"",a=t||this.templateNameSelect.value,i=this.promptTemplates.filter(r=>r.category===e);this.templateNameSelect.innerHTML='<option value="">选择模板</option>';for(const r of i){const c=document.createElement("option");c.value=r.id,c.textContent=r.name,this.templateNameSelect.appendChild(c)}const s=i.find(r=>r.name===a||r.id===a);s&&(this.templateNameSelect.value=s.id)}getSelectedPromptTemplate(){var e;const t=((e=this.templateNameSelect)==null?void 0:e.value)||"";return t&&this.promptTemplates.find(a=>a.id===t)||null}syncTemplateInputsFromSelection(){var e;const t=this.getSelectedPromptTemplate();if(!t){const a=((e=this.templateCategorySelect)==null?void 0:e.value)||"";this.templateCategoryInput&&a&&(this.templateCategoryInput.value=a);return}this.templateCategoryInput&&(this.templateCategoryInput.value=t.category),this.templateNameInput&&(this.templateNameInput.value=t.name),this.updateTemplateStatus(`已选择模板：${t.category} / ${t.name}`,"info")}async handleInsertTemplate(){await this.loadPromptTemplates();const t=this.getSelectedPromptTemplate();if(!t){this.updateStatus("请选择要插入的模板");return}this.syncTemplateInputsFromSelection(),this.insertTextAtCursor(t.content),this.updateStatus(`已插入模板：${t.category} / ${t.name}`)}insertTextAtCursor(t){if(!this.textarea)return;const e=this.textarea.selectionStart??this.textarea.value.length,a=this.textarea.selectionEnd??e,i=this.textarea.value.slice(0,e),s=this.textarea.value.slice(a);this.textarea.value=i+t+s;const o=e+t.length;this.textarea.focus(),this.textarea.setSelectionRange(o,o)}findUnresolvedTemplateVariables(t){const e=new Set,a=/\{\{\s*([^{}\s][^{}]*?)\s*\}\}/g;let i;for(;(i=a.exec(t))!==null;)e.add(i[1]);return Array.from(e)}findFirstUnresolvedTemplateVariableRange(t){const e=/\{\{\s*([^{}\s][^{}]*?)\s*\}\}/.exec(t);return e?{start:e.index,end:e.index+e[0].length}:null}escapeHtml(t){return t.replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;").replace(/"/g,"&quot;")}updateOriginalBox(){this.originalBox&&(this.originalBox.textContent=this.originalContent||"(无)")}updateHistoryList(){if(this.historyContainer){if(this.historyContainer.innerHTML="",this.historyRecords.length===0){const t=document.createElement("div");t.style.cssText=`
        color: #adb5bd;
        font-size: 13px;
        padding: 12px 8px;
        text-align: center;
      `,t.textContent="暂无历史记录",this.historyContainer.appendChild(t);return}for(const t of this.historyRecords.slice(0,20)){const e=document.createElement("div");e.style.cssText=`
        background: white;
        border-radius: 6px;
        padding: 10px;
        cursor: pointer;
        transition: all 0.15s ease;
        border: 1px solid #e9ecef;
      `;const a=new Date(t.timestamp),i=`${a.getMonth()+1}/${a.getDate()} ${a.getHours().toString().padStart(2,"0")}:${a.getMinutes().toString().padStart(2,"0")}`,s=(t.enhancedContent||t.originalContent||"").substring(0,50);e.innerHTML=`
        <div style="font-size: 11px; color: #adb5bd; margin-bottom: 4px;">${i}</div>
        <div style="font-size: 13px; color: #495057; white-space: nowrap; overflow: hidden; text-overflow: ellipsis;">${s||"(空)"}</div>
      `,e.addEventListener("mouseenter",()=>{e.style.borderColor="#667eea",e.style.boxShadow="0 2px 6px rgba(102, 126, 234, 0.15)"}),e.addEventListener("mouseleave",()=>{e.style.borderColor="#e9ecef",e.style.boxShadow="none"}),e.addEventListener("click",()=>{this.textarea&&(this.textarea.value=t.enhancedContent||t.originalContent||""),this.originalContent=t.originalContent||"",this.updateOriginalBox()}),this.historyContainer.appendChild(e)}}}handleKeyDown(t){if(t.key==="Escape"||t.keyCode===27){t.preventDefault(),this.handleCancel();return}const e=t.key==="Enter"||t.keyCode===13||t.code==="Enter"||t.which===13;!(t.isComposing||t.keyCode===229||t.which===229)&&e&&!t.shiftKey&&!t.ctrlKey&&!t.metaKey&&!t.altKey&&(t.preventDefault(),this.handleConfirm())}handleConfirm(){var a,i;const t=((a=this.textarea)==null?void 0:a.value)||"",e=this.findUnresolvedTemplateVariables(t);if(e.length>0){if(this.updateStatus(`请先替换变量：${e.map(s=>`{{${s}}}`).join("、")}`),this.textarea){const s=this.findFirstUnresolvedTemplateVariableRange(t);this.textarea.focus(),s&&(this.textarea.setSelectionRange(s.start,s.end),this.textarea.scrollTop=this.textarea.scrollHeight*(s.start/Math.max(t.length,1)))}return}if(document.removeEventListener("keydown",this.boundKeyDownHandler),t.trim()&&this.callbacks.onConfirm(t)===!1){this.updateStatus("内容没有成功写入页面输入框，请刷新页面后重试"),(i=this.textarea)==null||i.focus();return}this.hide()}setRecallControlsDisabled(t){this.recallMemoryBtn&&(this.recallMemoryBtn.disabled=t,this.recallMemoryBtn.style.opacity=t?"0.7":"1"),this.stockRecallSelect&&(this.stockRecallSelect.disabled=t,this.stockRecallSelect.style.opacity=t?"0.7":"1")}async handleRecallMemoryClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容");return}if(!this.callbacks.onRecallMemory){this.updateStatus("记忆召回功能不可用");return}this.setRecallControlsDisabled(!0),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="⏳ 召回中...");try{const a=await this.callbacks.onRecallMemory(t);this.textarea&&(this.textarea.value=a),this.updateStatus("记忆召回完成")}catch(a){console.error("[ConfirmDialog] Recall memory error:",a),this.updateStatus("记忆召回失败: "+a.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}async handleRecallStockClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}if(!this.callbacks.onRecallStock){this.updateStatus("股票增强召回功能不可用"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}this.setRecallControlsDisabled(!0),this.updateStatus("股票增强召回中...");try{const a=await this.callbacks.onRecallStock(t);this.textarea&&(this.textarea.value=a),this.updateStatus("股票增强召回完成")}catch(a){console.error("[ConfirmDialog] Recall stock error:",a),this.updateStatus("股票增强召回失败: "+a.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}async handleRecallPortfolioClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}if(!this.callbacks.onRecallPortfolio){this.updateStatus("股票持仓召回功能不可用"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}this.setRecallControlsDisabled(!0),this.updateStatus("股票持仓召回中...");try{const a=await this.callbacks.onRecallPortfolio(t);this.textarea&&(this.textarea.value=a),this.updateStatus("股票持仓召回完成")}catch(a){console.error("[ConfirmDialog] Recall portfolio error:",a),this.updateStatus("股票持仓召回失败: "+a.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}handleCancel(){document.removeEventListener("keydown",this.boundKeyDownHandler),this.callbacks.onCancel(),this.hide()}updateStatus(t){this.statusElement&&(this.statusElement.textContent=t,this.statusElement.style.color=/失败|不可用|未配置|超时|未匹配/.test(t)?"#dc2626":"#6c757d")}isActive(){return this.overlay!==null}}const P=new I({onConfirm:n=>{const t=w();return t?(D(t,n),!0):!1},onCancel:()=>{},onLoadPromptTemplates:()=>S(),onSavePromptTemplate:S});let x=[];function w(){return L(["#prompt-textarea",'[data-testid="prompt-textarea"]',"form textarea","textarea",'[contenteditable="true"]','[contenteditable="plaintext-only"]','[contenteditable=""]','[role="textbox"]:not(input)'])}function A(n){return n instanceof HTMLTextAreaElement?n.value:n.innerText}function D(n,t){var e;if(n.focus(),n instanceof HTMLTextAreaElement){const a=(e=Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype,"value"))==null?void 0:e.set;a==null||a.call(n,t)}else n.innerText=t;n.dispatchEvent(new InputEvent("input",{bubbles:!0,inputType:"insertText",data:t}))}async function S(n){const t=await chrome.runtime.sendMessage({action:"promptTemplates",save:n});if(t.error)throw new Error(t.error);return t.items}let u=null;const y=new B({onRecallMemory(){if(!(u!=null&&u.isConnected))return;const n=A(u);P.show(n,`请优化并改写以下 Prompt，保留原意，补充清晰的目标、上下文、约束和输出格式：

${n}`,x),x.unshift({id:crypto.randomUUID(),originalContent:n,enhancedContent:n,timestamp:Date.now()}),x.length=Math.min(x.length,20)}});function E(){const n=w();if(n===u){y.positionButtons();return}y.detach(),u=n,n&&y.attach(n)}let g=!1;function b(){g||(g=!0,requestAnimationFrame(()=>{g=!1,E()}))}new MutationObserver(n=>{n.some(t=>!(t.target instanceof Element&&t.target.closest("[data-web-helper-owned]")))&&b()}).observe(document.body,{childList:!0,subtree:!0,characterData:!0,attributeFilter:["class","style","hidden","aria-hidden","contenteditable","disabled","readonly"]}),window.addEventListener("resize",b),document.addEventListener("transitionend",b,!0),E()})();

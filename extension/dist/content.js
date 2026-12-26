(function(){"use strict";const D=['[data-web-helper-owned="true"]',"[data-web-helper-surface]","[data-web-helper-dialog]","[data-web-helper-overlay]"].join(", ");function z(a){var n;const t=[];for(const i of a){const o=Array.from(document.querySelectorAll(i));for(const r of o)r instanceof HTMLElement&&!r.matches(':disabled, [readonly], [role="searchbox"]')&&!r.closest('[hidden], [aria-hidden="true"], [inert], [role="search"]')&&K(r)&&!H(r)&&t.push({element:r,selector:i})}return t.length===0?null:((n=t.filter(({element:i},o,r)=>r.findIndex(l=>l.element===i)===o).sort((i,o)=>N(o.element,o.selector)-N(i.element,i.selector))[0])==null?void 0:n.element)??null}function U(a){const t=a.getAttribute("contenteditable");return t!==null?t==="true"||t==="plaintext-only"||t==="":a.getAttribute("role")==="textbox"||a.getAttribute("role")==="searchbox"}function H(a){return a.matches(D)?!0:!!a.closest(D)}function K(a){const t=window.getComputedStyle(a);return t.display!=="none"&&t.visibility!=="hidden"&&t.opacity!=="0"&&a.offsetWidth>0&&a.offsetHeight>0}function N(a,t){var r;let e=0;const n=a.getBoundingClientRect(),i=[a.id,a.className,a.getAttribute("name")||"",a.getAttribute("placeholder")||"",a.getAttribute("aria-label")||"",a.getAttribute("data-testid")||"",t].join(" ").toLowerCase();if(H(a))return Number.NEGATIVE_INFINITY;a.closest('rich-textarea, input-area-v2, [data-testid="chat_input"], [data-testid="chat-input"]')&&(e+=480),a===document.activeElement&&(e+=200),a.matches('#prompt-textarea, [data-testid="prompt-textarea"]')&&(e+=520),i.includes("prompt-textarea")&&(e+=180),i.includes("data-testid")&&i.includes("prompt")&&(e+=160),i.includes("composer")&&(e+=120),i.includes("message")&&(e+=90),i.includes("chat")&&(e+=40),i.includes("search")&&(e-=160),i.includes("title")&&(e-=80),/(web-helper|上下文召回|待发送内容|原始内容|模板|增强|recall)/.test(i)&&(e-=1200),a.matches("textarea")&&(e+=80),U(a)&&(e+=70),a.closest("form")&&(e+=60),a.closest('[data-testid*="composer"], [class*="composer"], footer')&&(e+=80),(r=a.closest("form"))!=null&&r.querySelector('button[type="submit"], [data-testid="send-button"]')&&(e+=80),n.width>=300&&(e+=30),n.height>=24&&(e+=20);const o=window.innerHeight||document.documentElement.clientHeight||0;if(o>0){const l=n.top+n.height/2,p=Math.max(0,o-l)/o;e+=Math.round((1-p)*60),l>=o*.45&&(e+=50)}return e}const q={chatgpt:{name:"ChatGPT",url:"https://chatgpt.com/"},gemini:{name:"Gemini",url:"https://gemini.google.com/app"},doubao:{name:"豆包",url:"https://www.doubao.com/chat/"}},V={chatgpt:{input:["#prompt-textarea",'[data-testid="prompt-textarea"]'],model:'[data-testid="model-switcher-dropdown-button"], button[aria-label*="model" i], button[aria-label*="模型"]',effort:'button[data-testid*="thinking"], button[aria-label*="thinking" i], button[aria-label*="思考"], button[aria-label*="推理"], button[aria-label*="reasoning" i]',send:'button[data-testid="send-button"], button#composer-submit-button'},gemini:{input:['rich-textarea [contenteditable="true"]','.ql-editor[contenteditable="true"]'],model:'button[data-test-id*="mode-switch"], button[data-test-id*="model-selector"], button.input-area-switch, bard-mode-switcher button, model-selector button, button[aria-label*="model" i], button[aria-label*="模型"]',effort:'button[data-test-id*="thinking"], button[aria-label*="思考"]',send:'button.send-button, button[aria-label="Send message"], button[aria-label="发送消息"]'},doubao:{input:['textarea[data-testid="chat_input_input"]','[data-testid="chat_input"] textarea','textarea[placeholder*="豆包"]','[data-slate-editor="true"]'],model:'[data-testid*="model_select"], [data-testid*="model-switch"], [data-testid*="model_switch"], button[aria-label*="模型"]',effort:'[data-testid*="deep_think"], [data-testid*="deepthink"], [data-testid*="thinking"], button[aria-label*="思考"]',send:'[data-testid="chat_input_send_button"], [data-testid="send_button"], button[aria-label="发送"]'}},S=a=>new Promise(t=>setTimeout(t,a)),B=a=>a.replace(/\s+/g," ").trim().toLowerCase(),L=a=>[a.innerText,a.getAttribute("aria-label"),a.title].filter(Boolean).map(t=>B(t)),b=a=>Array.from(document.querySelectorAll(a)).filter(t=>t.offsetWidth&&t.offsetHeight&&getComputedStyle(t).visibility!=="hidden"&&!t.closest("[hidden],[inert],[aria-hidden=true],[data-web-helper-owned]")&&!t.matches(":disabled,[aria-disabled=true]"));function T(a){return a.length===1?a[0]:void 0}function M(a,t){return L(a).includes(t)||Array.from(a.querySelectorAll("span,strong,div")).some(e=>e.offsetWidth&&B(e.innerText||"")===t)}async function Y(a,t){const e=V[a.site],n=new URL(q[a.site].url);function i(){if(Date.now()>a.deadline)throw Error("执行超时");const s=location.pathname.replace(/\/$/,""),d=s===n.pathname.replace(/\/$/,"")||a.site==="gemini"&&/^\/u\/\d+\/app$/.test(s)||a.site==="doubao"&&s==="/chat/new";if(location.origin!==n.origin||!d||location.search||location.hash||b('[data-message-author-role], user-query, [data-testid="message_content"]').length)throw Error("不是空白新会话，已停止");if(b('button, a[href*="login"], a[href*="accounts.google.com"]').some(x=>L(x).some(w=>/^(登录|登入|log in|sign in|登录或注册)$/.test(w))))throw Error("请先登录")}async function o(s,d,x=6e3){const w=Date.now()+x;do{i();const y=s();if(y)return y;await S(200)}while(Date.now()<w);throw Error(d)}const r=()=>z(e.input);await o(r,"找不到对话输入框，请检查登录状态",25e3),await S(800);const l=[];for(const s of["model","effort"]){if(!a[s])continue;const d=B(a[s]),x="无法确认"+(s==="model"?"模型":"推理档位")+"："+a[s],w=()=>T(b(e[s]))||T(b('button,[role="button"]').filter(g=>L(g).some(k=>(s==="model"?/^(chatgpt|gemini|豆包|切换模型|选择模型|select model)( |$)/:/^(深度思考|思考时间|思考时长|推理强度|thinking time|reasoning effort|standard|extended|heavy|light|标准|扩展)( |$)/).test(k)))),y=g=>g.matches("[aria-pressed],[aria-checked],[data-state=on],[data-state=off]"),I=()=>{const g=w();return!g||!M(g,d)||s==="effort"&&d==="深度思考"&&!y(g)?!1:!g.matches("[aria-pressed=false],[aria-checked=false],[data-state=off]")},C=await o(w,x);if(!I()){if(y(C)&&!M(C,d)||s==="effort"&&d==="深度思考"&&!y(C))throw Error(x);C.click(),y(C)||(await o(()=>T(b('[role=option],[role^=menuitem],[role=menu] button,[role=listbox] button,[data-testid^="model-switcher-"]:not([data-testid*="dropdown-button"]),.semi-select-option,.semi-dropdown-item').filter(k=>k!==C&&M(k,d))),x)).click(),await o(I,x)}l.push(I)}function p(){if(i(),!l.every(s=>s()))throw Error("模型或档位已改变")}p();const f=r();function u(s){if(s instanceof HTMLTextAreaElement)return s.value;const d=Array.from(s.children);return d.length&&d.length===s.childNodes.length&&d.every(x=>x.tagName==="P")?d.map(x=>x.textContent?x.innerText:"").join(`
`):s.innerText}if(!f||u(f).trim())throw Error("输入框不可用或已有草稿");if(f.focus(),f instanceof HTMLTextAreaElement)t(f,a.prompt);else if(!document.execCommand("insertText",!1,a.prompt))throw Error("编辑器拒绝写入");await S(400);const m=await o(()=>T(b(e.send)),"发送按钮不可用"),c=(await chrome.storage.local.get(a.key))[a.key];if(!(c!=null&&c.enabled)||c.revision!==a.revision)throw Error("计划已暂停或变更");p();const h=s=>s.replace(/\r\n/g,`
`).replace(/\u00a0/g," ").trim();if(r()!==f||h(u(f))!==h(a.prompt)||T(b(e.send))!==m)throw Error("输入内容或发送按钮变化，未发送");m.click();for(let s=0;s<25;s++){await S(200);const d=r();if(d&&!u(d).trim())return"已点击发送，输入框已清空"}return"已点击发送，结果待核对"}function W(a){let t=!1;chrome.runtime.onMessage.addListener((e,n,i)=>{if(!(n.id!==chrome.runtime.id||n.tab||t)){if(e.action==="planReady"){i(!0);return}if(e.action==="runPlan")return t=!0,Y(e,a).then(o=>i({status:o}),o=>i({status:o.message})),!0}})}class G{constructor(t){this.container=null,this.recallMemoryButton=null,this.targetElement=null,this.isAttached=!1,this.observer=null,this.boundPositionButton=()=>this.positionButtons(),this.callbacks=t}attach(t){this.targetElement=t,this.createButtons(),this.positionButtons(),this.startPositionObserver(),this.isAttached=!0}detach(){this.stopPositionObserver(),this.container&&(this.container.remove(),this.container=null),this.recallMemoryButton=null,this.targetElement=null,this.isAttached=!1}createButtons(){this.container||(this.container=document.createElement("div"),this.container.dataset.mcpPromptHelper="true",this.container.setAttribute("data-web-helper-owned","true"),this.container.setAttribute("data-web-helper-surface","action-button"),this.container.style.cssText=`
      position: fixed;
      z-index: 2147483647;
      display: flex;
      gap: 8px;
      align-items: center;
    `,this.recallMemoryButton=this.createButton("增强","linear-gradient(135deg, #667eea 0%, #764ba2 100%)","0 4px 12px rgba(102, 126, 234, 0.4)",()=>this.callbacks.onRecallMemory()),this.container.appendChild(this.recallMemoryButton),document.body.appendChild(this.container))}createButton(t,e,n,i){const o=document.createElement("button");return o.setAttribute("data-web-helper-action","enhance"),o.textContent=t,o.style.cssText=`
      background: ${e};
      color: white;
      border: none;
      border-radius: 20px;
      padding: 8px 16px;
      font-size: 13px;
      font-weight: 500;
      cursor: pointer;
      box-shadow: ${n};
      transition: all 0.2s ease;
      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
      white-space: nowrap;
    `,o.addEventListener("mouseenter",()=>{o.disabled||(o.style.transform="translateY(-2px)")}),o.addEventListener("mouseleave",()=>{o.style.transform="translateY(0)"}),o.addEventListener("click",r=>{r.preventDefault(),r.stopPropagation(),i()}),o}positionButtons(){if(!this.container||!this.targetElement)return;const t=this.targetElement.getBoundingClientRect();this.container.style.left=`${t.left+8}px`,this.container.style.top=`${t.top-44}px`}startPositionObserver(){this.stopPositionObserver(),this.observer=new ResizeObserver(this.boundPositionButton),this.targetElement&&this.observer.observe(this.targetElement),window.addEventListener("resize",this.boundPositionButton),window.addEventListener("scroll",this.boundPositionButton,!0)}stopPositionObserver(){this.observer&&(this.observer.disconnect(),this.observer=null),window.removeEventListener("resize",this.boundPositionButton),window.removeEventListener("scroll",this.boundPositionButton,!0)}isActive(){return this.isAttached}showLoading(){this.recallMemoryButton&&(this.recallMemoryButton.textContent="⏳ 处理中...",this.recallMemoryButton.disabled=!0,this.recallMemoryButton.style.opacity="0.7")}hideLoading(){this.recallMemoryButton&&(this.recallMemoryButton.textContent="增强",this.recallMemoryButton.disabled=!1,this.recallMemoryButton.style.opacity="1")}}class J{constructor(t){this.overlay=null,this.dialog=null,this.textarea=null,this.statusElement=null,this.originalBox=null,this.historyContainer=null,this.recallMemoryBtn=null,this.stockRecallSelect=null,this.templateCategoryInput=null,this.templateNameInput=null,this.templateCategorySelect=null,this.templateNameSelect=null,this.templateStatusElement=null,this.saveTemplateBtn=null,this.insertTemplateBtn=null,this.originalContent="",this.historyRecords=[],this.promptTemplates=[],this.promptTemplatesLoadPromise=null,this.promptTemplateSaveInFlight=!1,this.callbacks=t,this.boundKeyDownHandler=this.handleKeyDown.bind(this)}show(t,e,n=[]){this.originalContent=t,this.historyRecords=n,this.createDialog(),this.textarea&&(this.textarea.value=e),this.updateOriginalBox(),this.updateHistoryList()}hide(){this.overlay&&(document.removeEventListener("keydown",this.boundKeyDownHandler),this.overlay.remove(),this.overlay=null,this.dialog=null,this.textarea=null,this.statusElement=null,this.templateCategoryInput=null,this.templateNameInput=null,this.templateCategorySelect=null,this.templateNameSelect=null,this.templateStatusElement=null,this.saveTemplateBtn=null,this.insertTemplateBtn=null)}createDialog(){if(this.overlay)return;this.overlay=document.createElement("div"),this.overlay.setAttribute("data-web-helper-owned","true"),this.overlay.setAttribute("data-web-helper-surface","overlay"),this.overlay.setAttribute("data-web-helper-dialog","confirm"),this.overlay.style.cssText=`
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
    `,e.addEventListener("mouseenter",()=>{e.style.background="#e9ecef"}),e.addEventListener("mouseleave",()=>{e.style.background="#f8f9fa"}),e.addEventListener("click",()=>this.handleCancel()),t.appendChild(e),this.dialog.appendChild(t);const n=document.createElement("div");n.style.cssText=`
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
    `;const o=document.createElement("div");o.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,o.textContent="原始内容",i.appendChild(o),this.originalBox=document.createElement("div"),this.originalBox.style.cssText=`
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
    `,this.originalBox.textContent=this.originalContent||"(无)",i.appendChild(this.originalBox);const r=document.createElement("div");r.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #667eea;
      margin-bottom: 8px;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,r.textContent="待发送内容（可编辑）",i.appendChild(r),this.textarea=document.createElement("textarea"),this.textarea.setAttribute("data-web-helper-owned","true"),this.textarea.setAttribute("data-web-helper-surface","input"),this.textarea.setAttribute("data-web-helper-dialog","confirm"),this.textarea.style.cssText=`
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
    `,this.textarea.addEventListener("focus",()=>{this.textarea&&(this.textarea.style.borderColor="#667eea")}),this.textarea.addEventListener("blur",()=>{this.textarea&&(this.textarea.style.borderColor="#e9ecef")}),i.appendChild(this.textarea),n.appendChild(i);const l=document.createElement("div");l.style.cssText=`
      width: 260px;
      flex-shrink: 0;
      display: flex;
      flex-direction: column;
      gap: 12px;
    `;const p=document.createElement("div");p.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,p.textContent="Prompt 模板",l.appendChild(p),l.appendChild(this.createTemplatePanel());const f=document.createElement("div");f.style.cssText=`
      font-size: 12px;
      font-weight: 500;
      color: #6c757d;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    `,f.textContent="历史记录",l.appendChild(f),this.historyContainer=document.createElement("div"),this.historyContainer.style.cssText=`
      background: #f8f9fa;
      border-radius: 8px;
      padding: 8px;
      max-height: 520px;
      overflow-y: auto;
      display: flex;
      flex-direction: column;
      gap: 6px;
    `,l.appendChild(this.historyContainer),n.appendChild(l),this.dialog.appendChild(n);const u=document.createElement("div");u.style.cssText=`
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
    `,u.appendChild(this.statusElement);const m=document.createElement("button");m.textContent="恢复原文",m.style.cssText=`
      padding: 10px 16px;
      font-size: 14px;
      border: 1px solid #dee2e6;
      background: white;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `,m.addEventListener("mouseenter",()=>{m.style.background="#f8f9fa"}),m.addEventListener("mouseleave",()=>{m.style.background="white"}),m.addEventListener("click",()=>{this.textarea&&(this.textarea.value=this.originalContent)}),u.appendChild(m),this.recallMemoryBtn=document.createElement("button"),this.recallMemoryBtn.textContent="增强",this.recallMemoryBtn.style.cssText=`
      padding: 10px 16px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #10b981 0%, #059669 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
      transition: all 0.2s ease;
    `,this.recallMemoryBtn.addEventListener("mouseenter",()=>{this.recallMemoryBtn&&!this.recallMemoryBtn.disabled&&(this.recallMemoryBtn.style.transform="translateY(-1px)",this.recallMemoryBtn.style.boxShadow="0 4px 12px rgba(16, 185, 129, 0.4)")}),this.recallMemoryBtn.addEventListener("mouseleave",()=>{this.recallMemoryBtn&&(this.recallMemoryBtn.style.transform="translateY(0)",this.recallMemoryBtn.style.boxShadow="none")}),this.recallMemoryBtn.addEventListener("click",()=>this.handleRecallMemoryClick()),u.appendChild(this.recallMemoryBtn),this.stockRecallSelect=document.createElement("select"),this.stockRecallSelect.setAttribute("data-web-helper-action","recall-select"),this.stockRecallSelect.style.cssText=`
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
    `,this.stockRecallSelect.addEventListener("change",()=>{var d;const s=((d=this.stockRecallSelect)==null?void 0:d.value)||"";if(s==="stock"){this.handleRecallStockClick();return}s==="portfolio"&&this.handleRecallPortfolioClick()}),u.appendChild(this.stockRecallSelect);const c=document.createElement("button");c.textContent="取消",c.style.cssText=`
      padding: 10px 20px;
      font-size: 14px;
      border: none;
      background: #f8f9fa;
      color: #495057;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 500;
    `,c.addEventListener("mouseenter",()=>{c.style.background="#e9ecef"}),c.addEventListener("mouseleave",()=>{c.style.background="#f8f9fa"}),c.addEventListener("click",()=>this.handleCancel()),u.appendChild(c);const h=document.createElement("button");h.textContent="发送",h.style.cssText=`
      padding: 10px 24px;
      font-size: 14px;
      border: none;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      color: white;
      border-radius: 8px;
      cursor: pointer;
      font-weight: 600;
    `,h.addEventListener("mouseenter",()=>{h.style.transform="translateY(-1px)",h.style.boxShadow="0 4px 12px rgba(102, 126, 234, 0.4)"}),h.addEventListener("mouseleave",()=>{h.style.transform="translateY(0)",h.style.boxShadow="none"}),h.addEventListener("click",()=>this.handleConfirm()),u.appendChild(h),this.dialog.appendChild(u),this.overlay.appendChild(this.dialog),document.body.appendChild(this.overlay),this.loadPromptTemplates(),document.addEventListener("keydown",this.boundKeyDownHandler,!0),setTimeout(()=>{var s;(s=this.textarea)==null||s.focus()},50)}createTemplatePanel(){const t=document.createElement("div");t.style.cssText=`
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
    `,t.appendChild(this.templateStatusElement);const e=document.createElement("div");e.style.cssText="height: 1px; background: #e5e7eb; margin: 2px 0;",t.appendChild(e),this.templateCategorySelect=this.createTemplateSelect("选择分类"),this.templateNameSelect=this.createTemplateSelect("选择模板"),this.templateCategorySelect.addEventListener("change",()=>{this.renderTemplateNameOptions(),this.syncTemplateInputsFromSelection()}),this.templateNameSelect.addEventListener("change",()=>this.syncTemplateInputsFromSelection()),t.appendChild(this.templateCategorySelect),t.appendChild(this.templateNameSelect),this.insertTemplateBtn=this.createTemplateButton("插入到光标","#ffffff","#374151"),this.insertTemplateBtn.style.border="1px solid #d1d5db",this.insertTemplateBtn.addEventListener("click",()=>void this.handleInsertTemplate()),t.appendChild(this.insertTemplateBtn);const n=document.createElement("div");return n.style.cssText="font-size: 11px; color: #6b7280; line-height: 1.5;",n.textContent="模板变量使用 {{var}}，发送前必须替换完。",t.appendChild(n),t}createTemplateInput(t){const e=document.createElement("input");return e.placeholder=t,e.style.cssText=`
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
    `,e.innerHTML=`<option value="">${this.escapeHtml(t)}</option>`,e}createTemplateButton(t,e,n){const i=document.createElement("button");return i.type="button",i.textContent=t,i.style.cssText=`
      width: 100%;
      padding: 8px 10px;
      border: none;
      border-radius: 6px;
      background: ${e};
      color: ${n};
      cursor: pointer;
      font-size: 13px;
      font-weight: 600;
    `,i}async loadPromptTemplates(){if(this.promptTemplatesLoadPromise)return this.promptTemplatesLoadPromise;this.promptTemplatesLoadPromise=this.readPromptTemplates();try{await this.promptTemplatesLoadPromise}finally{this.promptTemplatesLoadPromise=null}}async readPromptTemplates(){if(!this.callbacks.onLoadPromptTemplates){this.promptTemplates=[],this.renderTemplateCategoryOptions();return}try{const t=await this.callbacks.onLoadPromptTemplates();this.promptTemplates=Array.isArray(t)?t.map(e=>this.normalizePromptTemplate(e)).filter(e=>!!e).sort((e,n)=>e.category.localeCompare(n.category)||e.name.localeCompare(n.name)):[],this.renderTemplateCategoryOptions()}catch(t){console.error("[ConfirmDialog] Load prompt templates error:",t),this.updateStatus("模板加载失败: "+t.message)}}normalizePromptTemplate(t){if(!t||typeof t!="object")return null;const e=t,n=String(e.category||"").trim(),i=String(e.name||"").trim(),o=String(e.content||"");return!n||!i||!o.trim()?null:{id:String(e.id||crypto.randomUUID()),category:n,name:i,content:o,updatedAt:Number(e.updatedAt||0)||Date.now()}}async handleSaveTemplate(){var i,o,r;if(this.promptTemplateSaveInFlight){this.updateTemplateStatus("模板正在保存中...","info");return}const t=((i=this.templateCategoryInput)==null?void 0:i.value.trim())||"",e=((o=this.templateNameInput)==null?void 0:o.value.trim())||"",n=((r=this.textarea)==null?void 0:r.value)||"";if(!t||!e){this.updateTemplateStatus("请填写模板分类和名称","error"),this.updateStatus("请填写模板分类和名称");return}if(!n.trim()){this.updateTemplateStatus("当前内容为空，不能保存模板","error"),this.updateStatus("当前内容为空，不能保存模板");return}this.promptTemplateSaveInFlight=!0,this.setTemplateControlsDisabled(!0),this.updateTemplateStatus("模板保存中...","info"),this.updateStatus("模板保存中...");try{await this.loadPromptTemplates();const l=this.getSelectedPromptTemplate(),p=this.promptTemplates.findIndex(c=>c.category===t&&c.name===e),f={id:(l==null?void 0:l.id)||(p>=0?this.promptTemplates[p].id:crypto.randomUUID()),category:t,name:e,content:n,updatedAt:Date.now()};if(!this.callbacks.onSavePromptTemplate)throw new Error("模板保存接口不可用");const u=await this.callbacks.onSavePromptTemplate(f);this.promptTemplates=Array.isArray(u)?u.map(c=>this.normalizePromptTemplate(c)).filter(c=>!!c).sort((c,h)=>c.category.localeCompare(h.category)||c.name.localeCompare(h.name)):this.promptTemplates,this.renderTemplateCategoryOptions(t),this.renderTemplateNameOptions(e);const m=l||p>=0?"模板已更新":"模板已保存";this.updateTemplateStatus(m,"success"),this.updateStatus(m)}catch(l){console.error("[ConfirmDialog] Save prompt template error:",l);const p="模板保存失败: "+l.message;this.updateTemplateStatus(p,"error"),this.updateStatus(p)}finally{this.promptTemplateSaveInFlight=!1,this.setTemplateControlsDisabled(!1)}}setTemplateControlsDisabled(t){this.templateCategoryInput&&(this.templateCategoryInput.disabled=t),this.templateNameInput&&(this.templateNameInput.disabled=t),this.saveTemplateBtn&&(this.saveTemplateBtn.disabled=t,this.saveTemplateBtn.textContent=t?"保存中...":"保存当前为模板",this.saveTemplateBtn.style.opacity=t?"0.75":"1",this.saveTemplateBtn.style.cursor=t?"not-allowed":"pointer")}updateTemplateStatus(t,e){if(!this.templateStatusElement)return;const n={info:"#6b7280",success:"#047857",error:"#b91c1c"};this.templateStatusElement.textContent=t,this.templateStatusElement.style.color=n[e]}renderTemplateCategoryOptions(t=""){if(!this.templateCategorySelect)return;const e=t||this.templateCategorySelect.value,n=Array.from(new Set(this.promptTemplates.map(i=>i.category))).sort();this.templateCategorySelect.innerHTML='<option value="">选择分类</option>';for(const i of n){const o=document.createElement("option");o.value=i,o.textContent=i,this.templateCategorySelect.appendChild(o)}e&&n.includes(e)&&(this.templateCategorySelect.value=e),this.renderTemplateNameOptions()}renderTemplateNameOptions(t=""){var r;if(!this.templateNameSelect)return;const e=((r=this.templateCategorySelect)==null?void 0:r.value)||"",n=t||this.templateNameSelect.value,i=this.promptTemplates.filter(l=>l.category===e);this.templateNameSelect.innerHTML='<option value="">选择模板</option>';for(const l of i){const p=document.createElement("option");p.value=l.id,p.textContent=l.name,this.templateNameSelect.appendChild(p)}const o=i.find(l=>l.name===n||l.id===n);o&&(this.templateNameSelect.value=o.id)}getSelectedPromptTemplate(){var e;const t=((e=this.templateNameSelect)==null?void 0:e.value)||"";return t&&this.promptTemplates.find(n=>n.id===t)||null}syncTemplateInputsFromSelection(){var e;const t=this.getSelectedPromptTemplate();if(!t){const n=((e=this.templateCategorySelect)==null?void 0:e.value)||"";this.templateCategoryInput&&n&&(this.templateCategoryInput.value=n);return}this.templateCategoryInput&&(this.templateCategoryInput.value=t.category),this.templateNameInput&&(this.templateNameInput.value=t.name),this.updateTemplateStatus(`已选择模板：${t.category} / ${t.name}`,"info")}async handleInsertTemplate(){await this.loadPromptTemplates();const t=this.getSelectedPromptTemplate();if(!t){this.updateStatus("请选择要插入的模板");return}this.syncTemplateInputsFromSelection(),this.insertTextAtCursor(t.content),this.updateStatus(`已插入模板：${t.category} / ${t.name}`)}insertTextAtCursor(t){if(!this.textarea)return;const e=this.textarea.selectionStart??this.textarea.value.length,n=this.textarea.selectionEnd??e,i=this.textarea.value.slice(0,e),o=this.textarea.value.slice(n);this.textarea.value=i+t+o;const r=e+t.length;this.textarea.focus(),this.textarea.setSelectionRange(r,r)}findUnresolvedTemplateVariables(t){const e=new Set,n=/\{\{\s*([^{}\s][^{}]*?)\s*\}\}/g;let i;for(;(i=n.exec(t))!==null;)e.add(i[1]);return Array.from(e)}findFirstUnresolvedTemplateVariableRange(t){const e=/\{\{\s*([^{}\s][^{}]*?)\s*\}\}/.exec(t);return e?{start:e.index,end:e.index+e[0].length}:null}escapeHtml(t){return t.replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;").replace(/"/g,"&quot;")}updateOriginalBox(){this.originalBox&&(this.originalBox.textContent=this.originalContent||"(无)")}updateHistoryList(){if(this.historyContainer){if(this.historyContainer.innerHTML="",this.historyRecords.length===0){const t=document.createElement("div");t.style.cssText=`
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
      `;const n=new Date(t.timestamp),i=`${n.getMonth()+1}/${n.getDate()} ${n.getHours().toString().padStart(2,"0")}:${n.getMinutes().toString().padStart(2,"0")}`,o=(t.enhancedContent||t.originalContent||"").substring(0,50);e.innerHTML=`
        <div style="font-size: 11px; color: #adb5bd; margin-bottom: 4px;">${i}</div>
        <div style="font-size: 13px; color: #495057; white-space: nowrap; overflow: hidden; text-overflow: ellipsis;">${o||"(空)"}</div>
      `,e.addEventListener("mouseenter",()=>{e.style.borderColor="#667eea",e.style.boxShadow="0 2px 6px rgba(102, 126, 234, 0.15)"}),e.addEventListener("mouseleave",()=>{e.style.borderColor="#e9ecef",e.style.boxShadow="none"}),e.addEventListener("click",()=>{this.textarea&&(this.textarea.value=t.enhancedContent||t.originalContent||""),this.originalContent=t.originalContent||"",this.updateOriginalBox()}),this.historyContainer.appendChild(e)}}}handleKeyDown(t){if(t.key==="Escape"||t.keyCode===27){t.preventDefault(),this.handleCancel();return}const e=t.key==="Enter"||t.keyCode===13||t.code==="Enter"||t.which===13;!(t.isComposing||t.keyCode===229||t.which===229)&&e&&!t.shiftKey&&!t.ctrlKey&&!t.metaKey&&!t.altKey&&(t.preventDefault(),this.handleConfirm())}handleConfirm(){var n,i;const t=((n=this.textarea)==null?void 0:n.value)||"",e=this.findUnresolvedTemplateVariables(t);if(e.length>0){if(this.updateStatus(`请先替换变量：${e.map(o=>`{{${o}}}`).join("、")}`),this.textarea){const o=this.findFirstUnresolvedTemplateVariableRange(t);this.textarea.focus(),o&&(this.textarea.setSelectionRange(o.start,o.end),this.textarea.scrollTop=this.textarea.scrollHeight*(o.start/Math.max(t.length,1)))}return}if(document.removeEventListener("keydown",this.boundKeyDownHandler),t.trim()&&this.callbacks.onConfirm(t)===!1){this.updateStatus("内容没有成功写入页面输入框，请刷新页面后重试"),(i=this.textarea)==null||i.focus();return}this.hide()}setRecallControlsDisabled(t){this.recallMemoryBtn&&(this.recallMemoryBtn.disabled=t,this.recallMemoryBtn.style.opacity=t?"0.7":"1"),this.stockRecallSelect&&(this.stockRecallSelect.disabled=t,this.stockRecallSelect.style.opacity=t?"0.7":"1")}async handleRecallMemoryClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容");return}if(!this.callbacks.onRecallMemory){this.updateStatus("记忆召回功能不可用");return}this.setRecallControlsDisabled(!0),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="⏳ 召回中...");try{const n=await this.callbacks.onRecallMemory(t);this.textarea&&(this.textarea.value=n),this.updateStatus("记忆召回完成")}catch(n){console.error("[ConfirmDialog] Recall memory error:",n),this.updateStatus("记忆召回失败: "+n.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}async handleRecallStockClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}if(!this.callbacks.onRecallStock){this.updateStatus("股票增强召回功能不可用"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}this.setRecallControlsDisabled(!0),this.updateStatus("股票增强召回中...");try{const n=await this.callbacks.onRecallStock(t);this.textarea&&(this.textarea.value=n),this.updateStatus("股票增强召回完成")}catch(n){console.error("[ConfirmDialog] Recall stock error:",n),this.updateStatus("股票增强召回失败: "+n.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}async handleRecallPortfolioClick(){var e;const t=((e=this.textarea)==null?void 0:e.value)||"";if(!t.trim()){this.updateStatus("请先输入内容"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}if(!this.callbacks.onRecallPortfolio){this.updateStatus("股票持仓召回功能不可用"),this.stockRecallSelect&&(this.stockRecallSelect.value="");return}this.setRecallControlsDisabled(!0),this.updateStatus("股票持仓召回中...");try{const n=await this.callbacks.onRecallPortfolio(t);this.textarea&&(this.textarea.value=n),this.updateStatus("股票持仓召回完成")}catch(n){console.error("[ConfirmDialog] Recall portfolio error:",n),this.updateStatus("股票持仓召回失败: "+n.message)}finally{this.setRecallControlsDisabled(!1),this.recallMemoryBtn&&(this.recallMemoryBtn.textContent="增强"),this.stockRecallSelect&&(this.stockRecallSelect.value="")}}handleCancel(){document.removeEventListener("keydown",this.boundKeyDownHandler),this.callbacks.onCancel(),this.hide()}updateStatus(t){this.statusElement&&(this.statusElement.textContent=t,this.statusElement.style.color=/失败|不可用|未配置|超时|未匹配/.test(t)?"#dc2626":"#6c757d")}isActive(){return this.overlay!==null}}const Q=new J({onConfirm:a=>{const t=$();return t?(O(t,a),!0):!1},onCancel:()=>{},onLoadPromptTemplates:()=>F(),onSavePromptTemplate:F});let E=[];function $(){return z(["#prompt-textarea",'[data-testid="prompt-textarea"]',"form textarea","textarea",'[contenteditable="true"]','[contenteditable="plaintext-only"]','[contenteditable=""]','[role="textbox"]:not(input)'])}function X(a){return a instanceof HTMLTextAreaElement?a.value:a.innerText}function O(a,t){var e;if(a.focus(),a instanceof HTMLTextAreaElement){const n=(e=Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype,"value"))==null?void 0:e.set;n==null||n.call(a,t)}else a.innerText=t;a.dispatchEvent(new InputEvent("input",{bubbles:!0,inputType:"insertText",data:t}))}async function F(a){const t=await chrome.runtime.sendMessage({action:"promptTemplates",save:a});if(t.error)throw new Error(t.error);return t.items}let v=null;const R=new G({onRecallMemory(){if(!(v!=null&&v.isConnected))return;const a=X(v);Q.show(a,`请优化并改写以下 Prompt，保留原意，补充清晰的目标、上下文、约束和输出格式：

${a}`,E),E.unshift({id:crypto.randomUUID(),originalContent:a,enhancedContent:a,timestamp:Date.now()}),E.length=Math.min(E.length,20)}});function _(){const a=$();if(a===v){R.positionButtons();return}R.detach(),v=a,a&&R.attach(a)}let A=!1;function P(){A||(A=!0,requestAnimationFrame(()=>{A=!1,_()}))}new MutationObserver(a=>{a.some(t=>!(t.target instanceof Element&&t.target.closest("[data-web-helper-owned]")))&&P()}).observe(document.body,{childList:!0,subtree:!0,characterData:!0,attributeFilter:["class","style","hidden","aria-hidden","contenteditable","disabled","readonly"]}),window.addEventListener("resize",P),document.addEventListener("transitionend",P,!0),_(),W(O)})();

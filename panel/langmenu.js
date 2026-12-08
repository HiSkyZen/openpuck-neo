import { $ } from './util.js';

// The language picker in the top bar: a button with the translate icon that opens a list. The native
// <select id="languageSelect"> stays (hidden) as the single source of truth, which i18n.js fills and listens to.
// Icon: Lucide "languages", ISC license (https://lucide.dev/license).
const LANG_ICON = '<svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m5 8 6 6"/><path d="m4 14 6-6 2-3"/><path d="M2 5h12"/><path d="M7 2h1"/><path d="m22 22-5-10-5 10"/><path d="M14 18h6"/></svg>';

export function initLangMenu(){
  const sel = $("#languageSelect"), btn = $("#langBtn"), list = $("#langList");
  btn.insertAdjacentHTML("afterbegin", LANG_ICON);
  const label = btn.querySelector(".lang-cur");
  const close = () => { list.classList.add("hide"); btn.setAttribute("aria-expanded", "false"); };
  // keep the open list inside the viewport: on a narrow phone the button can sit left of the list's width, and
  // the right-aligned list then ran off the left edge
  const place = () => {
    if(list.classList.contains("hide")) return;
    list.style.position = "fixed"; list.style.right = "auto";
    const b = btn.getBoundingClientRect(), w = list.offsetWidth, vw = document.documentElement.clientWidth;
    list.style.left = Math.max(8, Math.min(b.right - w, vw - w - 8)) + "px";
    list.style.top = (b.bottom + 6) + "px";
    list.style.maxHeight = Math.max(120, window.innerHeight - b.bottom - 14) + "px";
  };
  window.addEventListener("resize", place);
  window.addEventListener("scroll", place, {passive:true});
  const render = () => {
    list.textContent = "";
    for(const o of sel.options){
      const it = document.createElement("button");
      it.type = "button"; it.className = "lang-opt"; it.setAttribute("role", "menuitemradio");
      it.setAttribute("aria-checked", o.value === sel.value ? "true" : "false");
      it.dataset.i18nSkip = ""; it.textContent = o.textContent; it.lang = o.value;
      it.onclick = () => { close(); if(sel.value !== o.value){ sel.value = o.value; sel.dispatchEvent(new Event("change")); } btn.focus(); };
      list.appendChild(it);
    }
    const cur = sel.options[sel.selectedIndex];
    label.textContent = cur ? cur.textContent : "";
  };
  btn.onclick = e => {
    e.stopPropagation();
    if(!list.classList.contains("hide")) return close();
    render(); list.classList.remove("hide"); btn.setAttribute("aria-expanded", "true"); place();
    const on = list.querySelector('[aria-checked="true"]') || list.firstChild; if(on) on.focus();
  };
  list.addEventListener("keydown", e => {
    const items = [...list.children], i = items.indexOf(document.activeElement);
    if(e.key === "Escape"){ close(); btn.focus(); e.preventDefault(); }
    else if(e.key === "ArrowDown"){ items[(i + 1) % items.length].focus(); e.preventDefault(); }
    else if(e.key === "ArrowUp"){ items[(i - 1 + items.length) % items.length].focus(); e.preventDefault(); }
  });
  document.addEventListener("click", e => { if(!list.contains(e.target)) close(); });
  document.addEventListener("languagechange", render);
  render();
}

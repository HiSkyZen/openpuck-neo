// A setting whose only choices are on and off is the panel's on/off button, not a list.
//
// The <select> stays as the control the rest of the panel talks to, hidden: code sets select.value and listens for
// "change", and the values it carries (and so what the puck and a backup store) are the select's own. The button
// mirrors it: a value set from code repaints it, so does disabling or hiding the select, and a press picks the
// other option and fires "change" on the select.
const valueDesc = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value");

export function makeOnOff(sel, onValue = 1){
  const on = String(onValue);
  const b = document.createElement("button"); b.type = "button"; b.className = "onoff";
  const cur = () => valueDesc.get.call(sel);
  const paint = () => {
    const v = cur() === on;
    b.textContent = v ? "on" : "off";
    b.classList.toggle("active", v);
    b.disabled = sel.disabled;
    b.classList.toggle("hide", sel.classList.contains("hide"));
  };
  Object.defineProperty(sel, "value", { configurable: true, get: cur, set(v){ valueDesc.set.call(sel, v); paint(); } });
  b.onclick = () => {
    if(sel.disabled) return;
    const next = [...sel.options].find(o => o.value !== cur());
    if(!next) return;
    valueDesc.set.call(sel, next.value);
    paint();
    sel.dispatchEvent(new Event("change", {bubbles: true}));
  };
  new MutationObserver(paint).observe(sel, {attributes: true, attributeFilter: ["disabled", "class"]});
  sel.style.display = "none";
  sel.after(b);
  paint();
  return b;
}

// A number box with − and + beside it, for settings with a long run of evenly spaced values (strengths in 2%
// steps): typing the number is quicker than finding it in a list of 250.
//
// The <input> stays the control the rest of the panel talks to: code sets input.value, and listens for "change",
// which fires once per new value: when the typed number is committed (Enter or leaving the box), and shortly after
// the last press of −/+ or an arrow key, so holding a button sends one write rather than one per step. Before any
// other listener sees it the value is snapped to the step and clamped to the range; a box left empty or holding
// something that is not a number goes back to the last value. While a press is waiting to be sent the box counts
// as held (util.js held()), so a status poll does not put the old value back.
const STEP_COMMIT_MS = 400, REPEAT_DELAY_MS = 400, REPEAT_MS = 70;

export function makeStepper(input, {min, max, step = 1, unit = "%", label = "", dflt} = {}){
  input.type = "number";
  input.inputMode = "numeric";
  input.min = min; input.max = max; input.step = step;
  input.classList.add("stepper-in");
  if(label) input.setAttribute("aria-label", label);
  if(dflt !== undefined) input.title = "Default: " + dflt + unit;
  const snap = v => Math.min(max, Math.max(min, min + Math.round((v - min) / step) * step));
  // the plain value property, past the override at the end that tracks values set from code
  const desc = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value");
  const raw = () => desc.get.call(input), put = v => desc.set.call(input, v);
  let committed = raw() === "" ? (dflt !== undefined ? dflt : min) : snap(+raw());
  put(committed);

  const box = document.createElement("span"); box.className = "stepper";
  input.replaceWith(box);
  const mk = (txt, dir) => {
    const b = document.createElement("button"); b.type = "button"; b.className = "stepper-btn"; b.textContent = txt;
    b.setAttribute("aria-label", dir < 0 ? "Decrease" : "Increase");
    b.tabIndex = -1; // the box itself takes the arrow keys
    return b;
  };
  const dec = mk("−", -1), inc = mk("+", 1);
  const u = document.createElement("span"); u.className = "stepper-unit"; u.textContent = unit;
  box.append(dec, input, u, inc);

  let timer = 0;
  const fire = () => { clearTimeout(timer); timer = 0; delete input.dataset.pending; input.dispatchEvent(new Event("change", {bubbles: true})); };
  const bump = n => {
    if(input.disabled) return;
    const cur = raw() === "" || isNaN(+raw()) ? committed : +raw();
    const v = snap(cur + n * step);
    if(raw() !== "" && v === +raw()) return;
    put(v);
    input.dataset.pending = "1";
    clearTimeout(timer); timer = setTimeout(fire, STEP_COMMIT_MS);
  };
  // first in line: whatever listens after this sees a valid value, and only a new one
  input.addEventListener("change", e => {
    const t = raw().trim();
    const v = t === "" || isNaN(+t) ? committed : snap(+t);
    put(v);
    if(v === committed){ e.stopImmediatePropagation(); return; }
    committed = v;
  });
  input.addEventListener("keydown", e => {
    const big = e.shiftKey ? 10 : 1;
    if(e.key === "ArrowUp"){ e.preventDefault(); bump(big); }
    else if(e.key === "ArrowDown"){ e.preventDefault(); bump(-big); }
    else if(e.key === "PageUp"){ e.preventDefault(); bump(10); }
    else if(e.key === "PageDown"){ e.preventDefault(); bump(-10); }
    else if(e.key === "Enter"){ e.preventDefault(); fire(); }
    else if(e.key === "Escape"){ clearTimeout(timer); timer = 0; delete input.dataset.pending; put(committed); }
  });
  input.addEventListener("blur", () => { if(timer) fire(); });
  // a wheel over an unfocused box scrolls the page, never the value
  input.addEventListener("wheel", e => { if(document.activeElement === input) e.preventDefault(); }, {passive: false});
  // press and hold steps on, faster than clicking
  for(const [b, n] of [[dec, -1], [inc, 1]]){
    let hold = 0;
    const stop = () => { clearTimeout(hold); clearInterval(hold); hold = 0; };
    b.addEventListener("pointerdown", e => {
      if(e.button !== 0 || input.disabled) return;
      e.preventDefault();
      bump(n);
      hold = setTimeout(() => { hold = setInterval(() => bump(n), REPEAT_MS); }, REPEAT_DELAY_MS);
    });
    for(const ev of ["pointerup", "pointerleave", "pointercancel"]) b.addEventListener(ev, stop);
    // keyboard and assistive-technology activation (no pointer)
    b.addEventListener("click", e => { if(e.detail === 0) bump(n); });
  }
  // the buttons follow the box when code disables it
  new MutationObserver(() => { dec.disabled = inc.disabled = input.disabled; }).observe(input, {attributes: true, attributeFilter: ["disabled"]});
  // a value set from code (a status poll) is the new baseline
  Object.defineProperty(input, "value", {
    get: raw,
    set(v){ put(v); if(v !== "" && !isNaN(+v)) committed = snap(+v); },
  });
  return box;
}

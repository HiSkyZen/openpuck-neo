import { $ } from './util.js';
import { setField } from './protocol.js';
import { makeOnOff } from './onoff.js';

// ---- DirectInput trackpad centering (Advanced page; firmware blob p[255], fields 234 / 235) ----
// bit 7 of the byte = the firmware has the settings; bit 0 = center when the finger lifts, bit 1 = center on a click.
export const DI_PAD_FIELD0 = 234;
const IDS = ["advDiLift", "advDiClick"];

// the two setting bits of a status blob, or null on firmware without them
export const diPadFlags = p => (p[0] >= 31 && p.length > 253 && (p[253] & 0x80)) ? (p[253] & 3) : null;

export function dinputApply(p) {
  const v = diPadFlags(p);
  $("#advDiCard").classList.toggle("hide", v === null);
  IDS.forEach((id, i) => { $("#" + id).value = v === null ? 0 : (v >> i) & 1; });
}

export function initDinput() {
  IDS.forEach((id, i) => {
    const s = $("#" + id);
    makeOnOff(s);
    s.onchange = () => setField(DI_PAD_FIELD0 + i, +s.value);
  });
}

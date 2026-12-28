// ---- the impulse trigger tones: one profile's record (firmware impulse_tone.h ImpToneCfg, 17 bytes) ----
// No page and no puck here: imptone.js draws it and sends it, backup.js stores it, tests/impulse_tone checks it
// against the firmware.
export const IMP_LEN = 17, IMP_PROFILES = 3, IMP_RANGES = 4;
export const IMP_HZ = [40, 250], IMP_LEVEL = [-9, 12], IMP_LFO = [0, 60];
// the level is a signed byte
const s8 = v => v > 127 ? v - 256 : v;

export const impDefaults = () => ({level: 9, curve: 0, lfo: [20, 40], depth: 200,
  ranges: [[160, 175], [200, 220]], splits: [50]});

export function impParse(b){
  const n = b[5];
  return {level: s8(b[0]), curve: b[1], lfo: [b[2], b[3]], depth: b[4],
    ranges: [...Array(n).keys()].map(i => [b[6 + 2 * i], b[7 + 2 * i]]), splits: Array.from(b.slice(14, 14 + n - 1))};
}
export function impBytes(c){
  const b = new Array(IMP_LEN).fill(0);
  b[0] = c.level & 0xff; b[1] = c.curve; b[2] = c.lfo[0]; b[3] = c.lfo[1]; b[4] = c.depth; b[5] = c.ranges.length;
  c.ranges.forEach((r, i) => { b[6 + 2 * i] = r[0]; b[7 + 2 * i] = r[1]; });
  c.splits.forEach((s, i) => { b[14 + i] = s; });
  return b;
}
// the firmware's impToneValid(), for a record out of a backup file
export function impValid(b){
  if(!Array.isArray(b) || b.length !== IMP_LEN || !b.every(v => Number.isInteger(v) && v >= 0 && v <= 255)) return false;
  const n = b[5], level = s8(b[0]);
  if(level < IMP_LEVEL[0] || level > IMP_LEVEL[1] || b[1] > 1 || b[2] > b[3] || b[3] > IMP_LFO[1] || n < 1 || n > IMP_RANGES) return false;
  for(let i = 0, start = 0; i < IMP_RANGES; i++){
    const lo = b[6 + 2 * i], hi = b[7 + 2 * i];
    if(i >= n){ if(lo || hi || b[13 + i]) return false; continue; }
    if(lo < IMP_HZ[0] || lo > hi || hi > IMP_HZ[1]) return false;
    if(!i) continue;
    if(b[13 + i] <= start || b[13 + i] > 99) return false;
    start = b[13 + i];
  }
  return true;
}
// Moves one end of a [low, high] pair; the other end is pushed along, so the pair stays ordered.
export function impSetEnd(pair, end, v){
  pair[end] = v;
  if(pair[0] > pair[1]) pair[1 - end] = v;
}
// where range i + 1 may start: between the starts of its neighbours
export const impSplitLimits = (c, i) => [(i ? c.splits[i - 1] : 0) + 1, (i + 1 < c.splits.length ? c.splits[i + 1] : 100) - 1];
export function impSetSplit(c, i, v){
  const [lo, hi] = impSplitLimits(c, i);
  c.splits[i] = Math.min(hi, Math.max(lo, v));
}
// Another range: the one that covers the most strength is cut in two halves, which play what it played until one
// of them is moved. Returns the new range's index, or -1 when there is no room.
export function impAddRange(c){
  if(c.ranges.length >= IMP_RANGES) return -1;
  const edge = [0, ...c.splits, 100];
  let at = 0;
  for(let i = 1; i < c.ranges.length; i++) if(edge[i + 1] - edge[i] >= edge[at + 1] - edge[at]) at = i;
  const [lo, hi] = c.ranges[at], mid = Math.floor((lo + hi) / 2);
  c.ranges.splice(at, 1, [lo, mid], [mid, hi]);
  c.splits.splice(at, 0, Math.floor((edge[at] + edge[at + 1]) / 2));
  return at + 1;
}
// The range before takes over the strengths of a removed one (the first range's go to the second).
export function impRemoveRange(c, i){
  if(c.ranges.length < 2) return false;
  c.ranges.splice(i, 1);
  c.splits.splice(i ? i - 1 : 0, 1);
  return true;
}
// A record for a backup from before the tones: the defaults, at the level the firmware's own update step gives the
// old impulse strength (impToneLevelFromGain)
export function impFromGain(gain){
  const c = impDefaults();
  c.level -= [0, 12, 6, 2][gain] || 0;
  return impBytes(c);
}

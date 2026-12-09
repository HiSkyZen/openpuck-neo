#include "binds.h"
#include <string.h>

BindsCfg g_binds;

// Per slot and rule: is a macro playing, which one, at which step, since when.
struct MacroRun {
	bool run;
	uint8_t idx, step;
	uint32_t stepStartMs;
};
static MacroRun g_run[NSLOT][BINDS_RULES];
// per slot: the rules whose buttons were held on the previous call (rising-edge detection), and the table
// they belong to (a change of table starts clean)
static uint16_t g_prevOn[NSLOT];
static uint8_t g_prevTable[NSLOT];
// per slot and rule: when a held repeating wheel code notches next
static uint32_t g_wheelNextMs[NSLOT][BINDS_RULES];

void bindsResetRuntime()
{
	memset(g_run, 0, sizeof g_run);
	memset(g_prevOn, 0, sizeof g_prevOn);
	memset(g_prevTable, 0xFF, sizeof g_prevTable);
	memset(g_wheelNextMs, 0, sizeof g_wheelNextMs);
}

static void ruleClear(BindRule &r)
{
	memset(&r, 0, sizeof r);
	r.src[0] = r.src[1] = BINDS_SRC_NONE;
}

void bindsInitDefaults(BindsCfg &c)
{
	memset(&c, 0, sizeof c);
	for (int t = 0; t < BINDS_TYPES; t++)
		for (int k = 0; k < BINDS_RULES; k++)
			ruleClear(c.rule[t][k]);
}

static bool sourceOk(uint8_t s)
{
	return s < RS_COUNT && remapSourceTb(s) != 0;
}

// the one set of range rules for an action
static bool actionValid(uint8_t type, uint8_t arg, uint32_t mask, BindAction &a)
{
	switch (type) {
	case BA_COMBO:
		if (mask & CHORD_BACK4)
			return false;
		a.arg = 0;
		a.mask = mask;
		break;
	case BA_MACRO:
		// the arg is the remap.h macro slot code 128+idx, so a remap target and a
		// binds action name the same macro
		if (arg < REMAP_CODE_MACRO_BASE ||
		    arg >= REMAP_CODE_MACRO_BASE + BINDS_MACROS)
			return false;
		a.arg = arg;
		a.mask = 0;
		break;
	case BA_KEY:
		if (arg < BINDS_KEY_MIN || arg > BINDS_KEY_MAX || (mask >> 8))
			return false;
		a.arg = arg;
		a.mask = mask;
		break;
	case BA_MOUSE:
		if (arg < 1 || arg > BMO_MAX)
			return false;
		a.arg = arg;
		a.mask = 0;
		break;
	default:
		return false;
	}
	a.type = type;
	return true;
}

bool bindsSetRule(BindsCfg &c, uint8_t t, uint8_t idx, uint8_t src0,
		  uint8_t src1, uint8_t type, uint8_t arg, uint32_t mask)
{
	if (t >= BINDS_TYPES || idx >= BINDS_RULES)
		return false;
	if (type == BA_NONE) {
		ruleClear(c.rule[t][idx]);
		return true;
	}
	if (!sourceOk(src0) ||
	    (src1 != BINDS_SRC_NONE && (!sourceOk(src1) || src1 == src0)))
		return false;
	BindRule r;
	ruleClear(r);
	if (!actionValid(type, arg, mask, r.act))
		return false;
	// a two-button bind is kept in one order, so the same pair is the same bind
	if (src1 != BINDS_SRC_NONE && src1 < src0) {
		const uint8_t s = src0;
		src0 = src1;
		src1 = s;
	}
	r.src[0] = src0;
	r.src[1] = src1;
	c.rule[t][idx] = r;
	return true;
}

static int ruleIndex(const BindsCfg &c, uint8_t t, uint8_t src0, uint8_t src1)
{
	if (src1 != BINDS_SRC_NONE && src1 < src0) {
		const uint8_t s = src0;
		src0 = src1;
		src1 = s;
	}
	for (int k = 0; k < BINDS_RULES; k++) {
		const BindRule &r = c.rule[t][k];
		if (r.act.type != BA_NONE && r.src[0] == src0 &&
		    r.src[1] == src1)
			return k;
	}
	return -1;
}

const BindRule *bindsFind(const BindsCfg &c, uint8_t t, uint8_t src0,
			  uint8_t src1)
{
	if (t >= BINDS_TYPES)
		return nullptr;
	const int k = ruleIndex(c, t, src0, src1);
	return k < 0 ? nullptr : &c.rule[t][k];
}

bool bindsSetAction(BindsCfg &c, uint8_t t, uint8_t source, uint8_t type,
		    uint8_t arg, uint32_t mask)
{
	if (t >= BINDS_TYPES || !sourceOk(source))
		return false;
	int k = ruleIndex(c, t, source, BINDS_SRC_NONE);
	if (k < 0) {
		if (type == BA_NONE)
			return true;
		for (k = 0; k < BINDS_RULES; k++)
			if (c.rule[t][k].act.type == BA_NONE)
				break;
		if (k == BINDS_RULES)
			return false;
	}
	return bindsSetRule(c, t, (uint8_t)k, source, BINDS_SRC_NONE, type, arg,
			    mask);
}

bool bindsSetMacro(BindsCfg &c, uint8_t idx, const MacroStep *steps, uint8_t n)
{
	if (idx >= BINDS_MACROS || n > BINDS_STEPS || (n && !steps))
		return false;
	MacroDef &m = c.macro[idx];
	for (int k = 0; k < n; k++)
		if (steps[k].mask & CHORD_BACK4)
			return false;
	memset(&m, 0, sizeof m);
	m.count = n;
	for (int k = 0; k < n; k++)
		m.step[k] = steps[k];
	return true;
}

// Advance a running macro to nowMs; clears run once it has played out. uint32 subtraction keeps it wrap-safe.
static void macroAdvance(MacroRun &r, const MacroDef &m, uint32_t nowMs)
{
	while (r.run) {
		if (r.step >= m.count) {
			r.run = false;
			break;
		}
		uint32_t dur = m.step[r.step].ms;
		if ((uint32_t)(nowMs - r.stepStartMs) < dur)
			break;
		r.stepStartMs += dur;
		r.step++;
	}
}

// Add the KEY / MOUSE action `a` of one rule to kbm.
static void kbmAdd(BindsKbm &k, const BindAction &a, bool rising, bool held,
		   uint32_t nowMs, uint32_t &wheelNext)
{
	if (a.type == BA_KEY) {
		if (!held)
			return;
		k.mods |= (uint8_t)a.mask;
		for (int n = 0; n < BINDS_KEYS_MAX; n++) {
			if (k.keys[n] == a.arg)
				return;
			if (!k.keys[n]) {
				k.keys[n] = a.arg;
				return;
			}
		}
		return;
	}
	if (a.arg <= BMO_FORWARD) {
		if (held)
			k.buttons |= (uint8_t)(1u << (a.arg - 1));
		return;
	}
	const int8_t dir =
		(a.arg == BMO_WHEEL_UP || a.arg == BMO_WHEEL_UP_REP) ? 1 : -1;
	const bool rep = a.arg >= BMO_WHEEL_UP_REP;
	bool notch = rising;
	if (rising)
		wheelNext = nowMs + BINDS_WHEEL_REPEAT_MS;
	else if (rep && held && (int32_t)(nowMs - wheelNext) >= 0) {
		notch = true;
		// from now, not from the missed tick: no burst after a gap in the reports
		wheelNext = nowMs + BINDS_WHEEL_REPEAT_MS;
	}
	if (notch && k.wheel > -127 && k.wheel < 127)
		k.wheel = (int8_t)(k.wheel + dir);
}

static uint32_t ruleBits(const BindRule &r)
{
	uint32_t b = remapSourceTb(r.src[0]);
	if (r.src[1] != BINDS_SRC_NONE)
		b |= remapSourceTb(r.src[1]);
	return b;
}

uint32_t bindsApply(uint8_t slot, uint32_t raw, uint8_t etype, uint32_t nowMs,
		    BindsKbm *kbm)
{
	if (kbm)
		memset(kbm, 0, sizeof *kbm);
	if (etype >= BINDS_TYPES || slot >= NSLOT)
		return raw;
	// The full modifier chord passes through untouched: the chord / gesture detection in rf_link.cpp
	// and shortcutHostButtons() must see the raw paddle state while it is held.
	const bool chord = (raw & CHORD_BACK4) == CHORD_BACK4;
	if (g_prevTable[slot] != etype) {
		g_prevTable[slot] = etype;
		g_prevOn[slot] = 0;
	}
	const BindRule *rules = g_binds.rule[etype];

	// which binds are held: two-button binds first, and the buttons they hold are not a one-button bind's
	uint16_t on = 0;
	uint32_t taken = 0;
	for (int k = 0; k < BINDS_RULES; k++) {
		const BindRule &r = rules[k];
		if (r.act.type == BA_NONE || r.src[1] == BINDS_SRC_NONE)
			continue;
		const uint32_t b = ruleBits(r);
		if ((raw & b) == b) {
			on |= (uint16_t)(1u << k);
			taken |= b;
		}
	}
	for (int k = 0; k < BINDS_RULES; k++) {
		const BindRule &r = rules[k];
		if (r.act.type == BA_NONE || r.src[1] != BINDS_SRC_NONE)
			continue;
		const uint32_t b = ruleBits(r);
		if ((raw & b) && !(taken & b))
			on |= (uint16_t)(1u << k);
	}
	if (chord)
		on = 0;
	const uint16_t rising = on & (uint16_t)~g_prevOn[slot];
	g_prevOn[slot] = on;

	uint32_t out = raw;
	for (int k = 0; k < BINDS_RULES; k++) {
		const BindRule &r = rules[k];
		const BindAction &a = r.act;
		MacroRun &run = g_run[slot][k];
		const bool held = on & (1u << k), up = rising & (1u << k);
		if (a.type == BA_MACRO && !run.run && up &&
		    g_binds.macro[a.arg - REMAP_CODE_MACRO_BASE].count) {
			run.run = true;
			run.idx = (uint8_t)(a.arg - REMAP_CODE_MACRO_BASE);
			run.step = 0;
			run.stepStartMs = nowMs;
		}
		if (run.run) {
			// a started macro finishes even if the bind was changed or released meanwhile
			const MacroDef &m = g_binds.macro[run.idx];
			macroAdvance(run, m, nowMs);
			if (run.run && !chord)
				out |= m.step[run.step].mask & ~CHORD_BACK4;
		}
		if (chord || a.type == BA_NONE)
			continue;
		// a one-button bind always keeps its button; a two-button bind only while both are held
		const uint32_t b = ruleBits(r);
		if (r.src[1] == BINDS_SRC_NONE || held)
			out &= ~b;
		if (a.type == BA_COMBO) {
			if (held)
				out |= a.mask & ~CHORD_BACK4;
		} else if ((a.type == BA_KEY || a.type == BA_MOUSE) && kbm) {
			kbmAdd(*kbm, a, up, held, nowMs,
			       g_wheelNextMs[slot][k]);
		}
	}
	return out;
}

// ---- blob ----
static void put32(uint8_t *&p, uint32_t v)
{
	*p++ = (uint8_t)v;
	*p++ = (uint8_t)(v >> 8);
	*p++ = (uint8_t)(v >> 16);
	*p++ = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *&p)
{
	uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		     ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	p += 4;
	return v;
}
static uint16_t sum16(const uint8_t *p, size_t n)
{
	uint16_t s = 0;
	while (n--)
		s = (uint16_t)(s + *p++);
	return s;
}

size_t bindsSerialize(const BindsCfg &c, uint8_t *buf, size_t cap)
{
	if (cap < BINDS_BLOB_BYTES)
		return 0;
	uint8_t *p = buf;
	*p++ = BINDS_MAGIC;
	*p++ = BINDS_VERSION;
	*p++ = (uint8_t)(BINDS_PAYLOAD_BYTES & 0xFF);
	*p++ = (uint8_t)(BINDS_PAYLOAD_BYTES >> 8);
	const uint8_t *payload = p;
	for (int t = 0; t < BINDS_TYPES; t++)
		for (int k = 0; k < BINDS_RULES; k++) {
			const BindRule &r = c.rule[t][k];
			*p++ = r.src[0];
			*p++ = r.src[1];
			*p++ = r.act.type;
			*p++ = r.act.arg;
			put32(p, r.act.mask);
		}
	for (int m = 0; m < BINDS_MACROS; m++) {
		*p++ = c.macro[m].flags;
		*p++ = c.macro[m].count;
		for (int k = 0; k < BINDS_STEPS; k++) {
			put32(p, c.macro[m].step[k].mask);
			*p++ = (uint8_t)c.macro[m].step[k].ms;
			*p++ = (uint8_t)(c.macro[m].step[k].ms >> 8);
		}
	}
	for (int m = 0; m < PRESS_MODES; m++)
		for (int k = 0; k < 3; k++)
			*p++ = c.pressure[m][k];
	uint16_t s = sum16(payload, BINDS_PAYLOAD_BYTES);
	*p++ = (uint8_t)s;
	*p++ = (uint8_t)(s >> 8);
	return BINDS_BLOB_BYTES;
}

// the macros and the pressure setting, the same in versions 3 and 4
static bool tailRead(BindsCfg &t, const uint8_t *p)
{
	for (int m = 0; m < BINDS_MACROS; m++) {
		MacroDef &d = t.macro[m];
		d.flags = *p++;
		d.count = *p++;
		if (d.flags || d.count > BINDS_STEPS)
			return false;
		for (int k = 0; k < BINDS_STEPS; k++) {
			d.step[k].mask = get32(p);
			// paddle bits would feed the mode chord
			if (d.step[k].mask & CHORD_BACK4)
				return false;
			d.step[k].ms = (uint16_t)(p[0] | (p[1] << 8));
			p += 2;
		}
	}
	for (int m = 0; m < PRESS_MODES; m++)
		for (int k = 0; k < 3; k++) {
			uint8_t v = *p++;
			if (!pressureFieldValid((uint8_t)m, (uint8_t)k, v))
				return false;
			t.pressure[m][k] = v;
		}
	return true;
}

bool bindsDeserialize(BindsCfg &c, const uint8_t *buf, size_t len)
{
	if (!buf || len < 4 || buf[0] != BINDS_MAGIC)
		return false;
	const bool v3 = buf[1] == BINDS_VERSION_V3;
	const bool v4 = buf[1] == BINDS_VERSION_V4;
	const bool v5 = buf[1] == BINDS_VERSION_V5;
	const size_t payLen = v3 ? BINDS_PAYLOAD_BYTES_V3 :
			      v4 ? BINDS_PAYLOAD_BYTES_V4 :
			      v5 ? BINDS_PAYLOAD_BYTES_V5 :
				   BINDS_PAYLOAD_BYTES;
	if ((!v3 && !v4 && !v5 && buf[1] != BINDS_VERSION) ||
	    len != 4 + payLen + 2 ||
	    (size_t)(buf[2] | (buf[3] << 8)) != payLen)
		return false;
	const uint8_t *payload = buf + 4;
	if (sum16(payload, payLen) !=
	    (uint16_t)(payload[payLen] | (payload[payLen + 1] << 8)))
		return false;
	BindsCfg t;
	bindsInitDefaults(t);
	const uint8_t *p = payload;
	if (v3) {
		// one action per source: each bound one becomes a one-button bind of its type, in source order
		for (int e = 0; e < ET_COUNT; e++) {
			uint8_t n = 0;
			for (int s = 0; s < RS_COUNT; s++) {
				const uint8_t type = p[0], arg = p[1];
				p += 2;
				const uint32_t mask = get32(p);
				if (type == BA_NONE)
					continue;
				// more bound sources than rules: the rest are dropped
				if (n < BINDS_RULES &&
				    !bindsSetRule(t, (uint8_t)e, n++,
						  (uint8_t)s, BINDS_SRC_NONE,
						  type, arg, mask))
					return false;
			}
		}
	} else {
		// version 4 lacks the Xbox Series X and GameCube tables, version 5 the GameCube one: they start empty
		const int tables = v4 ? (ET_COUNT + 1) :
				   v5 ? (ET_COUNT + 2) :
					BINDS_TYPES;
		for (int e = 0; e < tables; e++)
			for (int k = 0; k < BINDS_RULES; k++) {
				const uint8_t s0 = p[0], s1 = p[1], type = p[2],
					      arg = p[3];
				p += 4;
				const uint32_t mask = get32(p);
				if (type == BA_NONE) {
					// an unused rule is stored cleared
					if (s0 != BINDS_SRC_NONE ||
					    s1 != BINDS_SRC_NONE || arg || mask)
						return false;
					continue;
				}
				// the setter holds the one set of range rules; a pair is stored in order
				if (!bindsSetRule(t, (uint8_t)e, (uint8_t)k, s0,
						  s1, type, arg, mask) ||
				    t.rule[e][k].src[0] != s0)
					return false;
			}
	}
	if (!tailRead(t, p))
		return false;
	c = t;
	return true;
}

bool bindsLoad(BindsCfg &c, const uint8_t *buf, size_t len)
{
	if (bindsDeserialize(c, buf, len))
		return true;
	bindsInitDefaults(c);
	return false;
}

// ---- WebUSB chunk transfer ----
uint8_t bindsReadChunk(const BindsCfg &c, uint8_t idx, uint8_t *scratch,
		       uint8_t *out)
{
	if (idx >= BINDS_CHUNKS ||
	    !bindsSerialize(c, scratch, BINDS_BLOB_BYTES))
		return 0;
	size_t off = (size_t)idx * BINDS_CHUNK;
	size_t n = BINDS_BLOB_BYTES - off;
	if (n > BINDS_CHUNK)
		n = BINDS_CHUNK;
	memcpy(out, scratch + off, n);
	return (uint8_t)n;
}

bool bindsStageChunk(BindsStage &st, uint8_t idx, const uint8_t *data,
		     uint8_t len)
{
	size_t off = (size_t)idx * BINDS_CHUNK;
	if (idx == 0)
		st.staged = 0;
	if (len == 0 || len > BINDS_CHUNK || off != st.staged ||
	    off + len > BINDS_BLOB_BYTES)
		return false;
	memcpy(st.buf + off, data, len);
	st.staged = (uint16_t)(off + len);
	return true;
}

bool bindsStageCommit(BindsStage &st, BindsCfg &c)
{
	if (st.staged != BINDS_BLOB_BYTES ||
	    !bindsDeserialize(c, st.buf, st.staged)) {
		st.staged = 0;
		return false;
	}
	st.staged = 0;
	return true;
}

// ---- live-state frame body ----
void bindsLiveBody(uint8_t *o, uint32_t raw, uint32_t out, uint8_t lt,
		   uint8_t rt, const int16_t sticks[4], uint8_t profile,
		   uint8_t slot, uint8_t etype, uint8_t linked, uint8_t batt,
		   uint8_t battState, uint8_t hostByte)
{
	for (int k = 0; k < 4; k++)
		o[k] = (uint8_t)(raw >> (8 * k));
	for (int k = 0; k < 4; k++)
		o[4 + k] = (uint8_t)(out >> (8 * k));
	o[8] = lt;
	o[9] = rt;
	for (int k = 0; k < 4; k++) {
		o[10 + k * 2] = (uint8_t)sticks[k];
		o[11 + k * 2] = (uint8_t)((uint16_t)sticks[k] >> 8);
	}
	o[18] = profile;
	o[19] = slot;
	o[20] = etype;
	o[21] = linked;
	o[22] = batt;
	o[23] = battState;
	o[24] = hostByte;
}

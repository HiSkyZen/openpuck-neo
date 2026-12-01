#include "binds.h"
#include <string.h>

BindsCfg g_binds;

// Per slot and source: is a macro playing, which one, at which step, since when.
struct MacroRun {
	bool run;
	uint8_t idx, step;
	uint32_t stepStartMs;
};
static MacroRun g_run[NSLOT][RS_COUNT];
// button word of the previous call (rising-edge detection)
static uint32_t g_prev[NSLOT];
// per slot and source: when a held repeating wheel code notches next
static uint32_t g_wheelNextMs[NSLOT][RS_COUNT];

void bindsResetRuntime()
{
	memset(g_run, 0, sizeof g_run);
	memset(g_prev, 0, sizeof g_prev);
	memset(g_wheelNextMs, 0, sizeof g_wheelNextMs);
}

void bindsInitDefaults(BindsCfg &c)
{
	memset(&c, 0, sizeof c);
}

bool bindsSetAction(BindsCfg &c, uint8_t etype, uint8_t source, uint8_t type,
		    uint8_t arg, uint32_t mask)
{
	if (etype >= ET_COUNT || source >= RS_COUNT)
		return false;
	BindAction &a = c.act[etype][source];
	switch (type) {
	case BA_NONE:
		a.arg = 0;
		a.mask = 0;
		break;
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

// Add the KEY / MOUSE action `a` of one source to kbm.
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

uint32_t bindsApply(uint8_t slot, uint32_t raw, uint8_t etype, uint32_t nowMs,
		    BindsKbm *kbm)
{
	if (kbm)
		memset(kbm, 0, sizeof *kbm);
	if (etype >= ET_COUNT || slot >= NSLOT)
		return raw;
	const uint32_t rising = raw & ~g_prev[slot];
	g_prev[slot] = raw;
	// The full modifier chord passes through untouched: the chord / gesture detection in rf_link.cpp
	// and shortcutHostButtons() must see the raw paddle state while it is held.
	const bool chord = (raw & CHORD_BACK4) == CHORD_BACK4;

	uint32_t out = raw;
	for (int s = 0; s < RS_COUNT; s++) {
		const uint32_t bit = remapSourceTb((uint8_t)s);
		if (!bit)
			continue;
		const BindAction &a = g_binds.act[etype][s];
		MacroRun &r = g_run[slot][s];
		if (a.type == BA_MACRO && !r.run && !chord && (rising & bit) &&
		    g_binds.macro[a.arg - REMAP_CODE_MACRO_BASE].count) {
			r.run = true;
			r.idx = (uint8_t)(a.arg - REMAP_CODE_MACRO_BASE);
			r.step = 0;
			r.stepStartMs = nowMs;
		}
		if (r.run) {
			// a started macro finishes even if the source was re-bound or released meanwhile
			const MacroDef &m = g_binds.macro[r.idx];
			macroAdvance(r, m, nowMs);
			if (r.run && !chord)
				out |= m.step[r.step].mask & ~CHORD_BACK4;
		}
		if (chord)
			continue;
		if (a.type == BA_COMBO) {
			out &= ~bit;
			if (raw & bit)
				out |= a.mask & ~CHORD_BACK4;
		} else if (a.type == BA_MACRO) {
			out &= ~bit;
		} else if (a.type == BA_KEY || a.type == BA_MOUSE) {
			out &= ~bit;
			if (kbm)
				kbmAdd(*kbm, a, rising & bit, raw & bit, nowMs,
				       g_wheelNextMs[slot][s]);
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
	for (int e = 0; e < ET_COUNT; e++)
		for (int s = 0; s < RS_COUNT; s++) {
			const BindAction &x = c.act[e][s];
			*p++ = x.type;
			*p++ = x.arg;
			put32(p, x.mask);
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

bool bindsDeserialize(BindsCfg &c, const uint8_t *buf, size_t len)
{
	if (!buf || len != BINDS_BLOB_BYTES || buf[0] != BINDS_MAGIC ||
	    buf[1] != BINDS_VERSION ||
	    (buf[2] | (buf[3] << 8)) != BINDS_PAYLOAD_BYTES)
		return false;
	const uint8_t *payload = buf + 4;
	if (sum16(payload, BINDS_PAYLOAD_BYTES) !=
	    (uint16_t)(payload[BINDS_PAYLOAD_BYTES] |
		       (payload[BINDS_PAYLOAD_BYTES + 1] << 8)))
		return false;
	BindsCfg t;
	memset(&t, 0, sizeof t);
	const uint8_t *p = payload;
	for (int e = 0; e < ET_COUNT; e++)
		for (int s = 0; s < RS_COUNT; s++) {
			uint8_t type = p[0], arg = p[1];
			p += 2;
			uint32_t mask = get32(p);
			// the setter holds the one set of range rules
			if (!bindsSetAction(t, (uint8_t)e, (uint8_t)s, type,
					    arg, mask))
				return false;
		}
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

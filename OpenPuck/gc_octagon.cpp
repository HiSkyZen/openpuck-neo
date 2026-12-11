// gc_octagon.cpp -- see gc_octagon.h. Pure logic: no Arduino, no globals beyond the constants.
#include "gc_octagon.h"
#include <math.h>

// full deflection at 90 % of the pad's half-width on each axis: the outer 10 % is the margin a finger can push
// past the gate's edge (what Edge Haptics feels)
const GcoPadCal kGcoPadCal = { 0.0f, 0.0f, 32767.0f * 0.90f, 32767.0f * 0.90f };

static const float kInvSqrt2 = 0.70710678f;

void gcoCorner(uint8_t k, float *ux, float *uy)
{
	static const float kx[8] = { 1,	 kInvSqrt2,  0, -kInvSqrt2,
				     -1, -kInvSqrt2, 0, kInvSqrt2 };
	static const float ky[8] = { 0, kInvSqrt2,  1,	kInvSqrt2,
				     0, -kInvSqrt2, -1, -kInvSqrt2 };
	k &= 7u;
	*ux = kx[k];
	*uy = ky[k];
}

uint8_t gcoOctant(float x, float y)
{
	if (y >= 0.0f) {
		if (x > 0.0f)
			return y < x ? 0u : 1u;
		return y > -x ? 2u : 3u;
	}
	if (x < 0.0f)
		return -y < -x ? 4u : 5u;
	return -y > x ? 6u : 7u;
}

static float sinOfDeg(uint8_t deg)
{
	return sinf((float)deg * 3.14159265f / 180.0f);
}

void gcoGeomFrom(const GcoSettings &s, GcoGeom *g)
{
	g->gate = s.gate != 0;
	g->snap = s.snap != 0;
	g->detect = s.snap || s.notchHap || s.exitHap;
	uint8_t diag = s.diagPct;
	if (diag < GCO_DIAG_MIN)
		diag = GCO_DIAG_MIN;
	if (diag > GCO_DIAG_MAX)
		diag = GCO_DIAG_MAX;
	g->diag = diag / 100.0f;
	// side k runs from corner k to corner k + 1; its outward normal is the edge direction turned clockwise
	for (uint8_t k = 0; k < 8; k++) {
		float ax, ay, bx, by;
		gcoCorner(k, &ax, &ay);
		gcoCorner((uint8_t)(k + 1u), &bx, &by);
		const float ra = (k & 1u) ? g->diag : 1.0f;
		const float rb = (k & 1u) ? 1.0f : g->diag;
		ax *= ra;
		ay *= ra;
		bx *= rb;
		by *= rb;
		const float dx = bx - ax, dy = by - ay;
		g->nx[k] = dy;
		g->ny[k] = -dx;
		g->c[k] = g->nx[k] * ax + g->ny[k] * ay;
	}
	uint8_t enter = s.enterDeg, exit = s.exitDeg;
	if (enter < GCO_ENTER_MIN)
		enter = GCO_ENTER_MIN;
	if (enter > GCO_ANGLE_MAX - 1u)
		enter = GCO_ANGLE_MAX - 1u;
	if (exit <= enter)
		exit = (uint8_t)(enter + 1u);
	if (exit > GCO_ANGLE_MAX)
		exit = GCO_ANGLE_MAX;
	const float se = sinOfDeg(enter), sx = sinOfDeg(exit);
	g->enterSin2 = se * se;
	g->exitSin2 = sx * sx;
	g->exitCos = cosf((float)exit * 3.14159265f / 180.0f);
	g->radius = s.radiusPct / 100.0f;
	g->edge = s.edgePct / 100.0f;
}

float gcoRho(const GcoGeom &g, float x, float y)
{
	if (!g.gate)
		return sqrtf(x * x + y * y);
	const uint8_t k = gcoOctant(x, y);
	const float d = g.nx[k] * x + g.ny[k] * y;
	return d <= 0.0f ? 0.0f : d / g.c[k];
}

// the corner radius along corner k's direction
static float cornerRadius(const GcoGeom &g, uint8_t k)
{
	return (k & 1u) ? g.diag : 1.0f;
}

GcoMapOut gcoMap(const GcoGeom &g, GcoTrack *t, float x, float y)
{
	GcoMapOut o;
	o.notchIn = o.notchOut = o.edgeIn = false;
	const float rawRho = gcoRho(g, x, y);
	o.rawRho = rawRho;
	float ox = x, oy = y, rho = rawRho;
	// the gate: radially onto the side the direction points at
	if (g.gate && rawRho > 1.0f) {
		ox = x / rawRho;
		oy = y / rawRho;
		rho = 1.0f;
	}
	const float r2 = ox * ox + oy * oy;

	if (g.detect && r2 > 0.0f) {
		if (t->notch >= 0) {
			float ux, uy;
			gcoCorner((uint8_t)t->notch, &ux, &uy);
			const float cr = ux * oy - uy * ox,
				    dot = ux * ox + uy * oy;
			const bool stay = dot > 0.0f &&
					  cr * cr <= g.exitSin2 * r2 &&
					  rho >= g.radius - GCO_RADIUS_HYST;
			if (!stay) {
				t->notch = -1;
				o.notchOut = true;
			}
		}
		if (t->notch < 0 && rho >= g.radius) {
			// the two corners around the octant; the nearer one is the only one that can be within the angle
			const uint8_t k0 = gcoOctant(ox, oy),
				      k1 = (uint8_t)((k0 + 1u) & 7u);
			float ux, uy, vx, vy;
			gcoCorner(k0, &ux, &uy);
			gcoCorner(k1, &vx, &vy);
			const float c0 = ux * oy - uy * ox,
				    c1 = vx * oy - vy * ox;
			const bool near1 = c1 * c1 < c0 * c0;
			const float cr = near1 ? c1 : c0;
			const float dot = near1 ? vx * ox + vy * oy :
						  ux * ox + uy * oy;
			if (dot > 0.0f && cr * cr <= g.enterSin2 * r2) {
				t->notch = (int8_t)(near1 ? k1 : k0);
				o.notchIn = true;
				// leaving and entering in one frame is a move to a new corner: no exit pulse for it
				o.notchOut = false;
			}
		}
	} else if (t->notch >= 0) {
		t->notch = -1;
		o.notchOut = true;
	}
	o.notch = t->notch;

	if (g.snap && t->notch >= 0) {
		const uint8_t k = (uint8_t)t->notch;
		float ux, uy;
		gcoCorner(k, &ux, &uy);
		const float len = sqrtf(r2);
		// with the gate, the same fraction of the gate radius along the corner (so a full push sits on the
		// corner); without it, the same length
		const float mag = g.gate ? rho * cornerRadius(g, k) : len;
		const float tx = ux * mag, ty = uy * mag;
		// full pull inside the entry angle, fading to none at the exit angle
		const float cr = ux * oy - uy * ox;
		const float s2 = len > 0.0f ? (cr * cr) / r2 : 0.0f;
		float w = 1.0f;
		if (s2 > g.enterSin2) {
			const float s = sqrtf(s2), se = sqrtf(g.enterSin2),
				    sx = sqrtf(g.exitSin2);
			w = sx > se ? (sx - s) / (sx - se) : 0.0f;
			if (w < 0.0f)
				w = 0.0f;
		}
		ox = tx * w + ox * (1.0f - w);
		oy = ty * w + oy * (1.0f - w);
	}

	if (!t->edge && rawRho >= g.edge) {
		t->edge = true;
		o.edgeIn = true;
	} else if (t->edge && rawRho < g.edge - GCO_EDGE_HYST) {
		t->edge = false;
	}
	o.x = ox;
	o.y = oy;
	return o;
}

static int16_t toS16(float v)
{
	float s = v * 32767.0f;
	if (s > 32767.0f)
		s = 32767.0f;
	if (s < -32767.0f)
		s = -32767.0f;
	return (int16_t)lrintf(s);
}

void gcoSlotReset(GcoSlot *s)
{
	for (uint8_t i = 0; i < GCO_STICKS; i++) {
		gcoTrackReset(&s->stick[i]);
		s->src[i] = GCO_SRC_STICK;
		s->lastEvMs[i] = 0;
		s->evArmed[i] = false;
	}
	for (uint8_t p = 0; p < 2; p++) {
		gcoTrackReset(&s->pad[p]);
		s->touch[p] = false;
		s->touchSeq[p] = 0;
		s->padStick[p] = 0;
	}
	s->seq = 0;
}

void gcoFrame(GcoSlot *s, const GcoFrameIn &in, const GcoGeom geom[GCO_STICKS],
	      const GcoSettings set[GCO_STICKS], uint32_t nowMs,
	      GcoFrameOut *out)
{
	out->nEvents = 0;
	// a new assignment (profile change): the pads start over
	for (uint8_t p = 0; p < 2; p++) {
		if (s->padStick[p] != in.padStick[p]) {
			s->padStick[p] = in.padStick[p];
			s->touch[p] = false;
			gcoTrackReset(&s->pad[p]);
		}
	}
	// touch-down order: pads touched in the same frame share a number, so the left one wins that tie
	bool down[2];
	bool anyDown = false;
	for (uint8_t p = 0; p < 2; p++) {
		const bool onStick = in.padStick[p] == 1u ||
				     in.padStick[p] == 2u;
		const bool t = in.touch[p] && onStick;
		down[p] = t && !s->touch[p];
		anyDown |= down[p];
		if (t != s->touch[p])
			gcoTrackReset(&s->pad[p]);
		s->touch[p] = t;
	}
	if (anyDown) {
		s->seq++;
		for (uint8_t p = 0; p < 2; p++)
			if (down[p])
				s->touchSeq[p] = s->seq;
	}

	for (uint8_t st = 0; st < GCO_STICKS; st++) {
		const GcoGeom &g = geom[st];
		const GcoMapOut phys = gcoMap(g, &s->stick[st],
					      in.stick[st][0] / 32767.0f,
					      in.stick[st][1] / 32767.0f);
		int8_t best = -1;
		for (uint8_t p = 0; p < 2; p++) {
			if (!s->touch[p] || in.padStick[p] != st + 1u)
				continue;
			if (best < 0 || s->touchSeq[p] > s->touchSeq[best])
				best = (int8_t)p;
		}
		GcoMapOut m = phys;
		uint8_t src = GCO_SRC_STICK;
		if (best >= 0) {
			const float nx = (in.pad[best][0] - kGcoPadCal.cx) /
					 kGcoPadCal.sx;
			const float ny = (in.pad[best][1] - kGcoPadCal.cy) /
					 kGcoPadCal.sy;
			m = gcoMap(g, &s->pad[best], nx, ny);
			src = (uint8_t)(GCO_SRC_LPAD + best);
		}
		s->src[st] = src;
		out->src[st] = src;
		out->stick[st][0] = toS16(m.x);
		out->stick[st][1] = toS16(m.y);

		// one event per stick per frame: a notch first, then the edge, then a notch exit
		int8_t type = -1;
		if (m.notchIn && set[st].notchHap)
			type = GCO_EV_NOTCH;
		else if (m.edgeIn && src != GCO_SRC_STICK && set[st].edgeHap)
			type = GCO_EV_EDGE;
		else if (m.notchOut && set[st].exitHap)
			type = GCO_EV_EXIT;
		if (type < 0)
			continue;
		if (s->evArmed[st] &&
		    (uint32_t)(nowMs - s->lastEvMs[st]) < GCO_COOLDOWN_MS)
			continue;
		s->evArmed[st] = true;
		s->lastEvMs[st] = nowMs;
		if (out->nEvents >= GCO_MAX_EVENTS)
			continue;
		GcoEvent &e = out->ev[out->nEvents++];
		e.type = (uint8_t)type;
		e.stick = st;
		e.side =
			src == GCO_SRC_STICK ?
				(st == GCO_MAIN ? GCO_SIDE_L : GCO_SIDE_R) :
				(src == GCO_SRC_LPAD ? GCO_SIDE_L : GCO_SIDE_R);
	}
}

int8_t gcoGainDb(uint8_t pct)
{
	if (pct > 100u)
		pct = 100u;
	const float db = -30.0f + 36.0f * sqrtf(pct / 100.0f);
	long r = lrintf(db);
	if (r < -30)
		r = -30;
	if (r > 6)
		r = 6;
	return (int8_t)r;
}

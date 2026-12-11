// gc_octagon_fw.cpp -- see gc_octagon_fw.h
#include "gc_octagon_fw.h"
#include "bonds.h"
#include "config.h"
#include "gamepad_util.h"
#include "haptics.h"
#include "profset.h"
#include "triton.h"
#include <Arduino.h>
#include <string.h>

static GcoSettings s_set[GCO_STICKS] = { GCO_DEFAULT_SETTINGS,
					 GCO_DEFAULT_SETTINGS };
static GcoGeom s_geom[GCO_STICKS];
static GcoSlot s_slot[NSLOT];
static bool s_ready;

void gcOctConfigure(const uint8_t *mainBlock, const uint8_t *cBlock)
{
	static_assert(sizeof(GcoSettings) == GCO_FIELDS,
		      "the profset block is a GcoSettings");
	memcpy(&s_set[GCO_MAIN], mainBlock, GCO_FIELDS);
	memcpy(&s_set[GCO_C], cBlock, GCO_FIELDS);
	for (uint8_t i = 0; i < GCO_STICKS; i++)
		gcoGeomFrom(s_set[i], &s_geom[i]);
	// a profile or mode change: every input starts over (no notch carried across)
	for (uint8_t s = 0; s < NSLOT; s++)
		gcoSlotReset(&s_slot[s]);
	s_ready = true;
}

static void gcOctPlay(uint8_t slot, const GcoEvent &e)
{
	const GcoSettings &st = s_set[e.stick];
	int gain = gcoGainDb(st.strength);
	uint16_t hz = GCO_NOTCH_HZ;
	if (e.type == GCO_EV_EDGE) {
		gain -= GCO_EDGE_DB_BELOW;
		hz = GCO_EDGE_HZ;
	} else if (e.type == GCO_EV_EXIT) {
		gain -= GCO_EXIT_DB_BELOW;
		hz = GCO_EXIT_HZ;
	}
	if (gain < -40)
		gain = -40;
	hapticLowPriTone(slot, e.side == GCO_SIDE_L ? HSIDE_LPAD : HSIDE_RPAD,
			 (int8_t)gain, hz, st.durMs);
}

void gcOctApply(uint8_t slot, int16_t *lx, int16_t *ly, int16_t *rx,
		int16_t *ry)
{
	if (slot >= NSLOT)
		return;
	if (!s_ready) {
		for (uint8_t i = 0; i < GCO_STICKS; i++)
			gcoGeomFrom(s_set[i], &s_geom[i]);
		for (uint8_t s = 0; s < NSLOT; s++)
			gcoSlotReset(&s_slot[s]);
		s_ready = true;
	}
	const PuckInput &in = g_in[slot];
	GcoFrameIn f;
	int16_t mx = in.lx, my = in.ly, cx = in.rx, cy = in.ry;
	stickDeadzone(&mx, &my, g_stickDz[0], g_stickDzOuter[0]);
	stickDeadzone(&cx, &cy, g_stickDz[1], g_stickDzOuter[1]);
	f.stick[GCO_MAIN][0] = mx;
	f.stick[GCO_MAIN][1] = my;
	f.stick[GCO_C][0] = cx;
	f.stick[GCO_C][1] = cy;
	f.pad[0][0] = in.lpx;
	f.pad[0][1] = in.lpy;
	f.pad[1][0] = in.rpx;
	f.pad[1][1] = in.rpy;
	f.touch[0] = (in.buttons & TB_LPADT) != 0;
	f.touch[1] = (in.buttons & TB_RPADT) != 0;
	f.padStick[0] = g_padStick[0];
	f.padStick[1] = g_padStick[1];
	GcoFrameOut out;
	gcoFrame(&s_slot[slot], f, s_geom, s_set, millis(), &out);
	*lx = out.stick[GCO_MAIN][0];
	*ly = out.stick[GCO_MAIN][1];
	*rx = out.stick[GCO_C][0];
	*ry = out.stick[GCO_C][1];
	for (uint8_t i = 0; i < out.nEvents; i++)
		gcOctPlay(slot, out.ev[i]);
}

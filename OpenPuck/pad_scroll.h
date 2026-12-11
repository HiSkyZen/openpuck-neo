// pad_scroll.h -- a trackpad as a scroll wheel: the vertical travel of a touching finger, scaled by the trackpad
// mouse speed (g_mDiv), accumulates into wheel notches. Lizard mode's left-pad scroll binding and Xbox mode's
// trackpad mouse share it. Pure, so the host tests run it as is.
#pragma once
#include <stdint.h>

// One pad's last sample: touch and the Y it was at.
struct PadScrollPad {
	int y;
	bool touch;
};

// The wheel travel (in notches, fractional) this sample adds. A touch-down only records its start point, so the
// first contact never scrolls; finger up (+Y on the pad) scrolls up (+wheel).
static inline float padScrollStep(PadScrollPad &p, bool touch, int y, int mDiv)
{
	float d = 0;
	if (touch && p.touch)
		d = (y - p.y) / (float)(mDiv * 24);
	if (touch)
		p.y = y;
	p.touch = touch;
	return d;
}

// Whole notches out of the accumulator, the fraction kept for the next report (the caller clamps the report).
static inline int padScrollTake(float &acc)
{
	int n = (int)acc;
	acc -= n;
	return n;
}

// ep0_pack.h -- control endpoint packets of 8 bytes on a 64-byte EP0 stack.
//
// The GameCube adapter (mode 19, WUP-028) declares bMaxPacketSize0 = 8, as
// the genuine one does (gc_adapter_proto.h). The core's TinyUSB runs EP0 at
// 64 bytes: usbd_control.c moves the data stage in pieces of up to 64 bytes
// and the nRF5x port sends each piece as one packet. A host that read
// bMaxPacketSize0 = 8 takes a longer packet as babble.
//
// mode_gc_adapter.cpp wraps dcd_edpt_xfer, usbd_control_xfer_cb and
// tud_control_xfer (Makefile) and runs every EP0 data-stage piece through
// this state machine: the piece goes out (or comes in) as packets of at most
// 8 bytes, the completions in between are kept from usbd_control.c, which
// sees one completion of the whole piece. When the data stage ends shorter
// than wLength on a full 8-byte packet, a zero-length packet follows (USB 2.0
// 8.5.3.2); usbd_control.c sends one itself only after a full 64-byte piece.
//
// Pure (no TinyUSB): tests/ep0_pack drives it on the host.
#pragma once
#include <stdint.h>

#define EP0_PACK_MPS 8u
// what usbd_control.c moves per piece (CFG_TUD_ENDPOINT0_SIZE)
#define EP0_PACK_STACK_MPS 64u

typedef struct {
	bool active; // a piece is in flight in packets
	bool in; // its direction
	bool zlp; // the closing zero-length packet is in flight
	uint8_t *buf;
	uint16_t total, done;
	uint16_t sent; // data-stage bytes of the earlier pieces
	uint16_t wLength;
} Ep0Pack;

// what the wrap does next
enum {
	EP0_PACK_PASS, // hand the call / completion through unchanged
	EP0_PACK_ISSUE, // start the packet in *buf / *len, keep the completion
	EP0_PACK_REPORT, // the piece is done: report *len bytes upward
};

// a new data stage (tud_control_xfer): wLength of its SETUP
static inline void ep0PackBegin(Ep0Pack *s, uint16_t wLength)
{
	s->active = s->zlp = false;
	s->sent = 0;
	s->wLength = wLength;
}

static inline void ep0PackReset(Ep0Pack *s)
{
	ep0PackBegin(s, 0);
}

// dcd_edpt_xfer on EP0. dataIn: the SETUP's direction is IN. Returns PASS
// (a status stage or zero-length packet, sent as asked) or ISSUE with the
// first packet in *buf / *len.
static inline int ep0PackXfer(Ep0Pack *s, uint8_t ep, bool dataIn,
			      uint8_t **buf, uint16_t *len)
{
	const bool in = (ep & 0x80u) != 0;
	s->active = s->zlp = false;
	if (*len == 0 || in != dataIn)
		return EP0_PACK_PASS;
	s->active = true;
	s->in = in;
	s->buf = *buf;
	s->total = *len;
	s->done = 0;
	if (*len > EP0_PACK_MPS)
		*len = EP0_PACK_MPS;
	return EP0_PACK_ISSUE;
}

// usbd_control_xfer_cb on EP0 with n bytes moved. Returns PASS (not ours),
// ISSUE (the next packet, or the closing zero-length packet when *len is 0),
// or REPORT (the piece's whole length in *len).
static inline int ep0PackDone(Ep0Pack *s, uint8_t ep, uint32_t n, uint8_t **buf,
			      uint16_t *len)
{
	const bool in = (ep & 0x80u) != 0;
	if (!s->active || in != s->in)
		return EP0_PACK_PASS;
	if (s->zlp) {
		s->active = s->zlp = false;
		*len = s->total;
		s->sent = (uint16_t)(s->sent + s->total);
		return EP0_PACK_REPORT;
	}
	if (n > EP0_PACK_MPS)
		n = EP0_PACK_MPS;
	s->done = (uint16_t)(s->done + n);
	if (n == EP0_PACK_MPS && s->done < s->total) {
		const uint16_t left = (uint16_t)(s->total - s->done);
		*buf = s->buf + s->done;
		*len = left > EP0_PACK_MPS ? (uint16_t)EP0_PACK_MPS : left;
		return EP0_PACK_ISSUE;
	}
	// the piece ends: a short packet from the host, or all of it sent.
	// usbd_control.c ends the data stage after a piece under 64 bytes; if
	// that falls on a full packet short of wLength the host still waits
	// for data, so a zero-length packet ends it.
	if (s->in && s->done == s->total && s->total < EP0_PACK_STACK_MPS &&
	    s->total % EP0_PACK_MPS == 0 &&
	    (uint32_t)s->sent + s->total < s->wLength) {
		s->zlp = true;
		*buf = nullptr;
		*len = 0;
		return EP0_PACK_ISSUE;
	}
	s->active = false;
	*len = s->done;
	s->sent = (uint16_t)(s->sent + s->done);
	return EP0_PACK_REPORT;
}

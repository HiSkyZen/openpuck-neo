// sc2_frame.h -- the controller's F1 reply as records, and report 0x42 / 0x45 / 0x47 as a PuckInput.
//
// Pure: no radio, no USB, no settings. Both radio paths decode through it -- rf_link.cpp (ESB owns the radio) and
// jc2_esb_coex.cpp (ESB in the idle windows of the Bluetooth modes) -- and tests/sc2_frame runs it as shipped.
// What the puck DOES with the input (binds, chords, trigger range) is sc2_input.h.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "triton.h"

#define SC2_REP_STATE 0x45u
// 0x45 plus the orientation quaternion (current controller firmware)
#define SC2_REP_STATE_QUAT 0x42u
#define SC2_REP_BATTERY 0x43u
#define SC2_REP_EVENT 0x44u

enum Sc2RecordKind : uint8_t {
	SC2_REC_INPUT, // input report, long enough for buttons, sticks, pads
	SC2_REC_STATUS, // report 0x43 / 0x44, at least one byte after the id
	SC2_REC_REPORT, // any other embedded HID report
	SC2_REC_RESULT, // tag 2: result of a relayed SET
	SC2_REC_RESPONSE, // tag 4: answer to a feature GET
	SC2_REC_OTHER, // unknown tag
};

struct Sc2Record {
	Sc2RecordKind kind;
	uint8_t len; // bytes at body, report id included
	uint8_t *body;
};

// Walks the [len][tag][body] records of one received frame, laid out as the radio stores it: [LENGTH][S1][F1]...
// LENGTH counts the payload only (no CRC). A record that claims more than was received ends the walk: past the
// payload the buffer still holds an older frame.
class Sc2FrameWalk {
    public:
	Sc2FrameWalk(uint8_t *frame, size_t cap);
	bool next(Sc2Record *out);

    private:
	uint8_t *m_frame;
	// int: a u8 index wraps on a garbled length and never ends
	int m_idx, m_end;
};

// Everything of an SC2_REC_INPUT record except the buttons goes into *in: sticks, pads, triggers scaled to 0..255
// with no range applied, and, when the record carries them, the IMU block and the quaternion. A short record (its
// IMU tail lost) leaves the last good motion in place.
void sc2DecodeInput(uint8_t slot, const uint8_t *rep, uint8_t len,
		    PuckInput *in);

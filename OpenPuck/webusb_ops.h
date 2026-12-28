// The WebUSB command set and its framing: the one list of which opcodes exist and how long each command is.
// Pure, so tests/webusb_ops runs the shipped code.
#pragma once
#include <stdint.h>
#include <string.h>
#include "binds.h" // BINDS_CHUNK

// Command length in bytes, opcode included, indexed by opcode. 0 = not a command (the byte is dropped to
// resync). A new op MUST get its full documented length here (PROTOCOL.md 10.2): argument bytes are only
// consumed with their op, otherwise they run as commands of their own (a kind byte of 3 is op 0x03, a mode
// switch). Unassigned ops inside the accepted ranges are 1-byte no-ops.
// 0x21 (fwup data) and 0x3D (binds chunk) give their header length; wbCmdLen adds the payload.
// clang-format off
static const uint8_t WB_OP_LEN[] = {
	// 0  1  2  3  4  5  6  7  8  9  A  B  C  D   E  F
	   0, 1, 3, 2, 1, 2, 1, 1, 1, 1, 4, 1, 1, 27, 2, 2, // 0x00
	   2, 1, 18, 2, 1, 1, 1, 1, 26, 1, 1, 0, 0, 0, 0, 0, // 0x10
	   9, 6, 1, 1, 1, 5, 1, 1, 1, 1, 2, 6, 2, 5, 3, 3, // 0x20
	   3, 5, 4, 5, 2, 1, 1, 1, 7, 3, 1, 2, 2, 3, 1, 2, // 0x30
	   2, 1, 3, 1, 1, 1, 3, 1, 2, 5, 2, 4, 1, 19, 3, 56, // 0x40
};
// clang-format on

// Length of the command starting at buf[0] given n buffered bytes, 0 if buf[0] cannot start one. A variable
// command whose length byte has not arrived yet reports its header length, which is more than n.
static inline uint8_t wbCmdLen(const uint8_t *buf, uint8_t n)
{
	const uint8_t op = buf[0];
	uint8_t len = op < sizeof WB_OP_LEN ? WB_OP_LEN[op] : 0;
	// the carried length is sanity-gated BEFORE it is trusted, so a corrupt byte costs a one-byte resync,
	// never a stuck parser
	if (op == 0x21 && n >= 6) {
		const uint8_t dl = buf[5];
		if (dl == 0 || dl > 128 || (dl & 3))
			return 0;
		len = (uint8_t)(len + dl);
	}
	if (op == 0x3D && n >= 3) {
		const uint8_t dl = buf[2];
		if (dl == 0 || dl > BINDS_CHUNK)
			return 0;
		len = (uint8_t)(len + dl);
	}
	return len;
}

// Drops bytes that cannot start a command, then returns the length of the complete command at the front of
// buf, or 0 to wait for more. The caller handles it and removes it.
static inline uint8_t wbFrame(uint8_t *buf, uint8_t &n)
{
	while (n) {
		const uint8_t need = wbCmdLen(buf, n);
		if (need)
			return n < need ? 0 : need;
		memmove(buf, buf + 1, --n);
	}
	return 0;
}

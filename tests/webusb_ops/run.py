"""WebUSB command set and framing (OpenPuck/webusb_ops.h, compiled as shipped).

A command whose opcode or length the table gets wrong has its ARGUMENT bytes parsed as commands of their own. That
is how ops 0x48..0x4B (per-profile settings, binds profile, profile-switch modifier) shipped past a filter that
stopped at 0x47: the kind byte 3 of "0x48 3" ran as op 0x03 (mode switch + reboot). The puck is sealed and WebUSB
is its only way back, so the mode switch, the bootloader reboots and the firmware-update ops are fed in whole,
short, over-long and split over packets.

  python3 tests/webusb_ops/run.py
"""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
fw = (root / 'OpenPuck/webusb_config.cpp').read_text(encoding='utf-8')

src = r'''#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "webusb_ops.h"

typedef std::vector<uint8_t> Bytes;
typedef std::vector<Bytes> Cmds;

// webusbPoll's receive loop: one byte at a time into a 160-byte buffer, every complete command taken at once
struct Parser {
	uint8_t buf[160];
	uint8_t n = 0;
	Cmds feed(const Bytes &in)
	{
		Cmds out;
		for (uint8_t c : in) {
			if (n < sizeof buf)
				buf[n++] = c;
			while (const uint8_t need = wbFrame(buf, n)) {
				out.push_back(Bytes(buf, buf + need));
				memmove(buf, buf + need, n - need);
				n = (uint8_t)(n - need);
			}
		}
		return out;
	}
};

static Cmds run(const Bytes &in)
{
	Parser p;
	return p.feed(in);
}

int main()
{
	// print the table for the script to check against the dispatcher and the panel
	for (unsigned op = 0; op < sizeof WB_OP_LEN; op++)
		if (WB_OP_LEN[op])
			printf("%u:%u ", op, WB_OP_LEN[op]);
	putchar(10);

	// mode switch (the way out of any mode), UF2 and serial bootloader, the firmware-update ops
	const Bytes mode = { 0x03, 0x00 }, uf2 = { 0x0C }, dfu = { 0x0B };
	const Bytes begin = { 0x20, 1, 2, 3, 4, 5, 6, 7, 8 };
	const Bytes data = { 0x21, 0, 0, 0, 0, 4, 0x0C, 0x0B, 0x03, 0x02 }; // payload that looks like commands
	const Bytes end = { 0x22 }, reboot = { 0x23 }, abort_ = { 0x24 };
	for (const Bytes &c : { mode, uf2, dfu, begin, data, end, reboot, abort_ }) {
		assert(run(c) == Cmds{ c });
		// split at every point: nothing runs until the last byte, then exactly the command
		for (size_t cut = 1; cut < c.size(); cut++) {
			Parser p;
			assert(p.feed(Bytes(c.begin(), c.begin() + cut)).empty());
			assert(p.feed(Bytes(c.begin() + cut, c.end())) == Cmds{ c });
			assert(p.n == 0);
		}
		// short: held, never half-run
		if (c.size() > 1)
			assert(run(Bytes(c.begin(), c.end() - 1)).empty());
		// behind bytes no command starts with
		Bytes g = { 0x00, 0x1B, 0x1F, 0x50, 0xA5, 0xFF };
		g.insert(g.end(), c.begin(), c.end());
		assert(run(g) == Cmds{ c });
		// over-long: the extra byte is its own command (or garbage), the one in front is unharmed
		Bytes l = c;
		l.push_back(0x0C);
		assert((run(l) == Cmds{ c, uf2 }));
		l.back() = 0xEE;
		Parser p;
		assert(p.feed(l) == Cmds{ c } && p.n == 0);
		assert(p.feed(c) == Cmds{ c });
	}

	// a data chunk with an impossible length costs one byte, never a stuck parser
	for (unsigned dl : { 0u, 1u, 129u, 132u, 255u }) { // values that are not themselves ops with arguments
		Parser p;
		const Cmds got = p.feed({ 0x21, 0xEE, 0xEE, 0xEE, 0xEE, (uint8_t)dl, 0x0C });
		assert(!got.empty() && got.back() == uf2 && p.n == 0);
	}
	// the longest chunk fits the buffer
	Bytes big = { 0x21, 0, 0, 0, 0, 128 };
	big.resize(6 + 128, 0x0C);
	assert(run(big) == Cmds{ big });
	// binds chunk stage: same gate on its length byte
	Bytes binds = { 0x3D, 0, BINDS_CHUNK };
	binds.resize(3 + BINDS_CHUNK, 0x03);
	assert(run(binds) == Cmds{ binds });
	for (unsigned dl : { 0u, 255u }) {
		Parser p;
		const Cmds got = p.feed({ 0x3D, 0xEE, (uint8_t)dl, 0x0C });
		assert(got.back() == uf2 && p.n == 0);
	}
	// the regression: the argument of 0x48 stays an argument
	assert((run({ 0x48, 3, 0x0C }) == Cmds{ { 0x48, 3 }, uf2 }));
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    p = Path(td) / 'test.cpp'
    p.write_text(src)
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(root / 'OpenPuck'), str(p), '-o', td + '/test'], check=True)
    out = subprocess.run([td + '/test'], check=True, capture_output=True, text=True,
                         env={'ASAN_OPTIONS': 'detect_leaks=0'}).stdout
table = {int(o): int(n) for o, n in (x.split(':') for x in out.split())}

# opcodes the dispatcher acts on
handled = {int(x, 16) for x in re.findall(r'\bop == (0x[0-9A-Fa-f]{2})\b', fw)}
bad = sorted(op for op in handled if op not in table)
assert not bad, 'handled opcodes missing from WB_OP_LEN: ' + ', '.join('0x%02X' % o for o in bad)

# opcodes the panel puts first in a send([...]) array, and the length of every one spelled out in full
sent = set()
for p in (root / 'panel').glob('*.js'):
    if p.name.startswith('i18n'):
        continue
    text = p.read_text(encoding='utf-8')
    for x in re.findall(r'\b(?:send|command|psOp|profileOp|j2Op|impOp)\(\[\s*(0x[0-9A-Fa-f]{2})\b', text):
        sent.add(int(x, 16))
    if p.name == 'dongle.js':
        continue  # talks to a ReversePuck dongle, whose commands are its own
    for op, rest in re.findall(r'\b(?:send|command|psOp|profileOp|j2Op|impOp)\(\[\s*(0x[0-9A-Fa-f]{2})\b([^\[\]()]*)\]\)', text):
        args = [a for a in rest.split(',') if a.strip()]
        if '...' in rest or int(op, 16) in (0x21, 0x3D):
            continue
        assert table.get(int(op, 16)) == 1 + len(args), '%s sends %s with %d bytes, WB_OP_LEN says %s' % (
            p.name, op, 1 + len(args), table.get(int(op, 16)))
bad = sorted(op for op in sent if op not in table)
assert not bad, 'panel sends opcodes the firmware drops: ' + ', '.join('0x%02X' % o for o in bad)
assert {0x48, 0x49, 0x4A, 0x4B} <= sent | handled
assert {0x4C, 0x4D} <= sent & handled

print('WebUSB framing tests passed: %d opcodes, %d handled, %d sent by the panel' % (len(table), len(handled), len(sent)))

"""WebUSB opcode coverage: every opcode the firmware handles, and every opcode the panel sends, must pass the
command parser's resync filter in webusb_config.cpp.

An opcode past the filter is dropped one byte at a time, and its ARGUMENT bytes then parse as commands of
their own. That is how ops 0x48..0x4B (per-profile settings, binds profile, profile-switch modifier) shipped
past a filter that stopped at 0x47: the kind byte 3 of "0x48 3" ran as op 0x03 (mode switch + reboot), a
profile byte 2 as op 0x02 (write a settings field), and so on.

  python3 tests/webusb_ops/run.py
"""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[2]
fw = (root / 'OpenPuck/webusb_config.cpp').read_text(encoding='utf-8')

m = re.search(r'#define\s+WB_OP_LAST\s+(0x[0-9A-Fa-f]+)', fw)
assert m, 'WB_OP_LAST is not defined in webusb_config.cpp'
last = int(m.group(1), 16)
f = re.search(r'if \(\(op < 0x01 \|\| op > (0x[0-9A-Fa-f]+)\) &&\s*\(op < (0x[0-9A-Fa-f]+) \|\| op > WB_OP_LAST\)\)', fw)
assert f, 'the resync filter no longer has the form the test expects'
lo_end, hi_start = int(f.group(1), 16), int(f.group(2), 16)


def accepted(op):
    return 0x01 <= op <= lo_end or hi_start <= op <= last


# opcodes the parser dispatches on (the command handler compares `op` against them)
handled = {int(x, 16) for x in re.findall(r'\bop == (0x[0-9A-Fa-f]{2})\b', fw)}
bad = sorted(op for op in handled if not accepted(op))
assert not bad, 'firmware handles opcodes its resync filter drops: ' + ', '.join('0x%02X' % o for o in bad)

# opcodes the panel puts first in a send([...]) / psOp([...]) / profileOp([...]) array
sent = set()
for p in (root / 'panel').glob('*.js'):
    if p.name.startswith('i18n'):
        continue
    for x in re.findall(r'\b(?:send|psOp|profileOp)\(\[\s*(0x[0-9A-Fa-f]{2})\b', p.read_text(encoding='utf-8')):
        sent.add(int(x, 16))
bad = sorted(op for op in sent if not accepted(op))
assert not bad, 'panel sends opcodes the firmware parser drops: ' + ', '.join('0x%02X' % o for o in bad)
assert {0x48, 0x49, 0x4A, 0x4B} <= sent | handled

print('WebUSB opcode filter covers %d firmware and %d panel opcodes (last 0x%02X)' % (len(handled), len(sent), last))

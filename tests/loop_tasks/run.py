# Regression guard: the loop must really CALL every task, in order, in every build. An integration once merged
# "cfgSaveTask();" into the tail of a // comment, so no panel setting ever reached flash while everything still
# compiled, and two copies of loop() (diagnostic and normal) once drifted apart. So: one loop() body, no build
# switches in it except the power switch, and the calls below in this order.
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
src = (root / 'OpenPuck/OpenPuck.ino').read_text()
code = re.sub(r'/\*.*?\*/', '', src, flags=re.S)
code = re.sub(r'//[^\n]*', '', code)

assert len(re.findall(r'^void loop\(\)', code, flags=re.M)) == 1
body = code[code.index('void loop()'):]
body = body[:body.index('\n}\n')]
pwr = '#if OPK_PWR_SWITCH\n\tpwrSwitchTask();\n#endif\n'
assert body.count(pwr) == 1
assert '#' not in body.replace(pwr, ''), 'loop() must not differ between builds'

calls = (
    'faultDiagBeat', 'faultDiagStackTick', 'faultDiagFlightTick',
    'hapticStabTask', 'clockDiagTick', 'wakeAutoRearmTask', 'bootGuardTask',
    'saveBonds', 'webusbPoll', 'g_active->task', 'serialConsolePoll',
    'g_active->pollRadioCoex', 'rfFlashKeepaliveArm', 'rfDiagTask',
    'rfLinkTask', 'hapticTask', 'shortcutModeTask', 'ledTask', 'pwrSwitchTask',
    'usbMountTask', 'btnmapTask', 'paddleLearnTask', 'kbmFwTask', 'cfgSaveTask',
    'sjTask', 'usbTxPump', 'puckCmdLogDrain',
)
at = 0
for call in calls:
    m = re.compile(r'(?<![\w.>])' + re.escape(call) + r'\s*\(').search(body, at)
    assert m, f'{call}() is missing from loop() or out of order'
    at = m.end()
print(f'loop(): one body, {len(calls)} task calls in order')

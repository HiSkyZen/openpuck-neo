"""The panel finds its puck again after a reboot (panel/protocol.js) against a mock browser.

A firmware update, mode switch, bond change or restore reboots the puck. The mock follows Chrome on Windows:
getDevices() in no useful order, an interface claim that waits for the function driver and can still fail, one
state change at a time per device, and transfers rejected on unplug. protocol.js is run unchanged; the modules
it imports (DOM pages) are replaced by stubs generated from its import lines."""
from pathlib import Path
import re, shutil, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]
node = shutil.which('node')
if not node:
    print('panel_reconnect: skipped (node not installed)')
    sys.exit(0)

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    src = (root / 'panel/protocol.js').read_text(encoding='utf-8')
    for name in ('protocol.js', 'pipe.js', 'tooldev.js'):
        shutil.copy(root / 'panel' / name, tmp / name)
    (tmp / 'package.json').write_text('{"type":"module"}')
    for names, mod in re.findall(r"^import \{([^}]*)\} from '\./([\w]+\.js)';", src, re.M):
        if mod in ('pipe.js', 'tooldev.js'):
            continue
        (tmp / mod).write_text(''.join(
            f'export const {n}=globalThis.stub("{n}");\n' for n in (x.strip() for x in names.split(','))))
    r = subprocess.run([node, str(Path(__file__).with_name('mock.mjs')), str(tmp)], capture_output=True,
                       text=True, encoding='utf-8', timeout=60)
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    sys.exit(r.returncode)

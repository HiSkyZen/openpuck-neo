"""Pairing a Steam Controller 2 from the panel (panel/sc2hid.js + panel/devslots.js).

The 2026-12-08 panel sent the controller's settings commands on feature report id 2, which a wired 28DE:1302
stalls (only the puck's slot interfaces use report id 2), so every attempt ended in "the controller did not
answer". The controller also has two bond slots and dials the one user/wireless_transport names, so a bond
written into the other slot was never used. This checks the module against a mock built from the live
controller's answers, and that devslots.js goes through it."""
from pathlib import Path
import re, shutil, subprocess, sys

root = Path(__file__).resolve().parents[2]
hid = (root / 'panel/sc2hid.js').read_text(encoding='utf-8')
dev = (root / 'panel/devslots.js').read_text(encoding='utf-8')

assert 'export const SC2_RID = 1;' in hid
# every controller feature report goes through SC2_RID: no literal report id 2 anywhere on the controller side
for src, name in ((hid, 'sc2hid.js'), (dev, 'devslots.js')):
    for m in re.finditer(r'(send|receive)FeatureReport\(([^,)]+)', src):
        assert m.group(2).strip() == 'SC2_RID', f'{name}: {m.group(0)} must use SC2_RID'
assert 'sendFeatureReport' not in dev and 'receiveFeatureReport' not in dev, 'devslots.js talks to the controller through sc2hid.js'
for fn in ('sc2Serial', 'sc2Bonds', 'sc2PickSlot', 'sc2Bond'):
    assert fn + '(' in dev, f'devslots.js must use {fn}'
assert '"esb/bond", "esb/bond_2"' in hid
# the bond can be picked on the page (Auto = sc2PickSlot); index.html carries the control
html = (root / 'panel/index.html').read_text(encoding='utf-8')
assert '<select id="devPairBond"><option value="-1">Auto</option><option value="0">Bond 1</option><option value="1">Bond 2</option></select>' in html
assert '$("#devPairBond")' in dev and '"user/wireless_transport"' in hid

node = shutil.which('node')
if not node:
    print('sc2_pairing: static checks ok (node not installed, mock skipped)')
    sys.exit(0)
r = subprocess.run([node, str(Path(__file__).with_name('mock.mjs')), str(root / 'panel/sc2hid.js')], capture_output=True, text=True)
sys.stdout.write(r.stdout); sys.stderr.write(r.stderr)
sys.exit(r.returncode)

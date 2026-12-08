"""CalVer releases (YY.M.N, e.g. 26.12.0): every place a version is parsed, stored or compared accepts them and
orders them above the upstream 0.9.x / 1.x tags the repository still carries.

- .github/workflows/firmware-release.yml: tag filter and CALVER_RE (both copies), previous-release lookup
- tools/ci_build_firmware.sh + webusb_config.cpp: the 12-character build ID the blob carries (p[41..52])
- panel/firmware.js: verTriple / verCmp / newestRelease (run under node when it is installed)"""
from pathlib import Path
import fnmatch, re, shutil, subprocess, json

root = Path(__file__).resolve().parents[2]
wf = (root / '.github/workflows/firmware-release.yml').read_text(encoding='utf-8')
ci = (root / 'tools/ci_build_firmware.sh').read_text(encoding='utf-8')
wb = (root / 'OpenPuck/webusb_config.cpp').read_text(encoding='utf-8')
fwjs = (root / 'panel/firmware.js').read_text(encoding='utf-8')

res = set(re.findall(r"CALVER_RE='([^']+)'", wf))
assert len(res) == 1, f'firmware-release.yml must define one CALVER_RE, found {res}'
calver = re.compile(res.pop())  # POSIX ERE subset that Python reads the same way
good = ['26.12.0', '26.1.0', '26.12.15', '27.3.2', '99.12.999']
bad = ['0.9.68', '1.0.5', '25.12.0', '26.13.0', '26.0.1', '26.01.0', '26.12.01', 'v26.12.0', '26.12', '26.12.0-rc1',
       'nightly', 'neo-1a2b3c4d']
for v in good:
    assert calver.match(v), v
    assert len(v) <= 12, v
for v in bad:
    assert not calver.match(v), v
assert 'grep -E "$CALVER_RE"' in wf, 'the previous-release lookup must skip the upstream tags'
assert 'SEMVER_RE' not in wf

tags = re.search(r"tags: \['([^']+)'\]", wf).group(1)
assert all(fnmatch.fnmatchcase(v, tags) for v in good), 'tag filter must start a release for CalVer tags'

# `sort -V` and the panel both compare three numbers: CalVer sorts above every older tag
key = lambda v: tuple(int(x) for x in v.split('.'))
order = sorted(['0.9.68', '1.0.5', '26.12.0', '26.12.10', '26.12.9', '27.1.0', '0.9.7'], key=key)
assert order[-4:] == ['26.12.0', '26.12.9', '26.12.10', '27.1.0'], order

# the build ID is 12 ASCII bytes in the blob and the build refuses a longer version
assert re.search(r'"\$\{#VERSION\}" -gt 12', ci)
assert 'memset(&p[41], 0, 12)' in wb and 'i < 12 && buildId[i]' in wb

# panel: three-number compare, newest by version rather than by list order
assert 'const rel=newestRelease(relCache);' in fwjs
node = shutil.which('node')
if node:
    a = fwjs.index('export function verTriple(')
    b = fwjs.index('export function checkUpdateNotice(')
    js = fwjs[a:b].replace('export function', 'function')
    rels = [
        {'tag_name': 'nightly', 'prerelease': True},
        {'tag_name': '0.9.68', 'prerelease': False},
        {'tag_name': '26.12.9', 'prerelease': False},
        {'tag_name': '26.12.10', 'prerelease': False},
        {'tag_name': '27.1.0', 'prerelease': True},
        {'tag_name': '1.0.5', 'prerelease': False},
    ]
    prog = js + '''
function relAsset(){ return true; }
const out = { newest: newestRelease(%s).tag_name, nightly: verTriple("neo-1a2b3c4d"),
  cmp: verCmp(verTriple("26.12.0"), verTriple("0.9.68")) > 0 && verCmp(verTriple("26.12.10"), verTriple("26.12.9")) > 0 };
console.log(JSON.stringify(out));
''' % json.dumps(rels)
    out = json.loads(subprocess.run([node, '-e', prog], check=True, capture_output=True, text=True).stdout)
    assert out == {'newest': '26.12.10', 'nightly': None, 'cmp': True}, out
    print('CalVer tests passed (panel compare run under node)')
else:
    # the JS regex literal is Python-compatible: compile it and check what it accepts
    a = fwjs.index('const m=/', fwjs.index('function verTriple(')) + len('const m=/')
    vt = re.compile(fwjs[a:fwjs.index('/.exec', a)])
    assert all(vt.match(v) for v in good + ['0.9.68']) and not vt.match('neo-1a2b3c4d') and not vt.match('26.12.0x'),         'verTriple must parse exactly three numbers'
    print('CalVer tests passed (node not installed: panel compare checked statically)')

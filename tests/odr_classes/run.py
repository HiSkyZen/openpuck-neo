"""One definition rule: no two firmware source files may define a class/struct/union of the same name at
namespace scope, unless it sits in an anonymous namespace.

The linker treats two such definitions as ONE type. Their in-class (inline) member functions and vtables are
merged, so one file silently runs the other file's code. That is how mode 15's Xbox 360 interface class
(mode_xbox360.cpp) replaced mode 1's of the same name (mode_xinput.cpp): mode 1 then enumerated without any
XInput pad, and Windows never saw a controller.

  python3 tests/odr_classes/run.py
"""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[2]
src = root / 'OpenPuck'
files = sorted(list(src.glob('*.cpp')) + list(src.glob('*.ino')))

decl = re.compile(r'^(?:class|struct|union)\s+([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?\{')
seen = {}
for f in files:
    anon = 0
    pending_ns = False
    for line in f.read_text(encoding='utf-8', errors='replace').splitlines():
        s = line.strip()
        if re.match(r'^namespace\s*\{', s) or (pending_ns and s == '{'):
            anon += 1
            pending_ns = False
            continue
        pending_ns = s == 'namespace'
        if pending_ns:
            continue
        if s.startswith('} // namespace') and anon:
            anon -= 1
            continue
        if anon or line[:1].isspace():
            continue
        m = decl.match(line)
        if m:
            seen.setdefault(m.group(1), []).append(f.name)

dups = {k: v for k, v in seen.items() if len(set(v)) > 1}
assert not dups, 'namespace-scope types defined in more than one file (put them in an anonymous namespace): ' + \
    '; '.join('%s in %s' % (k, ', '.join(v)) for k, v in sorted(dups.items()))
print('odr_classes: %d files, %d namespace-scope types, no duplicates' % (len(files), len(seen)))

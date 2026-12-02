# Regression guard: the loop must really CALL the deferred-save and keyboard tasks. An integration once merged
# "cfgSaveTask();" into the tail of a // comment, so no panel setting ever reached flash while everything still
# compiled. Strip comments first, then require each call in both loop paths (normal loop and the Joy-Con 2 one).
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
src = (root / 'OpenPuck/OpenPuck.ino').read_text()
code = re.sub(r'/\*.*?\*/', '', src, flags=re.S)
code = re.sub(r'//[^\n]*', '', code)
for call, at_least in (('cfgSaveTask();', 2), ('kbmFwTask();', 2)):
	n = len(re.findall(r'(?<![\w.])' + re.escape(call), code))
	assert n >= at_least, f'{call} is called {n} time(s) outside comments, expected >= {at_least}'
	# and never hidden in a comment
	assert not re.search(r'//[^\n]*' + re.escape(call), src), f'{call} appears inside a // comment'
print('Loop task calls (cfgSaveTask, kbmFwTask) present outside comments')

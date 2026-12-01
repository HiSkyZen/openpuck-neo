"""Xbox 360 console mode (MODE_XBOX360) native regressions.

The real runner is tools/test-xinput.py, which compiles the production
mode_xbox360.cpp / xinput_*.cpp / libxsm3 sources against the SDK mocks in
this directory. This thin wrapper keeps the CI loop `for t in tests/*/run.py`
picking the suite up:

  python3 tests/xinput/run.py            (extra args are forwarded, e.g. --asan)
"""

import runpy
import sys
from pathlib import Path

runner = Path(__file__).resolve().parents[2] / "tools" / "test-xinput.py"
sys.argv = [str(runner)] + sys.argv[1:]
runpy.run_path(str(runner), run_name="__main__")

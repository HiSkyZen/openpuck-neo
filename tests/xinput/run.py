"""Xbox 360 console mode (MODE_XBOX360) native regressions.

The real runner is tools/test-xinput.py, which compiles the production
mode_xbox360.cpp / xinput_*.cpp / libxsm3 sources against the SDK mocks in
this directory. This thin wrapper keeps the CI loop `for t in tests/*/run.py`
picking the suite up:

  python3 tests/xinput/run.py            (extra args are forwarded, e.g. --asan)
"""

import os
import runpy
import shutil
import sys
from pathlib import Path

# The runner builds C sources with CC (default "cc") and C++ with CXX (default "c++");
# Linux CI has both. This Windows toolchain has neither: the repo's clang shim is
# g++, and the C sources need a real C compiler (g++ rejects "-std=c11 foo.c" under
# -Werror as a deprecated c++-mode input), so fall back to the VS clang for CC.
if not os.environ.get("CC") and not shutil.which("cc"):
    os.environ["CC"] = "clang" if shutil.which("clang") else "g++"
if not os.environ.get("CXX") and not shutil.which("c++"):
    os.environ["CXX"] = "g++"

runner = Path(__file__).resolve().parents[2] / "tools" / "test-xinput.py"
sys.argv = [str(runner)] + sys.argv[1:]
runpy.run_path(str(runner), run_name="__main__")

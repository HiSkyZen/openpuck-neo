"""Mode 14 (Joy-Con 2 BLE) host tests: runs tools/test-joycon2.py so CI picks them up with tests/*/run.py."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.exit(subprocess.call([sys.executable, str(root / "tools" / "test-joycon2.py")]))

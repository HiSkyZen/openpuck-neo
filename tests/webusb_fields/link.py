"""Build a host test around the shipped WebUSB field setter: the test source plus OpenPuck/webusb_fields.cpp, with
stubs.cpp supplying whatever the test does not define itself."""
from pathlib import Path
import subprocess

here = Path(__file__).resolve().parent
root = here.parents[1]


def build(test_cpp, exe, std='c++11', extra=()):
    flags = ['g++', '-std=' + std, '-Wall', '-Wextra', '-Werror', '-Wno-unused-variable', '-Wno-int-in-bool-context', '-fsanitize=address,undefined',
             '-I' + str(here), '-I' + str(root / 'OpenPuck')]
    subprocess.run(flags + [str(test_cpp), str(root / 'OpenPuck/webusb_fields.cpp'), str(here / 'stubs.cpp'),
                            *map(str, extra), '-o', str(exe)], check=True)

"""Bluetooth modes 17 / 27 (Pro Controller 2, NSO GameCube controller):
libjoycon2 with the jc2_profile local patch + OpenPuck/ns2_ble.cpp, driven
through libjoycon2's loopback link layer as a virtual Switch 2.

Checks per profile: the advertisement (the Pro Controller 2's equals the
captured standard one, ndeadly bluetooth_interface.md), the four per-device
characteristic UUIDs and the shared ones (same source), the empty scan
response, GAP name and appearance and the Pro Controller 2's 0x0007 cache key
(the owner's genuine pads, 2026-12-10; ndeadly's capture), the GameCube
controller's command after its 4 rumble bytes on 0x0016, the
Bluetooth command header, the pairing exchange (15/01 answers the advertised
address, 15/04 the fixed B1, 15/03 saves host + LTK = A1 ^ B1), 63-byte native
input after the CCCD write, and rumble writes reaching the decoders. The
Joy-Con 2 pair keeps its own PIDs and UUIDs.

  python3 tests/ns2_ble/run.py
"""

from pathlib import Path
import shutil
import subprocess
import tempfile

R = Path(__file__).resolve().parents[2]
FW = R / "OpenPuck"
LIB = FW / "src" / "libjoycon2"
CC = shutil.which("gcc") or "gcc"
CXX = shutil.which("g++") or "g++"
SAN = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]

with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    objs = []
    for c in sorted(LIB.glob("*.c")):
        o = td / (c.stem + ".o")
        subprocess.run([CC, "-std=c99", "-O1", "-g", *SAN, "-DJC2_HOST_TEST=1",
                        "-I", str(LIB), "-c", str(c), "-o", str(o)], check=True)
        objs.append(str(o))
    exe = td / "t"
    subprocess.run([CXX, "-std=c++17", "-Wall", "-Wextra", "-O1", "-g", *SAN,
                    "-DJC2_HOST_TEST=1", "-DOPK_HOST_TEST=1",
                    "-I", str(FW), "-I", str(LIB),
                    str(R / "tests/ns2_ble/test_ns2_ble.cpp"),
                    str(FW / "ns2_ble.cpp"), str(FW / "ns2_proto.cpp"),
                    *objs, "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)

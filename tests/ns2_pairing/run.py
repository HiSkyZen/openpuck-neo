"""The saved Switch 2 pairings of the Bluetooth modes (ns2_bonds.cpp, ns2_ble_dev.cpp) over libjoycon2's loopback link
layer, with a virtual console that pairs, leaves and comes back.

Checks for each of the three controllers: a pairing survives power off half a second after it is made, with the link
still up; after a reboot the puck advertises to that console from the same address with its key loaded; pairing anew
keeps the old one until a console has paired, and answers 15/01 with the new address; a foreign host changes nothing; a
lost or damaged file comes back from the kept copy; the three do not touch each other's. The 48-byte files of older
builds load.

  python3 tests/ns2_pairing/run.py
"""
from pathlib import Path
import shutil, subprocess, tempfile

R = Path(__file__).resolve().parents[2]
FW = R / "OpenPuck"
LIB = FW / "src" / "libjoycon2"
SAN = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
DEF = ["-DJC2_HOST_TEST=1", "-DOPK_HOST_TEST=1", "-I", str(FW), "-I", str(LIB), "-I", str(R / "tests/ns2_ble")]
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    objs = []
    for c in sorted(LIB.glob("*.c")):
        objs.append(str(td / (c.stem + ".o")))
        subprocess.run(["gcc", "-std=c99", "-O1", "-g", *SAN, *DEF, "-c", str(c), "-o", objs[-1]], check=True)
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-O1", "-g", *SAN, *DEF,
                    str(R / "tests/ns2_pairing/test.cpp"),
                    *[str(FW / f) for f in ("ns2_bonds.cpp", "ns2_ble_dev.cpp", "ns2_ble.cpp", "ns2_proto.cpp")],
                    *objs, "-o", str(td / "t")], check=True)
    subprocess.run([str(td / "t")], check=True)

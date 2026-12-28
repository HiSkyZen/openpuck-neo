"""The Switch 2 console wake (ns2_wake.cpp) over libjoycon2's loopback link layer, with a virtual console.

Checks: the four back buttons + QAM for 500 ms, once per hold, and nothing less; the five buttons are parked only while
a wake is possible; the Bluetooth modes arm the wake byte for the advertised console and take it off on connect or after
15 s; the USB modes pick their pairing, advertise it, press HOME and B, hang up and give the radio back, also when no
console answers or it drops the link; nothing happens with the setting off, without a pairing or in another mode.
Also the panel's side of both (ns2_panel.cpp, ops 0x4E / 0x4F): the state it reads, pairing anew and back, deleting in
any mode, and pairings out of a backup, of this puck only.

  python3 tests/ns2_wake/run.py
"""
from pathlib import Path
import subprocess, tempfile

R = Path(__file__).resolve().parents[2]
FW = R / "OpenPuck"
LIB = FW / "src" / "libjoycon2"
SAN = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    (td / "Arduino.h").write_text("#pragma once\n#include <stdint.h>\n#include <stdlib.h>\n#include <string.h>\nuint32_t millis();\n")
    DEF = ["-DJC2_HOST_TEST=1", "-DOPK_HOST_TEST=1", "-I", str(td), "-I", str(FW), "-I", str(LIB),
           "-I", str(R / "tests/ns2_ble"), "-I", str(R / "tests/ns2_pairing")]
    objs = []
    for c in sorted(LIB.glob("*.c")):
        objs.append(str(td / (c.stem + ".o")))
        subprocess.run(["gcc", "-std=c99", "-O1", "-g", *SAN, *DEF, "-c", str(c), "-o", objs[-1]], check=True)
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-function", "-O1", "-g", *SAN, *DEF,
                    str(R / "tests/ns2_wake/test.cpp"),
                    *[str(FW / f) for f in ("ns2_wake.cpp", "ns2_panel.cpp", "ns2_bonds.cpp", "ns2_ble_dev.cpp", "ns2_ble.cpp",
                                            "ns2_proto.cpp", "jc2_esb_coex.cpp")],
                    *objs, "-o", str(td / "t")], check=True)
    subprocess.run([str(td / "t")], check=True)

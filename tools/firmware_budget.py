#!/usr/bin/env python3
"""Check a built firmware image against the flash budget.

    python3 tools/firmware_budget.py build/openpuck/OpenPuck.ino.hex [more .hex ...]

The app image starts at 0x26000 (after the SoftDevice). Two limits apply (fw_update.cpp, Makefile):

  * a WebUSB update stages at most FWUP_MAX_IMG = 0x5C000 = 376,832 bytes, so the image (its lowest to its
    highest programmed address in the app region) must fit in that;
  * the RF channel journal sits at RF_JOURNAL_BASE = 0x86000, so the image's load addresses (LMA) must all end
    before it.

The .hex is the loadable image as the linker placed it (initialised data at its load address), so its programmed
range is the LMA range. Records outside the app region (UICR, bootloader settings) are not part of the image.
Exits 1 when any image is over budget.
"""

import sys
from pathlib import Path

APP_BASE = 0x26000
MAX_IMG = 0x5C000  # 376,832
JOURNAL = 0x86000
APP_END = 0xED000  # internal LittleFS starts here


def hex_range(path):
    lo, hi, base = None, 0, 0
    for n, line in enumerate(Path(path).read_text().splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        if not line.startswith(":"):
            raise ValueError(f"{path}:{n}: not an Intel HEX record")
        rec = bytes.fromhex(line[1:])
        if sum(rec) & 0xFF:
            raise ValueError(f"{path}:{n}: bad checksum")
        count, addr, kind, data = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:-1]
        if len(data) != count:
            raise ValueError(f"{path}:{n}: bad length")
        if kind == 0x00:
            a = base + addr
            if APP_BASE <= a < APP_END and count:
                lo = a if lo is None else min(lo, a)
                hi = max(hi, a + count)
        elif kind == 0x02:
            base = int.from_bytes(data, "big") << 4
        elif kind == 0x04:
            base = int.from_bytes(data, "big") << 16
        elif kind == 0x01:
            break
    if lo is None:
        raise ValueError(f"{path}: no data in the app region")
    return lo, hi


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    bad = 0
    for p in argv:
        lo, hi = hex_range(p)
        size = hi - APP_BASE
        ok = lo >= APP_BASE and size <= MAX_IMG and hi <= JOURNAL
        bad += not ok
        print(f"{'OK  ' if ok else 'OVER'} {p}: 0x{lo:05X}..0x{hi:05X}, {size:,} of {MAX_IMG:,} bytes "
              f"({MAX_IMG - size:+,} left), LMA end {'<' if hi <= JOURNAL else '>'} 0x{JOURNAL:X}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

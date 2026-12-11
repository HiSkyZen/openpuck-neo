#!/usr/bin/env python3
"""Check the panel's JSON-valued ES-module translation tables."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LANGUAGES = ("en", "ko", "ja", "zh-Hans", "es", "de", "fr", "pt-BR")
PLACEHOLDER = re.compile(r"\{\d+\}")
FORBIDDEN_LIZARD = re.compile(r"도마뱀|トカゲ|蜥蜴|eidechse|lagarto|l[eé]zard", re.I)
PROTECTED_TOKEN = re.compile(r"\b[A-Z][A-Z0-9_]{2,}\b|0x[0-9A-Fa-f]*")
# Names the English UI always capitalizes. English shows the key itself, so a key that writes one in lowercase
# ("the lizard map") shows it that way; a lone lowercase key such as "steam" is a glyph/id fragment and is exempt.
PROPER_NAMES = ("Lizard", "Steam", "Xbox", "DualSense", "DualShock", "PlayStation", "Nintendo", "Joy-Con",
                "GameCube", "WebUSB", "Windows", "SInput", "DirectInput")
LOWERCASE_NAME = re.compile(r"(?<![\w./-])(" + "|".join(re.escape(n.lower()) for n in PROPER_NAMES) + r")(?![\w])")

# Keys whose uppercase English tokens are prose emphasis or translated UI status labels,
# not protocol/hardware identifiers. Every entry has a one-line reason.
TOKEN_ALLOWLIST = {
    ")? Make sure this is the TARGET puck, not the one you exported from — the panel only talks to the puck you last connected. This OVERWRITES its": "TARGET/OVERWRITES are English prose emphasis",
    "+ A to return to Steam mode. The back4+D-pad chords are how you get back INTO these modes without the panel — check their assignments in the chords card first.": "INTO is English prose emphasis",
    "Are you absolutely sure? The board will be blank. The ONLY way back is to drag a .uf2 firmware file onto the UF2 drive it mounts as.": "ONLY is English prose emphasis",
    "Copy {0} controller pairing(s) onto the CONNECTED OpenPuck (serial {1})? Existing pairings and settings are kept. The OpenPuck reboots afterwards. Keep the official puck unplugged while using this one: with both powered, they compete for the same controller.": "CONNECTED is English prose emphasis",
    "Factory erase? This reformats the settings storage on the copycat: • the paired-controller bond (you'll have to re-pair) • every saved setting (mode, chords, back paddles, mapping profiles, sensitivity) The firmware and the RF channel journal are kept. The copycat reboots to factory defaults. This CANNOT be undone. If pairings or settings still won't save afterwards, use Wipe board instead.": "CANNOT is English prose emphasis",
    "Make sure this is the TARGET puck, not the one you exported from — the panel only talks to the puck you last connected.": "TARGET is English prose emphasis",
    "NO HEARTBEAT": "UI diagnostic pill label translated for clarity",
    "NO HEARTBEAT {0}s — hard wedge": "UI diagnostic pill label translated for clarity",
    "NOTE: the single-HID PlayStation modes (and PS3), the PS5-auth console mode and the Xbox 360 console mode drop WebUSB + host-wake, so THIS PANEL WILL DISCONNECT and can't reach the device while it's in this mode. To get back, chord on the controller: hold": "NOTE and THIS PANEL WILL DISCONNECT are English prose emphasis",
    "NOTE: the single-HID PlayStation modes (and PS3), the PS5-auth console mode and the Xbox 360 console mode drop WebUSB + host-wake, so THIS PANEL WILL DISCONNECT and can't reach the device while it's in this mode. To get back, chord on the controller: hold {0} + A to return to Steam mode. The back4+D-pad chords are how you get back INTO these modes without the panel — check their assignments in the chords card first.": "NOTE, THIS PANEL WILL DISCONNECT and INTO are English prose emphasis",
    "On its first boot it wipes ALL settings and the controller pairing — you must re-pair the controller afterwards.": "ALL is English prose emphasis",
    "Reboot ONCE with the CDC serial console enabled (WebUSB goes away for that boot); auto-reverts on the next boot": "ONCE is English prose emphasis",
    "Reboot with the CDC serial console enabled? The puck reboots and comes back with a serial port (115200 baud) instead of WebUSB — this panel will disconnect and NOT reconnect until the next reboot. Connect a serial monitor to capture logs, then replug (or reboot) to return to normal WebUSB mode. The debug console auto-reverts after one boot.": "NOT is English prose emphasis",
    "Restore this backup onto the CONNECTED puck (serial": "CONNECTED is English prose emphasis",
    "Restore this backup onto the CONNECTED puck (serial {0})? Make sure this is the TARGET puck, not the one you exported from — the panel only talks to the puck you last connected. This OVERWRITES its {1} controller pairing(s) and ALL settings, then reboots it. Result: any controller paired to the original puck will connect to this one with no re-pairing.": "CONNECTED/TARGET/OVERWRITES/ALL are English prose emphasis",
    "STALLED @": "UI diagnostic pill label translated for clarity",
    "STALLED @ {0} {1}ms": "UI diagnostic pill label translated for clarity",
    "The board reboots with NO firmware and mounts as the UF2 bootloader drive. It will do so on EVERY boot until you flash OpenPuck (a .uf2) back onto it. This panel will disconnect and NOT reconnect until then.": "EVERY/NOT are English prose emphasis",
    "The board will be blank. The ONLY way back is to drag a .uf2 firmware file onto the UF2 drive it mounts as.": "ONLY is English prose emphasis",
    "The firmware and the RF channel journal are kept. The copycat reboots to factory defaults. This CANNOT be undone.": "CANNOT is English prose emphasis",
    "The puck reboots and comes back with a serial port (115200 baud) instead of WebUSB — this panel will disconnect and NOT reconnect until the next reboot.": "NOT is English prose emphasis",
    "This CANNOT be undone from software.": "CANNOT is English prose emphasis",
    "This OVERWRITES its": "OVERWRITES is English prose emphasis",
    "This is NOT a factory reset. It erases:": "NOT is English prose emphasis",
    "WIPE THE ENTIRE BOARD?": "Uppercase English warning heading",
    "WIPE THE ENTIRE BOARD? This is NOT a factory reset. It erases: • the OpenPuck FIRMWARE itself • every setting (mode, chords, back paddles, mapping profiles, sensitivity) • the paired-controller bond • the RF channel journal The board reboots with NO firmware and mounts as the UF2 bootloader drive. It will do so on EVERY boot until you flash OpenPuck (a .uf2) back onto it. This panel will disconnect and NOT reconnect until then. This CANNOT be undone from software.": "Uppercase English warning heading and prose emphasis",
    "controller pairing(s) and ALL settings, then reboots it.": "ALL is English prose emphasis",
    "controller pairing(s) and ALL settings, then reboots it. Result: any controller paired to the original puck will connect to this one with no re-pairing.": "ALL is English prose emphasis",
    "controller pairing(s) onto the CONNECTED OpenPuck (serial": "CONNECTED is English prose emphasis",
    "flash fine, but the puck it leaves behind CANNOT be updated from this panel — getting off it again": "CANNOT is English prose emphasis",
    "using the DEBUG build?": "DEBUG is emphasized build variant label",
    "using the DEBUG build? It keeps your settings and pairing. It adds the Capture view and diagnostic counters and uses about 25 KB more RAM; flash the standard build again to go back.": "DEBUG is emphasized build variant label",
    "using the FACTORY RESET build?": "FACTORY RESET is emphasized build variant label",
    "using the FACTORY RESET build? On its first boot it wipes ALL settings and the controller pairing — you must re-pair the controller afterwards.": "FACTORY RESET and ALL are English prose emphasis",
    "• the OpenPuck FIRMWARE itself": "FIRMWARE is English prose emphasis",
    "⚠ DOWNGRADE WARNING": "Uppercase English warning heading",
    "⚠ DOWNGRADE WARNING This image predates panel updates (releases up to 0.9.6 do). It will": "Uppercase English warning heading",
    "⚠ DOWNGRADE WARNING This image predates panel updates (releases up to 0.9.6 do). It will flash fine, but the puck it leaves behind CANNOT be updated from this panel — getting off it again means UF2 DFU + drag-and-drop. Flash it anyway?": "Uppercase English warning heading and CANNOT emphasis",
}


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key: {key!r}")
        if not isinstance(value, str) or not value.strip():
            raise ValueError(f"empty or non-string translation: {key!r}")
        result[key] = value
    return result


def load_table(language):
    path = ROOT / "panel" / f"i18n-{language}.js"
    source = path.read_text(encoding="utf-8")
    match = re.fullmatch(r"\s*export const (\w+) = (\{.*\});\s*", source, re.S)
    if not match:
        raise ValueError(f"{path.name}: expected one JSON-valued export const")
    return match[1], json.loads(match[2], object_pairs_hook=unique_object)


def roundtrip():
    """Run panel/i18n.js itself over every catalog (tools/i18n_roundtrip.mjs): English must show every key as
    written after any language was shown, and text copied in another language must map back to the right key."""
    node = shutil.which("node")
    if not node:
        print("i18n_check: warning: node not found, English round trip not checked", file=sys.stderr)
        return []
    r = subprocess.run([node, str(ROOT / "tools" / "i18n_roundtrip.mjs")], capture_output=True,
                       text=True, encoding="utf-8")
    if r.returncode:
        return [line for line in (r.stderr or r.stdout).splitlines() if line.strip()] or ["i18n roundtrip failed"]
    print(r.stdout.strip())
    return []


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", action="store_true", help="print coverage for every language")
    args = parser.parse_args()
    tables, exports, errors = {}, set(), []
    for language in LANGUAGES:
        try:
            name, table = load_table(language)
            if name in exports:
                errors.append(f"{language}: duplicate module export {name}")
            exports.add(name)
            tables[language] = table
        except (OSError, ValueError) as exc:
            errors.append(f"{language}: {exc}")
    source = tables.get("en", {})
    if not source:
        errors.append("English source table is missing or empty")
    for key, value in source.items():
        if value != key:
            errors.append(f"en: English shows its key; value differs: {key!r}")
        if " " in key or "-" in key:
            match = LOWERCASE_NAME.search(key)
            if match:
                errors.append(f"en: lowercase {match.group(1)!r} in English text: {key!r}")
    for key in sorted(TOKEN_ALLOWLIST.keys() - source.keys()):
        errors.append(f"TOKEN_ALLOWLIST: obsolete key: {key!r}")
    for language, table in tables.items():
        missing = source.keys() - table.keys()
        extra = table.keys() - source.keys()
        bad = [key for key in source.keys() & table.keys()
               if Counter(PLACEHOLDER.findall(source[key]))
               != Counter(PLACEHOLDER.findall(table[key]))]
        for label, keys in (("missing", missing), ("obsolete", extra), ("placeholder mismatch", bad)):
            for key in sorted(keys):
                errors.append(f"{language}: {label}: {key!r}")
        if language != "en":
            for key in sorted(source.keys() & table.keys()):
                value = table[key]
                match = FORBIDDEN_LIZARD.search(value)
                if match:
                    errors.append(
                        f"{language}: translated Lizard ({match.group(0)!r}): {key!r}"
                    )
                if key not in TOKEN_ALLOWLIST:
                    missing_tokens = [
                        tok for tok in dict.fromkeys(PROTECTED_TOKEN.findall(source[key]))
                        if tok not in value
                    ]
                    if missing_tokens:
                        errors.append(
                            f"{language}: missing token(s) {missing_tokens}: {key!r}"
                        )
        if args.report:
            covered = len(source) - len(missing) - len(bad)
            percent = 100 * covered / len(source) if source else 0
            print(f"{language:7} {covered}/{len(source)} ({percent:.1f}%)"
                  f"; missing={len(missing)}, obsolete={len(extra)}, placeholders={len(bad)}")
    if not errors:
        errors += roundtrip()
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"i18n: all {len(LANGUAGES)} languages match ({len(source)} keys)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

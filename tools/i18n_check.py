#!/usr/bin/env python3
"""Check the panel's JSON-valued ES-module translation tables."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
LANGUAGES = ("en", "ko", "ja", "zh-Hans", "es", "de", "fr", "pt-BR")
PLACEHOLDER = re.compile(r"\{\d+\}")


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
    for language, table in tables.items():
        missing = source.keys() - table.keys()
        extra = table.keys() - source.keys()
        bad = [key for key in source.keys() & table.keys()
               if Counter(PLACEHOLDER.findall(source[key]))
               != Counter(PLACEHOLDER.findall(table[key]))]
        for label, keys in (("missing", missing), ("obsolete", extra), ("placeholder mismatch", bad)):
            for key in sorted(keys):
                errors.append(f"{language}: {label}: {key!r}")
        if args.report:
            covered = len(source) - len(missing) - len(bad)
            percent = 100 * covered / len(source) if source else 0
            print(f"{language:7} {covered}/{len(source)} ({percent:.1f}%)"
                  f"; missing={len(missing)}, obsolete={len(extra)}, placeholders={len(bad)}")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"i18n: all {len(LANGUAGES)} languages match ({len(source)} keys)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

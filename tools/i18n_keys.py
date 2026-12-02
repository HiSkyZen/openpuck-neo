#!/usr/bin/env python3
"""List the translation keys of the static panel markup (docs/index.html, everything before the bundle).

panel/i18n.js keys an element by its own text with each child element written as {0}, {1}, ... and all whitespace
collapsed; this script computes the same keys from the HTML so a dictionary can be checked against the page.

    python3 tools/i18n_keys.py                 print every key (one per line)
    python3 tools/i18n_keys.py --missing ko    print the keys panel/i18n_ko.js does not translate
"""
import html.parser
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"}
SKIP = {"script", "style", "code", "pre", "textarea", "kbd", "samp", "svg"}
ATTRS = ("title", "placeholder", "aria-label")


def norm(s):
    return " ".join(s.split())


class Node:
    def __init__(self, tag, attrs, parent):
        self.tag, self.attrs, self.parent, self.kids = tag, dict(attrs), parent, []


class Tree(html.parser.HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = Node("#root", [], None)
        self.cur = self.root

    def handle_starttag(self, tag, attrs):
        n = Node(tag, attrs, self.cur)
        self.cur.kids.append(n)
        if tag not in VOID:
            self.cur = n

    def handle_startendtag(self, tag, attrs):
        self.cur.kids.append(Node(tag, attrs, self.cur))

    def handle_endtag(self, tag):
        n = self.cur
        while n is not self.root and n.tag != tag:
            n = n.parent
        if n is not self.root:
            self.cur = n.parent

    def handle_data(self, data):
        self.cur.kids.append(data)


def keys(markup):
    t = Tree()
    t.feed(markup)
    out = []

    def walk(n, skipped):
        skipped = skipped or n.tag in SKIP or n.attrs.get("translate") == "no" or n.attrs.get("id") == "log"
        if skipped:
            return
        for a in ATTRS:
            v = n.attrs.get(a)
            if v and re.search(r"[A-Za-z]", v):
                out.append(norm(v))
        k, i, text = "", 0, False
        for c in n.kids:
            if isinstance(c, str):
                k += c
                text = text or bool(c.strip())
            else:
                k += "{%d}" % i
                i += 1
        if text and re.search(r"[A-Za-z]", k):
            out.append(norm(k))
        for c in n.kids:
            if not isinstance(c, str):
                walk(c, False)

    walk(t.root, False)
    seen, uniq = set(), []
    for k in out:
        if k not in seen:
            seen.add(k)
            uniq.append(k)
    return uniq


def static_keys():
    src = (ROOT / "docs" / "index.html").read_text(encoding="utf-8")
    return keys(src[: src.index("<script>")])


if __name__ == "__main__":
    ks = static_keys()
    if len(sys.argv) > 2 and sys.argv[1] == "--missing":
        dic = (ROOT / "panel" / f"i18n_{sys.argv[2]}.js").read_text(encoding="utf-8")
        have = set(m.group(1).encode().decode("unicode_escape") if "\\u" in m.group(1) else m.group(1)
                   for m in re.finditer(r'^\s*"((?:[^"\\]|\\.)*)":', dic, re.M))
        have = {h.replace('\\"', '"').replace("\\\\", "\\") for h in have}
        ks = [k for k in ks if k not in have]
    for k in ks:
        print(k)

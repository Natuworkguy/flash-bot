"""docs/behaviors/reference.md, made from the headers themselves: run this after changing one of them."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADERS = ROOT / "firmware" / "include"
OUT = ROOT / "docs" / "behaviors" / "reference.md"
PARTS = ("hooks", "robot", "face", "screen", "head", "lights", "sound", "senses", "keep", "talk", "maths")
HEADING = re.compile(r"^/\* --- (.+?)\s*-{2,}\s*\*/$|^/\* --- (.+?)\s*-{2,}$")
SKIP = re.compile(r'^(#ifndef FLASHBOT_|#define FLASHBOT_|#ifdef __cplusplus|extern "C" \{$|\}$|#endif$|#include )')


def prose(comment: str) -> list[str]:
    """A comment's text, its examples (indented further) as code."""

    out, code = [], False
    for line in comment.strip("\n").rstrip().splitlines():
        line = re.sub(r"^ \* ?", "", line)
        deep = line.startswith("   ")
        if deep != code and (deep or line.strip()):
            out.append("```c" if deep else "```")
            code = deep
        out.append(line[4 if line.startswith("    ") else 2:] if code else line.strip())
    if code:
        out.append("```")
    return out


def chapter(name: str, path: Path) -> list[str]:
    text = path.read_text(encoding="utf-8")
    top, rest = re.match(r"/\* ?(.*?)\*/\n(.*)", text, re.S).groups()
    shown = path.relative_to(HEADERS).as_posix()
    out = [f"## {name.capitalize()}", "", *prose(top.replace(shown + ": ", "", 1)), ""]
    out[2] = out[2][:1].upper() + out[2][1:]
    code: list[str] = []

    def flush() -> None:
        while code and not code[0].strip():
            code.pop(0)
        while code and not code[-1].strip():
            code.pop()
        if code:
            out.extend(["```c", *code, "```", ""])
        code.clear()

    lines, i, depth = rest.splitlines(), 0, 0
    while i < len(lines):
        line = lines[i]
        found = HEADING.match(line)
        if found:
            flush()
            out.extend([f"### {(found.group(1) or found.group(2)).strip().rstrip('.')}", ""])
            if not line.endswith("*/"):  # what is said of the whole section comes with it
                said = []
                while True:
                    i += 1
                    said.append(lines[i].replace("*/", ""))
                    if "*/" in lines[i]:
                        break
                out.extend([*prose("\n".join(said)), ""])
        elif depth or not SKIP.match(line):
            code.append(line)
            depth += line.count("{") - line.count("}")
        i += 1
    flush()
    return out


def made() -> str:
    out = ["# What a behavior can use", "",
           "Everything in `flashbot.h`, part by part, then direct access. Made from the headers by `scripts/behavior_docs.py`:",
           "change them, not this. How to begin is in [the guide](README.md).", ""]
    out += [f"- [{name.capitalize()}](#{name})" for name in (*PARTS, "direct access")]
    out[-1] = "- [Direct access](#direct-access)"
    out.append("")
    for name in PARTS:
        out += chapter(name, HEADERS / "flashbot" / f"{name}.h")
    out += chapter("direct access", HEADERS / "flashbot_direct.h")
    return "\n".join(out).rstrip() + "\n"


if __name__ == "__main__":
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(made(), encoding="utf-8")
    print(f"Wrote {OUT.relative_to(ROOT)}.", file=sys.stderr)

#!/usr/bin/env python3
"""Vendor or check the Lucide icons named in assets/icons/icons.map.

  python3 tools/fetch_icons.py --check            verify every mapped icon is vendored
  python3 tools/fetch_icons.py LUCIDE_CHECKOUT    copy the mapped icons (and the
                                                  licence) from a lucide-icons/lucide
                                                  checkout, removing unused ones

Get a checkout with:
  git clone --depth 1 --branch <version> https://github.com/lucide-icons/lucide
"""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAP = ROOT / "assets/icons/icons.map"
OUT = ROOT / "assets/icons/lucide"


def read_map() -> dict[str, str]:
    entries: dict[str, str] = {}
    for n, raw in enumerate(MAP.read_text().splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        m = re.fullmatch(r"([a-z0-9_.]+)\s+([a-z0-9-]+)", line)
        if not m:
            sys.exit(f"icons.map:{n}: cannot parse: {raw.strip()}")
        if m[1] in entries:
            sys.exit(f"icons.map:{n}: action {m[1]} mapped twice")
        entries[m[1]] = m[2]
    return entries


def check() -> int:
    names = set(read_map().values())
    missing = sorted(n for n in names if not (OUT / f"{n}.svg").is_file())
    if not (OUT / "LICENSE").is_file():
        missing.append("LICENSE")
    if missing:
        print("Missing from assets/icons/lucide/: " + ", ".join(missing), file=sys.stderr)
        return 1
    print(f"OK: {len(names)} icons vendored for {len(read_map())} actions")
    return 0


def vendor(src: Path) -> int:
    icons = src / "icons"
    names = set(read_map().values())
    missing = sorted(n for n in names if not (icons / f"{n}.svg").is_file())
    if missing:
        print("Not in this Lucide version: " + ", ".join(missing), file=sys.stderr)
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.svg"):
        if old.stem not in names:
            old.unlink()
    for n in sorted(names):
        shutil.copyfile(icons / f"{n}.svg", OUT / f"{n}.svg")
    shutil.copyfile(src / "LICENSE", OUT / "LICENSE")
    version = subprocess.run(["git", "-C", str(src), "describe", "--tags", "--always"],
                             capture_output=True, text=True).stdout.strip() or "unknown"
    (OUT / "VERSION").write_text(version + "\n")
    print(f"Vendored {len(names)} icons from Lucide {version}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) == 2 and sys.argv[1] == "--check":
        sys.exit(check())
    if len(sys.argv) == 2:
        sys.exit(vendor(Path(sys.argv[1])))
    print(__doc__)
    sys.exit(2)

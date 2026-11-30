#!/usr/bin/env python3
"""Write dist/THIRD_PARTY_NOTICES.txt of the toolkit release (DEVELOPING.md "Making a release").

  gen_notices.py [--from <the build checkout's dist/THIRD_PARTY_NOTICES.txt>] [--out dist/THIRD_PARTY_NOTICES.txt] [--check]

The toolkit links the same libraries and loads the same DLLs as the program of the checkout it builds in (Aurora, Dawn, SDL3, nod
and the rest), at the same pinned versions. Their notices are taken from that checkout's committed notices file (which its own
generator writes from the licence texts), with the "In:" lines naming the toolkit's files; the toolkit's own third-party parts are
added from third_party/: Cascadia Mono, Noto Sans and stb_image.

--check compares instead of writing (exit status 1 when the committed file is not what this script writes now): tools/package.py
runs it, so a release never carries notices older than the libraries it ships.
"""
import argparse
import re
import sys
from pathlib import Path

TOOLKIT = Path(__file__).resolve().parents[1]
BUILD_CHECKOUT = TOOLKIT.parent
SOURCE = BUILD_CHECKOUT / "dist" / "THIRD_PARTY_NOTICES.txt"
OUT = TOOLKIT / "dist" / "THIRD_PARTY_NOTICES.txt"
RULE = "=" * 100
SUB = "-" * 100

# Entries taken from the source file -> the "In:" line in the toolkit's file. Only what the toolkit's programs link or load
# (tools/package.py checks every shipped DLL and every library on the programs' link lines against this file).
TAKE = {
    "aurora": "fk_toolkit.exe",
    "imgui": "fk_toolkit.exe",
    "freetype": "fk_toolkit.exe",
    "fmt": "fk_toolkit.exe",
    "abseil": "fk_toolkit.exe",
    "xxhash": "fk_toolkit.exe",
    "zstd": "fk_toolkit.exe, nod.dll",
    "sqlite": "fk_toolkit.exe",
    "tracy": "fk_toolkit.exe (linked, profiling off)",
    "libpng": "libpng16.dll",
    "zlib-ng": "zlib1.dll",
    "sdl3": "SDL3.dll",
    "dawn": "webgpu_dawn.dll",
    "dxcompiler": "dxcompiler.dll",
    "dxil": "dxil.dll",
    "nod": "nod.dll",
    "appendix-apache-2.0": "referenced above",
    "appendix-lgpl-2.1": "referenced above",
}
# Entries of the source file the toolkit does not use (the program's network layer and its menu's typeface and icons). Every
# entry of the source file must be in TAKE or here, so that a library added there is looked at here too.
SKIP = {"enet", "monocypher", "miniupnpc", "atkinson-hyperlegible-next", "lucide"}


def parse(text: str) -> list[tuple[str, list[str]]]:
    """The entries of a notices file: (id, lines from the "[id] title" line to the line before the next rule)."""
    lines, out = text.replace("\r\n", "\n").split("\n"), []
    starts = [i for i, line in enumerate(lines) if line == RULE]
    for a, b in zip(starts, starts[1:] + [len(lines)]):
        block = lines[a + 1:b]
        m = re.match(r"\[([a-z0-9][a-z0-9.-]*)\] ", block[0]) if block else None
        if m and len(block) > 1 and block[1].startswith("In: "):
            out.append((m.group(1), block))
    return out


def own_entries() -> list[tuple[str, list[str]]]:
    fonts, stb = TOOLKIT / "third_party" / "fonts", TOOLKIT / "third_party" / "stb"

    def entry(eid, title, where, version, licence, *texts):
        body = [f"[{eid}] {title}", f"In: {where}", f"Version: {version}", f"Licence: {licence}", SUB]
        for t in texts:
            body += [t.strip("\n"), ""]
        return eid, body
    return [
        entry("noto-sans", "Noto Sans (the interface typeface where Segoe UI is missing)", "fk_toolkit.exe",
              "google/fonts ofl/notosans/NotoSans[wdth,wght].ttf: static instances at weights 400 and 600, subset to Latin-1, "
              "Latin Extended-A and common punctuation", "SIL Open Font License 1.1",
              (fonts / "OFL-NotoSans.txt").read_text(encoding="utf-8")),
        entry("stb-image", "stb_image (PNG and JPEG reading)", "fk_toolkit.exe", "2.29 (nothings/stb)",
              "MIT (chosen from MIT or public domain)", (stb / "LICENSE").read_text(encoding="utf-8")),
        entry("cascadia-mono", "Cascadia Mono (the code typeface)", "fonts/CascadiaMono-Regular.ttf, fonts/CascadiaMono-Bold.ttf",
              "2407.24 (microsoft/cascadia-code release CascadiaCode-2407.24.zip, ttf/static/), unmodified",
              "SIL Open Font License 1.1 (also in fonts/OFL-CascadiaMono.txt)",
              (fonts / "OFL-CascadiaMono.txt").read_text(encoding="utf-8")),
    ]


def build(source: str) -> str:
    entries = parse(source)
    ids = [eid for eid, _ in entries]
    unknown = [eid for eid in ids if eid not in TAKE and eid not in SKIP]
    missing = [eid for eid in TAKE if eid not in ids]
    if unknown or missing:
        raise SystemExit("gen_notices: the source notices changed: "
                         + "; ".join(([f"new entries {unknown} (add each to TAKE or SKIP)"] if unknown else [])
                                     + ([f"entries {missing} are gone (update TAKE)"] if missing else [])))
    taken = []
    for eid, block in entries:
        if eid in TAKE:
            taken.append((eid, [block[0], f"In: {TAKE[eid]}"] + block[2:]))
    # the toolkit's own parts after the libraries, before the appendices
    cut = next(i for i, (eid, _) in enumerate(taken) if eid.startswith("appendix-"))
    taken[cut:cut] = own_entries()
    contents = []
    for eid, block in taken:
        title = block[0][len(eid) + 3:]
        contents.append(f"  [{eid}] {title}  ({block[1][4:]})")
    head = ["THIRD-PARTY SOFTWARE NOTICES", "",
            "The Falsebound Kingdom Toolkit uses the third-party software listed below. Each entry names the file it is in, its",
            "version and its licence, followed by the copyright notices and licence texts that its licence asks to be passed on.", "",
            "fk_isotool, fk_script, fk_data, fk_event and fk_stage contain only the toolkit's own code.", "",
            "Contents:", *contents, ""]
    parts = ["\n".join([RULE] + [line.rstrip() for line in block]).rstrip("\n") + "\n\n" for _, block in taken]
    return "\n".join(head) + "\n" + "".join(parts) + RULE + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--from", dest="source", type=Path, default=SOURCE, help="the build checkout's notices file")
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--check", action="store_true", help="compare with --out instead of writing it")
    args = ap.parse_args()
    if not args.source.is_file():
        raise SystemExit(f"gen_notices: {args.source} not found (the toolkit builds inside a checkout that has dist/)")
    text = build(args.source.read_text(encoding="utf-8"))
    if args.check:
        have = args.out.read_text(encoding="utf-8").replace("\r\n", "\n") if args.out.is_file() else None
        if have != text:
            print(f"gen_notices: {args.out} is out of date (run python tools/gen_notices.py and commit it)", file=sys.stderr)
            return 1
        print(f"gen_notices: {args.out} is up to date")
        return 0
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8", newline="\n")   # package.py writes the release copy with CRLF
    print(f"wrote {args.out} ({len(text):,} characters)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

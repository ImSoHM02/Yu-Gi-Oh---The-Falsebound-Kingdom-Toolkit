#!/usr/bin/env python3
"""Make the toolkit's Windows release folder and zip (DEVELOPING.md "Making a release").

  package.py --build-dir <build folder> --out <parent folder> [--dol <main.dol>] [--disc <image>] [--version <text>]
             [--no-pdb] [--zip] [--replace]

Writes <out>/fk_toolkit-<version>-windows-x64/ (the version: --version, else `git describe --tags --always --dirty` of this
repository) with exactly what a user needs:

  fk_toolkit.exe and the command-line tools (fk_isotool, fk_script, fk_data, fk_event, fk_stage); the DLLs they load from their own
  folder (found from their import tables, plus the two shader compiler DLLs Dawn loads at run time); fonts/ (Cascadia Mono and its
  licence); guides/ (the user guides: every tracked top-level *.md but the developer files, where Help > Guides opens them) and a
  copy of README.md at the top (its links to the guides pointing into guides/); THIRD_PARTY_NOTICES.txt (dist/, written by
  tools/gen_notices.py); and the programs' .pdb files (symbols for crash reports; --no-pdb leaves them out). The guides, the README
  and the notices get Windows line ends.

Fails (exit status 1, folder left for inspection) when
  * a program or DLL imports a DLL that is neither next to it nor a part of Windows or the Visual C++ runtime;
  * a shipped DLL or a library on a program's link line (build.ninja) has no entry in the notices, or the notices are older than
    what tools/gen_notices.py writes now;
  * a guide that the Help menu names (tk_app.cpp) is not shipped, or the folder holds any file it should not;
  * the content scan finds game data from the disc in the folder (--dol: the disc's main.dol; --disc adds the tables in host
    layout, which the game program of the same build folder writes with --dump-data into a temporary folder deleted afterwards).
--zip also writes <folder>.zip (the folder's files at the top level of the archive, as in the game program's release zip).

The checks and the content scan are those of the checkout the toolkit builds in (its tools/package.py and tools/content_scan.py),
loaded from there, so both releases follow the same rules.
"""
import argparse
import importlib.util
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

TOOLKIT = Path(__file__).resolve().parents[1]
CHECKOUT = TOOLKIT.parent
PLATFORM = "windows-x64"
GUI = "fk_toolkit.exe"
PROGRAMS = [GUI, "fk_isotool.exe", "fk_script.exe", "fk_data.exe", "fk_event.exe", "fk_stage.exe"]
FONTS = ["CascadiaMono-Regular.ttf", "CascadiaMono-Bold.ttf", "OFL-CascadiaMono.txt"]
GUIDES = "guides"
NOTICES = TOOLKIT / "dist" / "THIRD_PARTY_NOTICES.txt"
DEV_DOCS = {"DESIGN.md", "PRODUCT.md", "DEVELOPING.md"}   # developer files: never shipped
# Libraries on the toolkit programs' link lines that are the project's own code (the toolkit's libraries are built in the
# toolkit/ folder of the build; decomp_* and port_* are the game code and the platform layer the viewer draws with). Everything
# else goes through the checkout's LINK_RULES.
OWN_LIBS = r"(^|/)(toolkit/\w+|decomp_\w+|port_\w+)\.lib$"


def load(name: str, path: Path):
    """A module loaded by path (the checkout's tools/ has its own package.py and gen_notices.py)."""
    if not path.is_file():
        raise SystemExit(f"package: {path} not found (the toolkit builds and is packaged inside the checkout it belongs to)")
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def version() -> str:
    try:
        return subprocess.check_output(["git", "-C", str(TOOLKIT), "describe", "--tags", "--always", "--dirty"], text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        raise SystemExit("package: `git describe` failed; give the version with --version")


def shipped_dlls(pkg, build: Path) -> tuple[list[str], set[str]]:
    """The DLLs next to the programs that they need (imports, recursively, plus the run-time loaded ones), and the VC runtime used."""
    present = {p.name.lower(): p.name for p in build.glob("*.dll")}
    for n in pkg.RUNTIME_LOADED:
        if n.lower() not in present:
            raise SystemExit(f"package: {n} is missing from {build} (Dawn loads it at run time)")
    programs = {p.lower() for p in PROGRAMS}
    ship, vc, errors = {}, set(), []
    todo = [build / p for p in PROGRAMS] + [build / n for n in pkg.RUNTIME_LOADED]
    while todo:
        f = todo.pop()
        if f.name.lower() not in programs:
            ship[f.name.lower()] = f.name
        for imp in pkg.pe_imports(f):
            low = imp.lower()
            if low in present:
                if low not in ship:
                    todo.append(build / present[low])
            elif low in pkg.VC_RUNTIME:
                vc.add(low)
            elif not (low in pkg.WINDOWS or low.startswith(("api-ms-win-", "ext-ms-win-"))):
                errors.append(f"{f.name} imports {imp}, which is not in the build folder and not a part of Windows")
    if errors:
        raise SystemExit("package: " + "\n         ".join(errors))
    return sorted(ship.values(), key=str.lower), vc


def link_libraries(build: Path) -> dict[str, list[str]]:
    """The LINK_LIBRARIES of each program in build.ninja."""
    lines = (build / "build.ninja").read_text(encoding="utf-8", errors="replace").splitlines()
    out = {}
    for exe in PROGRAMS:
        head = re.compile(rf"^build {re.escape(exe)}( \|[^:]*)?:")
        for i, line in enumerate(lines):
            if head.match(line):
                libs = []
                for follow in lines[i + 1:]:
                    if not follow.startswith("  "):
                        break
                    m = re.match(r"\s+LINK_LIBRARIES = (.*)", follow)
                    if m:
                        libs = [t.replace("\\", "/") for t in m.group(1).split() if t.lower().endswith(".lib")]
                out[exe] = libs
                break
        else:
            raise SystemExit(f"package: no link line for {exe} in {build / 'build.ninja'}")
    return out


def check_notices(pkg, dlls: list[str], links: dict[str, list[str]]) -> list[str]:
    entries = pkg.notices_entries(NOTICES.read_text(encoding="utf-8"))
    errors = []
    for dll in dlls:
        if not any(re.search(rf"(^|[ ,(]){re.escape(dll)}($|[ ,)])", where, re.I) for where in entries.values()):
            errors.append(f"{dll} is shipped but no notices entry names it in its 'In:' line")
    for exe, libs in links.items():
        for lib in libs:
            if re.search(OWN_LIBS, lib, re.I):
                continue
            for pattern, eid in pkg.LINK_RULES:
                if re.search(pattern, lib, re.I):
                    if eid not in (None, "windows") and eid not in entries:
                        errors.append(f"{exe}: {lib} is linked; its notices entry [{eid}] is missing")
                    elif eid not in (None, "windows") and exe != GUI:
                        errors.append(f"{exe}: {lib} is linked, but the notices say the command-line tools have only own code")
                    break
            else:
                errors.append(f"{exe}: {lib} is linked but unknown to package.py (add it to OWN_LIBS or a notices entry)")
    # the toolkit's own third-party parts (compiled in or shipped from third_party/)
    for eid in ("noto-sans", "stb-image", "cascadia-mono"):
        if eid not in entries:
            errors.append(f"the notices entry [{eid}] is missing")
    return errors


def user_guides() -> list[str]:
    """Tracked top-level *.md files, without the developer files (an untracked local file never ships)."""
    out = subprocess.run(["git", "-C", str(TOOLKIT), "ls-files", "--", "*.md"], capture_output=True, text=True, check=True).stdout
    return sorted(n for n in out.split() if "/" not in n and n not in DEV_DOCS)


def menu_guides() -> list[str]:
    """The guide files the Help menu and the start screen open (k_guides in tk_app.cpp)."""
    src = (TOOLKIT / "tk_app.cpp").read_text(encoding="utf-8")
    block = re.search(r"k_guides\[\]\[3\] = \{(.*?)\n\};", src, re.S)
    if not block:
        raise SystemExit("package: k_guides not found in tk_app.cpp")
    return re.findall(r'"([^"/]+\.md)" \}', block.group(1))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build-dir", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path, help="folder to write the release folder (and zip) into")
    ap.add_argument("--dol", type=Path, help="the disc's main.dol for the content scan (default: the checkout's decomp orig/)")
    ap.add_argument("--disc", type=Path, help="the disc image: also scan for the host-layout tables (--dump-data)")
    ap.add_argument("--version", help="the version in the folder name (default: git describe of this repository)")
    ap.add_argument("--no-pdb", dest="pdb", action="store_false", help="leave out the .pdb files (default: included)")
    ap.add_argument("--zip", action="store_true", help="also write <folder>.zip")
    ap.add_argument("--replace", action="store_true", help="delete an earlier release folder of the same name first")
    args = ap.parse_args()
    if sys.platform != "win32":
        raise SystemExit("package: the toolkit release is made on Windows (it reads the Windows build)")

    gen = load("tk_gen_notices", TOOLKIT / "tools" / "gen_notices.py")
    pkg = load("checkout_package", CHECKOUT / "tools" / "package.py")
    build = args.build_dir.resolve()
    dol = (args.dol or pkg.REPO / "orig/GYFEA4/sys/main.dol").resolve()
    for exe in PROGRAMS:
        if not (build / exe).is_file():
            raise SystemExit(f"package: {build / exe} not found (build the toolkit first)")
    if not dol.is_file():
        raise SystemExit(f"package: {dol} not found: the content scan needs the disc's main.dol (--dol)")
    if args.disc and not (build / pkg.EXE).is_file():
        raise SystemExit(f"package: --disc needs {build / pkg.EXE} (the game program writes the host-layout tables)")

    # the notices: current, and covering every shipped DLL and linked library
    if gen.build(gen.SOURCE.read_text(encoding="utf-8")) != NOTICES.read_text(encoding="utf-8").replace("\r\n", "\n"):
        print(f"package: {NOTICES} is out of date (run python tools/gen_notices.py and commit it)", file=sys.stderr)
        return 1
    dlls, vc = shipped_dlls(pkg, build)
    errors = check_notices(pkg, dlls, link_libraries(build))
    guides = user_guides()
    errors += [f"the Help menu opens guides/{g}, which is not a tracked top-level guide" for g in menu_guides() if g not in guides]
    if "README.md" not in guides:
        errors.append("README.md is not tracked")
    if errors:
        print("package: the release is not complete:\n  " + "\n  ".join(errors), file=sys.stderr)
        return 1

    name = f"fk_toolkit-{args.version or version()}-{PLATFORM}"
    out = (args.out / name).resolve()
    if out.exists() and any(out.iterdir()):
        if not args.replace:
            raise SystemExit(f"package: {out} is not empty (--replace deletes an earlier release folder)")
        if not (out / GUI).is_file() or not (out / "THIRD_PARTY_NOTICES.txt").is_file():
            raise SystemExit(f"package: {out} does not look like a release folder; not deleting it")
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)

    files = [*PROGRAMS, *dlls]
    for n in files:
        shutil.copy2(build / n, out / n)
    (out / "fonts").mkdir()
    for n in FONTS:
        shutil.copy2(TOOLKIT / "third_party" / "fonts" / n, out / "fonts" / n)
        files.append(f"fonts/{n}")
    (out / GUIDES).mkdir()
    for n in guides:
        pkg.write_crlf(TOOLKIT / n, out / GUIDES / n)
        files.append(f"{GUIDES}/{n}")
    # the front page at the top too, its links to the guides pointing into guides/ (the copy there keeps the links as written)
    front = (TOOLKIT / "README.md").read_text(encoding="utf-8")
    front = re.sub(r"\]\((" + "|".join(re.escape(g) for g in guides) + r")([#)])", rf"]({GUIDES}/\1\2", front)
    (out / "README.md").write_bytes(front.replace("\r\n", "\n").replace("\n", "\r\n").encode("utf-8"))
    pkg.write_crlf(NOTICES, out / "THIRD_PARTY_NOTICES.txt")
    files += ["README.md", "THIRD_PARTY_NOTICES.txt"]
    pdbs = []
    if args.pdb:
        for exe in PROGRAMS:
            pdb = Path(exe).with_suffix(".pdb").name
            if not (build / pdb).is_file():
                raise SystemExit(f"package: {build / pdb} not found (--no-pdb leaves the symbols out)")
            shutil.copy2(build / pdb, out / pdb)
            pdbs.append(pdb)
        files += pdbs

    unexpected = sorted(str(p.relative_to(out)).replace("\\", "/") for p in out.rglob("*")
                        if p.is_file() and str(p.relative_to(out)).replace("\\", "/") not in files)
    unexpected += sorted(p.name + "/" for p in out.rglob("*") if p.is_dir() and p.name not in ("fonts", GUIDES))
    if unexpected:
        print(f"package: unexpected files in {out}: {unexpected}", file=sys.stderr)
        return 1

    # Content scan of every binary, the fonts and the symbols (the texts are the repositories' own), with the checkout's scanner.
    scan = [sys.executable, str(CHECKOUT / "tools" / "content_scan.py"), "--dol", str(dol)]
    with tempfile.TemporaryDirectory(prefix="fk_tkpkg_") as tmp:
        if args.disc:
            dump = subprocess.run([str(build / pkg.EXE), "--dump-data", tmp, "--disc", str(args.disc)], capture_output=True, text=True)
            if dump.returncode != 0 or not (Path(tmp) / "host").is_dir():
                print(f"package: --dump-data failed (exit {dump.returncode}):\n{dump.stderr[-2000:]}", file=sys.stderr)
                return 1
            scan += ["--host-tables", str(Path(tmp) / "host")]
        binaries = [n for n in files if n.endswith((".exe", ".dll", ".pdb", ".ttf"))]
        result = subprocess.run(scan + [str(out / n) for n in binaries])
    if result.returncode != 0:
        print("package: the content scan found game data in the release folder", file=sys.stderr)
        return 1

    total = 0
    print(f"\n{out}:")
    for n in files:
        size = (out / n).stat().st_size
        total += size
        print(f"  {size:>12,}  {n}")
    print(f"  {total:>12,}  total ({len(files)} files)")
    if vc:
        print(f"  needs the Visual C++ Redistributable (x64) for: {', '.join(sorted(vc))}")
    if args.zip:
        archive = out.parent / f"{name}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for n in files:
                z.write(out / n, n)
        print(f"  {archive.stat().st_size:>12,}  {archive}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

# Fonts

* `CascadiaMono-Regular.ttf`, `CascadiaMono-Bold.ttf`: Cascadia Mono 2407.24 (Microsoft, https://github.com/microsoft/cascadia-code,
  release `CascadiaCode-2407.24.zip`, `ttf/static/`), unmodified. SIL Open Font License 1.1: `OFL-CascadiaMono.txt`. The build copies
  them to `fonts/` next to `fk_toolkit.exe`; the toolkit's code views, ids, offsets and bytes use them.
* `noto_sans_regular.inc`, `noto_sans_semibold.inc`: Noto Sans (The Noto Project Authors, https://github.com/google/fonts,
  `ofl/notosans/NotoSans[wdth,wght].ttf`), static instances at weight 400 and 600, subset to Latin-1, Latin Extended-A and common
  punctuation by `tools/make_fonts.py`, as C arrays. SIL Open Font License 1.1: `OFL-NotoSans.txt`. Compiled into the program as the
  interface face for systems without Segoe UI (which is read from the Windows fonts folder at run time and never shipped).

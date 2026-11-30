# Falsebound Kingdom Toolkit

An all-in-one tool for Yu-Gi-Oh! The Falsebound Kingdom (GameCube, USA, `GYFEA4`): a model viewer and extractor, a model importer, a
disc patcher, a mission script editor, a cut-scene editor, an editor of the game's tables and text, a map stage painter, a new-monster
maker and an attack-effect skin editor in one window, with more tools to come as tabs. The models are drawn by the game's own model
library (HSD) through Aurora. The toolkit writes your changes as a patched copy of your disc image, as a `.fkp` patch file to share,
or as a mod folder.

The game's file formats, data and rules are written up on the project's website: <https://snorl.ax/fbk/>.

## Download

Releases are on the [Releases page](https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-Toolkit/releases). The first one
is a Windows pre-release: unzip it anywhere and start `fk_toolkit.exe`.
It needs the Microsoft Visual C++ Redistributable (x64); most PCs already have it. If the toolkit says `VCRUNTIME140.dll` or
`MSVCP140.dll` is missing, install it from Microsoft: <https://aka.ms/vs/17/release/vc_redist.x64.exe>.

The zip holds:

* `fk_toolkit.exe`: the GUI (its options are in [MANUAL.md](MANUAL.md), "Command line").
* `fk_isotool.exe`: the Patch tab's command-line twin ([IMPORT.md](IMPORT.md), "fk_isotool"). Both use the same patcher.
* `fk_script.exe`: the Scripts tab's command-line twin ([SCRIPTS.md](SCRIPTS.md)).
* `fk_data.exe`: the Text & Data tab's command-line twin ([DATA.md](DATA.md)).
* `fk_event.exe`: the Cut-scenes tab's command-line twin ([EVENTS.md](EVENTS.md)).
* `fk_stage.exe`: the Stages tab's command-line twin ([STAGES.md](STAGES.md)).
* the guides below, in `guides/`, which the start screen and Help > Guides open.

## First start

Start `fk_toolkit.exe` and pick your own disc image of the USA game with **Open disc image…**. Nothing from the game comes with the
toolkit. The toolkit reads your disc image and never writes to it. Exports, imported archives and patched images contain the game's
data: keep them private. `.fkp` patch files carry only your own changes and are the way to share a change ([IMPORT.md](IMPORT.md),
"Sharing a model").

The start screen then asks what you want to work on (monsters, battles and maps, the story, exploring the game, or all tools) and
shows that area's tabs. [MANUAL.md](MANUAL.md) has the rest, starting with "Starting it".

## Guides

| Guide | What it covers |
|---|---|
| [MANUAL.md](MANUAL.md) | Opening a disc, the window, every tab, making a mod, the command line, glTF export. |
| [IMPORT.md](IMPORT.md) | Importing a model from Blender (glTF), disc patches and `.fkp` files (`fk_isotool`). |
| [SCRIPTS.md](SCRIPTS.md) | Mission scripts: commands, the checker, a worked example (`fk_script`). |
| [DATA.md](DATA.md) | The game's tables and the text bank (`fk_data`). |
| [EVENTS.md](EVENTS.md) | Cut-scenes and new cut-scene numbers (`fk_event`). |
| [STAGES.md](STAGES.md) | New map stages: painting the terrain, the bases, the scenery, the mod folder (`fk_stage`). |

## Build

The toolkit builds inside a checkout of the PC port repository
(`https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-PC`), which provides Aurora (a GameCube SDK
reimplementation on SDL3 and WebGPU), the game-format converter and the game's model library (HSD):

    git clone --recurse-submodules https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-PC.git fbk
    cd fbk
    git clone https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-Toolkit.git toolkit
    python tools/pcbuild.py --build-dir <build dir> configure
    python tools/pcbuild.py --build-dir <build dir> build fk_toolkit
    python tools/pcbuild.py --build-dir <build dir> build fk_isotool

The parent project adds `toolkit/` when it is there; `fk_stage`, `fk_script`, `fk_data` and `fk_event` build the same way, and a plain
`build` builds them all. Windows, clang-cl (that repository's README lists what the build needs). `fk_isotool` is plain C with no Aurora (`isotool/fk_iso.c` and `isotool/fk_isotool.c`) and builds on its own with any
C compiler. The parts that come from that repository (Aurora, the model library and the libraries they bring) are credited in
its `CREDITS.md`.

## Use of AI

This project was made with heavy use of AI: most of the code, the tools and the docs were written by Claude (Anthropic) working as
coding agents under the maintainer's direction, and the maintainer decides, reviews and tests.

## Credits

* Fonts, in `third_party/fonts/` with their licences (`README.md` there): Cascadia Mono by Microsoft and Noto Sans by the Noto
  Project Authors, both under the SIL Open Font License 1.1 (`OFL-CascadiaMono.txt`, `OFL-NotoSans.txt`).
* `stb_image.h` by Sean Barrett (https://github.com/nothings/stb), the image reader of the Scene tab's backgrounds; its licence is
  in `third_party/stb/LICENSE`.
* [Aurora](https://github.com/encounter/aurora) by encounter and the libraries it brings (SDL3, Dawn, Dear ImGui with FreeType, zlib
  and others).

## Licence

No licence has been chosen yet: all rights reserved. The credits for imported code, libraries and community research are in the
Credits section above.

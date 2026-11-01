# Falsebound Kingdom Toolkit

An all-in-one tool for Yu-Gi-Oh! The Falsebound Kingdom (GameCube, USA, `GYFEA4`): a model viewer and extractor, a model importer, a
disc patcher, a mission script editor, a cut-scene editor, an editor of the game's tables and text, a map stage painter, a new-monster
maker and an attack-effect skin editor in one window, with more tools to come as tabs. "Making a mod" below walks through every kind of
change a mod folder can carry. The models are drawn by the game's own model library (HSD) through
Aurora.

* `fk_toolkit.exe`: the GUI (formerly `fk_modelview.exe`; every command-line option of the viewer still works, see below).
* `fk_isotool.exe`: the Patch tab's command-line twin (`IMPORT.md`, "fk_isotool"). Both use the same patcher library,
  `isotool/fk_iso.c` (`fk_iso.h`).
* `fk_script.exe`: the Scripts tab's command-line twin (`SCRIPTS.md`).
* `fk_data.exe`: the Text & Data tab's command-line twin (`DATA.md`).
* `fk_event.exe`: the Cut-scenes tab's command-line twin (`EVENTS.md`).
* `fk_stage.exe`: the Stages tab's command-line twin (`STAGES.md`).

The toolkit reads your own disc image and never writes to it. Exports, imported archives and patched images contain the game's data:
keep them private. `.fkp` patch files carry only your own changes and are the way to share a change (`IMPORT.md`, "Sharing a
model").

## Build

The toolkit builds inside a checkout of the PC port repository
(`https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-PC`, placeholder name), which provides Aurora (a GameCube SDK
reimplementation on SDL3 and WebGPU), the game-format converter and the game's model library (HSD):

    git clone --recurse-submodules https://github.com/ImSoHM02/Yu-Gi-Oh---The-Falsebound-Kingdom-PC.git fbk
    cd fbk
    git clone <this repository> toolkit
    python tools/pcbuild.py --build-dir <build dir> configure
    python tools/pcbuild.py --build-dir <build dir> build fk_toolkit
    python tools/pcbuild.py --build-dir <build dir> build fk_isotool

The parent project adds `toolkit/` when it is there; `fk_stage`, `fk_script`, `fk_data` and `fk_event` build the same way, and a plain
`build` builds them all. Windows, clang-cl (that repository's README lists what the build needs). `fk_isotool` is plain C with no Aurora (`isotool/fk_iso.c` and `isotool/fk_isotool.c`) and builds on its own with any
C compiler.

## Starting it

Double-click `fk_toolkit.exe`. The start screen has **Open disc image…** (a native file dialog for `.iso`/`.gcm`; `Ctrl+O`) and
**Apply someone's .fkp patch…** (it asks for the `.fkp` file, then for your disc image, and opens the Patch tab with the patch's entries in
the pending list, ready to write a patched copy), the recently opened images with when they were opened (**Open** on each; a missing file
says so), the option to reopen the last image at start (on by default), the guides (README, SCRIPTS, EVENTS, DATA and IMPORT, opened with
the program Windows uses for `.md` files, else Notepad; they are copied to `guides/` next to the program) and what each tab does. The tabs
stay disabled until a disc is open. Opening runs in the background with a progress bar; the image is checked first:

* a plain image must carry the GameCube disc magic, the game id `GYFEA4` and the retail `main.dol` (SHA-1
  `1fad2150196a99221f9f52bf748eb25b17076825`); anything else is refused with the reason ("this is disc GALE01, not ...",
  "main.dol SHA-1 ... is not the retail one", "Unknown disc format"). `--no-verify` turns the game checks into warnings.
* compressed images (RVZ...) open for viewing through nod; the Patch tab needs a plain image.

After loading, the SHA-1 of the whole image is computed in the background (about 8 s; the status bar shows it, Cancel stops it) and the
Patch tab shows it. **File > Close disc image** and opening another image work without a
restart: running jobs are cancelled first, the tabs free what they hold, and the pending patch list is emptied.

`fk_toolkit --disc <iso>` opens the image at start (a wrong image ends the program with the reason, as before).

### The window

* **Menu bar.** File (Open disc image… `Ctrl+O`, Apply someone's .fkp patch…, Recent, Close disc image, Exit), Edit (the current tab's
  edit commands), View (Theme: dark or light; Text size: 90 to 150 %; Log; the current tab's view options), Tools (switch tabs, the
  current tab's tools, open the settings folder), Help (Guides, where the documentation is, About). The open disc is named at the right
  of the menu bar (file name, game id, retail or not; the full path as a tooltip).
* **Tabs.** Model Viewer, Scene, Import, Scripts, Cut-scenes, Stages, Text & Data, Patch (and every tab that registers itself, see "Writing a
  tab"). The Patch tab carries the number of pending entries. `Ctrl+Tab` and `Ctrl+Shift+Tab` go to the next and previous tab.
* **Toolbar row.** A full-width row under the tabs with the current tab's actions in named clusters, and the tab's one primary action at
  the right end (on the Patch tab: Update all while entries are out of date, else Write .fkp patch…).
* **Status bar.** The same order on every tab: what is selected, where it is, its size, then the pending patch ("Patch: 3 pending, 1 out
  of date"). At the right, every running job with its progress bar and a Cancel button, then a message for 12 seconds: the last warning
  or error of any tab, or else the current tab's last note, as a plain sentence that starts with the tab's name ("Import: 27 joints had
  no mesh; 55 parts imported as rigid pieces."). A long one is cut at a word with "…" and shown whole in its tooltip; a click opens
  View > Log with that line highlighted. Nothing blocks the window: loading, exports, imports, image writes and checks run on worker
  threads. While a job that uses the game's HSD library runs (an export or an import), the 3D view pauses and says so.
* **Log.** View > Log shows the log as a strip above the status bar (Copy, Clear, hide). It keeps every line as the tools wrote it.
* **Lost edits.** Closing the disc drops what is not saved: Text & Data edits that were not exported, scripts and cut-scenes whose text
  was not saved. The start screen then says so in an "Edits were not kept" banner (until a disc opens again, or Dismiss).
* **Dividers.** The tabs with a side list (Model Viewer, Scene, Import, Text & Data) have a draggable divider between the list and the
  main area (the width is remembered per tab).

### Look and layout

One design system for every tab (`tk_ui.h`, which lists the tokens and components): a dark (default) and a light theme, grouped content
in titled frames, recessed wells for lists, tables and editors, property sheets with right-aligned labels, toolbars of named clusters, one
accent-coloured primary action per tab, amber only for warnings, teal only for "changed", and an icon next to every status. Text is set in
Segoe UI (from the Windows fonts folder; without it the embedded Noto Sans), code, ids, offsets and bytes in Cascadia Mono (in `fonts/`
next to the program, with its SIL Open Font License). View > Text size scales the whole interface. Tab and Shift+Tab move a visible focus
ring over the controls (after a tab switch the first Tab lands on that tab's first control), the arrow keys move it within a group, Space
or Enter presses. Text too long for its list or table cell ends in "…" with the whole text in a tooltip. Sliders show their value in a
field beside a thin track, never under the grab: drag the track, or click the value (or Ctrl+click anywhere) to type one; with the
keyboard, Space then the arrow keys move it.

A small window or a large text size never pushes a tab's primary action off the row: the toolbar first drops its cluster captions and
the shortcuts inside buttons (they stay in the tooltips), then moves its last tools into a **More** menu at the end of the row. Lists drop
their least needed columns before the main column gets too short (the row's tooltip has what is left out), and the side columns put
their main content first: in Text & Data the record's values keep the room and Used by, the raw bytes and Changes shorten.

### Settings

`fk_toolkit.ini` in the toolkit's user folder (`%APPDATA%\fk_toolkit\`, or `--user-dir <dir>`), next to Aurora's `imgui.ini`. It keeps
the recent images (and when they were opened) and the last one, the export folder, the panel width, the theme (`ui_theme`), the text size
(`ui_text_size`, percent), the game program of **Test in game…** (`test_game_program`, `test_game_own_saves`), the widths of the side lists (`viewer_list_w`, `scene_list_w`, `import_list_w`, `data_tree_w`) and the last
folders of each dialog. On the first start the
former viewer's `fk_modelview.ini` (`%APPDATA%\fk_modelview\`, or the same `--user-dir`) is taken over (its export folder); the old file
is left alone. Tools > Open the settings folder shows it.

## Making a mod

A mod folder holds your changes as loose files and data edits, for a game that loads mods from a folder next to the unchanged disc
(the layout is in "Patch tab", **Mod folder…**). Every tab ends in the Patch tab's list, and **Mod folder…** writes the whole list as one
folder. Some changes exist only in a mod folder (new missions, new map stages, new monsters, effect skins, enemy routes); the `.fkp` patch
and the patched image refuse those with the reason.

1. Open your disc image.
2. Make the changes in their tabs (below) and press **Add to patch** in each. A tab's checks say at the point of editing whether the
   game takes a value; **Add to patch** is off while a tab has errors.
3. In the Patch tab, type the mod's name under **Outputs** and press **Mod folder…**; choose a new folder named after your mod. The
   **Report** names every file written, or why nothing was written (one entry the folder cannot carry stops the whole write).
4. Put the folder into the game's mods folder and start the game: its mod list shows the mod with its counts and any refusal, with the
   file, the line and the reason.
5. To change the mod later, open its parts back (Scripts: **New mission…**, **Open from a mod folder…**; New monsters and Effect skins: **Open mod
   folder…**; Stages: **Open…** of the `.fkstage` project; Text & Data: **Import edits…** of `data/toolkit_edits.toml`), change them and
   write into the same folder again: the files it writes are replaced, the others kept.

| What you want | Tab | In the mod folder |
|---|---|---|
| Stats, names and texts of monsters, marshals and skill cards; growth and experience; arenas and stages (scenery, fog, lights, battle camera); missions' armies, start units, debug duels; any message | Text & Data | `data/toolkit_edits.toml` |
| A mission script changed | Scripts | `files/y01.lsc` |
| A mission after a story's last one | Scripts, **New mission** | `missions/y23.lsc`, `data/mission.toml`, `data/text.toml` |
| A new map stage | Stages | `data/stage27.toml`, `files/map027_map_027.dat`, `stage27/...` |
| Ways for a mission's enemy teams to walk (any mission, the game's or a new one) | Scripts, **Map** view, **Enemy routes** | `data/routes.toml` |
| Cut-scenes changed or added | Cut-scenes | `data/events.bin` |
| A monster's model replaced | Import | `files/Model/MONSTER.MRG/042.dat` |
| A card picture replaced | Patch, **Replace record…** on `Texture/PICTURE.MRG` with a PNG or a TPL | `files/Texture/PICTURE.MRG/042.tpl` |
| A new monster | New monsters (its own model from Import's **New monster**) | `data/new_monsters.toml`, `monsters/<key>/` |
| Another basic-attack effect, an effect skin | Effect skins | `data/effect_skins.toml`, `skins/<name>/` |
| A new battle arena (20 to 49), the empty arena 19 taken over | New arenas | `data/arena.toml`, `arena/<id>/`; `mod.ini` `requires` for another mod's arenas |
| Models placed on arenas and stages, your own models from glTF among them | New arenas, Stages (Props; Assets, Mod, **Add glTF…**) | `data/props.toml`, `props/<name>.dat` |
| A unit with a new monster, a duel in a mod's arena | Text & Data | `data/mod_units.toml` |
| Any other file or fixed-size record (a sound cue slot, a movie, a memory card icon) | Patch, **Replace file…** / **Replace record…** | `files/...` |

**A worked example: a new monster.** New monsters, **New monster…**, pick Red-Eyes B. Dragon as the donor. Type a key that starts with
your mod's name (`mymod_fire_drake`), the name "Fire Drake", HP 4321 and ATK 3210 under Members, and choose a PNG under **Model and
picture**. Leave the id on **Automatic** unless a script gives the monster (then **Fixed**, and the Scripts tab names the monster by that
id: `give mode=monster id=0xC0 level=1 popup=0`). Press **Add to patch**, then Patch, **Mod folder…**. The folder has
`data/new_monsters.toml` with the differences from the donor and `monsters/mymod_fire_drake/picture.tpl`. In the game the monster sits in
the card menu's grid by its book order, with the donor's model, sounds and attack effect and its own picture, stats and name.

**What a mod folder cannot carry** (the Report says which entry, and nothing is written): program code (the effect module archives),
bytes of the game code outside its tables, text bank and cut-scenes, files of a size the game's buffers do not take, and cut-scenes
that jump backwards. Write a patched image or an `.fkp` for those instead. `mod.ini` gets the mod's name and a description; add
`author = ...` and `version = ...` lines to it by hand (a later write keeps an existing `mod.ini`).

**Coming:** new arenas, and more new monsters than the 68 the game takes today.

### Test in game

**Test in game…** (the toolbar of the New arenas and Stages tabs, next to the primary slot) tries the place you are editing in the game
program: it puts the place into the Patch tab's list (as **Add to patch** does), writes the whole list as a mod folder into a test folder
and starts the game program straight in the place:

* a new stage on its map, through its **Try it with** mission (under Stage): the briefing and Team Make Up are skipped, the mission's own
  units are deployed, and the map starts with the mission's first window;
* an arena in a battle on it, at the time of day the view's **Time** switch shows: the army of Yugi's first mission against its first
  enemy unit (new arenas need a battle camera that works, which Checks makes sure of).

The first press asks for the game program with the native file dialog and remembers it; **Tools > Choose the game program…** changes it
(the menu shows the one in use). The test folder is in the toolkit's user folder (`test/mods`, emptied before every test, so it holds only
this mod and the mods it requires from the Requires list, copied from where they were read); your own mod folders are never written. The
game program gets a save folder of its own there too (`test/card`), so your saves are never touched; **Tools > Test with my own saves**
lets it use its usual saves instead. The game program runs on its own: the toolkit does not wait for it and never stops it; close it as
usual. Press **Test in game…** again only after closing the last test (the test folder is emptied for the next one).

It refuses, with the reason in the status line and nothing started, when the place has errors in Checks, when a stage has no Try it with
mission (or is one of the game's stages: those are played through their own missions), when the game program is not there any more, or
when the disc is a compressed image (a mod folder needs a plain one).

## Model Viewer tab

Everything the former `fk_modelview` window did. The layout: the catalogue in a frame on the left (behind a divider), the 3D view in the
middle, and frames on the right: **Model** (or **Texture file**) with the file, size, parts and bounds and **Open in Scene**, **Animation**,
**Export** and **View** (each folds away with the chevron on its border). The toolbar has View (Reset camera, Play or Pause) and Export
(Export folder…), and the primary **Export glTF…** at the right end. The status bar names the selection, its file and record, and its size.

* **Catalogue.** `Model/MONSTER.MRG` by id with the name from the DOL's text bank (187 records, `0x00-0xBA`), `Model/SCENE.MRG` (24 event
  scene models), the scenery of the battle arenas (`BATTLEnn.MRG`, 20 pieces per arena) and map stages (`LOCALnn.MRG`), 601 model
  archives in all; and the TPL files of `Texture/*.MRG` (303 images: system, monster pictures, minimaps, event, effect, general, base).
  The layouts are the game's (offset tables in the DOL, read from the disc's `main.dol` at the USA addresses). A group selector and a
  filter (name or id) narrow the list.
* **Viewer.** The archive is converted to host layout (byte order and pointer size, from type descriptors of the game's structures),
  HSD builds the joint tree exactly as the game does (one root, the joint tree of each model set as a child), and
  `HSD_JObjDispAll` draws it in the opaque and translucent passes through Aurora, with HSD's own materials and TEV. The camera orbits
  (left drag), pans (right or middle drag) and zooms (wheel) with the mouse over the view only. The viewer's own lights: an ambient light
  and one infinite light (sliders, optionally following the camera), not the lights of any game scene. Options: lit/flat, grid,
  translucent pass, background colour, field of view, follow-the-pose camera (also in the View menu).
* **Animations.** The archive carries them: `ModelSetDesc.anim[set]`, `matanim[set]`, `shapeanim[set]` for up to nine sets (the game's
  animation ids). The panel lists the sets with their frame counts (the longest frame of any of the three lists, as the game
  measures them), plays one at 30 frames per second with a speed slider or scrubs it, and shows the rest pose of the file. What a set
  *means* is up to the game (set 0 is the idle loop; sets 3 and 4 fall back to 1 and 0 when the monster's table says the model has no own
  ones; sets 5 and 6 end in 4); the viewer does not name them. Camera and light animations of an archive are not played.
* **Texture files.** A TPL entry shows its images (any GX format, I4 to CMPR, C4/C8 palettes) in the view and exports them.
* **Exports.** The Export frame's folder field, Browse… (the native folder dialog) and Open folder, "With animations"; **Export glTF…**
  in the toolbar, and in the frame "Textures of this model", "Images of this texture file", "All monsters (glTF)" and "All textures (PNG)"
  (the last two also in the Tools menu) write into that folder only; with no folder chosen yet the dialog opens first and the export runs when a folder comes back (cancelling exports
  nothing and says so). A folder that cannot be created or written is refused with the system's reason, and so is a folder name the
  exporter cannot write (it opens files with the system code page). Every export is a background job with progress and Cancel (a
  cancelled batch says how far it got); the result stays in the panel and the log. The last folder that worked is remembered;
  `--export-dir` overrides it for a run.

What the glTF export contains, and how it was verified: "glTF export" and "Verification" below.

**Open in Scene** (in the Model frame) puts the shown model into the Scene tab at its animation set and frame.

## Scene tab

Monsters (and any other model of the catalogue: event scene models, arena and stage pieces) placed together, posed joint by joint, in front
of a background, and captured as PNG up to 8K, opaque or with a transparent background. The models are drawn by the game's own model
library, as in the Model Viewer.

The layout: on the left (behind a divider) the **Models** frame and the **Joints** frame with the selected model's joint list; the view in
the middle; on the right the frames **Selected model**, **Joint N**, **IK**, **Pose presets**, **Background**, **Lights**, **Camera**,
**Capture**, **Animated capture** and **Expressions** (each folds away with the chevron on its border). The toolbar has Scene (New scene,
Open scene…, Save scene, Save as…) and View (Frame all), and the primary **Capture…** at the right end. The status bar names the selected
model and joint, the scene file and the number of models.

* **Models.** Add... (a list with a filter, double-click to add; new models are lined up along x), Duplicate, Delete, a visibility tick per
  model, Frame all. Per model: position, rotation (degrees) and scale, and the animation set and frame the pose starts from (or the file's
  rest pose), with Play. **Keep held items in hand** (shown for models that have one): some animations let go of an item the model
  holds; Dark Magician's attack (set 1) throws his staff at frame 0 and catches it at frame 107 (the staff, joint 88, follows a hidden
  joint, 144, while the attack runs). Ticked, the item stays where the hand puts it, as in the model's other animation sets, which switch
  that link off. Only links an animation set switches on and off count as held items; links that every set keeps on are part of the
  skeleton and are left alone (Dark Magician's root joint 1 and his hidden joints 127 to 129). Saved per model in scene files.
* **Pose.** The joint list (the export's `joint_N` numbering, indented by parent; `[mesh]` marks joints with mesh parts of their own,
  `*` edited ones; joints of shared copies cannot be edited) and, for the selected joint, its turn (X, Y, Z degrees, in the joint's own frame
  after the animation's: local = pose x Rz x Ry x Rx, the game's own rotation order) and scale. Reset joint, Reset all joints. In the view
  the joints of the selected model are dots (cyan, pink when edited, yellow when selected) joined by lines to their parents; a click on a
  dot selects the joint, and three rings around it (red X, green Y, blue Z, the joint's own axes) turn it when dragged. Edits stay on top of
  any frame: change the frame or play the set and the edit rides along. The game's matrix code builds the result, so the game's own IK
  chains, classical scaling and skinning behave as in the game. **Move** (a tick under the joint's values, off by default) adds an offset
  to the joint's place in its parent's frame; Reset joint clears it too.
* **IK.** Select a hand or foot joint and make a chain for it: the root is suggested two real bones up the skeleton (joints sitting on
  their child at the same place are not counted) and can be changed to any joint above. The **two bones** solver bends the chain at its
  middle joint (the one farthest from the root-end line, so twist and helper joints between are skipped) on the side of a **bend point**
  (the circle in the view; "Bend as now" puts it where the limb bends now). **Joint by joint** (CCD) turns every joint of a longer chain,
  for tails and necks. Drag the green square in the view (it moves on a plane facing the camera) or type the target. A target out of reach
  stretches the limb straight towards it, the same pose every time (no flip); a target too close to bend to is treated the same way.
  **Pinned** chains are solved again whenever their end has left the target, so a planted foot stays when the model moves, plays or
  another limb changes. The solver only writes ordinary joint turns (measured against the pose the game's matrix code builds after every
  step), so the result saves in scene files and presets, shows in the joint list and can be fine-tuned with the rings. Joints of the game's
  own IK chains (marked "game IK" in the list) are left alone: the game's solve sets their turns every frame. To steer such a chain, move
  the joint its target follows (the list names it, "game IK target: joint N", and a button selects it). Joints scaled to nothing (Larvae
  Moth's joint 33) cannot be turned and are skipped; bones of no length (two joints at one place) fall back to joint by joint.
* **Pose presets.** Save the selected model's set, frame and joint edits under a name; Apply or Delete them later. Presets are per model
  (monster id), in `scene_poses/g<group>_<id>/<name>.fkpose` in the user folder.
* **Expressions.** The game's models have no facial animation data: no eye or mouth texture swaps and no blend shapes on any monster (the
  census below), so the tab offers none. Pose a jaw or head joint where a model has one.
* **Background.** A solid colour, a vertical gradient, an image (PNG, JPG, BMP, TGA or GIF; fill and crop, fit with borders, or stretch;
  any size: images larger than 1024 pixels are drawn as several textures), or one of the game's own places: a **battle arena** (20) or a
  **map stage** (27), by day (where a new scene starts), in the evening or at night, with the lights and fog the game uses there (read from the disc's `main.dol`): the arena's
  scenery pieces placed as in a battle (with the objects shown at that time of day, and the parts of a piece a battle hides at that time
  hidden too (the sea of arena 2 has a sunset strip only in the evening); Rare objects adds the ones a battle shows one time in ten), all eight of
  its lights by their type, and its fog on the pieces that take fog (the models take it when any piece does); a stage as the map shows it
  (its first three lights as ambient, infinite and point light). The pieces are drawn in the battle's order: the last placement first and
  the first one last, each piece whole, then the models from the farthest to the nearest. Glows, light pools, dust and reflections (arena
  6's torches and windows, arena 7's coloured light on the floor, arena 4's dust, arena 8's light shaft) depend on that order. Its own
  lights and fog can be switched off (the viewer's lights then light everything). **Only the models, in its light** leaves the place out
  but keeps its lights and fog on the models: with a transparent capture this gives the models alone, lit exactly as in the full picture.
  Animate the scenery plays the pieces' own animations (water, texture scrolls). Camera to the middle looks at the arena's centre (where
  the battle camera looks) or over the stage. Arena 19 has nothing to show: the game's data places no scenery there and gives it no
  lights or fog (the tab says so and keeps the viewer's lights). No ground shadows are drawn.
* **Lights.** The viewer's ambient and infinite light (sliders, optionally following the camera), or the place's own. **Fill or rim
  light** (off by default): a second infinite light with a colour, a strength and a direction (degrees round the target, 0 = from the
  camera's side and 180 = from behind it for a rim, and a height; it follows the camera unless that is unticked). It lights the models
  only, on top of the viewer's or the place's lights; the place itself keeps the game's lighting. Saved in scene files.
* **Camera.** Orbit (left drag), pan (right or middle drag), zoom (wheel) over the view; field of view, yaw, pitch, distance and target
  as numbers. **Frame every model when the scene opens** (saved in the scene file) moves the camera, keeping its direction and field of
  view, until every visible model fits the picture (the view, or the capture's size for a command-line capture).
* **Capture.** The view's size or a preset or typed size (16 to 7680 pixels a side, at most 7680x4320 in all), Transparent background, and
  Capture... (a save dialog). The picture is drawn tile by tile (tiles of up to 1024 pixels, each with its own part of the camera's frustum,
  so the tiles join without a seam) and read back from the GPU; the panels never end up in it. A transparent capture draws every tile twice,
  on black and on white, and takes each pixel's opacity from the difference and its colour from the black pass: exact for everything the
  game blends over the background (translucent parts, alpha-tested edges, anti-aliased edges). Additive glows, which only add light, come
  out see-through, as they would over any background. The PNG is written in the background.
* **Scene files** (`.fkscene`, JSON): New scene, Open scene..., Save scene, Save as... in the toolbar. A file holds the models by catalogue
  group and id with their place, animation set, frame and edited joints, the camera, background (an image by its path), lights and
  capture settings, and no game data: anyone with the game's disc can open a shared scene.

Captures can be scripted: `fk_toolkit --disc <iso> --scene <file.fkscene> --scene-capture <png> [--capture-size WxH]
[--capture-transparent | --capture-opaque] [--scene-frame-all]` opens the scene, captures it and exits (status 0 when the PNG was written).
`--scene-frame-all` frames every visible model for the capture's size first, as the scene file's own "frame every model" does.

A model's joints can be listed without opening a scene: `fk_toolkit --disc <iso> --scene-joints <model> [--set N] [--frame F] [--keep-held]
[--out <file>]` (the model as a monster id or `group:id`; `--set -1` is the file's rest pose, the default the first animation set) prints
one line per joint: index, parent, the joint's flags, its place in the world at that pose, and what it does: `game-IK` (the game's IK solve
sets its turn), `IK-target(follows N)` (an IK chain aims at it, and it sits on joint N: move N to steer the chain), `constrained(on N)`
(its position is put on joint N; `held-item` when an animation set switches that on and off), `mesh` (mesh parts hang on it), `copy`
(a part of an instance copy), and on the joints others follow `goal-of(IK target N)` and `followed-by(N)`. For example `--scene-joints 24 --set 1 --frame 30` shows Dark Magician's staff, joint 88, `constrained(on
144) held-item mesh` and 19 units from the hand, and with `--keep-held` 1.2 units from it.

* **Animation** (under Capture). Play the selected model's set over a range of frames (or the whole set), with the other models playing
  too or holding still, and/or turn the camera round the target by a number of degrees (a turntable: over the animation, or over a
  chosen number of frames). 30 fps is the game's rate; 60 fps poses the models at half frames, which the game's own keyframe
  interpolation evaluates (no pictures are blended). Loop leaves out the last frame (it would repeat the first). Formats: **APNG** (one
  file, RGBA, transparency kept, each frame's delay 1/30 or 1/60 s), **GIF** (one file, its own 256-colour palette per frame by median
  cut, no dithering; with a transparent background either 1-bit transparency (alpha below half is clear) or composited over a chosen
  colour; delays in hundredths of a second, so 30 fps alternates 3, 3 and 4 and 60 fps plays at 50, the fastest players honour), and
  **PNG frames** (`name_0000.png` ...). The panel shows the frame count, the size and an estimate of the file and the time before it runs,
  then a progress bar with Cancel. Frames are written one at a time as they are captured (only the frame in hand is in memory); animations
  are limited to 3840x2160 in all. The file is written as `name.partial` and renamed at the end; Cancel (or a failure) deletes it, and the
  PNG frames already written. The scene's own frames, playing state and camera are put back afterwards.

`fk_toolkit --disc <iso> --scene-anim <file.fkscene> --anim-out <path> [--anim-format apng|gif|png] [--anim-frames A-B] [--anim-set N]
[--anim-fps 30|60] [--turntable <degrees> [--turntable-frames N]] [--capture-size WxH] [--capture-transparent]` makes an animated capture of
a scene and exits (status 0 when the file was written). Without these options the file's own animation settings are used.

## Import tab

A glTF/glb, as the Model Viewer exports it and edited in Blender, onto a donor monster's skeleton and animations (`IMPORT.md` has the
whole workflow, what the importer does and what it refuses). The layout: the donor list in a frame on the left (behind a divider), the
preview in the middle, and the frames glTF model, Options, Result, Animation and View on the right. The toolbar has glTF (Choose glTF…) and
Import (Import, Save .dat…, Show in Model Viewer), and at the right end the patch slot: **Add to patch**, **Update patch** after a newer
import, **In the patch** when the list holds this result.

1. **glTF model**: Choose glTF / glb... (the last folder is remembered).
2. **Donor monster**: a list with a filter (hex id and name); its skeleton, attach points and all animation sets are kept.
3. **Options**: the texture format (Automatic: CMPR, RGB5A3 where the image has partial alpha; or CMPR, RGB5A3, RGBA8 for all) and
   "Keep material animations" (of replaced meshes).
4. **Import** runs the importer as a background job: its warnings and its refusal ("bone 'Bone.50' is not a joint of the donor", "the
   archive is 884491 bytes, over the record size 0x80000", a JSON error...) are shown in the tab and the log, with the summary (meshes,
   primitives, vertices, triangles, DObjs, PObjs, materials and textures reused or new, archive size; the importer's messages behind a
   link). The result is loaded back through the converter before it is accepted.
5. **Preview**: the view on the right shows the donor; **Original / Imported** switches between the disc's archive and the result, with
   the animation sets and the same view options as the Model Viewer.
6. **Save .dat...** writes the archive (a save dialog; default `monster_NNN.dat`), **Add to patch** puts it in the Patch tab's pending
   list as `Model/MONSTER.MRG` record NNN, **Show in Model Viewer** shows it in the viewer in place of the disc's (the `--override`
   path; "Remove the viewer override" undoes it). **New monster** gives the result to a new monster with this donor instead (the New
   monsters tab opens with it as the monster's own model; the donor keeps its model).

## Patch tab

The disc patcher (`fk_iso.h`; `fk_isotool` does the same from the command line, byte for byte). Toolbar: **Apply a .fkp patch…** (to the
pending list; the arrow beside it also applies one straight to a new patched image) and **Verify a patched image…**; the primary action
at the right is **Update all (N)** while entries are out of date, else **Write .fkp patch…**.

* **Disc** (read only, never changed): the image, the game, whether the game code (`main.dol`) is the retail one and its SHA-1, the image
  SHA-1 (once computed), the size and the file count.
* **Files on the disc**: the 179 files and the game code, filterable by path and by folder, with sizes, offsets and what the pending list
  replaces in each ("Replaced", "1 record"). Select a file to **Replace file…** or **Save original…**; for the archives with fixed-size
  records (`Model/MONSTER.MRG` 0x80000, `Texture/PICTURE.MRG` and `MINIMAP.MRG` 0x1240, `GENERAL.MRG` and `BASE.MRG` 0x1840,
  `sd_intr/SECTL.MRG` 0x100) **Replace record…** picks a record and replaces it or saves the original record. A card picture
  (`Texture/PICTURE.MRG`) also takes a PNG of any size: it is scaled to 96 x 96 and converted to the game's picture format, with the
  record's own header. The game code is listed as
  "Game code (main.dol)" (its disc path `&&systemdata/main.dol` is the tooltip): it is written in place and never grows.
* **Pending replacements**: what the outputs will contain, in order: scripts from the Scripts tab, the game code from Text & Data or
  Cut-scenes, records from the Import tab, files or records replaced here by hand and entries of applied `.fkp` files. Each row says
  where it came from and when it was built, how it fits ("16,688 to 16,864 bytes, fits in place", "401 KB of its 512 KB slot", "moves to
  free space") and its state: **Fits in place**, **Fits its slot**, **Moves to free space**, **Mod folder only** (a new map stage from the Stages tab, the new monsters or the effect skins: only
  **Mod folder…** writes it, and it is then the primary action; the patched image and the `.fkp` refuse the whole list with the reason), or **Out of date** when the tab it was built
  from has changed since ("Scripts has 2 newer changed lines"); **Update** on the row, or Update all, builds it again from the tab. A later
  replacement of the same target replaces the earlier one, which stays listed struck through as **Superseded** until the list is cleared.
  Each addition is checked against the disc (the file exists, the record exists and the data fits it). Clear list, Move up, Move down,
  Remove.
* **Outputs** (the mod name goes into the `.fkp` file and a new mod folder's `mod.ini`); a banner says when entries are out of date
  (writing then uses the older builds):
  * A **new mission** (Scripts, New mission) goes into the mod folder only: while the list has one, Write .fkp patch and Write
    patched ISO are off and say why (the game on a disc has no room for more missions).
  * **Write .fkp patch…**: only what is new (COPY ranges point into the receiver's own disc), with the estimated size. After writing, the
    tab rebuilds every entry from the file on a copy of the disc and compares them ("Verified on a copy of this disc: all 3 entries
    rebuild with matching SHA-1").
  * **Write patched ISO…**: a new image (save dialog). Never the open image (any spelling or link of it is refused), never over the
    source; the free space of the output drive is checked first (the image needs about 1.46 GB); written as `<name>.partial` and renamed at
    the end, so a cancelled or failed write leaves nothing. Records are written in place and zero-filled to their stride; a whole file
    that fits its old size is written in place, a larger one is moved to the free area of the disc (`IMPORT.md`, "fk_isotool").
  * **Mod folder…**: the same changes as a folder of loose files and data edits, for a game that loads mods from a folder next to the
    unchanged disc (folder dialog; the mod name goes into a new folder's `mod.ini`). The layout:

        <mod folder>/
          mod.ini                        name = ..., description = ... (an existing one is kept)
          files/y01.lsc                  a whole file, at its disc path (scripts from the Scripts tab, files replaced by hand)
          files/Model/MONSTER.MRG/042.dat  one record of a fixed-stride archive, named <index>.<ext> (the Import tab's models, pictures)
          data/toolkit_edits.toml        main.dol's table and text edits (Text & Data): [monster.42] base_atk = 1500, [text] 183 = [...]
          data/events.bin                the cut-scene block (Cut-scenes), when a cut-scene changed
          missions/y23.lsc               a new mission's script (Scripts, New mission)
          data/mission.toml              the new missions' table entries: [mission.yugi.22] script, title, key, icon.*, stage, ...
          data/text.toml                 the new missions' own lines: [text] 0x4000 = "Take the fort."
          data/stage27.toml, files/map027_map_027.dat, stage27/...  a new map stage (Stages; STAGES.md "The mod folder")
          data/new_monsters.toml, monsters/<key>/model.dat, picture.tpl  new monsters (New monsters)
          data/effect_skins.toml, skins/<name>/texture45.png  effect skins and monsters' basic-attack modules (Effect skins)
          data/arena.toml, arena/<id>/piece<n>.dat  new arenas (New arenas); mod.ini gets requires = <mods> for the mods whose arenas it uses
          data/mod_units.toml            unit members with a new monster's id, duels in a mod's arena (Text & Data)

    `main.dol` itself never goes into the folder: the folder takes its changes as edits. Every table member is written by its key
    (`DATA.md`, "The edits file"); every changed message as its glyph codes, with the text in a comment, so it reads back exactly;
    the cut-scenes as the block's 104-byte offset table and its commands, or, when the block has more than 51 scripts, more commands
    than the game's room or other ids, as the area of "More cut-scene numbers" (`FKEV` header, ids, offsets, commands; `EVENTS.md`).
    What the folder cannot carry is refused, with the reason in the Report, and then **nothing** is written (the patched image and
    the `.fkp` can still carry it): a `main.dol` byte outside the tables, the text bank and the cut-scenes; `effect/B_MODULE.MRG` and
    `Z_MODULE.MRG` (program code); a file of a size the game's buffer does not take (a mission script is exactly 16,688 bytes, a
    map's terrain `map???_map_???.dat` 41,248, a `MAP???W.DAT` 1,236; `PICTURE.MRG` and the `BATTLE`/`LOCAL` archives at most 0x1D0000,
    `SECTL.MRG` 0x10000, a memory card icon file 0x4000); a cut-scene `jump` or `call` that goes backwards (in a mod folder every
    cut-scene must end, so they may only go forward; the console takes them). Writing into a folder again replaces the files it
    writes and keeps the others; a data file of an earlier write that this one does not produce is named in a warning. A folder whose
    name starts with `.` or `_` gets a warning: such folders are skipped as work in progress. The folder holds whole files (an edited
    script is the game's script): keep it for yourself and share the `.fkp`.
* **Report**: the last write or check: what went into the file per entry ("Copied from your disc: 16,402 bytes. New: 462 bytes."), the
  check of it, or the reason it failed. After writing an image, the toolbar has "Verify the image just written". Every job has progress and
  Cancel in the status bar.

## Scripts tab

The mission script editor (`SCRIPTS.md` is the reference for the text format, every opcode and the worked example; `fk_script` is its
command-line twin). The 56 mission scripts (`y01..y23`, `s01..s22`, `j01..j11`) are the programs that run the game's missions: dialogues,
gifts of monsters, enemy squads, battles and the tests that tell when something happens. The tab needs a plain image (the Patch tab's rule).

* **Toolbar** (the row under the tabs): **Script** (Open text…, Save text…, Save .lsc…), **Edit** (Undo, Redo, Duplicate, Insert
  command…, and apart from them Delete line), **Find** (Find Ctrl+F, Go to line Ctrl+G, Back to line N: where the last jump came from).
  At the right end **Build** and the primary action from the Patch tab's list: **Add to patch**, **Update patch** when the script changed
  since it was added, or "In the patch" when the patch has this version. In a narrow window the shortcuts move from the buttons into
  their tooltips. The Edit menu has Undo, Redo, Find, Replace, Go to line, Back, Duplicate, Delete line, Line below, Toggle comment,
  Insert command, Revert line and Revert file.
* **Mission scripts** (left, in a frame behind a divider you can drag; 360 px by default, remembered): file, story, map number and the
  first win condition of each script in a short form that leaves out the side named by the Story column ("Free MAKHAD" for "Yugi's
  forces free MAKHAD.", "Take RIZ-PHONN" for "Kaiba's forces take control of RIZ-PHONN."; conditions about someone else keep their
  words), in the rest of the list's width and cut with "…" when longer, the briefing's whole sentence in the tooltip; with a filter (it
  searches the whole sentence) and a story switch. An edited script's file cell is tinted with the change colour and a corner mark.
  Edits are kept while you look at other scripts and are dropped when the disc is closed (save the text first; the start screen warns).
* **Editor** (the middle frame, titled with the file name, then story, mission, map and "N lines changed" in the change colour): the
  frame's border carries the view switch **Text | Bytes | Both | Map** (and **Mission** for a new mission) and the tick boxes **Original bytes**, **Unreachable code** and
  **Autocomplete** (on a row inside the frame when the window is narrow). The text is the disassembly as one document you edit like code in
  a code editor (VS Code, Notepad++): a free caret, selections, the clipboard, undo, indenting, comments, line moves (keys below). One line
  is one 16-byte command slot. The text is coloured by what each word is (the colour key below); the gutter shows the line number, the
  slot number the line will have in the file and a
  bar for problems (red errors, amber warnings) or for lines that differ from the disc's version (teal; View > "Change bars in the
  editor" hides them). A line with a problem is underlined with a squiggle; hovering the squiggle or the bar shows the messages. Every
  label in a jump or call is a link: **Ctrl+click** it to jump there (it is underlined under the pointer), **Back** (or Alt+Left)
  returns. A click in the gutter selects the line; the editor does not scroll while the mouse button is held (dragging past an edge
  scrolls). A right click offers Cut, Copy, Paste, Select all, Toggle comment, Duplicate, Delete and Insert line, Insert command and
  Back. Names in comments and message texts come from the disc's text bank. A line's `;~` bytes (see "Original bytes" below) stay with its
  command while you edit: they move with Alt+Up/Down and with Enter in front of the command; a copied or duplicated line has none (its
  unread bytes become zero, which the game does not mind), and when two command lines are joined, the joined line keeps the first one's.
* **Check** (below the editor): the text is assembled and checked a moment after you stop typing (and at once before Build, Save and Add to
  patch). **Errors**, **Warnings** and **Notes** are tick boxes with their counts that filter the list; the slot count ("305 of 1,024
  command slots used") is on the right. Each row has the status, the line, the message and, where the message itself says what would mend
  it (its own advice, or the valid range it names), a dim "Fix: …" line; **Go to line** selects the line, and a message about a
  condition's taken block also offers **Go to the block**. Messages about the header (`node 3: …`, `reward skill card …`) point at their
  directive line. **Build** runs the check with unreachable code included. A script with errors cannot be saved as `.lsc` or added to the
  patch.
* **Selected line** (right): the caret's line and its label (or the label it is under), its slot ("(new)" for an added line; a label
  shows the slot of the command it names), the lines that jump to a label (links), the file and disc offsets of its bytes and the bytes
  themselves, and **Revert line**: back to the disc's version of that line (a new line goes away; Undo brings it back).
* **Changes**: what was added (commands, checks, labels), lines removed, jump targets moved (labels of the disc's version that sit at
  another slot now: the build moves every jump to them), the command slots used (and "was N"), whether it fits (a script is always the
  same size and is written in place), and its state in the patch (Not added, Current, or Out of date with when it was built and how many
  lines changed since). **List changes…** lists the lines that differ from the disc's version, **Show bytes** the byte changes (below),
  and **Revert file** returns to the disc's version (Undo brings your edits back).
* **Names on this line**: the messages, monsters, marshals and skill cards the caret's line names, with their ids; a name opens the
  lookup at its id. **Look up a name…** looks up the game's message texts, monsters, marshals and skill cards by text or id (a double
  click writes a message id into the `msg=` of the caret's line, or at the caret when the line has none); monsters, marshals and skill
  cards can also be typed as their name in quotes.
* **Insert command…** lists every opcode by group with its meaning and a template of its arguments and puts the template at the caret: on
  a blank line it fills the line, with the caret in front of a line's code it goes above that line, otherwise below it; the first argument's
  value is selected, so typing replaces it. **Duplicate** and **Delete line** (and Line below in the Edit menu) work on the caret's line
  (or the selected lines).
* **Autocomplete** (the tick box on the editor frame, also in the View menu; on by default and remembered in `fk_toolkit.ini`): while you
  type, a list offers command names (at the start of an indented line) and directives (after a `.`), the argument names of the line's
  command that are not written yet (`mode=`, `id=`, `taken=`), and values: the names a field knows (`dir=in`, `owner=player`,
  `mode=start_unit`), labels and `next`/`return` for branch targets, and the game's monster, marshal and skill card names in quotes
  (`id="Silver Fang"`; for `give` and `remove` by the line's `mode`/`kind`). The list filters as you type (beginnings first, then words
  that contain the text); **Up/Down** (Page Up/Down) choose, **Enter** or **Tab** accept, **Esc** closes it, **Ctrl+Space** opens it
  anywhere. It never takes a key you meant as text: any other key is typed as usual, a space or a comma closes the list, and when the word
  typed already is the chosen item Enter makes a new line and Tab indents. Accepting an argument name opens the list of its values. With
  Autocomplete on, the editor also shows the arguments of the command being written above its line (the one the caret is in in brackets,
  with its meaning) and closes a quote you open. Switched off: no list, no hint, no closing quote; Enter and Tab only edit.
* **Find (Ctrl+F)** opens a bar at the top of the editor frame and searches the open script in the view you are in. Enter or F3 goes to the
  next match, Shift+Enter or Shift+F3 to the previous one (also the Previous and Next buttons), Esc closes the bar; the counter says "3 of
  17" or "No matches", the search wraps at the end with a note, every match is marked (a blend of the selection and accent colours) and the
  current one is outlined and selected (in the text: the matching characters) and scrolled to; the search continues from the caret. The
  query starts with the selected text (one line, up to 60 characters), or with up to 8 selected bytes (as hex). In the **text** the search
  covers the lines as shown, comments included, so `Blue-Eyes` finds the lines that name it in their comments; **Match case** and **Whole
  word** are off by default, and the matches follow every edit. In the **bytes**, "Bytes as" **Text** searches the Decoded column, the
  meaning of every header field and argument (`Monster Reborn` finds `0x0099`, reward card 1) and the ASCII column; **Hex** searches byte
  values as a hex editor does (`1B 11 11`, spaces optional, `??` for any byte), across rows. In **Both** the search runs in the pane used
  last (or the one picked with "In: Text | Bytes"), and the usual sync selects the other side. **All scripts** lists the matches in all 56
  scripts; a click opens that script at the match. **Replace** (the tick box in the bar, or **Ctrl+H**; text only) adds a replacement
  field: **Replace** (or Enter in the field) replaces the selected match and selects the next one, **Replace all** replaces every match in
  the script as one Undo step and says how many; Match case and Whole word apply. **Go to line (Ctrl+G)** takes a line number as `:12` or
  `line 12` (in the text Ctrl+G starts the field with `:`), or a hex offset (with or without `0x`) in the offset mode shown, file or disc
  image, and refuses one outside the file.
* **Save text… / Open text…** write and read the text of the current script; **Save .lsc…** writes the built 16,688-byte file; **Undo** /
  **Redo** (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z) step through every edit of the script, typing and toolbar actions alike (a run of typed
  characters, of Backspaces or of Deletes is one step; the caret and selection come back with it).
* **Add to patch** builds the script and puts it in the Patch tab's pending list as the replacement of the disc's file (`y01.lsc`...). The
  Patch tab then writes a patched image or an `.fkp` patch file, as for any other replacement.
* **Map** (the fourth view), in its first mode **Units and bases** (the switch above the map; the second is **Enemy routes**, below):
  the script's sixteen units and eight bases on a top-down picture of the mission's stage: the Stages
  tab's stage when it has that number (with its bases, as you paint them), else the stage of the mod folder the new missions were
  read from (its `files/mapNNN_map_NNN.dat` and the bases of `data/stageNN.toml`), else the stage's terrain file on the disc; the
  line under it names the source. Each of its 90 x 90 cells is coloured by terrain (road, field, wasteland, forest, mountains, water,
  castles and towns, walls) and shaded by height, the edge of the map and, dashed, the line no unit crosses, the stage's bases (a
  ring of the base's size, its number, its owner's colour, "HQ" for a headquarters) and the units: player units as blue circles
  (`P0`..`P7`), enemy units as red diamonds (`E0`..`E7`), units in a base gathered around it. **Drag** a unit into a base (the base
  it would land in is outlined) or onto the ground; the wheel zooms about the pointer, a right or middle drag pans, `+`, `-` and `0`
  zoom and fit. A click selects a unit or a base: beside the map a unit's start (in a base or on the map), its base or its x and z,
  and a base's owner, headquarters flag, attitude (0 subjugated to 5 rebellious; a garrison's healing depends on it) and gold (`value`,
  paid when the base is taken) can be set; a base that gets an owner where its line had none also gets attitude 2 and kind 0, as
  retail bases in play have (the check warns about a base in play whose attitude is outside 0 to 5). The stage's own base positions
  are shown, not edited. The list under it
  names where every unit starts. Every change is a change of the `.place` and `.node` lines of the text (one Undo step each), so
  the text, the bytes and the check follow at once. The line under the map names the cell under the pointer (its position, cell,
  terrain and battle arena, height) and the hovered base's type.
* **Enemy routes** (the Map view's second mode): the ways the mission's enemy teams walk, for a mod folder (`SCRIPTS.md`, "Enemy
  routes", has the file and the game's rules). The list beside the map names each enemy unit with its marshal and level; an empty slot
  of the mission's enemy army is greyed and cannot have routes. A unit has up to 8 routes of up to 32 points, and one of them is chosen
  at random by weight when the mission starts.
  * **Points:** a click on the map adds a point at the end of the selected route (a unit's first click makes its route 0); a click on
    one of the route's lines inserts a point there (a white **+** shows where); a point is dragged to move it; **Delete** (or Backspace,
    or **Delete point**) removes the selected point. With **Snap to bases** on, a point clicked on a base's mark or dropped inside a base
    becomes that base (`"base:<n>"`: the team walks to the base's position). The selected point's x and z (or its base) can also be typed
    beside the map.
  * **Routes:** **Add route** and **Delete route**; each route has a colour of its own on the map (fixed in both themes, as the
    terrain's), a **Weight** (1 to 1000, shown as its share of the choices), **After** (AI: the unit's own AI takes over after the last
    point; Stay: it stays at the last point; Loop: it walks the route again from point 0) and **Start** (AI: when the unit's own AI first
    sends it out, so a garrison its AI keeps at home never starts; Mission: it leaves its base on its own when the mission's play starts).
  * **On the map:** the selected unit's routes in their colours with arrows (the selected one thicker, its points numbered), the other
    units' routes faint grey, dashed the way from the unit's start to point 0 (and from the last point back to point 0 for a loop); what
    each base point does with the team: **walks through** (a base of the enemy's side at the start that is the current point, except as
    the last point of a route that does not loop), **garrisoned** (the enemy's base as the last point), **enters** (a player's,
    third party's or neutral base: a battle or a capture); a ring and **taken in** where a line passes a base close enough for the team
    to be taken into it (the base's radius plus the team's, 10 times its first monster's size class); and under the unit's start
    whether it **waits for its AI** or **leaves at the mission's start**.
  * **Checks** (live, under the unit): what the game refuses (a point on a wall cell or past ±1408, a weight outside 1 to 1000, more
    than 8 routes or 32 points, a route without points, an empty unit slot), the warning the game gives (a line between two `[x, z]`
    points through a wall cell, sampled every 4 units as the game samples it), and as warnings what the game does not check: the way
    from the unit's start, lines that end at a base point, and a line passing a base it does not name. A base point whose base the stage
    does not have is skipped by the game (a warning). A click on a row selects the route and the point and centres the map on it.
  * **Undo and Redo** (the toolbar's, the Edit menu's, Ctrl+Z and Ctrl+Y over the map) step through the route edits, apart from the
    text's.
  * **Names in the file:** a mission of the game by its script (`y04`; the story's ending has no army and no routes), a new mission by
    its **key**. A new mission without a key offers **Set a key** (the mod's name and the mission, as the Mission view fills it in).
  * **Mod folder** (under the checks): **Add routes to the patch** puts every mission's routes into the Patch tab's list as one entry,
    "Enemy routes", which the mod folder writes as `data/routes.toml` (routes for the game's missions and for new ones in the same
    file); the `.fkp` and the patched image refuse it, as they refuse new missions. It is off while a route is refused. The tab's
    primary stays the script's **Add to patch**. **Open from a mod folder…** (here and in **New mission…**) reads the routes back with
    the folder's new missions, from every `.toml` file of its `data/` folder; an entry for a mission that is not open is kept as read
    and written back, and the entries the game would refuse are named in the log with their file, line and reason.
* **New mission…** (Script cluster) adds a mission after a story's last one: pick Yugi, Seto or Joey, and the toolkit writes a
  blank skeleton (never a copy of a game script): the two empty sections, the story hub's part (the hero's portrait, a fade in, one
  line), the map's set-up (camera, fade in, the briefing), the main loop with the four conditions every mission has (the hero's
  team beaten, the player's base lost and the time limit lose; taking the enemy's base wins), a win and a loss block, a base and
  eight units each side. It becomes the story's next mission (Yugi's first is mission 23, `y23`; the story's ending then comes after
  it; 16 at most a story) and is listed after the story's scripts as "New: <title>"; the ending's own row then says "Story ending,
  after the N new missions" (the disc's `Y23.lsc` stays Yugi's ending, now played as mission 24, next to the new `y23`). **Open from a mod folder…** in the same popup
  reads new missions back from a folder this toolkit wrote. A new mission is checked like any script, with two differences: message
  ids 0x4000 to 0x7FFF are its own lines (an id without a line is a warning), and its own hub icons 20 to 31 may be shown. The Names
  panel edits the line of the caret's `msg=` in place. A new mission lives only in a mod folder: the Patch tab lists it as "Mod
  folder only", and the `.fkp` and patched-image outputs refuse a list that has one (the game on a disc has no room for more
  missions); the mod folder gets its script, its entry in `data/mission.toml` and its lines in `data/text.toml`.
* **Mission** (the fifth view, a new mission only): its title (what the story's map shows when it starts), its key (what a save
  remembers it by; a new mission starts with the Patch tab's mod name and the mission, `Riverlands-y23`, which you may change; keep it
  once the mod is out), the stage (0 to 28; the list names the game's missions on each stage,
  27 and 28 are a stage mod's), how many teams go, which start units may and must go, its own hub icons (number 20 to 31, x and y on
  the 640 x 480 picture, the picture of one of the game's icons 1 to 19), the enemy army (eight units: marshal and level, three
  monsters with levels and skill cards; a unit without a marshal is not in the army, and the Map view draws its placement faint) and
  its lines (id, text, how many script lines use it; Add a line, and an unused line can be removed). Every value is checked as it is
  typed the way the game reads it (a line: printable ASCII and line breaks, 1 to 250 characters).
* **View: Text / Bytes / Both.** The command names of the text are the toolkit's; the game only sees bytes. **Bytes** shows the file as a
  hex editor (HxD) shows it: an offset column, 16 bytes per row and an ASCII column, hex in upper case and 0-based, so the numbers match
  HxD one to one. From 0x130 on every row is one command slot (slot N at 0x130 + N * 0x10), and a **Decoded** column names the command
  of the row. A row of controls over the bytes has **Offsets** (In the file: HxD on the extracted `y01.lsc`; In the disc image: HxD on the
  whole image), Follow scrolling (Both), Copy as hex, Copy offset, Export listing… and Export changes…, then how many bytes differ and the
  legend. Tints mark the header fields, each slot's kind byte, opcode byte and arguments; bytes the game does not read are dim, empty
  slots fainter, a line marks where a command starts. Hovering a byte names it: `y01.lsc +0x0234 (ISO 0x56FFA6D4): slot 16, opcode 35
  (give), argument 'mode' = 2 (start_unit)`, with the argument's meaning, the header field's text form, and the text line that made it.
  A click selects the byte's line in the text (and all its bytes), Shift+click selects a range. **Both** puts the text and the bytes side
  by side: selecting a line selects its bytes and scrolls there, clicking a byte selects its line, and with **Follow scrolling** scrolling
  one side scrolls the other. The reward line maps to its 3 header bytes, an `enemy_squad` line to its two slots.
* The Bytes view always shows the build of the current text (it is rebuilt after every change); bytes that differ from the disc's file are
  in the change colour and underlined. While the text does not assemble it shows the disc's bytes and says so. **Show bytes** (in Changes)
  lists every change as file offset, disc offset, old and new bytes and meaning (`0x0099  0x56FFA539  1B -> 2A  reward card 1: 0x1B
  (Monster Reborn) -> 0x2A (Polymerization)`); a row selects its bytes. Inserting or deleting lines moves every later slot: the list then
  says which commands moved and shows each rewritten slot whole (old and new bytes with both decoded).
* **Copy as hex** (`1B 11 11`) and **Copy offset** (in the current offset mode) put the selection on the clipboard. **Export listing…**
  writes the whole script as an annotated listing (`y01_bytes.txt`, the same as `fk_script hexdump --annotate`) for people without the
  toolkit: the layout explained at the top, then every row with the meaning of each slot and header field; **Export changes…** writes the
  change list (`y01_byte_changes.txt`, as `fk_script bytediff`). Both ask for a folder and remember it.
* **Status bar**: the caret's line and label, column, slot and file offset (and how much is selected), the slots used, then the patch
  summary.

Settings: the last script, the list's width, the Autocomplete switch and the last folder of the dialogs are remembered. The tab edits the
scripts only; the text bank is the game's and is not changed.

### Colour key

Both code editors (this tab's and the Cut-scenes tab's) colour a word by what it is, decided from the language's own tables (the opcode
table, the directives, each argument's names, the script's labels). One kind of word has one colour in both editors:

| What | Example | Dark | Light |
|---|---|---|---|
| command | `give`, `dialogue`, `load`, `talk` | violet | violet |
| flow control: conditions, battles, jumps, calls, returns, ends, waits | `if_flag`, `battle_point`, `goto`, `return`, `end_mission`, `wait`, `skip`; `jump`, `call`, `end` | rose, bold | rose, bold |
| directive | `.header`, `.node`, `.code`, `.script` | the text colour, bold | the text colour, bold |
| argument key | `mode=`, `taken=` (and the commas of a list) | slate | warm grey |
| number | `5`, `0x0A78`, `@120`, `pad=00,5a` | clay | clay |
| named value | `player`, `none`, `next`, `curtain`, `"Silver Fang"` | sky | deep cyan |
| label | `L0100:` and every reference to it | the link colour | the link colour |
| string | the message beside a `talk` line | the string colour | the string colour |
| comment | `; ...` | the comment colour | the comment colour |

A word in the plain text colour is one the language does not know there (an unknown command or a value the argument does not take); the
check's squiggle says why. Problems stay squiggles and gutter bars, and changes stay teal gutter bars: no syntax colour is a warning, an
error or a change. The colours follow View > Theme and change nothing in what the editor saves.

### Editor keys

| Keys | What they do |
|---|---|
| typing | inserts at the caret (replaces the selection) |
| Backspace / Delete | one character before / after the caret; at the start / end of a line they join it with the line above / below |
| Ctrl+Backspace / Ctrl+Delete | a word before / after the caret |
| Enter | splits the line; the new line keeps the indentation (after a label alone on its line it is indented) |
| Ctrl+Enter / Ctrl+Shift+Enter | a new line below / above, keeping the indentation |
| Left, Right, Up, Down | move the caret, across lines (Up and Down keep the column) |
| Ctrl+Left / Ctrl+Right | a word left / right |
| Home / End | to the first character of the line's code (again: column 1) / to the line's end |
| Ctrl+Home / Ctrl+End | to the start / end of the script |
| Page Up / Page Down | a page up / down |
| Ctrl+Up / Ctrl+Down | scroll a line without moving the caret |
| Shift + any move | selects |
| mouse | click places the caret, drag selects, Shift+click extends, double click selects a word, triple click a line, a click in the gutter a line |
| Ctrl+A | selects everything |
| Ctrl+L | selects the line (again: one more) |
| Ctrl+C / Ctrl+X / Ctrl+V | copy / cut / paste; without a selection Ctrl+C and Ctrl+X take the whole line, and pasting such a line puts it above the caret's line; a pasted script keeps its `;~` bytes |
| Ctrl+Insert / Shift+Delete / Shift+Insert | copy / cut / paste |
| Ctrl+Z / Ctrl+Y, Ctrl+Shift+Z | undo / redo |
| Tab / Shift+Tab | with lines selected: indent / outdent them by 4 spaces; without: spaces up to the next stop of 4 / outdent the line |
| Ctrl+] / Ctrl+[ | indent / outdent the lines |
| Ctrl+/ | comments the selected lines out with `;` (or back in); a commented command takes no slot |
| Alt+Up / Alt+Down | moves the lines up / down |
| Shift+Alt+Up / Shift+Alt+Down, Ctrl+D | duplicates the lines (Ctrl+D below) |
| Ctrl+Shift+K | deletes the lines |
| Ctrl+click on a label | jumps to it; Alt+Left (or **Back**) returns |
| Ctrl+Space | opens the completion list (Autocomplete on) |
| Esc | closes the completion list, then drops the selection |
| Ctrl+F / Ctrl+H / Ctrl+G | Find / Replace / Go to a line (`:12`) or offset; F3 and Shift+F3 next / previous match |

### Editing tips

Short rules that keep an edited script working in the game. `SCRIPTS.md` explains why ("How a script runs") and walks through a whole
edit in the editor ("Worked example in the editor").

* **Guard every monster gift** with a test that the player does not own it yet (`if_monster_owned monster=... taken=next
  not_taken=<your block>`, or `taken=return` at the top of the block). A second `give` of a monster the player owns resets it: level back to
  the given one, experience 0, out of its formation, and its three equipped skill cards are lost. Gift levels are 1 to 99.
* **Make a one-time event run once**: set one of the 16 flags at the top of its block and test it first (`if_flag flag=14 value=1
  taken=return not_taken=next`, then `set_flag flag=14 value=1`), or use the owned test above. Check which flags the script already uses
  (Find `flag=`).
* **Put a new block after a line that ends a block** (`return`, `return_all`, `goto` or `end_mission`), so nothing runs into it from above,
  and end it the same way. Where the block sits does not matter (the labels move with it); where the line that calls it sits decides when
  the event happens.
* **Comment lines out with Ctrl+/** instead of deleting them: a commented command takes no slot and Ctrl+/ brings it back.
* **Never remove the win and lose blocks** (the ones with `end_mission`): without them the mission cannot end.
* **A block called from the set-up part** (before the `goto` into the main loop) must not start with a `marker` of mode 5 or more: it would
  run twice. Leave the marker out there (the check warns).
* **Keep the three commands in front of the map entry together** (the briefing `popup`, `map_windows mode=open`, the `goto`): one way into the
  map starts three slots before the entry.
* **Watch the check panel**: fix every error before Build (a script with errors cannot be saved as `.lsc` or added to the patch), and read the
  warnings. The check follows the script the way the game runs it.
* **Save text... often.** The text is your work: the `.lsc`, the patch and the patched image are all built from it, and edits are dropped
  when the image is closed.
* **Share `.fkp` patch files**, never patched images or script text (those contain the game). A `.fkp` carries only your changes and needs
  the player's own disc.

## Cut-scenes tab

The editor of the game's cut-scenes: story dialogue scenes, the endings, the god cards' scenes and every scene a mission script plays with
its `event` command (`EVENTS.md` is the reference: the format, every command, the checks, the room; `fk_event` is the command-line twin).
The 52 scripts are one block of byte code in `main.dol`; the tab edits all of them at once and **Add to patch** puts `main.dol` with the
new block in the Patch tab's list (written in place: `main.dol` never grows). It needs a plain image.

The layout is the Scripts tab's: the list on the left behind a divider, the editor and the check in the middle, panels on the right.

* **Toolbar**: **Cut-scenes** (Open text…, Save text…, Save block…: the offset table and the commands as one file), **Edit** (Undo, Redo,
  Duplicate, Insert command…: a template of any of the 21 commands below the caret, and apart from them Delete line), **Find** (Find
  Ctrl+F, Go to line Ctrl+G, Back). At the right end **Build** and the primary action for the game code (`main.dol`) in the Patch tab's
  list: **Add to patch**, **Update patch** after newer edits, or "In the patch". When the Text & Data tab's game code is already in the
  list, the cut-scenes go into that one (the Text & Data tab does the same the other way round). The Edit menu has Undo, Redo, Find,
  Replace, Go to line, Back, Duplicate, Delete line, Line below, Toggle comment, Insert command, Revert line, Revert script and Revert
  all; the Tools menu has New cut-scene…, Cut-scene room… and Remove every mark command.
* **Cut-scene scripts** (left; 30 % of the window, 380 to 470 px, until the divider is dragged, then remembered): every script with its
  number, its id (`group/number`, what a mission's `event` command names), the mission scripts or the part of the game that start it
  ("the map", "a battle"; the whole sentence is in the row's tooltip), and its first line of dialogue; Started by is as wide as its
  entries and First line takes the rest, cut with "…" (the row's tooltip has both whole). A narrow list drops the Id column first, a
  very narrow one First line too. When the right column would not fit, the Block frame shows its numbers on one line (the legend and
  the counts in its tooltip). An edited one's number cell is tinted with the change colour. The filter takes a number, an id, a file name or words of the
  dialogue; hovering a row shows size, offset and command counts.
* **The editor** (titled "Script N" with the id, the mission scripts, the size and offset and "N lines changed"; Autocomplete on its
  border, the same setting as the Scripts tab's): the code editor of the Scripts tab (same keys, Undo per script, label links with
  Ctrl+click and Back, the same colour key). The gutter shows each command's offset in the block (hex). Every `talk` line shows its
  message beside it in the string colour, updated as you type. **Find (Ctrl+F)** opens a bar at the top of the frame: Previous and Next, Match case, Replace (Ctrl+H; Replace and Replace
  all), All scripts, and **Go to** a line of the script (`:12`, Ctrl+G).
* **Check** (below): the check runs a moment after the typing stops, over the whole block: **Errors** and **Warnings** as filter tick boxes
  with counts, the bytes used on the right, and rows with the line (or "Script N, line M" in another script), the message, a "Fix: …" line
  where the message says what would mend it, and **Go to line**. Squiggles mark the lines in the text. A block with errors is not built.
* **Block** (right): a meter of the block's room (the scripts, the `mark` commands nothing reads and that can go, the free room) with its
  legend, the bytes used and free ("4 bytes, or 157 without the marks"), the script count, and whether it fits the game's own block, uses
  the code patch, or does not fit. **Room…** explains the room and has the button that removes every `mark` command (153 bytes) and the
  option More cut-scene numbers; **New cut-scene…** adds one.
* **Selected line**: the caret's line and label, the lines that jump to a label, its offset in the block, its address and its offset in
  `main.dol`, the command's bytes, and **Revert line**.
* **Changes**: this script's changed and removed lines, all edited scripts with the bytes that differ, and the state in the patch.
  **List changes…** shows every edited script with its new and removed lines; **Revert script** and **Revert all** return to the disc's
  version (Undo brings each script back).
* **Names on this line**: the message of a `talk` line. **Look up a name…** has the messages (searchable; a double click puts the id into
  the caret's `talk` line or adds one), the pictures and portraits the script loads, the scene models and event textures with their sizes,
  and monster and marshal names.
* **Scripts tab link**: right-click a mission script's `event` line > Open this cut-scene. The Scripts tab's completion offers every
  cut-scene id after `event group=` and `number=`, the new ones too.
* **More cut-scene numbers** (off by default; Room… or **New cut-scene…**): "Allow new cut-scene numbers (patches main.dol code)".
  It changes 15 instructions of the game's cut-scene player so that the block can have new scripts (numbers 51 to 254, each with an
  id a mission script plays) and up to 44,944 bytes instead of 24,784; the tables then live at the end of the text bank's region, and the
  text bank is stored with identical messages once. **New cut-scene…** adds the next number with a group and number and a short
  template; the Room window lists the 15 instructions (address, the game's word, the patched word) and has **Undo the patch** (removes
  the new cut-scenes: the game's own code and tables come back). An image that already has the patch opens with the option on, and the
  Block frame says "Uses the code patch" while the block needs it; an image whose cut-scene code another tool changed is refused.
  `EVENTS.md` "More cut-scene numbers" has the layout, every instruction and a worked example.
* **Status bar**: the caret's line, label and script, column and block offset (and how much is selected), the bytes used, then the patch
  summary.

Edits live until the disc is closed (save the text to keep them).

## New arenas tab

Battle arenas a mod adds next to the game's 20: new ones with ids 20 to 49, or the game's own arena 19 (which has no battle camera and
hangs a battle) taken over; and **props** on any arena, the game's 0 to 18 included (models placed with a position, a turn and a scale
per axis, "Props" below). Mod folder only. The arena is edited in a 3D view (the shared editor, "The 3D editor" below) with its lists,
members and live checks beside it.

The layout is the editor layout ("Editor layout" under "The 3D editor"): the view bar across the top (the editor's tools and the
**Checks** summary); on the left the **Scene** dock with the **New arenas** list, **Requires** and the **Outliner** (with a filter); in
the middle the 3D view with the **Assets** tray under it (the browser; the scenery and props meters on its top line); on the right the
**Inspector** with three pages: **Tool** (**Assets become** Placements or Props; then **Scenery**, the placements' pieces, or **Props**,
the groups; **Monsters**), **Selected** (the selected placement, prop or marker) and **Arena** (**Arena**, **Battle camera**, **Lights**,
**Fog**, **Members**). Every frame folds with the chevron on its border. The toolbar has Arenas (New arena…, Duplicate, Open mod
folder…), Edit (undo, redo), View (**Battle camera**: look through it; **Frame all**), **Test in game…** ("Test in game" under "Making a
mod") and the primary slot.

* **New arenas** (the list on the left): each arena with its donor and the arena it behaves like; **Remove**. **New arena…** picks a free
  id, then the retail arena it starts as, or Empty; **Duplicate**; **Open mod folder…** reads the `[new_arena.<id>]` sections of a
  folder's `data/*.toml` files, the piece files they name and `mod.ini`'s `requires` (the mods it requires are read from the folders
  beside it). The primary slot adds the list and every arena's props as one entry, "New arenas", which only **Mod folder…** writes.
  **The game's** (under the list) shows one of the game's arenas 0 to 18 in the view: its pieces, lights, fog, battle camera and where
  the monsters stand, as the game has them, all read only (its pieces are locked in the view); props can be placed on it.
* **Requires** (under the list): the mods whose arenas this mod uses. **Add required mod…** reads a mod folder's arenas; the mod folder
  output then writes `requires = <folder names>` into `mod.ini`. Arenas of other mod folders beside the one opened that are not
  required are listed with the hint to require them.
* **Outliner**: the twenty placements with their pieces (`(empty)` for none; dim when the piece is not drawn at the view's time of day).
  A click selects (Ctrl adds, Shift a range), a double click frames it.
* **The view**: the arena's pieces drawn as a battle draws them (the last placement first, each piece whole, its parts hidden at that
  time of day hidden, fog on the pieces that take it, the arena's eight lights by their type), the time of day from the view's row (it opens on Day, the game's day).
  The placements are moved and turned with the handles or the fields under **Selected**, in whole units and whole degrees (the game's
  `s16` values; a battle draws scenery at its own size, so there is no scale), and written as the same `place.<n>.pos` and
  `place.<n>.rot_deg` members the Members table shows. Placement 19 is not drawn in battles (the map's pointer slot). Overlays:
  * **where the monsters stand**: three discs a side as the battle places them, from the monsters' sizes (side 0 at +z, turned to face
    side 1 at -z; the middle monster 40 units out plus half its depth, the others beside it by the widths); **Monsters** picks
    monsters to stand there (their models are drawn), an empty slot counts as an average size;
  * **the battle camera**: the thirty grid positions (`cam_pos_a`, blue where the cursor masks allow them, grey where not), positions B
    and C (`cam_pos_b`, orange; `cam_pos_c`, violet) and the point they look at (a diamond: (0, 15, 0), or the God-summon arenas'
    own centre for a `like` of 14, 17 or 18). Drag a position's marker to move it. **Battle camera** (the frame) picks a position on
    a grid of cells (filled: allowed), switches its mask bit (**Allowed**, with the start rule checked live) and shows where the
    battle puts the eye: a grid position gives the direction from the centre, and the battle sets the distance to 160 units (the
    minimum 140 plus 20; 240 for a like of 14 or 17, 520 for 18; never past Max offset, farther only when a monster would not fit).
    **Look through it** (also the toolbar's **Battle camera**) makes the view that camera: that eye, the game's field of view
    (41.5 degrees vertically) and its 4:3 picture framed, the rest dimmed. B and C are shown from where they are stored (the battle
    turns them to the targets);
  * **the lights**: the eight lights of the time of day as markers in their colour (an infinite light as a sun in the direction it
    shines from, a spot light with a line to its target; the ambient light has no marker). Drag a marker to move the light; **Lights**
    sets each light's type and colour, and the selected light's position and target;
  * **the fog** of the time of day, live: **Fog** sets its type, colour, start and end.
* **Assets** (the tray under the view): the shared browser; what a placed asset becomes is **Assets become** on the Inspector's Tool
  page, **Placements** or **Props** (the game's arenas take props only). A placement takes a whole piece: an arena piece, a stage piece or base building (`local:<stage>:<piece>`), or a file of
  the mod; double-click, **Place** or drag into the view (a drop puts it on the ground there, in the first empty placement; with one
  placement selected, Place gives that placement the piece). Single meshes, cut-scene models and monsters are refused with the reason
  (switch to Props). In Props anything becomes a prop: whole pieces, single meshes, monsters, cut-scene models and the mod's own files.
* **Checks** (live; the summary at the right end of the view bar, a click lists every problem with **Go to**, which shows the problem's
  arena and selects and frames its placement, prop or group, or opens the Arena page): an id outside 19 to 49 or twice in the list, a donor past 18, a bad piece reference, a piece file that is not a
  scene archive, cursor masks that would hang the battle for the arena's **like** (row 1 needs a position 0 to 9, some row the start
  column, masks B and C a position 0 to 4; the start column is 2 when **like** is 14, 17 or 18, else 3), an empty arena without a
  camera. Warnings: no scenery piece, no camera position, another mod (required or beside it) that defines the same id.
* **Arena** (the Inspector's Arena page): the **id** (the list shows ids other mods use), the **donor** (picking one sets every placement to the donor's own piece
  by reference) and **like** (what it changes is in the tooltip: the trait terrain and base defence bonus, the map's sparks and water
  rings, the shore sounds of 2, the God-summon tint and camera of 14, 17 and 18), and whether a battle can use it.
* **Selected** (the Inspector's Selected page; a click in the view or the outliner opens it): the selected placement's piece, its place and turn as fields, and per time of day whether it is shown (hidden, shown,
  one battle in ten) and takes fog; or the selected marker's settings.
* **Members** (the Arena page): every `[arena.N]` member by group (**Camera**, **Fog**, **Lights**, **Placements**), the value (click to edit) and the
  value it starts with; edited ones are tinted teal. **Camera** shows the cursor mask rule's verdict as you edit.
* **Scenery** (the Tool page, with Assets become: Placements): the twenty placements, each with its piece (`battle:<arena>:<piece>`, `local:<stage>:<piece>`, read from the player's
  disc, nothing copied; **File…** for a scene archive of your own; **Clear** for none), its size, and the total against the scene buffer
  of a mod folder's place (32 MB, 0x2000000 bytes; pieces past it are left out by the game). The same total is the Scenery meter on the
  Assets tray's top line (a narrow Inspector drops the Bytes column; each piece's bytes stay in its tooltip).

### Props

A prop is any model the game can read, placed on an arena with a position, a turn and a scale per axis: an arena or stage piece
(`battle:<arena 0-18>:<piece>`, `local:<stage 0-26>:<piece>`), one mesh of one (**part**), a cut-scene model (`scene:<0-23>`), a monster
(`monster:<id 0-186>`, playing its idle) or a model archive of your own. Props go into **groups**; the game builds each group into one
model that fills one free scenery placement of the arena, so a group's props share their models (twenty copies of a building cost one
building).

* **Placing.** Switch Assets to **Props**, then double-click, **Place** (under the middle of the view) or drag into the view: the bottom
  middle of the model's box (or of the chosen mesh's box) stands on the ground where it drops, and the handles stand on the box's
  middle. Arena pieces are modelled where they stand in their own arena, far from their origin, buildings and monsters round their own
  middle; either way the prop lands where you put it and turns and scales round its visible middle, and the offset goes into its
  position. Meshes that cannot stand alone are greyed in the browser's mesh list with the reason in the tooltip (a mesh skinned to other
  joints, a mesh under an IK joint, a mesh on an instance joint): most of a monster's meshes. **Add file…** (Props) takes a model archive
  of your own (an HSD archive with `scene_data`, no external symbols), copies it into the mod folder as `props/<name>` and places it;
  **Add glTF…** (the Assets tray's Mod line) makes one from a glTF ("Props from glTF" below).
* **Editing.** Move, turn and scale with the handles or the fields under **Selected** (free values; the scale per axis from 0.001 to 1000,
  a minus sign mirrors); several props move together and turn round the first one. Snapping, Ctrl+D (40 units beside), Delete and undo
  work as for everything in the view. The game's own pieces of a retail arena stay locked.
* **Groups** (the **Props** frame on the Inspector's Tool page): the arena's free placements, each group with its props and the placement it fills (or "left out"),
  **New group**, **Move selected here**, and the selected group's **Name** (the toolkit's own, kept as a comment in the file),
  **Placement** (the first free one, or a placement you choose; one that holds a piece needs **Replace**), **Shown** per time of day,
  **Fog** and **Shadow**; **Select its props**, **Remove group** (its props go to another group). In the **Outliner** the props are listed
  under their group's heading (dim when hidden at the view's time of day); a click on a heading selects the group's props.
* **Checks** (live, as the game makes them when it loads the mod): an unknown asset or mesh, a mesh that cannot stand alone, a group on
  placement 19 (never drawn in battles), on arena 10's screens or on the God-summon tint placements 0 and 1 (arenas like 14, 17, 18), on
  an occupied placement without Replace, no free placement left; the limits per arena, all mods together: 512 props, 16 monster props,
  2,048 meshes and 8,192 joints (a single mesh counts one mesh and eight joints; the props past a limit are left out); 8 MB of display
  lists, the geometry the game draws every frame (a whole asset counts the display lists of every mesh, a single mesh its own; counted
  group by group and prop by prop as the game lays the place out, so each prop that would pass the budget is left out and a smaller one
  after it may still fit; one warning names how many props the game leaves out and which, and Go to selects the first; the selected
  prop says so for the others); and the scene
  buffer: the arena's pieces and its groups (each group about its distinct models' archives plus a little per prop) against 32 MB. Each
  limit has a meter on the Assets tray's top line (amber at the limit; it stays when the tray is folded); the scenery meter counts the
  groups too. A warning when a mod folder beside the one opened, or a mod
  it requires, has a group that fills the same placement of the same arena: with both installed, the group of the mod later in the load
  order takes the next free placement (the game lists the conflict in its Mods tab).
* **Times of day.** A group's **Shown** has the game's three environments, day, evening and night (`show = [day, evening, night]` in
  the file).

The props are one set for both place tabs: the Stages tab places props on map stages ("Stages tab" below) into the same document, so
one mod folder gets one `data/props.toml` with the arenas' and the stages' sections (this tab's entry and the Stages tab's write the same
file; a change in either tab puts both entries out of date). Each tab's undo covers its own places.

In the mod folder: `data/arena.toml` (one `[new_arena.<id>]` section per arena: `donor`, `like` when set, `scenery.<n>`, and every
member that differs from the start) and `arena/<id>/piece<n>.dat` for the pieces of your own; `data/props.toml` (one
`[props.arena.<id>]` section per arena with props, the game's 0 to 18 included: `group.<g>.place`, `replace`, `show`, `fog`, `shadow`
where they differ from the defaults, a `# group.<g> = "name"` comment, and `prop.<n>.asset`, `part`, `pos`, `rot`, `scale`, `group`;
prop numbers stay as they were made) and `props/<name>` for model files of your own. **Open mod folder…** reads the props back too. The arena view (the game's arenas 0 to 18,
this mod's own, those of the mods it requires) is what the Stages painter offers and checks, what the Scripts tab's checker takes in
an engagement's `arena`, and what a debug duel's `scene_arg` in Text & Data may name.

### Props from glTF

A model of your own, a `.gltf` (with its `.bin` and pictures beside it) or a `.glb`, becomes a prop: **Add glTF…** on the Assets
tray's **Mod** line (New arenas and Stages) converts it into a model file of the mod, `props/<name>.dat`, adds it to the Mod group with
its thumbnail and places it as a prop (with the Props tool on; otherwise it waits in the Mod group). It is then an asset like any other:
place it again, drag it in, pick one of its meshes, scale it; the game draws it with the place's lights, fog and times of day.

* **What it takes.** The default scene's nodes become joints (a node without a mesh below it is left out), with their turns, scales
  and positions; each primitive becomes a mesh with its material: the base colour texture (embedded, or a PNG or JPEG beside the file;
  KHR_texture_transform applied), the base colour factor, vertex colours (`COLOR_0`), the alpha mode (OPAQUE; MASK, cut out at the
  cutoff; BLEND, drawn translucent after the opaque parts), double-sided or not, and KHR_materials_unlit for an unlit material.
  Everything else is lit the way the game's scenery is lit. Triangles, strips and fans are read; a mesh without normals gets flat ones.
* **What it leaves out, with a line each in the report:** animations (a prop of this kind is static), skins (the mesh is drawn in its
  rest pose), morph targets (the base shape), cameras, lights and other extensions, points and lines, and the normal, occlusion,
  emissive and metal/roughness textures. A file that requires an extension (Draco, meshopt, Basis textures) is refused.
* **The scale.** glTF is in metres; **10 units per metre** by default, so a 1 m cube is 10 units: a base building is about
  90 x 44 x 60 units and a monster about 25 tall, and on a map stage everything is drawn twice as large. The **Scale** of a picked file
  changes it (0.01 to 1000); the prop's own scale stays for each copy. The Mod line shows the options the next Add glTF uses.
* **Textures** are resized to powers of two (the GameCube repeats and mipmaps only those), up to 1024, and encoded **Automatic**ally:
  CMPR when opaque, RGB5A3 with alpha (a texture of an OPAQUE material counts as opaque); **Textures** forces CMPR, RGB5A3 or RGBA8 for
  every texture of the file. **Mip levels** (on by default) adds smaller copies for the distance, as the scenery's own textures have.
* **The report** (under the picked file, **Report** for every line, and in the log): meshes, primitives, triangles, vertices, textures
  with their size, format and bytes, the display-list bytes, polygon objects, joints, the file's bytes and the model's size in units;
  then the warnings: a texture that had to be made smaller, a mesh split into several polygon objects (at most 65,535 vertices each),
  and what the game would refuse: more than 2,048 meshes, 8,192 joints or 8 MB of display lists in one model (the place's limits, so
  the game leaves such a prop out), more than a quarter of the display-list budget, a file larger than the place's scene buffer
  (refused).
* **Re-import** (beside **Place**) converts the same glTF again, with the options shown: after an edit in Blender, every prop that uses
  the file shows the new model. **The mod folder holds no path of your computer:** `data/props.toml` keeps only the options, as a
  comment line the game skips (`# gltf "props/crate.dat" scale=10 texture=auto mipmaps=1`). Where each file came from is kept in the
  toolkit's user folder (`gltf_sources.txt`: the converted file's name, a hash of its bytes and the glTF's path), so **Open mod folder…**
  on the same computer still offers Re-import; for a mod folder of another computer or person, Re-import first asks for the glTF with
  the file dialog. The Stages tab's project (`.fkstage`), which stays on your computer, keeps the glTF's path and makes the file again
  from it when the project is opened.
* **The same file twice** with other options gets a file of its own (`props/crate_2.dat`).

The command line converts too: `fk_toolkit --gltf-prop crate.glb --prop-out crate.dat` ("Command line").

## The 3D editor

The New arenas tab's view is a shared editor (`scene3d/`) that other place tabs will use too: it draws the place with the game's own
model library, its lights and fog, and edits what the tab gives it.

### Editor layout

The New arenas and Stages tabs share one layout (`tk_docks.h`): a view with three docks, so the view gets the room and every panel is
one click or one key away.

* **The view bar** runs across the top: the left dock's fold button at its left end, then the view's own clusters (in 3D the editor's
  Tool, Snap, Time and Camera), and at the right end the **Checks** summary and the fold buttons of the tray and the right dock. The
  summary is a status ("No problems" with a check, "5 warnings", "2 errors" with their icons); a click opens the list of every problem
  (its icon, its sentence and **Go to**, which selects and frames the problem's place in the view or on the map). The problems are also
  marked in the view and on the map as before. A narrow bar first drops the clusters' captions (they stay in the tooltips), then
  shortens the summary to its icon and count (it is never dropped), then turns each cluster into a drop-down.
* **Scene** (the left dock, about 300 px): New arenas has its list, Requires and the outliner; Stages has Reference and the outliner
  (placements, bases, prop groups and props, with a filter; only the rows in sight are drawn, so 500 props stay quick).
* **Inspector** (the right dock, about 340 px): one segmented control at its top switches three pages, **Tool** (the active tool's
  options), **Selected** (the selection's properties, or a sentence that says what to click) and **Arena** or **Stage** (the place's own
  settings). A pick in the view or the outliner opens Selected. Frames fold with the chevron on their border; segmented controls that do
  not fit the dock's width become drop-downs. A game place shown for reference has a one-line note on the pages it locks.
* **Assets** (the tray under the view, about 240 px): the asset browser. Its top line has the meters in one line (scenery bytes, props,
  monsters, meshes, joints, display lists; dim, amber at a limit), and stays when the tray is folded.
* **Folding.** Each dock has a splitter and folds to a thin rail (24 px; the tray to its top line) with a ghost chevron; a click on the
  rail, its fold button or its key opens it again: `[` the Scene dock, `]` the Inspector, `\` the Assets tray (when no text field has the
  keyboard focus and no popup is open; the editor's Q W E R, F, Delete, Ctrl+D/Z/Y and W A S D Q E keep theirs). The folded Inspector's
  rail shows the error (or warning) count in the badge look.
* **Remembered** per tab: the sizes and folded states (settings `arenas_docks`, `stages_docks`), restored at start.
* **Narrow windows.** When the view would get narrower than 560 px or shorter than 360 px, the docks fold themselves: the Scene dock (for
  the width), then the tray (for the height), then the Inspector. A dock you open stays open until the window's size changes again.

* **Camera.** **Orbit** or **Fly** (the view's row; remembered): right drag orbits round the target, or in Fly looks around from where
  the camera stands; W A S D move while the right button is held, Q and E down and up, Shift four times faster; middle drag pans; the
  wheel moves in and out; Alt and left drag orbits too. F frames the selection, **Frame all** everything but skies and far backdrops.
* **Selecting.** A click picks what is under the pointer: markers first, then the nearest object, by its box and then by its triangles
  (so a click through the empty part of a piece's box reaches what is behind). Ctrl or Shift adds or removes; a click on nothing clears.
  The selection is outlined in its box (the first one brighter).
* **Handles.** **Move** (W): three arrows along the world axes and a square for the ground plane; **Turn** (E): three rings about the
  world axes (the readout shows the angle); **Scale** (R): the object's own axes and a middle box for all three (only for objects the
  tab lets you scale: props, not placements). The handles stand on the object's pivot (a placement's origin, a prop's visible middle);
  several selected objects move together and turn round the first one's pivot, and each grows round its own. Objects a tab locks (the
  game's own pieces of a retail arena) can be selected but get no handles. Markers the tab lets you drag (lights, camera positions) get
  the move handles.
* **Snapping** (the view's row): **Grid** (moves on a 10-unit grid, scales in steps of 0.05), **Ground** (a moved object stands on the
  surface under it: the highest triangle of the other objects below a point a little above it), **Angle** (turns in 15-degree steps).
  The tab can ask for whole units and whole degrees (the arenas do).
* **Edits.** Undo and redo (Ctrl+Z, Ctrl+Y; the toolbar's Edit cluster and the Edit menu) cover the handles, the fields and the tab's own
  panels (the arenas: lights, fog, masks, flags, pieces). Ctrl+D duplicates, Delete removes (what that means is the tab's: a placement
  keeps its slot and loses its piece).
* **Assets.** Groups: **Arena** (the arenas' pieces), **Stage** (the stages' pieces but the base buildings), **Buildings** (one entry per
  base building type, named by the type: Fortress, Castle, Base, Fort, Capital, Town, Village, Terminal, Machine core), **Cut-scene**
  (the cut-scene models), **Monsters** and **Mod** (the mod's own model files; its line over the grid has **Add glTF…**, and a picked
  file made from a glTF shows **Re-import**, its options and its report). A filter narrows by name or reference. Each entry has a
  thumbnail, rendered once with the game's model library and kept in the user folder (`thumbs/<game id>/`; never in a mod or a patch).
  A click shows the entry beside the grid with its single meshes (DObjs: numbered depth first through the joint tree, as the game numbers
  a model's parts; with the joint they hang on and their polygon objects); picking a mesh marks it on the preview with its box and its
  own thumbnail in the corner. A mesh that cannot stand alone as a prop is greyed, with the reason in its tooltip. The numbering is the
  one a prop's `part` uses: model set 0 first, from its root joint depth first, a joint's own meshes before its children, no descent
  below an instance joint (the archive walk `scene3d/s3d_arcinfo.cpp` and the drawn tree agree on every mesh of the disc).
* **Outliner groups.** A tab may list objects under headings (props in their groups); a click on a heading selects its objects.
* **The scenery meter** on the Assets tray's top line: the pieces' bytes (each rounded up to 32, prop groups included) against the place's scenery
  buffer (32 MB for a mod folder's place), red when past it.
* **What a tab adds** (the Stages tab uses all of them): a tool of its own that takes the left button in the view (a terrain brush:
  `Host::tool_active`, `tool_input`), lines of its own on the picture (`Host::overlay`, `draw_line3d`), the axes each object's handles
  offer (`Object::move_axes`, `turn_axes`: a map base moves on the ground and turns about the vertical), a fixed scale the handles leave
  alone (`Rules::keep_scale`), one undo list kept by the tab (`Rules::host_undo`), names for the time-of-day switch (`time_labels`),
  and many objects at once: `Editor::scatter` spreads one asset over a disc (random turns and sizes, each standing on the surface) and
  `Editor::add_many` hands a list to `Host::add_objects` as one undo step (the Stages tab makes them props), and a factor the Scale
  fields leave out (`Object::scale_unit`: a map stage's props show their own scale, not the map's 2).
* **Time of day.** The view's row opens on **Day** (the game's day, environment 0) in every place tab.

## Stages tab

A painter for new map stages that look like the game's own (`STAGES.md` is the guide; `fk_stage` is the command-line twin). The ground
is made from a game stage's **tiles** by the rule the game's grounds follow, with the game's forest, river, sea and surf over it (shaped
as the game's: smooth rivers with forks, smooth shorelines with the surf's three bands, smooth canopy outlines), the
game's sky, pointer and base buildings, every one by reference to your disc (nothing of the game goes into the mod folder; the swatches,
the map's ground and the 3D view are read from your disc into memory). **New > From a game stage…** starts from one of the game's stages
0 to 22 and keeps only your changes as a patch (`vanilla = <stage>`, the changed cells and heights, moved bases, replaced pieces, props).
The tab uses the editor layout ("Editor layout" under "The 3D editor"). The middle is the **Map** (the stage's ground as the game draws
it, by default, with the sea to its shoreline, the river strips and the forests' outlines; or its terrain by kind; the cell grid an
overlay of its own) or the stage in **3D** (the toolbar's View; both edit the same stage, and the same
docks wrap both). The **Scene** dock on the left has **Reference** (a retail stage on the map, read only) and the outliner: the twenty
placements with what fills each, the eight bases with their names, and the props under their groups, with a filter (a click selects, a
double click shows it on the map or frames it in 3D). The **Inspector** on the right has three pages. **Tool**: **Terrain** paints kinds
with a round brush (a size in cells, fractional, also on Ctrl + the wheel; an optional rough edge), a line or a fill (the palette offers
the kinds the tile set has a look for, with its squares as swatches; the wall is a layer that blocks units over its neighbours' ground; a
battle id the set has no square for gets a ground look), **Curves** draws roads, rivers and coasts as smooth lines, with clicks or
freehand, on the map or on the ground in 3D (the cells under them are derived and sit over the painted ones; the river's water and the
shoreline follow the drawn line; `STAGES.md` "Curves"), **Height** raises, lowers,
smooths and flattens the vertex heights (and carves river beds), **Tiles** picks a cell's square of the tile set by hand, **Bases** drags
the eight bases, **Scenery** moves and turns placements 1 to 8 (in 3D), **Props** places any model on the stage (in 3D: one at a time, or
many with the scatter brush; buildings block units with their footprint; "Props on a stage" below), then the **Props** groups and the
**Map camera** (in 3D). **Selected**: the selected base (place, type, radius, heading, name and description), placement (its model; in 3D
placements 1 to 8 also their place and turn as fields), prop or group. **Stage**: the id (27 or 28, or 23-26), the mod name, the donor
stage of the lights and fog (or the game stage it starts from and a count of the changes), the tile set, the overview, an optional
mission to try it with, the seed, the minimap, and the **Bases** list with their names. The **Checks** summary in the view bar lists the
checks (live: a base on a wall or outside the walkable area, bases walls cut off, ground no unit reaches, wall corners units can slip
through; the walk check: a wall on the straight line between two bases, ground higher than 150 units; the tiles: patterns the tile set
lacks, river cells as high as their banks; and the props' checks) with **Go to** (the base, the cell, the prop or the group). The
**Assets** tray under the view holds the browser in 3D, and the meters on its top line. The terrain kinds also list the mod's own arenas and those of the mods it requires (New arenas
tab); another mod's arenas are shown unavailable with the hint to require it. **New** (blank, a generated landscape, or from a game stage), **Open…**, **Save**, **Save as…** (`.fkstage`, text),
Undo and Redo. The primary slot adds the stage as one entry, "New stage 27 (mod folder only)": the Patch tab's **Mod folder…** writes
its files; the patched image and the `.fkp` refuse it (a patched disc has no room for a new map stage: its stage, base and minimap tables are full).

**The 3D view** is the shared editor ("The 3D editor" above) with the stage in it, drawn the way the map draws it:

* the ground (made from the tile set, rebuilt as you paint, with its textures filled from your disc as the game fills them), the forest,
  river and sea (following each stroke when it ends), the scenery of placements 1 to 8, the sky and the base models, every piece at the map's scale 2 (the sky at 2, 3, 2); a base's model stands at the base on the
  terrain, turned by the base's heading; placements 1 to 8 stand where the stage places them (the donor's place until moved), the ground
  and the sky where the donor has them; the donor's lights and fog of the clock key (**Day**, **Evening**, **Night**: 07:00, 17:00,
  19:00) as the map makes them (lights 0 to 2 as ambient, infinite and point);
* **Terrain** and **Height** paint on the surface under the pointer (the terrain's own heights, where units walk) with a ring for the
  brush drawn on the ground; every stroke is one undo step, as on the map; the Line tool shows its line on the ground;
* **Curves** draw and edit roads, rivers and coasts on the surface as on the map (clicks or a freehand drag; a click on a curve selects
  it and shows its points; the cells it takes tinted); the river and the sea follow when an edit ends;
* **Bases**: a click on a base's model selects it; the move handle drags it on the ground (its height is the terrain's), the turn ring
  (only the vertical one) turns its heading; the fields under Selected do the same. Every base's radius is a ring on the ground with a line
  for its heading. A base without a model has a marker to drag;
* **Scenery**: placements 1 to 8 are moved and turned with the handles or the fields under Selected (whole units and whole degrees; no
  scale: the map draws every piece at 2); the ground (0) and the sky (9) are not movable, 10 to 17 follow the bases. **Assets** (the tray
  under the view) is the shared browser: a disc piece goes into the selected placement or the first empty one of 1 to 8 (double-click, Place, or drop it on
  the ground); single meshes, cut-scene models and monsters are props (the Props tool). Ground snapping is on (a moved piece stands on the surface);
* **Map camera**: the game's own map camera at a point you pick (drag its diamond, type it, or pick a base): turn, pitch and distance
  as the game sets them (the start: turn 180, pitch -60.2 degrees, distance 500; the C stick's range -80.2 to -5.7, the triggers' 100 to
  700), the eye kept inside the map and 1 unit above the ground under it. **Look through it** makes the view that camera (41.5 degrees
  vertically, its 4:3 picture framed); the frame warns when the ground under the eye is above it (the game puts the eye inside the hill)
  or a rise hides the point, and **Too near the ground** tints every place where this camera, looking there, would end inside the ground.

**Beaches and bridges** (`STAGES.md`, "Beaches and bridges"), as the game's own stages have them, both on for new stages:

* **Sand beach** (the Stage page, Beaches and bridges): wasteland cells along every coast, the way the game's sea stages paint their
  beaches (stages 0, 3 and 10: on almost every coastal cell, 2 to 3 cells deep with a wandering inner edge), with a width in cells
  (2.5 by default, measured on the game's). Only field cells become sand, and never beside a road or a mountain (the game's beaches meet
  only plain ground), so the kinds you paint win; the Terrain tool's **Sand beach** brush erases the sand where you do not want it, or
  gives it back. The sand plays as wasteland (battles there are fought in arena 4). It is made, not painted: the ground, the overview,
  the minimap, the checks and the terrain file see it; switching it off gives your cells back. A tile set without a sand square (stages
  7, 8, 11, 13, 14 among others) makes no beach, with a note.
* **Bridges**: a road painted across a river gets the game's own bridge (stage 14's piece 8, by reference), one per crossing, turned along
  the road, stretched along its length to reach both banks (the game stretches its own up to 1.5 times), standing at the banks' height;
  the road's cells under it become river cells, as under every bridge of the game, so the river runs on under it with no taper. They are
  the stage's props, written into the stage's own entry (`[props.stage.<id>]`, group 19 in placement 8, props 4032 on). They show on the
  map, in 3D, and in the outliner under **Bridges**; **Selected** shows one (the crossing, the river's width and angle, its length) with
  a nudge, a turn, **Remove** and **Reset**; in 3D Scenery and Props pick them, the handles move and turn them, Delete removes one. A
  nudge or a removal stays with its crossing as you paint. Checks warns about a crossing at more than 30 degrees from square and one too
  wide for the bridge (more than 1.5 times its length; stretched at most twice).

**Props on a stage** (`STAGES.md`, "Props", has the details):

* **Props** (the Tool page, in 3D) places props as the New arenas tab does ("Props" above): the same browser, handles, snapping,
  groups, checks and meters, on the stage's free placements (0 to 8 and 18 on a map: 9 is the sky, 10 to 17 the base buildings, 19
  the pointer), each prop standing on the terrain with the bottom of its box where it drops. Positions are world units; the map draws
  scenery at 2, so a prop at scale 1 has the map's size (the Scale field shows the prop's own scale). Objects 20 on are the props.
  **Add glTF…** on the Assets tray's Mod line works here too ("Props from glTF"); the project keeps each glTF's path and options and
  converts it again when it is opened.
* **Scatter** (beside Place): a brush that paints props of one or a few assets on the ground, with a radius, a density (props per
  100 x 100 world units, each prop kept that far from the others), a size range and a random turn; **Erase** takes them out. One
  stroke is one undo step, the meters follow it, and past a limit of the place the stroke keeps what fits and stops with the reason.
* **Blocks units** (per prop, under Selected): the prop's footprint (its box at its place, size and turn about the vertical) becomes
  wall cells in the terrain the mod folder gets, tinted in the view and drawn as walls on the map, seen by Checks and the walk check;
  the cells follow the prop and undo. On by default for the game's buildings (every base building model, whole or one of its meshes),
  off for everything else; kept in `data/props.toml` as the toolkit's own comment `# prop.<n>.blocks = true|false` when it differs.
* **The game's stages**: with **Reference** on a stage 0 to 22 the 3D view shows that stage as the map draws it (its pieces locked, its
  terrain read only) and Props places props on it (`[props.stage.<n>]`; Blocks units is shown unavailable: its terrain is the disc's).
  The primary slot then adds the props alone.
* **Writing**: Add to patch puts the stage's entry in the Patch tab's list and, when there are props, a second entry, "Props", with
  `data/props.toml` (every place's props, the New arenas tab's too) and `props/<name>` for model files of your own; the stage's terrain
  file carries the footprints. The stage project (`.fkstage`) keeps the stage's props at its end, as comment lines `fk_stage` skips.

## New monsters tab

Monsters added to the game without replacing one, for the mod folder only. A new monster starts as a copy of a roster monster, its
**donor**: every member of the donor's monster record, its eight texts, its model and picture, its sounds and its basic-attack effect.
You change what you want; the rest stays the donor's.

* **New monsters** (the list on the left, behind a divider): the id the monster would get, its name and its key; **Remove**. The toolbar
  has **New monster…** (a list of the 177 roster monsters to pick the donor from), **Duplicate** and **Open mod folder…** (reads the
  `[new_monster.<key>]` sections of a folder's `data/*.toml` files back, with the model and picture files they name; a key already in
  the list is replaced). The primary slot adds the whole list as one entry, "New monsters", which only **Mod folder…** writes.
* **Checks** (live): a key that is not 1 to 47 letters, digits, `_` and `-`, or that two monsters share; a fixed id that two monsters
  share, or a reserved one; more monsters than ids; a member outside its range; a special module (`fx_module`) that names no effect
  module; a text with a character outside the font or longer than 250 characters; a model or picture the game would refuse; a monster
  with its own model whose `card_number` is outside 0 to 9998 or belongs to another monster (retail or new: the game finds the model
  through it). Warnings: the donor's name kept (two monsters of one name in the card menu), a basic-attack module past 182 (no effect), a
  skin name (it must come from a skin of the mod).
* **Monster**: the **key** (what a save remembers the monster by: start it with your mod's name and keep it), the **id** (**Automatic**:
  the game gives the lowest free id when it loads the mods, so a script cannot name it; **Fixed**: 187 to 9999, for a script that gives
  the monster; type it, or **Pick** from the list, where the reserved ids 255, 439, 530 and 531 and the ids other monsters of the list
  hold are shown as unavailable) and the **donor**. Up to 9,809 new monsters; take fixed ids from a range of your own (5000 to 5099, say)
  so two mods rarely clash.
* **Texts**: name, the two special attacks' names and texts, the three traits' names; an edited text has a teal bar and **Revert**
  (back to the donor's).
* **Model and picture**: the picture the monster shows (its own or the donor's); **Choose model…** (a monster model archive of at most
  512 KB, as the Import tab's **Save .dat…** writes it; a whole record saved from the disc is cut to its archive), **Choose picture…**
  (a PNG, scaled to 96 x 96 and converted, or a 96 x 96 TPL), **Use the donor's**. The Import tab's **New monster** puts its result here
  as the model of a new monster with the import's donor. A model of its own is still moved by the donor's attack effect: pick a donor
  built the same way.
* **Effects**: the basic attack's module (**donor** or `0` to `182`) and an effect skin's name (the Effect skins tab makes skins).
* **Members**: every member of the monster record by group (stats, size, animation windows, passive ability, special attack, traits),
  the value (click to edit; enum names work as in Text & Data), the donor's value beside it; edited ones are tinted teal. The tooltip
  names the member, its range and its key in the file. `book_order` and `alpha_order` (the card menu's sort numbers) take 0 to 9999.

In the mod folder: `data/new_monsters.toml` (one `[new_monster.<key>]` section per monster: `donor`, `id` when fixed, `model` and
`picture` when it has them, and every text and member that differs from the donor's) and `monsters/<key>/model.dat`,
`monsters/<key>/picture.tpl`. The game decides the ids of the automatic ones when it loads the mods (first the fixed ids, then the lowest
free one in load order), so a monster's id can change when other mods are added; saves find it by its key. The Scripts tab knows every
new monster with a fixed id: its name in listings and completion, and the checker takes `give mode=monster id=0xC0` (a note says only a
mod folder adds it). `fk_script check --new-monster 0xC0="Fire Drake"` does the same on the command line. Ids above 255 in `remove` and
`enemy_squad` are written in their extended form (SCRIPTS.md, "Monster ids above 255"). A new mission's enemy units (Scripts tab,
Mission view) and the unit tables of Text & Data (start units, mission enemies, debug duels) can name a new monster with a fixed id too
(Text & Data: "Units with new monsters").

## Effect skins tab

Pictures of their own for the textures the attack effects draw with, a colour tint and a hue turn, used while a monster's attack effects
run; and which basic-attack effect a monster plays. Mod folder only.

* **Effect skins** (the list on the left): **New skin**, **Open mod folder…** (reads `[effect_skin.<name>]` sections and the
  `basic_effect` / `effect_skin` members of `[monster.<n>]` sections back, with the pictures), **Remove**. The primary slot adds every
  skin and every monster choice as one entry, "Effect skins".
* **Checks**: a name that is not a key or that two skins share, a texture number outside 0 to 65, a picture that is not a PNG, is over
  8 MB, or whose sides are not powers of two from 4 to 1024, a hue outside -180 to 180, a monster listed twice. Warnings: a skin that
  changes nothing, a skin name no skin here has (another mod must define it), a module past 182.
* **Monsters**: a row per retail monster: its **basic attack** module (-1 its own, else `b000` to `b182`) and its **skin**. New monsters
  take theirs in the New monsters tab.
* **Skin**: its **name** (what monsters name it by), **Tint** (multiplies the colours the effect draws; the fourth value multiplies alpha),
  **Hue** (degrees, before the tint), **Tint also** screen copies and model copies (the see-through copies of monster models some effects
  draw), **Used for** the basic and the special attack.
* **Battle effect textures**: the 66 pictures of the effect texture set, the disc's beside the skin's; **Choose PNG…** replaces one while
  an effect of a monster with the skin runs, **Save original…** writes the disc's picture as a PNG to start from (keep it for yourself),
  **Use the disc's** takes a replacement away.

In the mod folder: `data/effect_skins.toml` (`[effect_skin.<name>]` with `texture.<n>`, `tint`, `hue` and the flags that are off;
`[monster.<n>]` with `basic_effect` and `effect_skin`) and `skins/<name>/texture<n>.png`. An effect uses only some of the 66 pictures:
the beam of Blue-Eyes White Dragon (module 172) uses 1, 2, 36, 37, 40, 45 and 49.

## Text & Data tab

The editor of the game's tables and text (`DATA.md` is the reference: every table and member, the text notation, the edits file and the
budget; `fk_data` is the command-line twin). Monsters, skill cards, marshals, the growth and experience tables, the affinity tables,
the arenas and stages (scenery, fog, lights, the battle camera), the missions with their enemy armies, the start units and all 4,791
messages live in `main.dol`; the tab edits a copy of it, and **Add to patch** puts the result in the Patch tab's list. It needs a plain
image.

* **Tables** (a frame on the left, behind a divider): a tree in five groups, **Text** (Messages), **Monsters and marshals** (Monsters, Skill
  cards, Marshals, Monster growth, Experience, Marshal growth, Affinity bonus, Affinity thresholds), **Arenas** (Scenery, Fog, Lights,
  Battle camera), **Stages** (Scenery, Fog, Lights) and **Missions** (Missions, Enemy armies, Start units, Debug duels, and the read-only
  Mission counts). A group folds with its chevron (folded, it says how many tables it has); every table with edits shows "N edits" in
  teal. The table is remembered.
* **Text bank** (under the tables): a meter of the text region (what the messages take, and what storing repeated text once frees),
  **Used** and **Free** in bytes (`DATA.md`, "The budget"), a warning when the edits fit only with shared text and an error when they do
  not fit at all (Add to patch is refused then), and **Text layout: …**, which shows how Add to patch will write the messages and lets you
  choose: Automatic (the smallest patch: unedited messages stay where they are when they can, else in order, else shared), In order or
  Shared.
* **The table** (the main frame): its name and row count, a one-line description (the whole text as a tooltip), **Filter rows** (a name or
  an id; scene and mission rows carry several ids, `4.2.6` = arena 4, time 2, light 6, and the filter takes `4.2`), **Edited rows only**,
  and **Columns**: a tick per group of columns, on one line; the groups that do not fit (the last ones first) move into a **Columns…**
  popup. The grid: the id (monospace) and the row's name stay on the left; a group row names each group once over all its columns (the
  name stays in view while the table scrolls sideways; lines only between groups), and the column names wrap to two lines (a column is as
  wide as the wider line, so no name is cut in a word; one narrowed by hand ends in "…"); hovering one explains the member, its range and
  its key in edits files. A value or name too long for its cell ends in "…" and the tooltip has it whole. Enums show their meaning (`75 (z075)`, `4095 (none)`, a trait kind with the game's own description), floats with a point, masks
  and flag bytes in hex (monospace), colours with a swatch (click it for a colour picker; the value is kept when the mouse is let go; or
  type `#RRGGBBAA` or `r g b a`), a light's six description words as its type reads them (the tooltip names the word: `cutoff`,
  `ref_dist`, `k2`...). Monsters, marshals and skill cards show by name and can be typed by name. Edited cells are tinted teal with a
  corner mark; the selected row is highlighted and the selected cell outlined. A read-only table says so and does not open the editor.
* **Editing**: click a value. Enter keeps it, Up and Down keep it and edit the value above or below, Tab and Shift+Tab the next or
  previous column, Esc cancels. Numbers are decimal or `0x..`; enum names work too (`none`, `z075`, `yes`). A value outside the member's
  range is refused with the reason and the field stays open. A right click offers Revert this value, Revert the row, Copy the value and,
  for a text, Go to the message. A click on a row's id or name selects the row.
* **The record** (on the right): the selected row as a property sheet, its members by group in the table's order (they scroll), an
  edited value in teal with "was …" beside it, and at the frame's foot, always in view, **Raw bytes**: the record's address and its bytes
  in main.dol in rows of eight (changed bytes in teal; the first 32, the rest in the tooltip of "and N more bytes"), then **Open model**
  (monsters, shows the monster in the Model Viewer) and **Revert row**. The values come first in the right column (about 13 rows, or all
  of them): when the window is short, Raw bytes is one row (the address and the size, every byte in its tooltip) and Used by one link
  per kind; when it is very short (a large text size), Used by folds to its title (the chevron on its border opens it), Changes is one
  row and the Raw bytes row scrolls with the values.
* **Used by**: what the tables say refers to the selection: a monster's, marshal's or skill card's rows in the enemy armies, start units
  and debug duels, and the messages it owns; for a message, the rows that show it. Each is a link there. Each kind takes two lines at
  most: the links that fit, then **and N more**, a link that lists every one (a click there goes to it); in a short window each kind is
  one link with its count ("Enemy armies 113") that lists every one. The list opens under its link, or above it when that has more room,
  stays inside the window and scrolls when it is long.
* **Changes**: "N edits in M tables" with **List changes…** (every change, old and new; a click goes there, Revert per change) beside it,
  and **Revert all** (Undo brings them back) on its own row.
* **Messages** (the Text group): every message with its id, what it is ("monster 42 name") and its text in the notation (`[100]` is the
  line break, `[n]` a glyph code, `[[` a bracket; `DATA.md`, "The text"); a filter (text, id or what it is) and **Edited rows only**.
  Under the list the selected message's text (Enter makes a line break; the edit is kept when you leave the box or press Ctrl+Enter) and,
  beside it, the original; the glyph count, bytes, lines and widest line, and a note when a name or text is longer than the game's windows
  were made for. The record frame shows the message's id, length (was …), lines, **Full-width** glyphs and **Revert message**. Messages 0
  to 3 are locked.
* **Toolbar**: Edits file (**Export edits…**: only your changes, as a TOML file to share; **Import edits…**: all or nothing, a file with
  errors changes nothing and the errors are listed with their lines), Edit (Undo, Redo; also Ctrl+Z / Ctrl+Y outside a text field), Find
  (the field searches the table you are in, names and values as shown, or the messages: Enter or F3 next, Shift+Enter or Shift+F3
  previous, Esc stops highlighting; "3 of 17", Match case; the match is selected and scrolled to; Ctrl+F goes to the field), and at the
  right end the patch slot: **Add to patch**, **Update patch** when the edits changed since main.dol was added, **In the patch**. The Edit
  menu has Undo, Redo, Find, Find next, Find previous, Match case, List changes… and Revert all. Tools > "Text & Data: dump every table
  and message…" writes everything (for your own use).
* **Status bar**: the table, row and member selected, its address in main.dol and its size (bytes or bits); for a message its id, what it
  is and its length.

Settings: the view and the folder of the dialogs are remembered. Edits live until the disc is closed (export them to keep them).

## Command line

`fk_toolkit [--disc <iso>] [options]`; with no options the GUI starts on the start screen. The options of the former `fk_modelview`:

| Option | What it does |
|---|---|
| `--disc <iso>` | open this image at start (`YUGIOH_DISC` works too); a wrong image ends the program with the reason |
| `--window-pos X,Y`, `--window WxH` | window place and size (default 1280x720; test runs use the second monitor, `2080,100`) |
| `--user-dir <dir>` | the user folder (settings, ImGui state) and the shader caches (`dawn_cache.db`, `pipeline_cache.db`); `PORT_CACHE_DIR` moves the caches on their own; the toolkit never touches a memory card |
| `--no-verify` | accept a disc that is not the USA GYFEA4 (warnings instead) |
| `--no-reopen` | do not reopen the last image at start |
| `--list` | print the catalogue (904 entries), no window |
| `--text <id,..>` | print messages of the game's text bank (monster names are message `id + 0xB7`) |
| `--info <sel,..>` | print what archives hold (joints, DObjs, PObjs, textures, animation sets with frame counts, rest-pose bounds), no window. `sel` is a monster id or `group:id` (1 event scenes, 2 arena pieces `arena*100+piece`, 3 stage pieces) |
| `--select <sel>` | open an entry at start (`monster:0x1C`, `2:603`, `5:28` for picture 28...) |
| `--export-all <dir>` | export every monster to glTF + PNG, then exit (a window is open while it runs: HSD needs the renderer's memory) |
| `--export-ids a,b` / `--export-groups g,g` | restrict `--export-all` to ids / export other groups (1, 2, 3) |
| `--export-dir <dir>` (alias `--out`) | the Model Viewer's export folder for this run; not remembered unless changed in the panel |
| `--no-anim`, `--fps N` | without animations / baked at N samples per second of game time (default 30) |
| `--export-textures <dir>` | every TPL file of the disc and every model's textures as PNG |
| `--screenshot <png> --select S` | draw the entry once and save the window as PNG, then exit; `--screenshot-dir <dir> --shot-ids a,b,..` one PNG per monster |
| `--shot-yaw/--shot-pitch/--shot-set/--shot-frame/--shot-no-grid/--shot-ui/--follow` | camera, pose, grid, panel and follow-the-pose camera for screenshots |
| `--import <gltf> --donor <id> --import-out <dat>` | model import onto a donor's skeleton and animations (`IMPORT.md`); `--tex-format cmpr\|rgb5a3\|rgba8`, `--keep-matanim`; with `--screenshot` the result is drawn |
| `--gltf-prop <in.gltf\|.glb> --prop-out <file.dat>` | a static prop from a glTF ("Props from glTF"), with the conversion report on stdout; `--prop-scale N` (units per metre, default 10), `--tex-format auto\|cmpr\|rgb5a3\|rgba8`, `--max-texture N`, `--no-mipmaps`. No window and no disc; exit code 0 written, 1 refused (`--out` works for `--prop-out`) |
| `--override <id>=<file.dat>` | show this archive for monster `<id>` instead of the disc's (repeatable) |
| `--roundtrip <ids\|all>`, `--roundtrip-groups g,g` | archive writer test: write back byte for byte, and with every block moved (no window) |
| `--arcdump <sel>` | joints, DObjs, PObjs, vertex formats and envelopes of an archive as the importer sees them |
| `--dump-joints <sel,..\|all> --dump-out <dir> [--dump-step N]` | test option: every joint's matrix as the model is drawn (after the animation and the game's matrix setup, instance copies included; not taken from the export), at the rest pose and at every Nth game frame of every animation set; `<dir>/joints_monster_042.bin`: u32 `FKJ1`, u32 joints, u32 records, u32 0, then per record i32 set (-1 = rest), i32 frame and a row-major 3x4 float matrix per joint, in the export's `joint_N` order. `all` = the 187 monsters. Opens a window while it runs |
| `--scene <file.fkscene>` | open a scene in the Scene tab; with `--scene-capture <png>` capture it and exit (`--capture-size WxH`, `--capture-transparent` or `--capture-opaque` override the file's capture settings; `--scene-frame-all` frames every visible model first) |
| `--scene-joints <model> [--set N] [--frame F] [--keep-held] [--out <file>]` | one line per joint of a model at a pose: index, parent, flags, world position, game IK joint / IK target and the joint it follows / constrained joint and held item / mesh (Scene tab section); opens a window while it runs |
| `--scene-anim <file.fkscene> --anim-out <path>` | an animated capture of a scene, then exit (`--anim-format apng\|gif\|png`, `--anim-frames A-B`, `--anim-set N`, `--anim-fps 30\|60`, `--turntable <deg>`, `--turntable-frames N`, `--capture-size WxH`, `--capture-transparent`) |
| `--anim-census <txt> [--census-pngs <dir>] [--census-all]` | material, texture-swap and shape animations of every monster (`--census-all`: every model archive), one line per animated material, texture layer and shape, with the swap tables' images as PNG; no window |
| `--test-ui <a,..>`, `--test-ui-file <f>` | test hooks (below) |

The screenshot is the window as the compositor shows it (PrintWindow); a capture the compositor
has not updated yet is one flat colour and is repeated up to six times. Screenshots, exports and imports from the command line are the
same as the former `fk_modelview` (checked pixel by pixel and byte by byte, "Verification").

Environment: `MV_DEBUG=1` prints the camera and viewport of the first frames. `PORT_CACHE_DIR=<dir>` puts the shader caches in `<dir>` (over
`--user-dir`); without either they are in `%APPDATA%\fk_toolkit\`.

## Test hooks

Every tab can be driven without clicks (the native dialogs cannot be scripted, and a test run must never open one):

* **Run folders**: every test run passes `--user-dir <scratch>`. It holds the settings and the shader caches, so a run writes nothing
  into `%APPDATA%\fk_toolkit\`; `PORT_CACHE_DIR=<dir>` moves only the caches (for example to start from an empty cache).
* `--test-ui a,b,c` or `--test-ui-file <file>` (one action per line, `#` comments) runs actions in order and exits when all ran
  (status 1 when one failed). The runner waits between actions until no job runs, no dialog is waiting, no disc is loading and every
  tab is idle.
* **Dialog answers**: `TK_TEST_PICK_<ID>=<path>` answers the dialog `<id>` (upper case) from another thread, as the dialog would;
  several answers for repeated dialogs are separated by `|` (the last one repeats); `cancel` answers like a cancelled dialog. During a test
  run a dialog without an answer is cancelled and logged, never opened. `MV_TEST_PICK` still answers the export folder dialog.
  Dialog ids: `start_fkp`, `data_export`, `data_import`, `data_dump`, `scripts_save_txt`, `scripts_save_lsc`, `scripts_open_txt`, `scripts_open_mission`, `scripts_export_dir`, `events_save_txt`, `events_open_txt`, `events_save_block`, `open_iso`, `export_dir`, `import_gltf`, `import_save_dat`, `patch_repl_file`, `patch_extract`, `patch_out_iso`,
  `patch_mod_dir`, `patch_fkp_save`, `patch_fkp_open`, `patch_verify_iso`, `scene_open`, `scene_save`, `scene_capture`, `scene_bg_image`,
  `stage_open`, `stage_save`, `stage_piece`, `monsters_open_mod`, `monsters_model`, `monsters_picture`, `skins_open_mod`, `skins_texture`,
  `skins_save_original`, `test_game_program`.
* **Test in game**: the actions `stages.testgame` and `arenas.testgame` press the button; `TK_TEST_GAME_ARGS` adds arguments after the toolkit's when it starts the game program (`|` between them; a test run
  gives the program a window position, a scratch settings file and no sound this way); the environment (window position variables, cache
  folders) is passed on to it. `tk_argrec` (built next to `fk_toolkit`) is a stand-in program that appends the arguments, the working folder
  and the window variables it gets to the file `TK_ARGREC_OUT` names (`tools/testgame_test.py`).
* **Actions** (`verb:arg`):
  * app: `open` (the Open disc image dialog) or `open:<path>`, `recent:<n>`, `close`, `tab:<id>`, `wait:<frames>`,
    `scroll:<part of a panel's name>,<pixels|top|end>` (scrolls the first scrollable panel whose ImGui name contains the part, such as
    `##arright` or `##placeside`; the next frames show it, so a `shot:` can follow), `shot:<png>` (the
    toolkit's own window capture), `expect:<text>` (a log line since the last expect contains the text; consecutive expects match in
    order), `expectnot:<text>`, `mark`, `cancelsoon:<frames>` (cancel the jobs of the next action after that many frames), `log:1|0` (the
    log strip), `about:1|0`, `exit`, `theme:dark|light`, `textsize:<percent>` (75 to 200; both saved like the View menu's),
    `navkey:<tab|shift+tab|space|enter|esc|up|down|left|right>[*<n>]` (keyboard navigation through ImGui's input queue),
    `expectpatchsummary:<text>` (the status bar's patch text contains it), `uigallery:1|0` (every component of `tk_ui.h` in one window, in the
    current theme), `expectnotice:<text>` (the status bar's message, as shown, contains it), `noticeclick` (a click on that message: View >
    Log at its line), `expectdropped:<text>` (the start screen's "Edits were not kept" banner contains it), `mouse:<x>,<y>` (the pointer
    held there, window pixels, for hover states) and `mouse:off`, `mousedown:1|0` (the left button held down at that point, for pressed
    states, and let go; move the pointer off the item first, or the release is a click), `navinfo` (logs where the keyboard focus is); the start screen: `start.applyfkp` (dialogs `start_fkp`, then
    `open_iso`), `start.guide:<0..5>` (README, SCRIPTS, EVENTS, DATA, IMPORT, STAGES; a test run only logs the path), `start.reopen:1|0`;
  * Model Viewer (`viewer.`): `select:<sel>`, `set:<n>`, `frame:<f>`, `expectmodel:<text>`, and `model`, `modeltex`, `tpl`,
    `allmonsters`, `alltextures`, `browse` (also without the `viewer.` prefix, as in the former viewer); the view with the real mouse
    (events through ImGui's input queue, one per frame): `viewdrag:<dx>,<dy>[,<button>]` (a drag from the view's middle; 0 left, 1 right,
    2 middle), `viewwheel:<n>`, and the check `expectview:changed|same` (the camera since the last viewdrag or viewwheel); the same three
    for Import (`import.`) and Scene (`scene.`), and `scene.viewclickjoint:<j>` (a real click on the joint's dot). They check that the
    view takes the mouse in a tab that lays out its whole body; they work while the window does not have the keyboard focus (with the
    focus, the platform layer puts the real pointer into ImGui every frame, which the Scene's `ringdrag` and `ikdrag` avoid with a
    stand-in mouse);
  * Import (`import.`): `gltf[:<path>]`, `donor:<id>`, `texfmt:auto|cmpr|rgb5a3|rgba8`, `keepmatanim:1|0`, `run`,
    `preview:original|imported`, `expectpreview:original|imported`, `save`, `addpatch`, `showviewer`, `unoverride`, `newmonster` (the
    result to a new monster);
  * Patch (`patch.`): `addfile:<disc path>`, `addrecord:<disc path>:<index>`, `extract:<disc path>[:<index>]`, `remove:<i>`, `up:<i>`,
    `down:<i>`, `clear`, `expectpending:<n>`, `name:<mod name>`, `writeiso`, `writemod`, `writefkp`, `applyfkp`, `applyfkpiso`,
    `applyfkpmod`, `verify[:<image>]`, `verifylast`, `expectok:1|0`, `updateall`, `update:<i>` (the row's Update), `select:<i>|old<k>` (a
    row of the pending list or a superseded one), `selectfile:<disc path>`, `filter:<text>`, and the checks `expectstale:<n>` (entries out
    of date), `expectsuperseded:<n>`, `expectorigin:<i>:<tab id>` (the tab that built entry i; empty for one replaced by hand or from an
    .fkp);
  * Scripts (`scripts.`): `select:<file>` (`y01`), `loadtext[:<path>]`, `savetxt`, `savelsc`, `addpatch`, `build`, `revert`, `undo`, `redo`,
    `edit:<line>:<text>`, `editsel:<text>`, `insert:<after line>:<text>`, `delete:<line>`, `find:<text>`, `goto:<label>`, `insertcmd:<command>`,
    `beginedit:<line>` (the caret to the line's end, the editor focused), `openfinder[:<text>]`, `opendiff`, `closepopups`, and the checks `expectok:1|0`, `expecterrors:<n>`,
    `expectwarnings:<n>`, `expectdiag:<text>`, `expecttext:<text>`, `expectnotext:<text>`, `expectlines:<n>`, `expectmodified:1|0`,
    `expectchanges:<n>`, `expectsel:<line>`, `expectslot:<line>:<slot>`, `expectidentical` (the built file is the disc's file byte for byte),
    `expectaddrefused`, `finder:<id>:<text>` (a message of the text bank contains the text). The Map view: `view:map`, `mapdrop:<unit>,<x>,<z>`
    (a drop at that world point: into a base when it is inside one), `mapnode:<base>,owner|kind|attitude|value,<value>`, `mapselect:place:<n>|base:<n>`,
    `mapzoom:<pixels per unit>[,<x>,<z>]` (0 fits), `mapbases` (logs the stage's bases), and the check `expectplace:<unit>,base:<b>` or
    `expectplace:<unit>,map:<x>:<z>`. Enemy routes (on the open mission): `mapmode:units|routes`, `rtunit:<0..7>` (an empty slot is
    refused), `rtroute:<r>`, `rtaddroute`, `rtdelroute[:<r>]`, `rtclick:<x>,<z>` (a click on the map: on one of the selected route's
    lines, within 12 units, inserted there; snapped to a base as the setting says), `rtpoint:<x>,<z>|base:<n>` (appended),
    `rtinsert:<k>:<x>,<z>|<k>:base:<n>`, `rtmove:<k>:<x>,<z>|<k>:base:<n>` (a drag of point k dropped there), `rtdelpoint[:<k>]` (the
    Delete key), `rtmapclick:<x>,<z>` and `rtmapdrag:<x0>,<z0>,<x1>,<z1>` (real mouse events on the route map, one per frame; the
    point must be in view, `mapzoom` places it), `rtset:weight=<n>|after=ai|stay|loop|start=ai|mission`, `rtsnap:1|0`, `rtundo`, `rtredo`, `rtsetkey` (Set a key),
    `rtaddpatch` and `rtaddpatchbad` (which must be refused), `rtdump` (logs the routes text, the checks and the map marks), and the
    checks `rtexpect:<text>` / `rtexpectnot:<text>` (a check's message), `rtexpectcount:<refused>,<game warnings>,<warnings>`,
    `rtexpectroute:<r>:<points as written>` (`[912, -700], "base:1"`), `rtexpectpoint:<r>:<k>:<x>,<z>[,<tolerance>]|<r>:<k>:base:<n>`,
    `rtexpectpoints:<r>:<n>`, `rtexpectroutes:<n>`, `rtexpectmark:<r>,<k>,pass|garrison|enter|taken`,
    `rtexpectsection:<name>|none` (the mission's name in the file). New missions: `newmission:yugi|seto|joey`, `openmission:<mod folder>`, `nmset:<member>=<value>` (and `nmsetbad:`, which must be refused)
    (`title`, `key`, `stage`, `deploy_max`, `allowed`, `required`, `enemy.<u>.marshal`, `.marshal_level`, `.monster.<k>.id|level|skill.<s>`,
    `icon.<20..31>.x|y|image`), `nmline:<id>=<text>` (`\n` a line break; empty removes the line), `view:mission`; `select:newmission/y23`
    picks one. The Bytes view: `view:text|bytes|both`,
    `offsets:file|iso`, `clickbyte:<offset>[:shift]` (a click on a byte, offsets in hex), `hoverbyte:<offset>` (logs the hover text),
    `scrolltext:<line>`, `scrollbytes:<row>` (a scroll as the user's), `copyhex`, `copyoffset` (a test run keeps the system clipboard
    untouched), `openbytediff`, `exportbytes`, `exportchanges`, and the checks `expectbytesel:<a>-<b>|none` (the selected bytes, hex file
    offsets), `expectbyteline:<offset>:<line>` (0 = no line), `expecttip:<text>`, `expectcopy:<text>`, `expectbytechanges:<n>` (bytes that
    differ from the disc's file), `expectchangestext:<text>`, `expectlisting:<text>`, `expecttexttop:<line>`, `expectbytestop:<row>`.
    Find: `findopen[:<query>]` (as Ctrl+F, with the prefill), `gotoopen` (Ctrl+G), `findquery:<text>`, `findmode:text|hex`,
    `findpane:text|bytes`, `findcase:1|0`, `findword:1|0`, `findall:1|0`, `findnext`, `findprev`, `findclose` (Esc), `gotooffset:<hex>`,
    `pickallhit:<i>`, and the checks `expectfind:<counter>` (`3 of 17`, `17 matches`, `No matches`), `expecthit:line:<n>|<a>-<b>` (the
    current match), `expecthitat:...` (some match), `expectfindnote:<text>`, `expectfindquery:<text>`, `expectgotonote:<text>`,
    `expectallhits:<n>`, `expectscript:<file>`. Replace and Go to: `replaceopen` (Ctrl+H), `replacequery:<text>`, `replaceone`,
    `replaceall[:<expected count>]`, `gotoline:<n>` (also `gotooffset::<n>`). The editor, as the user types and clicks (the events go
    through ImGui's input queue one step per frame; the runner waits for them): `focus`, `blur`, `key:<chord>[*<n>]` (`backspace`,
    `ctrl+shift+left`, `alt+down`, `ctrl+/`, `shift+tab`, `enter*3`; keys `left right up down home end pgup pgdn backspace delete
    enter tab esc space insert / [ ] a-z 0-9 f1-f12`), `type:<text>` (characters as typed; `\s` a space, `\t`, `\\`),
    `click:<line>:<col>[:shift][:ctrl][:alt][:x2|:x3]` (1-based; `x2` double, `x3` triple click), `gutterclick:<line>[:shift]`,
    `drag:<l1>:<c1>:<l2>:<c2>`, `setcaret:<line>:<col>`, `setsel:<anchor line>:<col>:<caret line>:<col>`, `back` (Alt+Left),
    `setclipboard:<text>|@<file>` (a test run's own clipboard; `\n` for a line break), `autocomplete:1|0` (the tick box, saved),
    `usemsg:<id>` (a double click in the lookup), `bench[:<n>]` (logs the time of a check), and the checks `expectcaret:<line>:<col>`,
    `expectselection:<l1>:<c1>:<l2>:<c2>|none`, `expectseltext:<text>`, `expectline:<n>:<exact text>`, `expectraw:<n>:<words>` (the
    line's `;~` bytes), `expectdoc:<file>` (the whole text), `expectclipboard:<text>`, `expectpopup:1|0`, `expectcompletion:<item>`
    (offered), `expectcompsel:<item>` (chosen), `expectautocomplete:1|0`, `expectundo:<steps>`, `expectproblems:<line>:<text>` (the
    squiggle's hover text), `expectclass:<n>:<word>:<class>` (the run of line n whose text is the word has that syntax class and the
    class's colour and weight in the current theme; classes `plain command flow directive key number name string label comment`). The mouse position goes in with every button event, because the platform layer sets the real pointer
    position each frame while the window has the focus.
  * Scene (`scene.`): models `add:<monster id>|<group>:<id>`, `select:<i>`, `duplicate`, `delete`, `new`, `pos:x,y,z`, `rot:x,y,z`,
    `scale:<s>`, `visible:1|0`, `set:<n>`, `frame:<f>`, `play:1|0`; posing `joint:<j>`, `jrot:<j>:x,y,z`, `jscale:<j>:x,y,z`,
    `resetjoint[:<j>]`, `resetall`, `ring:<axis>:<degrees>` (what a drag of a ring does), `pickjoint:<j>` (a click on the joint's dot,
    through the view's picking), `pickring:<axis>:<degrees>` (a click on the selected joint's ring, through the picking, then that turn),
    `presetsave:<name>`, `presetapply:<name>`; background `bg:solid|gradient|image|arena|stage`, `bgtop:r,g,b`, `bgbottom:r,g,b`,
    `bgimage:<path>`, `fit:0|1|2`, `arena:<n>`, `stage:<n>`, `time:0|1|2`, `envlights:1|0`, `envfog:1|0`, `animscenery:1|0`, `envinfo`
    (logs the placements, lights and fog); camera `cam:<yaw deg>,<pitch deg>,<distance>`, `target:x,y,z`, `fov:<deg>`, `frameall`,
    `frameenv`, `lights:<lit>,<ambient>,<diffuse>`; `capture:<png>[:<W>x<H>|:view][:t]` (`t` = transparent background), `tilesize:<n>`
    (test: tiles of n pixels), `save:<path>`, `open:<path>`; checks `expectobjects:<n>`, `expectlabel:<text>`, `expectjoint:<j>`,
    `expectjrot:<j>:x,y,z`, `expectjscale:<j>:x,y,z` (0.05 tolerance), `expectedited:<n>`, `expectjointmoved:<j>:1|0` (the joint's
    position differs from the unedited pose), `expectcapture:ok|fail`, `expectpresets:<n>`, `expectenv:<pieces loaded>`. Joint moves
    `jmove:<j>:x,y,z`; IK `ikadd:<end>`, `ikselect:<i>`, `ikroot:<j>`, `iksolver:twobone|ccd`, `iktarget:x,y,z`, `iktargetrel:dx,dy,dz`
    (from where the end is now), `ikpole:x,y,z`, `ikpolenow`, `ikpoleflip` (the bend point mirrored across the root-target line), `ikpin:1|0`,
    `iksolve`, `ikdrag:<dx>,<dy>` (a drag of the target square by that many pixels, through the view's own drag code with a stand-in
    mouse: the platform layer would put the real pointer into ImGui every frame), `ringdrag` now uses the same stand-in, `ikstress:<max>`
    (every joint as the end of a chain, both solvers, a target 0.37 of the chain's reach away: fails on any pose that is not finite,
    logs the chains that stay farther than `max` of their reach and the game's own IK joints), `ikgoals`, and the checks
    `expectikerror:<d>`, `expectikreach:1|0`, `expectikend:<d>` (after a fresh pose, pins included), `expectpoleside:1|0`,
    `expectikstable:<deg>` (solving again changes no turn by more), `expectikchains:<n>`, `expectikgoal:<target>:<joint>`; animation
    `animformat:apng|gif|png`, `animfps:30|60`, `animplay:1|0`, `animscene:1|0`, `animrange:<a>-[<b>]`, `animloop:1|0`,
    `turntable:<deg>[:<frames>]`, `gifbg:transparent|r,g,b`, `cancelat:<frame>` (the next animation cancels itself there),
    `anim:<path>[:<W>x<H>|:view][:t]`, and the checks `expectanimframes:<n>`, `expectfile:<path>`, `expectnofile:<path>`. Held items,
    lights, framing: `keepheld:1|0`, `hideplace:1|0`, `fill:1|0`, `fillcolor:r,g,b`, `fillstrength:<s>`, `filldir:<yaw deg>,<height deg>`,
    `fillfollows:1|0`, `frameopen:1|0` (frame every model when the scene opens), `framefit:<W>x<H>` (frame every model for that picture),
    `camlog`, `envinfo:materials` (also every piece's materials), `piecemask:<piece>:<hex>` (test: hide parts of a piece), and the checks
    `expectheld:<n>` (held items of the selected model), `expectkeepheld:1|0`, `expectjointdist:<a>:<b>:<min>:<max>` (world distance of two
    joints of the selected model), `expecthideplace:1|0`, `expectfill:<on>,<r>,<g>,<b>,<strength>,<yaw deg>,<height deg>,<follows>`,
    `expectdist:<min>:<max>` (the camera's distance). Model Viewer: `viewer.openinscene`. Dialog id `scene_anim`.
  * Cut-scenes (`events.`): `select:<number>` (-1..50), `navigate:event:<group>/<number>|script:<n>` (as the Scripts tab's link),
    `edit:<line>:<text>`, `insert:<after line>:<text>`, `delete:<line>`, `find:<text>` (the caret to the first line with it),
    `setcaret:<line>:<col>`, `focus`, `key:<chord>` (`ctrl+f`, `enter`), `type:<text>`, `jumplabel:<label>`, `back`, `undo`, `redo`,
    `revert[:all]`, `removemarks`, `insertcmd:<command>`, `usemessage:<id>` (a double click in the lookup), `findquery:<text>`,
    `findall:1|0`, `findnext`, `findprev`, `replacequery:<text>`, `replaceone`, `replaceall`, `savetext`, `opentext`, `saveblock`,
    `build`, `addpatch`, `popup:lookup|changes|room|close`, and the checks `expectselected:<number>`, `expectidentical` (the block, its
    offset table and the ids rebuild to the disc's bytes), `expectok:1|0`, `expecterrors:<n>`, `expectwarnings:<n>`, `expectdiag:<text>`,
    `expectused:<bytes>`, `expectchanged:<bytes that differ>`, `expecttext:<text>`, `expectnotext:<text>`, `expectline:<n>:<text>`,
    `expectghost:<n>:<text>` (the message shown beside a line), `expectclass:<n>:<word>:<class>` (as the Scripts tab's),
    `expectoffset:<n>:<hex>`, `expectcaretline:<n>`, `expecthits:<n>`,
    `expectmodified:1|0`, `expectaddrefused`; More cut-scene numbers: `extend:1|0`, `newscript:<group>/<number>`,
    `expectnewrefused:<group>/<number>`, `removescript` (the selected new one, the last), `undopatch`, `expectscripts:<n>` (scripts with an
    id), `expectextended:1|0` (the build needs the code patch), `expectdiscpatched:1|0`. Scripts tab: `openevent` (the caret's `event`
    line opens its cut-scene).
  * Stages (`stages.`): painting, bases, pieces, the tile set and tiles by hand, stages started from a game stage, the mod folder's files and entry, the 3D view (strokes on the surface, bases and scenery with the handles, the map camera), props (`props.<verb>` as in New arenas, the scatter brush, footprints), the automatic beach and bridges, real mouse drags on the map and their checks, curves (real
    clicks, drags, double clicks and keys on the map and in 3D, the derived cells), the rough brush and Ctrl + the wheel; the list is in
    `STAGES.md`, "Test hooks";
  * New monsters (`monsters.`): `new:<donor>`, `select:<key>|<index>`, `set:<entry>=<value>` (`key`, `id` (`auto` or a number),
    `donor`, `basic_effect`, `effect_skin`, a member or a text, as typed; `\n` in a text is a line break) and `setbad:` (the same, which
    must be refused), `model:<file>`, `picture:<file>`, `remove`, `openmod:<folder>`, `addpatch`, and the checks `expectcount:<n>`,
    `expecterrors:<n>`, `expectwarnings:<n>`, `expectvalue:<entry>=<value>` (`id` is the planned id);
  * The 3D editor (`<tab>.3d.`, in the New arenas tab `arenas.3d.`): selection `select:<i>[,<j>...]|none` (objects by index; the arenas'
    placements are 0 to 19), `selecttag:<n>`, `selectmarker:<index>|<kind>,<id>`, `tool:select|move|turn|scale`, `time:0|1|2`,
    `snap:grid|ground|angle=1|0`, `grid:<units>`, `anglestep:<degrees>`, `showgrid:1|0`, `envlights:1|0`, `envfog:1|0`, `animate:1|0`;
    edits as the fields make them `move:dx,dy,dz` (every selected object), `setpos:x,y,z`, `setrot:x,y,z`, `scale:<s>|x,y,z`,
    `turn:<axis 0-2>,<degrees>` (about the world axis, round the first object), `undo`, `redo`, `duplicate`, `delete`; the camera
    `cam:<yaw deg>,<pitch deg>,<distance>`, `target:x,y,z`, `fov:<deg>`, `cammode:orbit|fly`, `frameall`, `framesel`, `look:1|0`,
    `fly:<keys of wasdqe>,<frames>` (the keys held as with the right button); the view's own input with a stand-in mouse (one step per
    frame): `pickobj:<i>` (a click on the object's triangle nearest the camera), `pickat:<fx>,<fy>` (a click at fractions of the view),
    `pickmarker:<i>`, `handledrag:<handle>,<dx>,<dy>` (a drag of the selected object's or marker's handle by pixels: 0 to 2 an axis or a
    ring, 3 the ground square or the middle box), `dropasset:<fx>,<fy>` (the browser's entry dropped there), `clickworld:x,y,z` and `dragworld:x0,y0,z0,x1,y1,z1[,<steps>]` (the left button
    at a world point, dragged to another: a host's own tool such as a terrain brush); many objects `scatter:<asset>,<x>,<z>,<radius>,<count>,<seed>`
    (`Editor::scatter` handed to `add_many`) and `scatterbad:` (the same, which the host must refuse); the browser
    `browse:arena|stage|buildings|scene|monsters|mod`, `browsesel:<index>|<reference>`, `browsepart:<mesh>`, `filter:<text>`,
    `place[:x,y,z]`, `placebad` (must be refused), `thumbsall` (every entry of the group asks for its thumbnail), `waitthumbs` (the
    runner waits for the thumbnails); `capture:<png>` (the view's picture, looking through the battle camera its 4:3 part; the overlay
    is not in it); and the checks `expectsel:<i,...>|none`, `expectmarkersel:<i>`, `expectpos:<i>:x,y,z`, `expectrot:<i>:x,y,z` (0.5),
    `expectscale:<i>:x,y,z`, `expectobjects:<n>`, `expectshown:<n>` (objects with a piece drawn at the time of day), `expectdecor:<n>`,
    `expectmarkers:<n>`, `expectloaded:<n>`, `expectparts[:<n>]` (the browser entry's meshes, counted from its triangles and from the tree
    the model library draws, which must agree), `expectitems:<n>`, `expectitem:<i>=<text>`, `expectthumbs:<n>`, `expectgroupthumbs:<n>`
    (entries of the group with a thumbnail), `expectthumbsnew:<n>` (rendered this run; the rest came from the cache), `expectundo:<n>`,
    `expectredo:<n>`, `expectbudget:<bytes>`, `expectover:1|0`, `expectlook:1|0`, `expecttool:<tool>`, `expecttime:<t>`,
    `expecteye:x,y,z` (the picture's eye, 1 unit), `expectreadonly:1|0`, `expectcapture:ok|fail`, `camlog`; for props
    `selectgroup:<g>` (every object of an outliner group), `expectpivot:x,y,z` (where the main object's handles stand),
    `expectlocked:<i>=0|1`, `checkparts:<reference>` and `checkpartsall:<group>` (every mesh of the asset, or of every asset of a browser
    group, numbered alike by the archive walk, which is how a prop's `part` is numbered, and by the drawn tree; logs the meshes that cannot
    stand alone), `expectpartok:<reference>,<mesh>=0|1`, `saverawall:<group>=<folder>` (every asset of a group as its archive bytes and a
    line per asset with the walk's counts; disc content, for a scratch folder only);
  * The editor layout (`arenas.` and `stages.`, "Editor layout"): `dock:<left|right|tray|all>=1|0` (as the fold buttons),
    `dockkey:<[|]|\|left|right|tray>` (the key through ImGui's input queue), `docksize:<left|right|tray>=<CSS px>` (as a splitter),
    `page:<tool|selected|arena|stage>`, `checks:1|0` (the Checks popup), `goto:<n>` and `gototext:<text>` (Go to of problem n, or of the
    first problem holding the text), `outlfilter:<text>` (the outliner's filter), `docklog` (logs the docks' states and sizes, the view's
    size, the page and the counts), and the checks `expectdock:<part>=1|0`, `expectpage:<page>`, `expectchecks:<errors>,<warnings>`,
    `expectproblem:<n>=<text>`, `expectgo:<n>=1|0` (Go to offered), `expectpopup:1|0`; Stages also `outllog` (the outliner's rows and the
    time it took), `expectoutl:<rows>` and `expectpick:<none|base|piece|prop|group|marker>[:<id>]` (what the Selected page shows).
    `tools/layout_test.py` drives them;
  * New arenas (`arenas.`): `new:<id>,<donor or -1>`, `select:<id>`, `set:<entry>=<value>` (`id`, `donor` (`none`), `like` (`donor`),
    `scenery.<n>` (a reference or `none`), a member as typed, or `<member>=revert`) and `setbad:` (must be refused), `piecefile:<n>=<file>`,
    `require:<mod folder>`, `openmod:<folder>`, `group:<0-3>` (Camera, Fog, Lights, Placements), `addpatch`, and the checks
    `expectcount:<n>`, `expecterrors:<n>`, `expectwarnings:<n>`, `expectissue:<text>` (a line under Checks holds it),
    `expectusable:<id>=0|1` (the arena view), `expectvalue:<member>=<shown>`;
    the 3D view's overlays `ref:<0-18>|none` (a retail arena shown read only), `overlay:monsters|camera|lights=1|0`,
    `camcell:a,<col>,<row>|b,<i>|c,<i>`, `look:1|0`, `monster:<side>,<slot>=<id|-1>`, `logmember:<member>` (logs its value), and the checks
    `expectmonsterpos:<side>,<slot>=x,y,z`, `expectmarker:<kind>,<id>=x,y,z` (1 light, 2 grid camera position with id column * 3 + row,
    3 B, 4 C, 5 monster, 6 the camera centre), `expectshown:<placement>=0|1`, `expectfog:<type>,#RRGGBBAA,<start>,<end>`,
    `expectlight:<l>=<type>,#RRGGBBAA` (the view's time of day); props: `propmode:prop|placement` (what the browser places on a new
    arena), and `props.<verb>` on the shown arena (a new one or `ref:<0-18>`): `place:<reference or file>[,<mesh>][=x,y,z]` (a prop whose
    box's bottom middle stands at the point, else under the middle of the view) and `placebad:` (must be refused), `addfile:<.dat>`,
    `newgroup:<name>`, `group:<g>,name|place|replace|show|fog|shadow=<value>` (`place=-1` the first free one, `show=1,1,0`),
    `removegroup:<g>`, `selectgroup:<g>`, `selectprop:<n>[,<n>...]`, `togroup:<g>` (the selected props), `markmiddle:<n>`, `log` (the
    place's checks, meters, placements and every prop with its middle), and the checks `expectcount:<n>`, `expectgroups:<n>`,
    `expectprop:<n>=<asset>[,<mesh>][,g<group>]`, `expectpos|expectrot|expectscale:<n>=x,y,z`, `expectfoot|expectmiddle:<n>=x,y,z`,
    `expectsamemiddle:<n>`, `expectplacement:<g>=<placement or -1>`, `expectmeters:<props>,<monsters>,<meshes>,<joints>`,
    `expectdl:<display-list bytes kept>,<props left out for them>`, `expectdlfirst:<n>` (the first prop left out for them, -1 none),
    `expecterrors:<n>`, `expectwarnings:<n>`, `expectline:<text>`, `expectfree:<text>` (the free placements as listed),
    `expectshown:<n>=0|1`, `expectfile:<path in the mod>`; props from glTF: `gltfoptions:scale=<units per metre>,texture=auto|cmpr|rgb5a3|rgba8,mipmaps=0|1`
    (what Add glTF uses next), `addgltf:<.gltf|.glb>` (converted, added to the Mod group and placed) and `addgltfbad:` (must be refused),
    `setgltf:<path in the mod>=scale|texture|mipmaps,<value>` (a file's options), `reimport:<path in the mod>`, `gltfreport:<path in the
    mod>` (the report into the log; `reimport:` of a file whose glTF is not known asks through the dialog `props_gltf_source`), and the
    checks `expectgltf:<path in the mod>=<text of the source path>`, `expectgltfunknown:<path in the mod>`, `expectreport:<path in the
    mod>=<text of a report line or the summary>`;
  * Effect skins (`skins.`): `new[:<name>]`, `select:<name>`, `texture:<n>=<png>` and `texturebad:` (must be refused),
    `saveoriginal:<n>=<png>`, `tint:r,g,b[,a]`, `hue:<degrees>`, `flag:<tint_screen|tint_models|basic|special>=0|1`,
    `monster:<id>=<module or -1>|<skin>`, `openmod:<folder>`, `addpatch`, `expectcount:<n>`, `expecterrors:<n>`, `expectwarnings:<n>`;
  * Text & Data (`data.`): `view:<table>|text` (`arena_light`, `stage_fog`, `enemy`...), `set:<section>:<key>=<value>`
    (`set:monster.0:base_atk=3500`, `set:exp:level.2=60`, `set:monster.0:name=...`, `set:arena.4:env.2.light.6.color=#FF000080`,
    `set:mission.0.0:enemy.0.monster.1.id=Seiyaryu`; as typed into a cell), `edit:<row>:<key>=<value>` (through the cell editor of the
    current table; the row is its index in the table, the key the member without the section's path),
    `canceledit`, `revert:<section>:<key>`, `text:<id>=<notation>`, `textwide:<id>=<notation>`, `selecttext:<id>`, `edittext:<text>`
    (the editor of the selected message, `\n` for a line break, then as if the box was left), `edittextwide:<text>`, `reverttext:<id>`,
    `revertall`, `undo`, `redo`, `addpatch`, `export[:<path>]`, `import[:<path>]`, `dump[:<path>]`, `filter:<text>`, `editedonly:1|0`,
    `columns:<group>=1|0`, `columnsmenu` (the Columns… popup, when some groups do not fit), `usedall:<kind>` (Used by's "and N more" list of
    that kind, e.g. `Enemy armies`), `opendiff`, `closepopups` (also closes those two), `gotochange:<n>`, `navigate:monster:<n>|marshal:<n>|skill:<n>|message:<id>` (as
    another tab's link: `Tab::navigate` with that target selects the row or message and scrolls to it), the find actions `findopen[:<query>]`, `findquery:<text>`,
    `findcase:1|0`, `findnext`, `findprev`, `findclose`, and the checks `expectvalue:<section>:<key>=<value>`,
    `expectorig:<section>:<key>=<value>`, `expecttext:<id>=<text>` (line breaks as `[100]`), `expectchanges:<n>`, `expectfits:0|1|2`,
    `expectrefused:<text>` (the last refusal contains the text), `expectaddrefused`, `expectstale:1|0`, `expectrows:<n>`,
    `expectediting:1|0`, `expectfind:<counter>`, `expecthit:<row>:<key>|<row>:name|<id>`, `expectsel:...`.

Example (open an image through the dialog hook, import onto monster 129, add it to the pending list, write an `.fkp`):

    set TK_TEST_PICK_OPEN_ISO=F:\games\fbk.iso
    set TK_TEST_PICK_PATCH_FKP_SAVE=F:\scratch\green.fkp
    fk_toolkit --no-reopen --user-dir F:\scratch\u --test-ui "open,expect:opened,tab:import,import.gltf:F:/scratch/knight.gltf,import.donor:129,import.run,expect:Imported,import.addpatch,tab:patch,patch.writefkp,patch.expectok:1"

## Writing a tab

The tab framework is `tk_tab.h` (read its comments first). A tab is one file and one registration line:

    // script/script_tab.cpp  (any folder directly under the toolkit's root; CMake globs */*_tab.cpp)
    #include "tk_tab.h"
    #include <imgui.h>

    namespace {
    class ScriptsTab : public tk::Tab {
    public:
        const char* id() const override { return "scripts"; }    // test actions "scripts.<verb>", settings keys
        const char* title() const override { return "Scripts"; }
        void draw_panel(tk::Context& ctx) override
        {
            ImGui::Text("%d files on %s", ctx.disc().iso ? ctx.disc().iso->n_files : 0, ctx.disc().name.c_str());
        }
    };
    }
    TK_REGISTER_TAB(ScriptsTab, 40);   // order: Model Viewer 10, Scene 15, Import 20, Scripts 40, Cut-scenes 45, Stages 47, New monsters 48,
                                       // Effect skins 49, Text & Data 50, Patch 90

A folder may add sources or libraries with a `tk_tab.cmake` file next to the tab (included by `CMakeLists.txt` after the `fk_toolkit`
target exists, e.g. `target_sources(fk_toolkit PRIVATE ${CMAKE_CURRENT_LIST_DIR}/script_asm.c)`). Re-run CMake's configure (any build
does it when the glob changes) after adding the file.

What a tab gets through `tk::Context`:

* the open disc (`disc()`: path, the nod reader `MvDisc`, the catalogue, the plain-image reader `FkDisc`, game id, SHA-1s) and the
  `on_disc_opened` / `on_disc_closing` notifications;
* settings (`setting`, `set_setting`: saved at once in `fk_toolkit.ini`);
* the log and status bar (`log(Level, fmt, ...)`: start a tab's line with its name, "Scripts: …", and write a sentence for people; the
  status bar shows it as "<Tab>: <sentence>", a note only on its own tab, a warning or error on every tab for 12 seconds);
* background jobs (`start_job(JobSpec)`: `work` on a worker thread with `Job::progress`, `Job::cancelled`, `Job::log` and the
  `FkProgress`/`FkLog` adapters for `fk_iso.h`; `done` on the main thread with the job's report). `JobSpec::engine` marks a job that uses
  HSD or `MvDisc`: while it runs `engine_busy()` is true and the main thread leaves them alone;
* native file dialogs (`open_file_dialog`, `save_file_dialog`, `folder_dialog`; answers on the main thread; the dialog `id` is the
  test-hook name);
* the Patch tab's pending list (`pending()`, `add_pending(...)`, `pending_changed()`);
* the viewport (`wants_viewport()`, `draw_viewport_ui`, `render` for GX/HSD drawing; with `full_body()` the tab lays out the whole body
  and places the view with `place_viewport`), the toolbar row (`toolbar`: `ui::toolbar_cluster`, `ui::toolbar_right`, `ui::primary_slot`;
  buttons, icon buttons, split buttons and checkboxes move into the More menu on their own when the row is short, another widget in the
  left part counts its width with `ui::toolbar_natural` and asks `ui::toolbar_room`), the status bar (`status`: selection, location, size) and the Edit, View and Tools menus (`edit_menu`, `view_menu`, `tools_menu`);
* the shared 3D editor (`scene3d/s3d_editor.h`): a tab that edits a place derives from `s3d::Host` and owns an `s3d::Editor`; each frame
  it fills the editor's objects (an asset by reference or a file of the mod, an optional single mesh, a free transform, whether it is drawn
  and takes fog at the time of day), markers, decor models, the place's lights and fog and the scenery bytes, places `view_bar` and `view`
  in its body and passes `draw_viewport_ui`, `render`, `frame`, `idle` and the `3d.` test actions on; the editor calls `Host::edited`,
  `marker_moved`, `place_asset`, `duplicate`, `remove`, `add_objects`, `snapshot` and `restore`, so every edit lands in the tab's own data
  (and, for a tab with tools of its own, `tool_active`, `tool_input`, `overlay` and `drop_snapshot`: `stage/stage3d.inc` is the example). Objects
  carry their own rules next to the tab's (`whole`, `scalable`, `locked`, a `pivot` and a `foot` in model space), and `groups` gives the
  outliner its headings;
* props on any place (`scene3d/s3d_props.h`): keep an `s3d::PropsEdit` (its `PropsDoc` holds every place's props, groups and own files,
  writes `data/props.toml` and reads it back); set its `changing` (push the editor's undo) and `changed` (your version, then rebuild the
  objects); in the sync that fills the editor, call `check` with the place's `PropsBase` (which placements hold a piece, their bytes, the
  arena it behaves like) and then `fill` (the props become objects after your own, tagged `kPropTag + n`); route `edited` through
  `take_edits`, and `place_asset`, `duplicate`, `remove`, `refuse_asset` and `asset_bytes` to it when props are what the browser places;
  append `doc.snapshot()` to your undo text; draw `frame` (the Props frame), `selected` (inside your Selected frame) and `meters` (under
  the view), and pass `props.<verb>` test actions to `test_action`. On a map stage set `world_scale = 2` (the game draws scenery at
  scale 2; positions stay world units). The document is one for every tab (`shared_props_doc()`, which `PropsEdit::doc` refers to):
  keep your undo to your places (`doc.snapshot(1)` / `restore(s, 1)` for the arenas, `2` for the stages) and mix `doc.fingerprint()` into
  the version of every pending entry that writes `data/props.toml`. `frame_extra` adds your own lines at the end of the Props frame;
  `blocks`, `footprint` and `blocks_ui` / `blocks_note` serve "blocks units" (a footprint as wall cells, `stage/stage3d.inc`
  `sync_feet`); `brush`, `brush_panel`, `ground` and `stroke_begin` / `stroke_dab` / `stroke_end` are the scatter brush, driven from
  your `Host::tool_input`;
* the design system (`tk_ui.h`: tokens, fonts, icons, frames, wells, tables, property sheets, buttons, checkboxes, segmented controls,
  split buttons, banners, empty states, edited markers, the divider, sliders and drag fields, and `text_fit` for every list or table
  cell whose text can be longer than the cell);
* patch freshness: `patch_state(this, path, record)` gives the primary slot's state (Add to patch / In the patch / Update patch); a tab that
  adds entries reports `patch_version` (changes with its content), and `patch_rebuild` / `patch_stale_note` for the Patch tab's Update;
* test hooks (`test_action(verb, arg)`, `test_fail`, `idle()`).

Every Tab and Context call is on the main thread; nothing may block it.

## Files

| File | What it is |
|---|---|
| `tk_main.cpp` | options, the command-line modes, Aurora and HSD start-up, `--override`, `--import` |
| `tk_app.cpp/.h` | the application: window, menus, toolbar, tabs, status bar, log, start screen, disc loading, settings, jobs, dialogs, pending list, test runner |
| `tk_tab.h` | the tab framework (Tab, Context, Job, JobSpec, PendingInfo, TK_REGISTER_TAB) |
| `tk_ui.h/.cpp` | the design system: theme tokens, fonts, icons and components (frames, wells, tables, property sheets, toolbar, buttons, status texts) |
| `third_party/fonts/` | Cascadia Mono (SIL OFL 1.1, copied to `fonts/` next to the program) and the embedded Noto Sans fallback (SIL OFL 1.1; `tools/make_fonts.py` makes it) |
| `tk_tab_viewer.cpp`, `tk_viewer.h` | Model Viewer tab |
| `tk_tab_import.cpp` | Import tab |
| `tk_tab_patch.cpp` | Patch tab |
| `script/scripts_tab.cpp`, `script/code_edit.h`, `script/code_edit.cpp`, `script/tk_tab.cmake` | Scripts tab and its code editor (links `fks_core`) |
| `script/placement_view.cpp/.h` | the Scripts tab's Map view: placements and bases of a script on the map view |
| `script/new_mission.cpp/.h` | new missions: the blank skeleton, the table entry, the lines, the Mission view, reading a mod folder back |
| `script/route_view.cpp/.h`, `script/routes.cpp/.h` | the Map view's Enemy routes mode (the route editor on the map view), and its model, the `routes.toml` text written and read back, and the checks (no ImGui) |
| `map/map_view.cpp/.h`, `map/fkm.h`, `map/fkm_stage.c`, `map/tk_tab.cmake` | the map view, a component any tab can use (a top-down stage with zoom, pan, markers, pick and drag; its API is in `map_view.h`), and the plain C stage reader under it (terrain grid, heights, base slots; `fkm_core`) |
| `data/data_tab.cpp`, `data/tk_tab.cmake` | Text & Data tab (links `fkd_core`) |
| `event/events_tab.cpp`, `event/tk_tab.cmake` | Cut-scenes tab (links `fke_core`; uses the Scripts tab's code editor) |
| `event/fke*.c/.h` | the cut-scene engine: command table (`fke_ops.c`), the block in `main.dol`, disassembler, assembler, checker and summaries (`fke_core.c`) (`fke_core`, on top of `fks_core` and `fkd_core`); `event/fk_event.c` is the command-line tool; `EVENTS.md` |
| `event/fke_patch.c/.h` | the "More cut-scene numbers" code patch: its 15 instructions, the area at the end of the text region, reading and writing them (`fke_patch`, no dependencies; the data engine uses it to keep its text below the area) |
| `data/fkd*.c/.h` | the data engine: table descriptors (`fkd_tables.c`), values, text bank, layouts and output (`fkd_core.c`), the edits file (`fkd_toml.c`) (`fkd_core`); `data/fk_data.c` is the command-line tool; `DATA.md` |
| `script/fks_*.c/.h` | the script engine: opcode table, disassembler, assembler, validator, disc and text-bank reader, byte map, hex listing and byte changes (`fks_bytes.c`) (`fks_core`); `script/fk_script.c` is the command-line tool; `SCRIPTS.md` |
| `monsters/monsters_tab.cpp`, `monsters/newmon.cpp/.h` | New monsters tab and its engine (the set, checks, the mod-folder files, reading a folder back) |
| `monsters/skins_tab.cpp`, `monsters/fxskin.cpp/.h`, `monsters/tk_tab.cmake` | Effect skins tab and its engine |
| `tools/new_monster_test.py` | test of both tabs, the picture from a PNG and `fk_script --new-monster` |
| `stage/stage_tab.cpp`, `stage/stage3d.inc`, `stage/tk_tab.cmake` | Stages tab (painter on the map view, bases, pieces, checks; links `fkst_core`); `stage3d.inc` is its 3D view (the host of the shared editor: the terrain painted on the surface, bases and scenery moved, the map camera) |
| `stage/fkst_coast.c/.h`, `stage/stage_coast.inc` | the automatic sand beach and the bridges where roads cross rivers: the derived terrain, the crossings, the bridges' place and props, their checks and project lines (`fkst_coast`, in `fkst_core`); the tab's side (the Stage page's settings, the beach brush, the bridges on the map, in 3D, in the outliner and under Selected, test hooks) |
| `tools/stage3d_test.py` | test of the Stages tab in 3D (strokes on the surface, bases and placements with the handles, the map camera, the mod folder and the project read back) |
| `tools/routes_test.py` | test of the route editor (edits, the live checks, keys, the mod folder written and read back, a hand-written file's refusals) |
| `stage/fkst*.c/.h` | the stage engine: terrain, painting, checks, generated scenery and minimap, the stage entry, the mod folder's files, the `.fkstage` project file (`fkst_core`, plain C, no disc); `stage/fk_stage.c` is the command-line tool; `STAGES.md` |
| `scene/scene_tab.cpp`, `scene/tk_tab.cmake` | Scene tab (models, posing, backgrounds, captures, scene files, presets) |
| `scene3d/s3d_editor.cpp/.h`, `scene3d/s3d_browser.cpp`, `scene3d/s3d_test.cpp`, `scene3d/s3d_math.h`, `scene3d/tk_tab.cmake` | the shared 3D editor: the picture, camera, picking, handles, snapping, undo, outliner, fields, scenery meter; the asset browser and its cached thumbnails; its `3d.` test hooks |
| `scene3d/s3d_arcinfo.cpp/.h` | a model archive read as a prop's asset (header, model sets, joints, meshes numbered as a prop's `part`, which meshes can stand alone) |
| `scene3d/s3d_props.cpp/.h`, `scene3d/s3d_props_ui.cpp` | props: the document and `data/props.toml`, the game's checks and the meters; props in the 3D editor, the Props frame, the selected prop, the `props.` test hooks |
| `tk_limits.h` | what the game allows a mod folder's place: the 32 MB scene buffer and the props limits (one place for the arena and stage engines and the editor) |
| `mv_gltfprop.c/.h` | props from glTF: a `.gltf`/`.glb` into a static model archive of the mod (joints, lit materials, textures, the limits, the report) |
| `mv_gltf.c/.h` | glTF reading shared by the importer and the prop converter (the file, its buffers, node matrices, accessors, images) and the triangle strips |
| `tools/gltf_prop_test.py`, `tools/gltf_test_models.py` | test of props from glTF (the converter on the command line and its archives read back, Add glTF in both tabs, Re-import, the mod folder, the stage project) and its test models, written without Blender |
| `tools/props_test.py` | test of props (numbering, refusals, placing, handles, groups, checks, limits, undo, the game's arena 6, the mod folder and its read-back) |
| `tools/dlmeter_test.py` | test of the display-list budget (the count per asset and per mesh, the props left out past 8 MB, the warning and Go to, both tabs) |
| `scene3d/s3d_gfx.c/.h` | its C side: a model's triangles in model space and its single meshes (DObjs) numbered with their boxes, a ray against them, drawing one mesh alone (`s3d_gfx`, on `mv_core`) |
| `arena/arenas_tab.cpp`, `arena/arena3d.inc` | New arenas tab; `arena3d.inc` is its 3D view (the host of the shared editor, the overlays and their frames) |
| `tools/arena3d_test.py` | test of the 3D editor and the New arenas tab in 3D (edits, overlays, browser, thumbnails, the mod folder and its read-back) |
| `scene/sc_doc.cpp/.h` | scene files (`.fkscene`) and pose presets (`.fkpose`) |
| `scene/sc_ik.cpp/.h`, `scene/scene_ik_anim.inc` | IK solvers (two bones, joint by joint); the tab's IK and animated-capture parts |
| `scene/sc_animenc.cpp/.h` | animated capture writers: APNG, GIF (median cut, LZW) and PNG frames |
| `scene/sc_readback.cpp/.h` | GPU read-back of the 3D picture for captures (Aurora's encoder-task extension point and one of its internal headers) |
| `scene/sc_image.c/.h`, `third_party/stb/` | background images through stb_image v2.29 (public domain or MIT, `third_party/stb/LICENSE`) |
| `mv_stage.c/.h`, `mv_pose.c` | drawing several models in one picture (camera tiles, backgrounds, the viewer's or a game place's lights and fog), the game's arena and stage tables, joint edits on a pose |
| `mv_census.c/.h` | the animation census (`--anim-census`) |
| `tk_modelpane.cpp/.h` | a model in the view (camera, light, animation, view options), shared by the viewer and the import preview |
| `tk_options.h` | the command-line options |
| `isotool/fk_iso.c/.h` | the disc patcher library; `isotool/fk_isotool.c` its command-line front end |
| `mv_*.c/.h` | the viewer and importer core (disc, catalogue, model, HSD drawing, export, archive graph and writer, glTF import, texture codecs) |
| `tools/gltf_edit_test.py` | test edits of an exported glTF without Blender |
| `tools/arena_check_test.py` | test of the checks that keep a battle from hanging or crashing as it starts (terrain ids, camera masks, duel and script arenas) |
| `tools/make_fonts.py` | makes the embedded Noto Sans subset (`third_party/fonts/noto_sans_*.inc`) |

## glTF export

`<dir>/monster_042.gltf` + `.bin` + `monster_042_tex<N>.png` (scenery: `battle06_03`, `local12_00`, event scenes `scene_04`). Built from
the converted descriptors, with HSD's own matrices where the descriptor is not enough:

* **Skeleton**: one node per joint (`joint_N`) whose world matrix is the game's matrix of that joint as drawn (this includes the IK
  joints, effectors, classical scaling and the parent-scale compensation that the plain translation/Euler/scale of the file do not
  reproduce): each node's local matrix is the game's `inverse(parent) * joint`, decomposed into translation, rotation and scale. Instance
  joints get a copy of the tree they show. Node `extras` carry the HSD flags and a `hidden` mark (hidden joints' meshes are not exported).
* **Joints written as two nodes** (`extras.split`): a joint without the classical-scale flag compensates its parent's scale, so under a
  parent scaled unevenly its local matrix is a stretch along turned axes, which one translation-rotation-scale node cannot hold. Such a
  joint gets an extra parent node `joint_N_stretch` (translation, rotation, non-uniform scale; `extras.stretch_of`) and `joint_N` becomes
  its child holding a rotation, so that the product is the game's local matrix at every sample (the split follows the axes smoothly from
  frame to frame). A parent scaled to 0 along an axis (models hide parts that way) has no inverse: the pseudo-inverse is used and the
  missing axis completed, so the rotation stays a rotation and the scale is 0. 513 joints in 32 of the 187 monsters (and 133 in 3 other archives) are written that way.
* **Meshes**: every PObj is one primitive (display list decoded: quads, triangles, strips and fans to triangle lists; vertices
  de-duplicated by their raw record) with `POSITION` (min/max), `NORMAL`, `TEXCOORD_0`, `COLOR_0` where the material takes the vertex
  colour. Rigid PObjs hang off their joint's node: the game draws them with that joint's matrix and nothing else (Dark Magician's and Dark
  Magician Girl's staffs, Robotic Knight's pieces). Envelope PObjs are skinned: `JOINTS_0`/`WEIGHTS_0` (the four heaviest, renormalised;
  `dropped_weights` counts envelopes with more), one skin whose joints are all the nodes, and the inverse bind matrices of the file. The
  file's matrices are relative to the skeleton root's own space, so a joint without one gets a bind pose in that space: the identity for
  a skeleton root, its ancestors above it by their rest-pose local matrices, any other joint (a rigid piece's joint, for instance) its
  rest-pose place relative to its parent's bind pose. The bind pose (the armature's rest in Blender's Edit Mode) then holds the whole
  model together, staffs in the hands, near the origin at the skeleton's own scale. A mesh joint whose rest place comes from a
  position constraint that the first animation set switches off (the game moves such a joint onto another joint while the constraint
  is on) gets the place its own description gives it instead: Dark Magician's staff (joint 88) is on in the file, on a hidden joint
  about 6 units from the hand, and sits in the hand in the bind pose (3 monsters: 24, 131, 175; only their inverse bind matrices change).
  Vertices that the game skins with the joint's own matrix (first weight 1 on the skeleton root) are moved into the space the inverse bind
  matrix expects.
* **Bind matrices with a scale** (the game's envelope matrices of scaled joints; 1,312 joints in 56 monsters): glTF allows them, but tools that build the
  armature's rest from the bind pose drop each joint's scale relative to its parent (Blender), which misplaces every joint below it and the
  mesh with them (up to about 1% of the model's size before this was handled). Such a joint's vertices are bound to a bind helper instead,
  `joint_N_bind` (a child of `joint_N`, `extras.bind_of`): constant local matrix `V S^-1 V^T` (from the bind matrix `B = U S V^T`), inverse
  bind matrix `inverse(B V S^-1 V^T)` = the rotation `U V^T` with B's translation, so the skinning is the same and the bind pose has no
  scale (a stretch along turned axes takes two nodes, `joint_N_bind_stretch` and `joint_N_bind`). Every other node whose bind matrix holds
  a scale gets the straightened (rotation-only) inverse bind matrix and `extras.ibm_straightened`; the Import tab then keeps the donor's
  own bind for it.
* **DObjs on a joint other than the skeleton root** (57 archives, 55 of them monsters): the game multiplies their skin matrices by
  `inverse(skeleton joint) * that joint`. The positions are exported with that matrix at the rest pose. Where an animation moves the joint
  relative to its skeleton joint (only Hercules Beetle, 104: the DObjs on joints 45 and 53, by a stretch of up to 18%), those vertices are
  skinned to **helper joints**: a pair per (joint, DObj joint), `joint_N_dobj_M_stretch` (a child of `joint_N`; rotation and non-uniform
  scale) and `joint_N_dobj_M` (its child; a rotation; the skin joint), both the identity at rest and in the bind pose, animated so that
  their product is the change of that matrix (a stretch along turned axes, which one node cannot hold). Cost for 104: 4 nodes and 37
  channels. The node `extras` say `helper_of` and `dobj_joint`; the Import tab treats a helper as its joint `N`.
* **Shared-vertex PObjs** (a rigid PObj whose second matrix is another joint's) are counted in the log and exported rigid; the game's
  archives have none.
* **Materials**: base colour factor from the material's diffuse colour and alpha, the first UV texture layer as `baseColorTexture` with
  its wrap modes, `BLEND` for the translucent render flag, `MASK` for alpha cut-out joints, `doubleSided` unless the PObj culls back
  faces. The other TEV layers (toon, shadow, reflection, extra textures), texture transforms and the render flags are in the material's
  `extras`, not applied.
* **Animations** (default on, `--no-anim` off): every animation set as one clip, baked at `--fps` samples per second from the game's
  matrices after `HSD_JObjAnimAll` (translation, rotation, scale per node, as above). A node gets a channel whenever a clip differs from
  the node's own value (the rest pose) at any sample, also when the clip holds it at one value all through (the animation sets pose many
  joints away from the file's rest pose without moving them; 186 of the 187 monsters have such joints, the export log counts them as
  "held channels"), and a channel one clip needs is written in every clip: by the glTF rules a node without a channel shows its rest
  pose, but tools that switch between clips (Blender's actions) keep what the previous clip left there. The log's "anim error" is the
  largest difference, over the rest pose and every clip, sample and node, between the node's world matrix as a glTF reader composes it
  and the game's own matrix (model units): at most 0.0055 over the monsters (in Ra, about 1,300 units across) and 0.018 in event scene 03 (27,000 units
  across), except one meshless end joint of Larvae Moth (105) under a joint scaled to 0 (0.35). Where the game's matrix is not finite (a joint under a parent scaled to 0
  gets 0 * 1/0 from the parent-scale compensation; seen on meshless end joints only) the node keeps its previous value and the log
  counts the samples. Shape
  animations (morph targets), material and texture animations and the archive's camera and light animations are not exported.
* **Textures**: PNG, 8-bit RGBA, real compression; I4/I8 decode as grey with alpha = intensity (as the GPU), palettes and CMPR are
  handled. A texture is written once per archive image.

## Verification

### The shader caches in the user folder; long curves drawn whole (2026-11-02)

* With `--user-dir <dir>` the toolkit's shader caches (`dawn_cache.db`, `pipeline_cache.db`) are written into `<dir>`: during the
  `paint`, `props`, `layout`, `vground` and `testgame` runs (each with `--user-dir`) the two files in `%APPDATA%\fk_toolkit\` kept
  their modification times, and the caches appeared in the run folder. With `PORT_CACHE_DIR=<dir>` as well, the caches went into
  `<dir>` and only the settings into the user folder.
* `tools/paint_test.py` adds a winding coast of 120 points (about 2,500 cells of line): drawn whole on the map and in 3D
  (`expectcurvedrawn`: 2,764 points at a step of 0.92 cells, the closing line under a cell). With the fine step alone the same check
  fails: 4,096 points cut off and a closing line of 74 cells across the map. Suites: `paint` 29, `props` 25, `layout` 11, `vground` 30,
  `testgame` 9 against `tk_argrec` and 4 with the real game program, all pass.

### Props from glTF (2026-11-01)

* `tools/gltf_prop_test.py` (40 checks, all pass): the test models of `tools/gltf_test_models.py` (a textured 1 m cube in a GLB, a
  cut-out plane with an external PNG and a translucent pane, a two-node hierarchy with vertex colours, no normals, an animation and a
  camera, a JPEG-textured cube, a 740 x 740 grid of 547,600 vertices, lines only, a JSON that ends early) converted on the command line
  with their reports, refusals and options; every archive read back (one public `scene_data`, no external symbols, relocations inside
  the data, the joints, meshes and passes the report counts); Add glTF in the New arenas tab (four files, two refused, a second scale
  as `props/hierarchy_2.dat`), the display-list meter (1,728 bytes for nine props; the grid left out past 8 MB, Go to's first prop), the
  Mod group's entries, Re-import with another scale, the mod folder (each `props/*.dat` byte for byte what the command line writes;
  only the options as comments; no file of it, nor of the Stages tab's mod folder, holds the glTF's folder, the user folder or the
  temporary folder), the folder opened again after the glTF was edited (the user folder's record gives the source; Re-import takes the
  edit), the same folder with a fresh user folder (Re-import asks for the glTF), the Stages tab with a saved and reopened project (the
  files made again from their glTF files). After the merge of Test in game: `props`, `layout`, `dlmeter` and `testgame` (9, against
  `tk_argrec`) pass.
* The importer after its glTF reader moved to `mv_gltf.c`: an edited Robotic Knight export (`tools/gltf_edit_test.py`) imports to the
  same archive, byte for byte, as with the toolkit before the change; every other suite passes unchanged (vground 30, stage3d 15,
  stageprops 22, props 25, arena3d 20, new_arena 7, mod_folder 25, routes 15, script_mode 9, layout 11, dlmeter 8, paint 28).
* In the game (a mod folder the toolkit wrote: arena 20 with the cube, the plane and the hierarchy as props, beside a copy of a stage 27
  mission whose open cells fight in arena 20, with the same files as stage props): the props draw on stage 27 and in the arena 20
  battle by day and by night, lit by the place's environment; both battles play to their end; the Mods tab lists the mod with no
  refusal. The game needed no change.

### Test in game (2026-11-01)

`tools/testgame_test.py <build folder> <iso>`: 9 checks against the stand-in program (`tk_argrec`): the refusals (a stage without a Try it
with mission, an arena with an error in Checks: nothing asked, nothing started), the program asked for once (the dialog's test answer)
and remembered, the arguments for stage 27 through y01 and for arena 20 at night (the disc, the test folder as the mods folder, the start
in the place, the test save folder, the test hook's arguments last, the environment and the program's folder as its working folder passed
on), the test folder (the stage's entry with its mission, the arenas after the arena test, a leftover folder removed), a program that is
missing (refused) and **Test with my own saves** (no save folder given). `--game <program> --shots <folder>`: the same two places with
the real game program, each run ending by itself; its own screenshots show stage 27's map with y01's first window and a battle on arena
20 by night (about 50 and 20 seconds after the press). The suites `vground`, `stage3d`, `stageprops`, `props`, `arena3d`, `new_arena`,
`mod_folder`, `routes`, `script_mode`, `layout`, `dlmeter` and `paint` still pass.

### Painting stages without squares: curves, round brushes, the smooth map (2026-11-01)

* `tools/paint_test.py`: about 200 actions in the tab plus fk_stage, all pass. Through real clicks, drags, double clicks and keys: a
  river drawn point by point (Enter), a road freehand across it (simplified to a few points; its cells over the river's at the
  crossing), a lake clicked and closed on its first point, a curve picked on its line, a point dragged (the cells follow; undo and redo),
  a point added by a double click and removed with Delete, Escape; a wall painted under the road stays a wall, forest painted under the
  river is kept and saved; Fill stops at curves; Ctrl + the wheel sizes the brush on the map and in 3D; the plain brush paints exactly
  the cells whose middles lie in its circle, the rough edge wanders (cells outside, gaps inside); in 3D a river freehand and a road by
  clicks on the ground; the project saved and read back identical, a project without curves saved again unchanged.
* fk_stage writes the same 11 files as the tab for the same project. The river strip's sections lie on the drawn line (centre within
  0.01 cells) and square to it (89 to 90 degrees), its water 3.00 cells for a width of 3; the surf's line 0 lies within 0.05 cells of the
  drawn coast (90th percentile); a river ending on another is one mesh with a fan. `check` reports a curve off the map, a point past the
  margin (an error), a coast crossing itself, rivers crossing without a fork, a river tighter than its width and a road ending a cell
  short of the edge.
* With the automatic beach and bridges: a road curve across a river curve gets one bridge (its crossing cells back to river), the drawn
  river's water runs on under it, and the sand follows a drawn coast (278 cells on the test stage).
### Beaches and bridges in the Stages tab (2026-11-01)

* `tools/vground_test.py` (part 6, 14 checks; all 30 pass): a stage written by `fk_stage` with a sea, a winding river, a road across it
  square, one at about 45 degrees and one ending at its bank. The sand covers 100% of the coastal cells, 91% two cells in and none four
  cells in, 2.5 cells deep on average (the game's stage 3: 100%, 87%, 0%, 2.6), and never touches a road; the river has river cells on
  every row; two bridges of `local:14:8` in placement 8, one square across the road (scale 1.004), one turned along the angled road; the
  road ending at the bank gets none; the river's water runs on under the square bridge; the angled crossing and a river 12 cells wide
  warn; a project of an earlier version writes no sand and no bridges; sand erased on two rows, the angled bridge removed and the other
  turned by hand; a stage started from stage 7 with a road over its river gets one bridge in the first free placement. The tab: the same
  stage, the brush (erase, give back), a bridge removed (its warning goes) and undone, a nudge and a turn, the bridge picked in 3D, the
  settings off and on, saved and opened again with the erased sand and the edits; the tab writes the same files as `fk_stage`.
* In the game (the proof stage 27, by day and at night; retail stage 3's beach and stage 7's bridge beside it): the sand along the coast,
  both bridges standing where the tab shows them, the river running under them, and a team of Yugi's first mission walking over the
  angled bridge along the road (14 units from its middle at the nearest).
* The other suites (`stage3d`, `stageprops`, `props`, `arena3d`, `new_arena`, `mod_folder`, `routes`, `script_mode`, `layout`,
  `dlmeter`) pass unchanged.

### The display-list budget of props (2026-11-01)

* `tools/dlmeter_test.py`: 101 actions plus a Stages run, all pass. Arena 20: one mesh of arena 6's castle (`battle:6:2` part 12: 160
  bytes), then 49 tree rings (`battle:1:3`, 174,816 bytes each) in a second group: 47 fit (8,216,512 bytes), props 48 and 49 are left
  out with one warning naming them, Go to selects prop 48, and one more castle mesh after them still fits (8,216,672 bytes). Arena 6: a
  ring, the mesh and the whole castle, 322,720 bytes. Stages: a new stage with a ring and the castle, 322,560 bytes.
* Against the game, with the test's mod folder (two places): its asset lines give 174,816 bytes for `battle:1:3` and 147,744 for
  `battle:6:2`, the toolkit's counts; it left out exactly props 48 and 49 of arena 20 ("would pass 8 MB of display lists") and built
  that group with 48 props, and arena 6 with all 3. The game prints no per-mesh count; a single mesh's bytes are checked by that boundary
  only.
* The other suites (`vground`, `stage3d`, `stageprops`, `props`, `arena3d`, `new_arena`, `mod_folder`, `routes`, `script_mode`,
  `layout`) pass unchanged.

### The editor layout of New arenas and Stages (2026-11-01)

`tools/layout_test.py` (1600 x 900, then 1280 x 720 and text size 150 %): the three docks open at first (Stages with the tray folded), fold
and open by their test hooks and by `[`, `]` and `\` through ImGui's input queue; the Inspector's pages; a real click on an object in the
view opens Selected; the Checks summary counts a props group on placement 19 and an empty arena, its popup opens, and Go to selects the
group's prop or opens the Arena page; in Stages a base on a wall goes to that base on Selected; 400 scattered props in the Stages
outliner and its filter; the sizes and folded states come back in a second run; at 1280 x 720 the docks fold themselves and a dock the
user opens stays open. The other suites pass unchanged but for the pages their controls moved to (`new_arena_test.py` opens the Arena
page instead of scrolling the old right column).

### Smooth rivers, coasts and forests in the Stages tab (2026-11-01)

* `tools/vground_test.py` measures the shapes on a stage written by `fk_stage` (a river at 45 degrees forking south and east, a coast
  drawn as a stair of single cells): the river's sections lie within 15 degrees of square to it and turn with it (none along the grid),
  a 3-cell river's strip is 39 units wide, the fork is one mesh with a 15-triangle fan, the surf's u takes 1, 2/3, 1/3 and 0 (three
  quads across), 95% of the shoreline's turns are under 12 degrees with none of its points on grid points, the ground has 106 sunk rim
  points off the grid and the sea 474 points in its cut cells; the tab: a road against a forest's corner gives the forest cell the
  road's single-corner transition, the cells inside keep the forest floor. All the earlier checks pass.
* In the game (stage 27 painted again with the earlier lane's actions, carved by the new rule; day and night, the same views as before;
  a retail stage 3 coast and stage 7 river beside them): the river a smooth strip, the coast a smooth shoreline with the surf's bands,
  the road beside the forest without notches; a stage started from stage 5 keeps 97.4% of stage 5's ground polygons on its unchanged
  cells exactly, as before.

### Props on map stages in the Stages tab (2026-11-01)

* `tools/stageprops_test.py`: 114 actions plus the checks of the written mod folder and the read-back project, all pass: the New arenas
  and Stages tabs open on Day; a base building dropped on stage 27 (its foot on the surface) blocks units by default with 20 wall cells
  under it, which follow it when it moves, become 88 when it turns 45 degrees and grows to scale 2, come back with undo and redo, go
  when it is set not to block or removed and come back with undo; a monster blocks nothing; five buildings across the line between two
  bases, which the walk check reports; a scatter stroke of a copse and a rock in a group of its own (12 props, one undo step), the
  eraser (one undo step), a monster stroke that stops at the limit of 16 with the game's reason; the game's stage 3 read only (its
  pieces locked, free placements 2, 4, 8, 18) with two props; the mod folder with `data/props.toml` (`[props.stage.27]`,
  `[props.stage.3]`, the group names, `# prop.1.blocks = false`), and the terrain file with the village as wall cells; the stage project
  read back with its 30 props and the same walk check. `stage3d_test.py` (many objects at once are now props), `props_test.py`,
  `arena3d_test.py`, `new_arena_test.py`, `mod_folder_test.py`, `routes_test.py` and `script_mode_test.py` still pass.
* In the game (`<scratch>/review/files/tkstageprops/`, in-app captures only): the Riverlands stage 27 with a village of six base buildings
  across the road from the camp to the sand fort and a scattered forest of 16 trees and rocks, and the game's stage 3 with four props,
  written to one mod folder (with the Riverlands mission y23 and Try it with y01): the Mods tab lists it with no refusal and no
  conflict; the village and the forest stand where the toolkit's map camera shows them, by day and by night (`tk_stage27_*` against
  `game_stage27_*`); team 1 sent from the camp straight east to a point beyond the village stops at x = -128, the west edge of cell
  (41, 72), the cell the toolkit's walk check names ("Bases 1 and 3: the straight line between them crosses a wall at cell (41, 72)"),
  and stands there (`game_stage27_walk_stopped.png`); y04 on stage 3 shows its props (`game_stage3_*`).

### Props in the New arenas tab (2026-11-01)

* `tools/props_test.py`: 172 actions plus the checks of the written and read-back files, all pass: every mesh of the disc's 485 model
  assets (3,246 meshes) numbered alike by the archive walk and the drawn tree; a monster's skinned mesh, a mesh an asset lacks and an
  arena past 18 refused; a building dropped from the browser and placed at a point (its box's bottom middle on that point), duplicated
  twice 40 units apart; the move handle (the middle on the 10-unit grid), the turn ring (30 degrees in 15-degree steps, the middle kept),
  the scale handle's middle box (x1.8 evenly, the middle kept), a scale of 1.5, 2, 1.5 by the fields; a single mesh of arena 6's castle
  (`battle:6:2` part 12) from the browser, a monster, a cut-scene model and a file of the mod's own; a night-only group, a renamed group
  and props moved into it, the placements 5, 6 and 7 they fill; placement 19 and an occupied placement refused, the occupied one taken
  with Replace; a seventeenth monster left out, sixteen undos; a removal undone and redone; the game's arena 6 (its pieces locked, free
  placements 5-18, three props in two groups); the mod folder with `data/props.toml`, `props/rock.dat` and `data/arena.toml`, read back
  with the same props, groups, names and values; a mod folder with props on arena 6 only (no `data/arena.toml`).
  `arena3d_test.py` (with the game's arena 6 now showing its pieces locked rather than the whole view read only), `new_arena_test.py`,
  `arena_check_test.py` and `mod_folder_test.py` still pass.
* In the game: arena 20 from arena 1 with nine props in two groups (four copies of a base building, part 12 of arena 6's castle, a
  building scaled 0.6, 1.4, 0.6, a Dark Magician, two windmill villages shown only at night) and the game's arena 6 with five (two
  buildings, a Dark Magician, two night-only villages), written to a mod folder and played as the challenge duel (arena 20, and arena 6
  through `scene_arg = 6`) and as the debug menu's night battle in arena 6: the game loads the mod with no refusal (Mods tab), builds
  the groups (its sizes within 0.1% of the toolkit's estimate), and the toolkit's view through the battle camera (the duel's camera
  cell and monsters) and the game's battle agree in where every prop stands; the night-only group shows at night only, in both.

### The Stages tab in 3D (2026-11-01)

* `tools/stage3d_test.py`: 154 actions through the view's own input plus 15 checks of the results, the written files and a read-back,
  all pass: hills raised and smoothed with strokes on the surface, a river with the brush and the line tool (one undo step a stroke,
  undo and redo), the generated ground rebuilt as the strokes paint (it takes about 1 ms to generate and 4 ms to load with its
  triangles, so it is rebuilt at most 30 times a second while painting); the 2D map painting the same stage; base 0 moved with the
  fields and turned past 180 degrees, then dragged with the move handle and turned with the vertical ring; two building pieces placed
  from the browser, one moved and turned with the fields (340, 10, 180; 30 degrees), one with the handles; the ground and the sky not
  selectable; scatter into the free placements and refused past them; a footprint written as wall cells and undone; the map camera's
  eye at base 0 against the game's formula (900, 248.8, -466.3), its warning inside a tall hill and the cells where it ends in the
  ground; pictures through it by day and by night; the stage entry with `place.<n>.pos.<k>` and `rot_deg`, read back by the tab and
  written the same by `fk_stage export`. `arena3d_test.py`, `new_arena_test.py`, `arena_check_test.py`, `new_mission_test.py`,
  `mod_folder_test.py` and `script_mode_test.py` still pass.
* In the game: a stage edited only in 3D (hills, a river, both headquarters dragged and turned with the handles, two disc buildings in
  placements 1 and 2 moved and turned), written to a mod folder and played as Yugi's first mission: the game loads it with no refusal
  (Mods tab), its map opens with the camera on the player's base at turn 180, pitch -60.2 degrees, distance 500, the values the tab
  starts with; the tab's view through its map camera at that base and the game's map agree in the framing, the base's model and
  turn, the two placements, the river and the pointer's light, by day (08:05) and at night (19:45). The fort under the pointer looked
  cream with orange roofs in the game and grey with red roofs in the tab: that is the game's highlight of whatever stands under the
  pointer (a base or a unit pulses with an added colour, for a base 128, 96, 16 at full strength), not the lighting. With the pointer
  moved off the base (the camera stays) and the tab's pointer light put at the same place (`stages.mappointer`), the two pictures
  are the same pixel for pixel on the fort, its roofs and the ground by day (08:09), in the evening (17:39) and at night (19:49).

### Enemy routes in the Scripts tab (2026-11-01)

* `tools/routes_test.py <bin> <iso>`: 19 checks pass. A stage 27 with a wall painted in the Stages tab and a new mission on it: routes
  made with the editor's actions (clicks, an insertion on a line, a drag into a base and out of it, a deleted point, a second route with
  weight, after and start, Undo and Redo), the live checks (a wall point refused and the routes not added, a line through the wall, a
  line passing a base, the base rules: entered, garrisoned, walked through on a loop), a new mission without a key (no routes until
  **Set a key**), the story's ending (none), a route on mission y04; the mod folder's `data/routes.toml` read back (the new mission found
  by its key) and written again byte for byte; the real mouse on the map (clicks add points, a click on a line inserts one, a point
  dropped in a base snaps to it and dragged out again, the Delete key); a hand-written file: six refused entries named with their reasons, a section with a
  multi-line array and comments read, an entry for a mission that is not open written back as read, the `.fkp` and the patched image
  refused with the reason. `script_mode_test.py`, `new_mission_test.py` and `mod_folder_test.py`: 0 failed.
* In the game (the routes debug view on): the toolkit's routes for a copy of a stage-27 test mod (y23: unit 1 with two routes of
  weight 1 out of a walled keep's gate, unit 0 with `start = "mission"` through its own Sand Fort) and for y04's unit 1 (`start =
  "mission"`), all in one mod folder: the Mods list shows the mod with no refusal; seed 11 took unit 1's route 0 and seed 12 its route
  1, and the team walked each through the gate to the player's camp; unit 0 left at once, walked through the Sand Fort and attacked
  the camp; y04's unit 1 left its base on its own and walked its points until the player's teams met it.

### The 3D editor and the New arenas tab in 3D (2026-11-01)

* `tools/arena3d_test.py`: 126 actions plus 21 checks of the results and the written files, then the read-back: all pass. The move handle moved a
  placement 90 units on the grid, the turn ring 45 degrees in 15-degree steps; undo and redo of a move of two placements; a light's
  marker dragged; duplicate, remove and undo; a building lifted 300 units put back on the floor by ground snapping; W in the fly camera; pieces placed by a click, a drop on the ground and from the Mod group (the file copied
  to the new placement); single meshes and monsters refused; arena 6 read only; the castle piece of arena 6 (`battle:6:2`) has 25
  meshes counted both ways; the monsters' positions; the battle camera's eye for grid position 3, 1 of arena 1, (52.7, 38.9, 149.2);
  the thumbnails of all 135 arena pieces rendered, then read from the cache by the second run (none rendered again). `tools/new_arena_test.py` and `tools/arena_check_test.py` still pass.
* In the game: arena 20 from arena 1, edited in the view (placement 3 moved 90 units and turned 45 degrees with the handles, placement 4
  moved and turned, light 2 of the day dragged and recoloured blue, the day's fog blue from 150 to 1,200, the camera masks on grid
  position 3, 1), written to a mod folder with the challenge's first duels in it, played as the challenge duel: the game loads it with
  no refusal (Mods tab), the battle runs in arena 20 at camera position 3, 1 at depth 160. The toolkit's view through that camera
  (with the duel's monsters picked under Monsters) and the game's battle agree in the camera, the scenery, the fog and where the
  monsters stand; the same again at night after the camera position was dragged in the view.

### New monsters, effect skins and pictures from PNGs (2026-10-31)

* `tools/new_monster_test.py`: 11 checks, 0 failed (two new monsters, one with a fixed id, its own stats, texts, model and picture; a
  skin given to a retail monster and to the new monster; a card picture from a PNG; refused values; the `.fkp` refused; the folder read
  back into both tabs and written again byte for byte; a fixed id or a key twice; `fk_script --new-monster`). `new_mission_test.py`,
  `mod_folder_test.py`, `arena_check_test.py` and `script_mode_test.py` (roundtrip 56/56) unchanged: 0 failed.
* Played from the written folder: the new monster (fixed id 0xC0, its own picture and a model of its own) is listed in the challenge's
  monster grid, goes into a formation (its name, stats and picture in the detail window, its model in the preview) and fights the
  challenge battle to its end; a story script edited in the Scripts tab gives it at the start of a new game, it goes into the first
  formation, the game is saved, and a load in a new run restores the formation with it. The game's mod list shows the mod with no
  refusal. The skin: the battle demo's attacker plays module 172 with the skin's texture 45 and the green tint.
* Import to New monster: Red-Eyes B. Dragon exported to glTF, imported onto itself, **New monster** (test action `import.newmonster`):
  a new monster with donor 6 and the import as its own model (494,703 bytes), written to a mod folder.
* Both themes and the 150 % text size looked at in screenshots of both tabs.

### The Stages tab and fk_stage (2026-10-30)

* A stage painted from blank through the test hooks (103 actions, 0 failures): hills with the height tools (real mouse drags on the map
  and vertex edits), a river and a road with a bridge (lines), a forest (mouse drags), a walled compound with a gate, four bases with
  names; the checks (a base on a wall is an error; closing the gate cuts base 0 off; undo takes both back), save, both themes, the 3D
  preview with the donor's lights, Add to patch, the `.fkp` refused with the reason (no file written), the mod folder written.
* The mod folder played: Yugi's first mission on the stage. The map, minimap and generated scenery draw; a team walked over the hills
  stays on the terrain's own heights (174 samples within 0.1 of the terrain file's height, 0 to 174.6 units); ordered across the
  compound's west wall it stops at the wall cell's edge; through the gate it goes in; a battle on a river cell was fought in arena 2;
  the base names and descriptions show in the base list and the status window.
* `fk_stage new --sample` / `mod` against the sample generator it was written from: the same files (the minimap byte for byte, the
  archives of the same sizes and layout; heights differ in the last float bits). `mod_folder_test.py` 0 failed,
  `new_mission_test.py` 0 failed, `fk_script roundtrip` 56/56, `fk_data roundtrip` and `fk_event roundtrip` byte-identical.

### New missions, the Map view and the map view component (2026-10-30)

Driven by the test hooks (no clicks; in-app captures only), window on the second monitor, a scratch user folder:

* `tools/new_mission_test.py <bin> <iso>`: 16 checks pass: a new mission of Yugi's story written, checked (0 errors, 0 warnings),
  refused by the `.fkp` and patched-image outputs, written as a mod folder (`missions/y23.lsc`, `data/mission.toml` with the entry,
  key, own icon and army, `data/text.toml`), read back and written again to the same files; six broken copies of the skeleton give
  their warning each; the 56 scripts of the disc still give one warning (S07) and round-trip 56/56.
* `tools/script_mode_test.py` and `tools/mod_folder_test.py`: 0 failed.
* `tools/arena_check_test.py <bin> <iso>` (2026-10-31): 12 checks pass: a stage with cells of ids 19 and 40 has two errors and writes
  no mod folder, ids 16, 17 and the wall none; edits files that leave arenas 5, 6 and 7 with camera masks that hang the battle are
  refused with the arena named, masks set through such a state that end usable are accepted, the disc's own camera table (arena 19's
  zero masks) reads back; a duel in arena 19 is refused; a battle_point in arena 19 or 25 is an error, terrain and arena 14 pass.
* The game, with the written mod folder as its mods folder and `--start-mission y23`: the story's map shows the mission's title and
  its hub line with the hero's portrait, Team Make Up opens, START starts the map on stage 0, the briefing shows the mission's own
  win and loss conditions, and the map plays. The map view's orientation (x to the right, z down) matches the game's minimap.

### The redesign, follow-up: small windows and large text (2026-10-21)

Driven by the test hooks (no clicks; in-app captures only), window on the second monitor, a scratch user folder:

* Captures of every tab at 1280x720 and 1600x900, dark and light, text size 100 % and 125 % (dark also 150 %): the toolbars keep their
  primary whole (captions and shortcuts go first, then the More menu, opened in a capture), Cut-scenes keeps Revert script and Revert
  all in view at 1280x720, Text & Data shows about 10 rows of the record at 1280x720 and 8 at 125 %, the Used by list opens inside the
  window; the Scripts, Cut-scenes and Files lists drop columns before the main one gets too short.
* Hover, pressed and keyboard focus states of buttons, the primary, Delete line, list rows, tabs and checkboxes in both themes
  (`mouse:`, `mousedown:`, `navkey:`).
* Every earlier flow on the new build and on the build before it, with the same inputs: the same results. `fk_script roundtrip` 56/56,
  `fk_event roundtrip` byte-identical, `fk_data roundtrip` byte-identical.

Not verified: real clicks, drags and hover by a person, high-DPI.

### The redesign, phase 2: Model Viewer, Scene, Import, Text & Data (2026-10-19)

Driven by the test hooks (no clicks; in-app captures only), window on the second monitor, a scratch user folder:

* Captures of the four tabs in the dark and the light theme at 1600x900 and 1280x720 (the viewer with a model and a texture file, the
  Scene empty, with a posed model and an IK chain, in arena 6 at night, Import before and after an import, Text & Data's monsters with
  edits, the messages, the arena lights, the missions and the changes window), compared with the Data board and the Patch tab.
* Every earlier flow of these tabs on the new build and on the build before it, with the same inputs: the Scene's 15 flows and their
  capture checks (seams, transparency, the animated captures, the fill light, the place's light), Text & Data's four flows, the GUI flows
  with an import, and three new ones (the viewer's exports and a texture file, an import with preview, save, patch and viewer override,
  Text & Data edits, messages, find, undo and the patch state): the same results. Flows that fail on both need actions or files no
  longer there (`patch.verifylast`, a written image).
* The view takes the real mouse in the tabs that lay out their whole body: drags orbit and pan, the wheel zooms, a click on a joint's dot
  selects it (`viewdrag`, `viewwheel`, `viewclickjoint`), while the window has no keyboard focus.
* The command-line screenshots (`--screenshot`, with and without `--shot-ui`); `fk_script roundtrip` 56/56, `fk_event roundtrip`
  byte-identical, `fk_data roundtrip` byte-identical.

Not verified: real clicks, drags and hover by a person, the native dialogs, high-DPI.

### The redesign, phase 1: design system, shell, start screen, Patch tab (2026-10-19)

Driven by the test hooks (no clicks; in-app captures only), window on the second monitor, a scratch user folder:

* Captures of every tab in the dark and the light theme at 1600x900, and of the start screen and the Patch tab at 1280x720 and 1920x1080,
  compared with the design boards.
* Patch freshness: a script added from the Scripts tab, the game code from Text & Data, then a newer script edit: the entry is out of
  date (the tab's badge, the row, the banner, the status bar), Update all builds it again, the older build stays listed as superseded; the
  tab that built each entry (`patch.expectorigin`).
* Write .fkp patch…: the tab's check rebuilds both entries from the written file with matching SHA-1; the start screen's Apply someone's
  .fkp patch… then opens that file on the disc again (two entries in the list, built by no tab).
* Text size 125 % and back (the fonts are rebuilt while the program runs), keyboard focus on the start screen.
* Every earlier test flow of the toolkit (Scene, Text & Data, the code editor, Cut-scenes, the Bytes view, More cut-scene numbers, the GUI
  flows; 42 flows at 1280x720) on the new build and on the build before it: the same results, except the code editor's mouse flow at
  1280x720, where a shift-click on the last, partly hidden line now scrolls the editor while the button is down and selects one line more
  (the editor is shorter by the toolbar row; the flow passes at 1600x900). Flows that failed before as well need input files that are no
  longer kept (an `.fkp`, glTF models, a cut-scene text). `fk_script roundtrip` 56/56, `fk_event roundtrip` byte-identical, `fk_data
  roundtrip` byte-identical.

Not verified: real clicks and hover, the native dialogs, a system without Segoe UI (the embedded face), high-DPI.

### The Scene tab: draw order, hidden parts, held items, fill light, framing (2026-10-18)

* **Draw order.** The arenas' torch and window glows (arena 6 at night) drew as flat grey discs and squares that came out see-through in a
  transparent capture, and with Rare objects on, arena 4's dust hid the sky or, depending on the frame of its animation, everything but a
  few rocks (the "missing scenery" by day; it came and went because the dust pieces play an animation). Cause: those pieces write depth
  where they are clear, and the tab drew them before the walls and the ground behind them, which then failed the depth test and left the
  background showing. The battle puts the scenery into one bucket of its ordering table, which is drawn in the reverse order the pieces
  were put in (the last placement first), each piece whole, and the monsters after it, sorted far to near; the tab now does the same.
  The game's own battle demo (screenshots of arena 6 at night, arenas 7 and 2 by day, arena 8) shows the same
  pictures as the tab after the change: warm torch glows on the wall, glowing windows, coloured light pools and reflections on arena 7's
  floor, the light shaft of arena 8. The arenas shown by day (4, 5, 7 to 10) draw their full scenery at all three times of day, before and after;
  arena 19 is empty in the game's data.
* **Hidden parts.** One placement of all 20 arenas and 27 stages hides parts by time of day: arena 2's piece 1 hides its first, second and
  fourth parts by day and at night and its third in the evening (the sunset strip on the sea). The tab hides them as the battle does
  (counted as the game counts them); the day and night sea now ends in blue as in the battle demo.
* **Held items.** `--scene-joints 24 --set 1 --frame 30`: staff joint 88 is 19.0 units from the hand joint 87; with Keep held items in
  hand 1.196 (the staff's own place, as in sets 0, 2 to 4); frames 60, 106 and 110 the same; after the catch both states agree. Dark
  Magician has one held item; his root and hidden joints 127 to 129 are constrained in every set and are left alone. Flow s20.
* **Fill light.** Flow s21 and `check_new.py`: off by default; a light from the camera's side changes the model by 17 levels on average,
  a rim from behind by 1.3 (its edges); the background and, in arena 6, every pixel that is not the model stay identical; the reopened scene
  draws the same light (largest difference 1, from the six digits the file keeps).
* **Only the models.** Flow s22: the transparent capture composited over magenta and green equals the opaque captures on those colours
  (99.9% within 1 level), the models' opaque pixels equal the full arena picture (99% within 0 levels), tiled and single-tile captures agree.
* **Framing.** Flow s23: every model inside the picture for 800x450 and 300x600 (the tighter side touches within a few per cent); the
  scene-file mode and `--scene-frame-all` give the same picture as the panel's framing.
* All earlier Scene flows (s1, s2_verify, s4_pose, s6_env, s7_viewer_8k, s8_bigwin, s9_drag, s10_ik, s12_stress, s14_anim, s15_gameik)
  pass, with the seam, transparency and animation checks.

### Dark Magician's staff and staff arm (2026-10-17)

In animation set 1 (the attack) Dark Magician lets go of his staff at frame 1, it flies forward and up, hangs in the air (frames
51-80) and comes back to the hand at frame 107. That is the model's own animation: the staff joint 88 has a position constraint to a
hidden joint (144) that the set switches on from frame 0 to 106, and that joint starts on the grip and meets it again at frame 107
within 0.001 units, which only holds when the arm's IK solve is the one the animation was made with. Checked:

* **Joint matrices against the game's own drawing**: the game's model code, playing every set frame by frame as a battle does, and
  the toolkit's `--dump-joints` give the same matrices bit for bit for all 187 monsters (every set, every frame, and the rest pose).
* **IK sweep** of the 71 monsters with the game's IK (1,700 IK joints): the 400 targets a solve reads land on their goals within 0.002
  units at every frame, apart from goals out of the chain's reach; one-frame turns of up to 174 degrees come from goals that jump
  (or joints that no solve turns). Rigid pieces that leave their joint: Dark Magician's staff (24, 175) and monster 131's piece 37,
  thrown along a constraint in set 1; the others (126, 152, 174, 183) move by their own keys or constraints in every set.
* **Bind pose**: the staff now sits in the hand in the glTF bind pose (Blender 5.1.1: 1.260 units from the hand bone, was 6.463);
  every joint of the Dark Magician export still matches the game's matrices in Blender through all 771 frames (largest 1.5e-6);
  the export of the other 184 monsters is byte-identical; re-importing the new export onto Dark Magician draws the same as before
  (10 pixels differ by 1 level).
* The Model Viewer's rest pose (no animation) keeps the staff on the hidden joint, as the game's own code places it.

### The Scene tab, stage 2: IK and animated captures (2026-10-17)

* **IK.** Blue-Eyes' wing chain (end joint 22, root 14, two bones): a reachable target is reached (0.0000 from it), the middle joint
  stays on the bend point's side and moves to the other side when the bend point is mirrored, solving again changes no turn, a target
  out of reach (400 units away) gives the straight limb and the same pose on every solve, joint by joint reaches its target (0.011 after
  16 sweeps), a pinned chain keeps its end on the target (0.0000) when the model moves and when the frame changes, a mouse drag of the
  target square ends within 0.1, and the chain and turns come back from a scene file. Every joint as the end of a chain with both
  solvers (a target 0.37 of the chain's reach away): Blue-Eyes 260 chains, Larvae Moth (a joint scaled to 0) 138, Rocket Warrior (joints
  0.008 apart) 62, Dark Magician 58: no pose that is not finite; 98-100% end within 2% of their reach (the rest: chains through a joint
  scaled to nothing or rebuilt by the game, logged). Chains through the game's own IK joints (128 in Rocket Warrior, 230 in Dark
  Magician) are not turned there; moving Dark Magician's goal joint 131 turns its staff arm (130 turns the other arm), moving the
  targets themselves does nothing, as the game's solve says.
* **Animated captures.** APNG of 21 frames (set 0, frames 0-20) with a transparent background: every frame composited over magenta and
  over green matches the frame drawn on that colour within 1 level of 255; delays 33.3 ms (16.7 at 60 fps, 21 frames for 10 game frames,
  the half-frame poses differ); GIF of 21 frames decodes (Pillow), its opaque pixels are the APNG's (100.00% agree), 92% clear; the GIF
  over a colour is opaque on that colour; 21 PNG frames, the first equal to the APNG's; a 24-frame 360-degree turntable; a cancel at
  frame 5 of 24 leaves neither the file nor the `.partial`, and the next capture starts normally. The command line wrote a 36-frame
  transparent turntable APNG.

### The Scene tab (2026-10-17)

* **Captures.** The same 640x480 picture (Blue-Eyes, Jellyfish, Pumpking) drawn as one tile and as twelve 200-pixel tiles: identical on
  every tile border (largest difference 0), 3 of 307,200 pixels differ elsewhere (sub-pixel rasterisation inside a model); with a gradient
  or an image background the borders differ by at most 1 level. A transparent capture composited over magenta and over green against the
  picture drawn on that colour: largest difference 1 level of 255 (0.55% of the pixels partly transparent: edges and the Jellyfish), the
  same for a tiled transparent capture. Captures of 7680x4320 (66 tiles), 3840x2160 transparent and 2500x1500 written; a window wider than
  the 11-bit scissor limit (1800x950: the view runs in logical units) captures correctly after the first frames of a capture only draw (the
  switch to pixel units takes a frame).
* **Posing.** A turn of a joint moves its descendants and nothing else (world positions of the joints before and after); the edit stays
  on top of another frame of the set; a click on a joint's projected dot selects it; a click on a ring finds that ring; turns about a
  joint's own axes compose as expected (90 about x, then 45 about the new y: Rz(45) Rx(90)); presets and scene files read back the same
  values.
* **Backgrounds.** Arena 4 at its three times of day, arena 6 at night, arena 1 by day, stages 0 and 5, the viewer's lights in an arena,
  an image background in fill and fit modes (2500x1500, six textures) and tiled.
* **Facial animation census** (`--anim-census --census-all`): of the 601 model archives none animates a material colour or alpha, 120
  scroll textures, 7 swap textures (Moisture Creature's radar screens, smoke and flame flipbooks of event scenes 16, 19 and 22 and arena
  pieces 6/1, 7/2 and 13/0) and 4 have blend shapes (event scenes 01, 11, 14 and arena 8 piece 3). No monster has a facial texture swap or a
  blend shape. The images of every swap table were looked at.
* The earlier tabs' flows (Scripts editor e1-e5, Cut-scenes ev1-ev2, Text & Data data1, find_test1) give the same results as the build
  without the Scene tab.

### More cut-scene numbers (2026-10-17)

See `EVENTS.md`, "Tested": a new cut-scene 51 (id 9100/0) built by the tab and by `fk_event build --extend` gives the same block; the
patched `main.dol` reads back exactly (`fk_event roundtrip`, `check` 0 errors, `fuzz` 2,000 damaged copies of it and of the retail block
round-trip); with the new script removed the build gives the retail `main.dol` byte for byte; a Text & Data edit added before or after
the cut-scenes gives the same `main.dol` byte for byte; another tool's change to the 15 instructions is refused. The game, started with
the image, plays story 1's opening, the new scene, a later scene of its own (by its id, from the moved tables) and mission 1's map talk.
Two new flows of test hooks (83 actions: the option, a new cut-scene and its refusals, the Room window, the Scripts tab's completion of
the new id and its link, both orders with the Text & Data tab, the image and `.fkp`), 0 failures; the earlier Cut-scenes and Scripts
flows, `fk_event roundtrip`, `fk_script roundtrip` (56/56) and `fk_data roundtrip` still pass. On a console or in Dolphin: left to the user.

### The Cut-scenes tab and fk_event (2026-10-17)

See `EVENTS.md`, "Tested": `fk_event roundtrip` rebuilds the retail block, its offset table and its ids byte for byte (with and without
comments), `fk_event check` finds 0 errors and 0 warnings, `fk_event fuzz` builds 2,000 damaged blocks back byte for byte; the worked
example's block from the tab and from `fk_event` are the same, and its patched image passes verify. The tab through three flows of test
hooks (145 actions: the retail block, the check's refusals, editing, find and replace, files, the Scripts tab's link, Add to patch alone and
with a Text & Data edit, the image and `.fkp`), 0 failures; the Scripts and Text & Data tabs' flows still pass. Real clicks and keys and
the image on a console or in Dolphin were left to the user.

### Text & Data v2: arenas, stages, missions, units (2026-10-16)

See `DATA.md`, "Tested": `fk_data roundtrip` re-applies a dump of 54,832 entries to the original and to a `main.dol` with every table
byte cleared, both rebuilt byte-identical; the 42,273 new members equal an independent typed copy of the tables; an edit of a stage's
fog and light, an arena's camera, a mission, an enemy unit and a start unit passes `fk_isotool verify` and `fk_data diff` reads back
exactly those six changes, with the tab's `.fkp` and image equal to `fk_data`'s; in Dolphin a red day sun in arena 1 lights the
attract battle red. The tab through a new flow of 170 hook actions (every new view, typed values, refusals, colours, light words,
read-only, undo, changes, export and import, the patch outputs), 0 failures; the three earlier Text & Data flows, the Scripts tab's
flows and `fk_script roundtrip` (56/56) still pass. Real clicks (the colour picker especially) were left to the user.

### The Text & Data tab and fk_data (2026-10-16)

See `DATA.md`, "Tested": `fk_data roundtrip` (every message through the notation, every original value inside its range, a dump of
everything re-applied to a byte-identical `main.dol`, the three text layouts read back); every value equal to an independent typed copy
of the tables (11,579 members, 4,787 messages); a patched image with a monster's attack and name, a skill card's value and a dialogue
line edited passes `fk_isotool verify` and reads back exactly those four changes; the tab's `.fkp` and image equal `fk_data`'s; a
patched image run in Dolphin shows the edited title and battle words from a bank written with sharing. The tab through its test hooks:
three flows (values and refusals, names, undo and redo, find, filter, changes, export and import, wide text, the dump, text that does not
fit, Add to patch, the Patch tab's `.fkp`, image and verify of a `main.dol` replacement), 0 failures; the Scripts tab's flows (Find,
the Bytes view) still pass and `fk_script roundtrip` gives 56/56. Real clicks and keys were left to the user.

### Every joint through every animation (2026-10-15)

After the first Blender test the user opened a Blue-Eyes export in Blender and asked for every joint to be checked through its
animations. Ground truth is `--dump-joints` (Command line): each joint's matrix as the model is drawn, taken from the drawing path
(after the animation and the game's matrix setup), not from the export.

* **Method.** Blender 5.1.1, headless, factory settings, default importer options, scene at 30 frames per second. For every joint,
  every animation set and every game frame, Blender's evaluated bone world matrix (in glTF axes) against the game's. The importer turns
  bones to point along their child and converts the axes, so each bone gets one constant correction `C_b = inverse(Blender bone world at
  the rest pose) * (game rest matrix)`, measured on a second import of the same file without its animations (Blender then poses every bone
  at the glTF rest values) and never fitted to an animated frame; `C_b` came out a rotation within 7e-5 in 185 models (Larvae Moth's joint scaled to 0 and one
  joint of 183, 0.0095, are the exceptions; 183 still passes). Reported per
  joint: translation error (absolute and relative to the model's size), rotation error (degrees, between the polar rotations; skipped for a
  matrix scaled to 0), largest relative scale error. Also Blender's evaluated skinned vertices against the game's skinning of the
  exported vertices (`sum w * game matrix * inverse bind * v`) at 2 frames per set (6 for Blue-Eyes). Thresholds: translation above 1e-4
  of the model's size, rotation above 0.05 degrees, scale above 1e-3: ten times the noise floor of the models that are right (about
  1e-5, 0.003 degrees, 3e-5) and far below anything visible. Scripts and the sheets are not part of the toolkit.
* **Blue-Eyes White Dragon** (5 sets, 297 frames, 131 joints): worst translation 7.4e-6 of the size (0.001 units), rotation 0.0014
  degrees, scale 3.0e-5; vertices 7.5e-6 of the size. Contact sheets of the toolkit's view next to Blender every 10 frames of each set
  look the same.
* **All 187 monsters** (all frames of all sets: 63,974 frames, 18,397 joints): every joint within the thresholds except Rocket Warrior
  (174; 83 joints at 1.1e-3 of the size, 0.002 degrees: its joints 1 and 2 lie 0.008 units apart, and Blender's bone between them cannot
  be held exactly; the glTF itself matches the game to 2e-4 units) and Larvae Moth's joint 33 (a matrix scaled to 0). Vertices: all within
  1e-4 of the size but Rocket Warrior (1.1e-3). The six animated event scenes are within the thresholds too. The glTF composed by the
  spec against the game, without Blender: at most 0.0055 units in a monster, except Larvae Moth's joint 34.
* **What the check found and what was changed:** (1) local matrices that one node cannot hold (a stretch under an unevenly scaled parent,
  a parent scaled to 0): written as two nodes, and every node's values now come from the game's matrices directly (up to 15.6 units
  off before in 32 monsters, much more under a joint scaled to 0); (2) a channel one clip needs is written in every clip (Blender kept the previous clip's value when switching
  actions); (3) bind matrices with a scale: bind helpers and straightened inverse bind matrices (Blender's vertices were up to 0.9% of the
  size off in 18 monsters); (4) joints without a bind matrix get their bind pose in the skeleton root's space (Blender's bones lost
  precision far from the origin: Ra, event scene 03). On the export of the first round the same sweep found 1,140 joints over the
  thresholds and rotations up to 180 degrees; the exports before that also lacked whole one-pose animation sets (Blue-Eyes' sets 3 and 4).
* Gates after the changes: 601 exports, the structural check (187 + 414 files), the archive writer round trip 601 of 601, re-imports onto
  their donors (24, 35, 92, 104, 131, Blue-Eyes) drawn the same as with the previous toolkit and export.

### Held animation channels, bind pose of rigid pieces, helper joints (2026-10-15)

A Blender test found Dark Magician's and Dark Magician Girl's staffs turned about 90 degrees and their hat tips bent. Cause: a joint got an
animation channel only when its value changed within the clip, so a joint the clip held at one value other than the rest pose kept its
rest pose in every glTF reader (the staff joint 88's rotation, the hat tips). The staffs are plain rigid PObjs drawn with their joint's
matrix, as exported; at game frame 0 the toolkit's drawing matrix of joint 88 and the glTF's composed node matrix now agree (row 1
`0.7305 0.5550 0.2465`, translation `-1.231 16.363 2.905`; before, the glTF gave `0.8489 0.3157 0.2867`).

* **Blender 5.1.1** (headless, factory settings, default importer options), silhouette against the toolkit's own screenshot from the same
  camera, animation set 0 game frames 0 and 20, before and after: Dark Magician 0.875 / 0.872 -> 0.983 / 0.984 (set 3 frame 15: 0.983 ->
  0.984), Dark Magician Girl 0.700 / 0.701 -> 0.982 / 0.982 (set 3 frame 15: 0.975 -> 0.984), Blue-Eyes 0.938 / 0.926 -> 0.952 / 0.945,
  Dark Witch 0.897 / 0.902 -> 0.914 / 0.970, Gate Guardian 0.989 / 0.989 unchanged, Summoned Skull 0.970 / 0.950 -> 0.971 / 0.952,
  Kuriboh 0.995 / 0.991 -> 0.995 / 0.995, Obelisk 0.939 / 0.938 -> 0.941 / 0.939, Alpha the Magnet Warrior 0.9907 -> 0.9903 at frame 20
  (about 40 edge pixels; its frame-0 capture was incomplete), Hercules Beetle 0.986 / 0.986 -> 0.986 / 0.987. Spot checks with the
  follow camera (silhouettes aligned, since the printed camera is not the capture's): Gaia the Dragon Champion 0.22 / 0.14 -> 0.94 /
  0.94, Rocket Warrior 0.36 / 0.39 -> 0.94 / 0.93, Stuffed Animal 0.96 / 0.94 -> 0.994 / 0.994, Jellyfish 0.60 / 0.74 -> 0.985 / 0.987,
  Invitation to a Dark Sleep 0.78 / 0.81 -> 0.994 / 0.994, Black Luster Soldier 0.51 / 0.51 -> 0.969 / 0.969, Moisture Creature 0.970 ->
  0.978 (frame 20); with the fixed camera: Gamma the Magnet Warrior 0.32 / 0.31 -> 0.988 / 0.989, Armored Zombie 0.940 / 0.950 -> 0.985 /
  0.988. What is left is edge antialiasing and the parts the game does not draw at that frame (Dark Witch's skirt at frame 0).
* **The spec against the game's matrices**: (superseded the same day, see "Every joint through every animation" below: this check
  compared with the matrices rebuilt from the decomposed values, so it could not see what a decomposition loses). Blender's evaluated meshes against a numpy skinning by the spec: Dark Magician set 0 frame 20 0.00006, Dark Magician Girl set 3
  frame 15 0.012 (model size 24), Hercules Beetle set 1 frame 10 0.14 (model size 43) in two parts that use no helper joint (0.67 before;
  probably Blender's handling of bones under scaled parents), the helper-skinned parts exact.
* **Bind pose** (Blender's armature rest, which is what the inverse bind matrices describe): the staffs now sit at the hands of Dark
  Magician and Dark Magician Girl, and Blender shows Dark Magician Girl in one T pose (before: the staffs floated above the heads and
  Blender showed her arms raised, with the joints that have no inverse bind matrix of their own at their rest pose).
* **How many models changed**: posed by the spec at set 0 frame 20, 74 of the 187 monsters move by more than 0.1% of their size between
  the old and the new export; in 40 the skinned mesh and in 11 a rigid part moves by more than 1% (up to 38% of the size: Armored Zombie,
  Gaia, Rocket Warrior, Stuffed Animal, Jellyfish, Dark Magician Girl, Invitation to a Dark Sleep, Black Luster Soldier...). The
  clips: 902 instead of 704 (198 sets hold one pose; the old rule wrote no clip for them). Helper joints: Hercules Beetle only.
* All 187 monsters, 24 event scenes and 390 scenery pieces export without failure and pass the structural check (`pygltflib`: accessors,
  bounds, indices, skin joints and inverse bind matrix count, weights summing to 1, no cycles, images, samplers); the files are smaller
  (monsters 302 -> 250 MB: channels whose values only had rounding noise are no longer written). The archive writer round trip is still
  601 of 601. The Model Viewer panel's export (test hooks) writes the same files as `--export-all`.
* **Import tab**: the new export of Dark Magician re-imported onto monster 24, drawn at set 0 frame 20: silhouette 1.0000 against the disc's
  model, 6 pixels differing (the same with an export made before the change, and with the previous toolkit); Dark Magician Girl 0.9997
  (as with the previous toolkit and export); Hercules Beetle (helper joints) 1.0000.
* Not checked: other glTF readers than Blender, Blender's GUI, the shared-vertex PObj path (no archive has one).

### The code editor of the Scripts tab (2026-10-16)

The editor is written for the toolkit (`script/code_edit.h`, `code_edit.cpp`; no third-party editor widget). It takes ImGui's active id
and the editing keys while it has the focus, as ImGui's own InputText does, so the tests drive it through ImGui's input queue (real key,
character and mouse events, not calls into the editor). Flows (one action per line; each run starts with a fresh user folder):

* mouse (36 actions): click, Shift+click, double and triple click, drag, gutter click and Shift+gutter click, Ctrl+click on two labels and
  Alt+Left back twice;
* keys (209): single-character Backspace and Delete, undo groups (three Backspaces one step, a Delete another), Ctrl+Y and Ctrl+Shift+Z,
  a typed run undone in one step, joining lines with Backspace and Delete and splitting them with Enter (indentation kept, after a label
  indented), the `;~` bytes following their command through Enter and Backspace, every movement key, Ctrl+Left/Right, Ctrl+Backspace and
  Ctrl+Delete, Shift selections (arrows, Ctrl+Right, End, Home, Up/Down, Page Up/Down), Ctrl+A, a multi-line selection deleted as one edit,
  Tab/Shift+Tab with and without a selection, Ctrl+/ (a commented command loses its slot, the next one moves up), Alt+Up/Down with the
  bytes, Ctrl+D, Ctrl+Shift+K, Ctrl+Enter, and Revert undone and redone; after each round the build is the disc's file byte for byte;
* clipboard (58): Ctrl+C/Ctrl+X of a whole line and its paste above the caret's line, a multi-line copy pasted over a selection (one undo
  step), Ctrl+Insert / Shift+Delete / Shift+Insert, the paste of the whole `fk_script dump` of y01 over Ctrl+A (builds the disc's file,
  the `;~` bytes are the lines' bytes again), and an edit typed over a selection saved as text and `.lsc`: `fk_script build` of the saved
  text gives the saved `.lsc` byte for byte, which differs from the disc's file in the one byte edited;
* Find and Replace (84): the match selected in the text, Ctrl+F starting with the selection, next and previous from the caret, Replace one,
  Replace all (15 occurrences, the same bytes as before, one undo step, redo), Match case and Whole word, Go to `:200`, `line 120`, a line
  outside the text and a hex offset, Insert command above a line and on a blank line with the value selected, a message id from the
  lookup into `msg=`;
* Autocomplete (100): command, argument, value, label and quoted-name lists, Enter, Tab, Down, Esc, typing past the list, Enter on a word
  that is already the item (a new line), Ctrl+Space, and switched off (no list, Tab and Enter edit, no closing quote); the setting kept over
  two restarts (three runs on one user folder);
* all 56 scripts opened, unchanged, OK, and saved with Save .lsc: `fk_script bytediff` against the disc reports 0 changed bytes for each;
  `fk_script roundtrip` 56/56;
* review shots (squiggles, selection, the signature hint, Both view, Replace) and the check's time: about 2-3 ms for y01 (366 lines) and
  Y22, so the check runs 0.25 s after the typing stops.

The earlier flows pass unchanged against this build: Find (122 actions), Bytes view (113 and 32), Text & Data (105, 287, 170); the Text &
Data flow that verifies `brief.iso` fails the same way with the build before this change (the image is no longer on the disk). One
keyboard run lost a typed pair of characters once in about ten runs (no repeat on a rerun; probably the window losing the system focus,
which empties ImGui's input queue).

### Find and Go to in the Scripts tab (2026-10-15)

Through the test hooks on y01 (122 actions, 0 failures): in the text, `Monster Reborn` gives 5 matches (the shop and reward comments)
and wraps both ways with its note; `makhad` gives 3 matches, none with Match case, and 3 as `MAKHAD`; `flag` 36 matches, 18 as a whole
word; `give` goes from 5 to 6 matches when a `give` line is inserted with the bar open and back to 5 after Revert; `Silver Fang` lands on
a line that names it only in its comment. In the bytes, Text mode: `Monster Reborn` from the `.reward` line lands on `0x0099`; Hex mode:
`1B 11 11` (and `1B1111`) is one match at `0x0099`-`0x009B`, `00 23 00 ??` gives 5 matches (y01's 5 `give` lines), a pattern across the
rows `0x90`/`0xA0` is found, half a byte is refused. A 3-byte selection fills the query as hex. Go to `0x12E0` (and `12e0`) lands on
slot 283 in file offsets and `0x56FFB780` in disc-image offsets; `0x4130`, `zz` and a file offset in disc-image mode are refused. In Both,
a match in the bytes selects its text line and a match in the text selects its bytes. All scripts: `Polymerization` lists 16 matches and
the first opens y06 at its line. The real keys (Ctrl+F, Ctrl+G, F3, Enter, Esc) and clicks were not pressed by a person.

### The Bytes view of the Scripts tab (2026-10-15)

* Listings: for all 56 scripts, `fk_script hexdump` plain, `--annotate` and `--annotate --iso-offsets` were parsed back into bytes (rows
  and the folded empty-slot lines): 168 of 168 rebuild the disc's file byte for byte (SHA-1 equal). For the ISO-offset listings the image was
  read at every row's offset: 9,604 rows of 9,604 equal. The tab's exported listing of `J05`, `S07`, `Y23`, `y01` is the same text as
  `fk_script hexdump --annotate`.
* Changes: y01's reward edited to `"Polymerization","Monster Reborn",none` gives exactly three rows, `0x0099`-`0x009B` (ISO `0x56FFA539`-
  `0x56FFA53B`), `1B -> 2A`, `11 -> 1B`, `11 -> FF`; a `give` changed to Silver Fang gives its 4 changed bytes in 4 field rows; a line inserted
  at slot 17 reports 288 moved commands (original slots 17-304 moved by +1), the two entry points and each rewritten slot.
* Through the test hooks (window on the second monitor, scratch user folder, no clicks): the selection follows both ways for `.header`,
  `.node`, `.reward`, `.messages`, `.place`, `.entry`, a one-slot command, `enemy_squad` (two slots) and a `.space` line; hover texts for a
  header field, an argument, an opcode byte, an unread byte, the second slot of `enemy_squad` and an empty slot; copy as hex and copy offset
  in both offset modes; scrolling either side of Both moves the other; both exports through the folder dialog hook. The earlier Scripts tab
  flows (below) still pass, all 56 scripts still rebuild byte for byte through the tab, and `fk_script roundtrip` gives 56/56. The layout
  was looked at in `shot:` captures. Real clicks, real scrolling and the native folder dialog were not exercised.

### The Scripts tab (2026-10-15)

Driven by the test hooks only (no clicks, no native dialog opened), window on the second monitor, a scratch user folder:

* All 56 scripts of the disc selected one after the other: each rebuilds from its editor text to the disc's file byte for byte
  (`scripts.expectidentical`), unedited.
* The recruitment example of `SCRIPTS.md` loaded as text into `y01`, built (0 errors, 0 warnings), saved through the dialog hook as
  `.lsc` (byte for byte the file `fk_script build` makes from the same text) and added to the Patch tab's list, from which an `.fkp` was
  written.
* Edits through the hooks: a command inserted from the opcode table, a bad message id (error shown with its line, Add to patch refused),
  an unknown label, a script flag out of range, Undo and Redo, Revert (no differences from the disc afterwards), Save text and Open text
  round trip, the message finder.
* The layout was looked at in `shot:` captures of the toolkit's own window (list, editor with colours, gutter and error bars, the editing
  line, the finder and the changes list). The real mouse and keyboard in the editor (click to edit, Up and Down, the right-click menu) and the
  native file dialogs were not exercised.

### The GUI (2026-10-15)

Driven by the test hooks only (no clicks, no native dialog opened; the real clicks are left to the user), window on the second monitor,
scratch user folders (the test scripts are not committed):

* Start screen with no disc; Open ISO through the dialog hook; Close ISO; reopening from Recent; opening an image while one is open (the
  first is closed, the pending list emptied); the last image reopened at the next start; `fk_modelview.ini` taken over.
* Wrong images refused with the reason, no crash: a text file ("Unknown disc format"), a GameCube header with another game id ("this is
  disc GALE01"), the image's first 1.7 MB with one `main.dol` byte changed ("main.dol SHA-1 ... is not the retail one"). (nod aborted the
  process on the second before plain images were checked by `fk_iso` first.)
* Model Viewer: models, a TPL picture, a pose; glTF, texture and TPL exports from the panel (`--test-ui` and the folder hook) are byte
  for byte the former viewer's exports of the same entries; a cancelled "All monsters" batch stops between monsters and says how many it
  wrote; the export folder refusals (cancelled dialog, a folder under a file, a missing drive) as before.
* Import: the tinted, scaled Robotic Knight (129) of `tools/gltf_edit_test.py` imported in the tab; the archive is byte for byte the
  former `fk_modelview --import` and the new `fk_toolkit --import` of the same glTF; preview original/imported; Save .dat; Add to patch;
  Show in Model Viewer and removing the override; refusals shown: a broken JSON file, a missing file, RGBA8 textures over the record size.
* Patch: the `.fkp` and the patched image written by the tab are byte for byte those of the former and the new `fk_isotool` (same
  replacement); verify of the tab's image: 178 identical, 1 changed (record 129); a cancelled image write leaves no file and no
  `.partial`; the open image as the output is refused (the tab and `fk_isotool`); an output on a missing drive fails with "cannot
  create"; a damaged `.fkp` adds nothing ("rebuilt wrongly (damaged patch)"); an `.fkp` applied to the list and straight to an image
  (identical to the image from the list); a grown whole file (`J01.lsc` 16,688 -> 40,000 bytes) moved to the free area plus a record,
  verified (177 identical, 2 changed); reorder and remove in the pending list; extracting an original file. (The mod-folder output, now
  shown disabled, was checked the same way before it was switched off.)
* **Window sizes**: maximized, fullscreen, restored and dragged sizes from 700x500 to 1920x1080 in both 3D views (`window:` test action,
  in-app captures).
* The command-line modes: `--list`, `--info`, `--export-all` (3 monsters, 199 files), `--screenshot`, `--screenshot-dir`, `--import ...
  --screenshot` and `--override ... --screenshot` give the same files and pixel-identical captures as the former `fk_modelview`.

Not verified: real clicks (the user tests them), the native dialogs themselves (SDL3 `SDL_ShowOpenFileDialog`, `SDL_ShowSaveFileDialog`,
`SDL_ShowOpenFolderDialog` parented to the window), high-DPI, an RVZ image, the free-space refusal on a full drive (only computed; the
drive used had room), a non-ASCII path in the Import tab (refused with a message by design: the importer opens files with the system code
page).

### The viewer and exporter (2026-10-15, as `fk_modelview`)

* **All 187 monsters, 24 event scenes and 390 scenery pieces export without failure** (601 model archives; 715,000 vertices and 1.06
  million triangles in the monsters alone, 704 animation clips) and pass a structural check with `pygltflib` (accessors inside their views,
  `POSITION` bounds equal to the data, indices in range, joint indices inside the skin, weights summing to 1, no cycles, images decode,
  animation samplers valid).
* **Geometry and skinning against the renderer.** For 21 monsters the exported rest pose was skinned in numpy, projected with the viewer's
  camera and compared with the viewer's own render of the same archive (HSD, lit): the triangle mask of the glTF and the drawn pixels agree
  with an intersection-over-union of 91 to 99.6% for 19 of them, 82.5% for Dark Witch (IK; her skirt is exported but not drawn by HSD at the
  rest pose) and 87.9% for Alpha the Magnet Warrior. This is what found the instance joints, the weight-1 skin matrices, the IK joints and
  the non-root envelope matrix (each was a visible hole before it was fixed).
* **Textures and UVs.** The glTF rasterised with its own base-colour textures (z-buffered) against the render: luminance correlation 0.67
  to 0.80 over 35,000 to 130,000 pixels for 8 monsters (a wrong UV or texture gives about 0; lighting only scales the colours).
* **Textures.** `--export-textures` wrote 8,227 PNG files (189 MB): every image of the 293 TPL files of `Texture/*.MRG` that decodes and
  every model's textures; the 10 members `0xB1-0xBA` of `PICTURE.MRG` are not TPL files (the model-only God entries have no picture) and
  are skipped.
* Not compared: the viewer against the game's own Team Make Up previews running on PC, a person looking at the glTF in Blender or another
  renderer, exports of animations in another renderer.

## The four unused God models

`0xB1-0xB3` and `0xB7` are cut-scene models that nothing in the game shows.

| Id | What it is | Archive |
|---|---|---|
| `0xB1` | Obelisk the Tormentor: the mesh and textures of the battle Obelisk `0xA1` (and title `0xB8`), one 330-frame animation: it appears (off-screen at frame 0), raises its arms, spreads its wings, crouches, stands | 131 joints, 22 PObjs, 5 lights, camera |
| `0xB2` | Slifer the Sky Dragon: the mesh of `0xA2`, one 200-frame animation: it dives in from the distance, uncoils and spreads its wings | 94 joints, 36 PObjs, 2 lights, fog, camera |
| `0xB3` | The Winged Dragon of Ra: the mesh of `0xA3`, one 120-frame animation: the wings unfold and flap | 135 joints, 13 PObjs, 2 lights, fog, camera |
| `0xB7` | Ra's golden sphere: a different model (28 DObjs, 54 textures, 9 skinned PObjs), one 740-frame animation: the sphere turns and its shell splits open to show feathered wings | 91 joints, 33 PObjs, 2 lights, fog, camera |

The battle Gods and their second forms have four to five animation sets (idle, move, attack...). The three appearance models and the title
models `0xB8-0xBA` have one long animation each. Nothing in the game starts them; the viewer is the only way to see them.

## Technical notes

* HSD's camera sets the viewport with `GXSetViewportJitter(left, top, w, h, 0, 1, VIGetNextField())` for the interlaced render mode. With
  field 0 Aurora's version shifts the top by -0.5 and nothing is drawn under the native viewport policy; the toolkit's VI shim returns 1.
* GX keeps the scissor box in 11-bit fields with an offset of 342, so no scissor edge can lie past pixel 1705. HSD's camera scissors to
  its viewport; in a window wider or taller than that (maximized or fullscreen on a 1080p screen) the box wrapped and the 3D view stayed
  empty. There the toolkit sets the render mode to the framebuffer divided by a whole factor and lets Aurora's stretch policy map those
  units onto the framebuffer (`mv_model.c`); smaller windows use pixel coordinates as before.
* HSD starts without a disc open (Aurora's `DVDInit` does nothing), so the GUI starts before an image is chosen.
* HSD (model loading, posing, the glTF bake, the importer) runs on a worker thread during the toolkit's engine jobs while the main thread
  leaves it alone; exports and imports made that way are byte for byte those made on the main thread.
* nod aborts the process (a Rust panic) on some malformed GameCube images (a valid header whose `main.dol` lies past the end of the file);
  the toolkit checks plain images with `fk_iso` before nod sees them.

## Extending it

* Animations in glTF beyond bone TRS: shape animations as morph targets, material and texture animations (`KHR_animation_pointer` or a
  texture-transform clip), the archive's camera and light animations as glTF cameras/lights.
* Arenas as scenes: place each scenery piece with the game's placement lists and export a whole arena or stage as one glTF with
  the lights and fog.
* A batch "export everything" (monsters, scenes, scenery, textures, pictures) with an index file (names, ids, card numbers, animation
  lengths).
* Wireframe and normals views; per-scene lighting presets taken from the game's tables; a mask editor for the 256-bit PObj visibility mask
  the game uses to hide parts.
* Name the animation sets once their uses are catalogued (the game's cue tables give the animation id of each cue).
* Model importer stage 2 (`IMPORT.md`), more tabs (the 51 event scripts, a block graph for the Scripts tab), drag and drop
  of files onto the window, a texture atlas view, HD texture packs by texture hash.

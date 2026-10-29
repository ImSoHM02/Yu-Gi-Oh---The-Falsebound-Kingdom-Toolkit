# Model import and disc patching (stage 1, 2026-10-15; in the toolkit GUI since 2026-10-15)

Replace a monster's model with one edited in Blender (or any glTF tool), in a patched copy of the user's own disc image that runs on
Dolphin and the console. Two programs of the Falsebound Kingdom Toolkit (`README.md`):

* **`fk_toolkit`** (formerly `fk_modelview`; its Import and Patch tabs, "The workflow in the toolkit" below) and its command line:
  `--import <file.gltf|.glb> --donor <monster id>` writes a new model
  archive built on the donor's skeleton and animations, and `--override` shows any archive file in place of the disc's.
* **`fk_isotool`** (`isotool/fk_isotool.c`, the Patch tab's command-line twin; both use `isotool/fk_iso.c`) writes a patched **copy** of the disc image and
  small `.fkp` patch files that carry only the modder's work.

Everything here reads the user's own disc and never writes to it. Exports, imported archives, patch files built from them and
patched images are derived from the game: keep them private ("Sharing a model" below says what can be shared).

## Build

`README.md`, "Build" (`fk_toolkit` and `fk_isotool`; `fk_isotool` is plain C with no Aurora).

## The workflow in the toolkit

Double-click `fk_toolkit.exe` and open your disc image (File > Open ISO...).

1. **Export** the donor: Model Viewer tab, pick the monster, "glTF (this model)" (choose an export folder the first time).
2. **Edit** in Blender ("Blender" below). Keep the armature: bone names stay `joint_N`.
3. **Import** tab: "Choose glTF / glb...", search the donor in the list (the monster whose skeleton and animations you kept), set the
   texture format and "Keep the material animations" if needed, **Import**. The importer's warnings and, when it refuses, the reason are
   shown in the tab. The view shows the result: switch **Original / Imported** to compare, play the animation sets.
4. **Try it** in the Model Viewer: **Show in Model Viewer** (the `--override` path; "Remove the viewer override" undoes it), or save the
   archive with **Save .dat...**.
5. **Install**: **Add to patch**, then in the **Patch** tab:
   * **Patched ISO...** for Dolphin and the console (a new file; never the open image), then "Verify the image just written";
   * **.fkp patch file...** to share; whoever has the game applies it in their Patch tab ("Apply .fkp to the list...", "Apply .fkp
     to a new ISO...") or with `fk_isotool patch --patch`.
   * **Mod folder...** for a game that loads mods from a folder: the archive goes to `files/Model/MONSTER.MRG/<id>.dat` (README,
     "Patch tab", has the whole layout).

   Any other disc file or record can be replaced by hand in the Patch tab (select it, "Replace file..." / "Replace record...").

## The workflow on the command line

1. **Export** the donor: `fk_toolkit --disc <iso> --export-all <dir> --export-ids 42` (or the panel's "glTF (this model)"). You get
   `monster_042.gltf`, `.bin`, `monster_042_tex<N>.png`: nodes `joint_N` (the skeleton), materials `mat_N`, one skinned mesh and one mesh
   per joint that carries rigid parts.
2. **Edit** in Blender (below). Keep the armature: bone names stay `joint_N`.
3. **Import**: `fk_toolkit --disc <iso> --import <edited.gltf> --donor 42 --import-out monster_042.dat [--screenshot shot.png]`
   (opens a small window: the game's HSD library computes the donor's rest pose). It prints what it did and refuses what it cannot do
   with the reason; the new archive is loaded back through the converter before it is written.
4. **Try it**: `fk_toolkit --disc <iso> --override 42=monster_042.dat --select monster:42` shows it with its animations.
5. **Install**:
   * Dolphin / console: `fk_isotool patch --disc <iso> --record Model/MONSTER.MRG:42=monster_042.dat --out <new.iso>` and
     `fk_isotool verify --disc <iso> --patched <new.iso>`.
   * To share: `fk_isotool make-patch --disc <iso> --record Model/MONSTER.MRG:42=monster_042.dat --out mymonster.fkp`; whoever has the
     game applies it with `fk_isotool patch --disc <their iso> --patch mymonster.fkp --out <new.iso>`.

The same `--record`/`--file` replacements work for any file (`--file y01.lsc=my_script.lsc`) and for the other fixed-size record
archives (`Texture/PICTURE.MRG`, `MINIMAP.MRG`, `GENERAL.MRG`, `BASE.MRG`, `sd_intr/SECTL.MRG`).

## Blender (recommended settings; not tried with Blender in this task)

* **Import** (File > Import > glTF 2.0): the defaults (Guess Original Bind Pose on). Do not rename bones; do not apply or change the
  armature object's transform (the importer reads skinned positions in model space).
* **Edit**: change or replace the mesh and its UVs; weight paint to the existing bones only; at most 4 influences per vertex (Weights >
  Limit Total, 4). Textures as PNG. Keep the material names `mat_N` to reuse the game's material (its TEV setup, reflection and
  toon layers, render mode); a new name builds a material from the donor's first textured (or untextured) material. A material may
  have a base colour texture and a base colour factor; nothing else of the glTF material is read.
* **Export** (File > Export > glTF 2.0): format glTF Separate or glTF Binary; Include: the armature and meshes; Transform: +Y Up (on);
  Data > Mesh: Apply Modifiers, UVs, Normals, Vertex Colors only if the material uses them; Data > Armature/Skinning: on, "Include All
  Bone Influences" off; Shape Keys off; Compression (Draco) off; Images: Automatic or PNG (not JPEG); **Animation off** (the donor's
  animation sets are kept as they are; exported clips are ignored).

## What the importer does

* The donor archive is cut into its blocks (`mv_hsdarc.c`), walked as the viewer numbers it (`mv_arcwalk.c`), and edited as a graph:
  every visible mesh (DObjs of non-hidden joints of the skinned model set) is detached; the new DObjs are attached; material and shape
  animations of the detached joints are detached too (they apply by DObj order; `--keep-matanim` keeps them); everything only the old
  meshes used is dropped; the archive is written with a fresh relocation table. Joints, inverse bind matrices, the 16 attach points
  (joint indices), all animation sets, the camera, lights and fog stay byte for byte.
* **Skinned donors** (a joint with `JOBJ_SKELETON_ROOT`, e.g. Blue-Eyes, Curse of Dragon, the Gods): every triangle becomes an envelope
  PObj on the skeleton root, the way the game's own models are built: a vertex bound to one joint at weight 1 is stored in that joint's
  space, weighted vertices in bind space (positions of the glTF skinned mesh are bind-space positions); weights are rounded to 1/20 and
  every distinct weighting is one envelope; at most 10 envelopes per PObj (GX has ten position matrices), so a mesh is split into PObjs
  greedily in triangle order. Rigid glTF meshes (on a `joint_N` node or under one) become weight-1 envelopes on that joint; the frame of
  the file's joint is mapped onto the donor's through the bind pose both describe (the skin's inverse bind matrix of that joint). A
  donor joint that has no inverse bind matrix of its own takes the one the glTF's skin gives it (so older exports, which put
  such joints at their rest pose, import the same as newer ones). The export's helper joints `joint_N_dobj_M` and
  `joint_N_dobj_M_stretch` count as `joint_N` (in the bind pose they sit on it), and so do `joint_N_stretch`, the extra parent node of
  a joint the export writes as two nodes, and the bind helpers `joint_N_bind` / `joint_N_bind_stretch` (vertices of a joint whose bind
  matrix holds a scale are bound to them; the vertex positions are the same bind-space positions). A joint whose node says
  `ibm_straightened` keeps the donor's own bind: the export wrote its inverse bind matrix without the scale.
* **Rigid donors** (no skeleton root, e.g. Robotic Knight: pieces hung on joints): each triangle must follow one joint at weight 1;
  the triangles of a joint become rigid PObjs in DObjs on that joint.
* **Geometry**: triangles (glTF modes 4, 5, 6) to GX triangle strips (greedy, winding kept) plus one `GX_TRIANGLES` command for the
  rest; vertex arrays shared by every DObj (until one passes 65,535 entries) and indexed by 16 bits; positions, normals and UVs as
  float (the format the game's monster archives use), vertex colours RGBA8. The vertex attribute list of each material comes from a donor
  PObj that used it (so `TEXnMTXIDX` for reflection layers, a second UV set, vertex colours are there when the material reads them).
* **Materials**: `mat_N` with the same image and colour reuses the donor's MObj; a changed image or base colour clones the MObj (and its
  colour block or TObj chain); the TObj the exporter took as base colour (the first UV layer with a colour map) gets the new image.
* **Textures**: PNG (8/16-bit grey, grey+alpha, RGB, RGBA, palette; not interlaced) encoded to the donor image's format family: CMPR
  (opaque or 1-bit alpha), RGB5A3 (partial alpha), or the donor's RGBA8/RGB5A3; `--tex-format cmpr|rgb5a3|rgba8` forces one. Mip levels
  as the donor's image (box filter). Images with the same pixels share one image. Sizes up to 1024; non-power-of-two only where the
  material clamps (the game has 768x384 textures).
* **Size**: the archive must fit its 0x80000-byte record (with the donor's skeleton and animations; monsters are 175-518 KB on the
  disc). An unchanged re-import is 0.3-7% larger than the original (triangle strips from a greedy stripper against the original's
  quads and strips).

**Refused, with the reason**: a vertex weighted to a bone that is not `joint_N` of the donor ("bone 'Bone.50' is not a joint of the
donor"), more than four influences (`JOINTS_1`), weights on a joint without an inverse bind matrix unless at weight 1, joints of another
model set, instance copies, particle or spline joints, points and lines, primitives without a material, sparse accessors, required glTF
extensions (Draco, meshopt), JPEG or other non-PNG images, textures over 1024 or non-power-of-two on a repeating material, an archive over
the record size, a triangle bending between joints on a rigid donor, a donor that is not a model archive. Warned: morph targets
(ignored), a mesh on a billboard joint (it no longer turns to the camera), materials without a texture on a textured donor material
(donor textures kept), new materials (built from a template).

Not imported: morph targets / shape animations, new joints or a new skeleton, material and texture animations of the new meshes,
texture transforms, more than one model set, PObj order for the game's PObj masks (below).

## The archive writer and the round trip

`mv_hsdarc.c` reads an archive as blocks: a block starts at offset 0, at every public symbol and at every address a relocated pointer
holds, and runs to the next start, so it carries the padding and unreferenced bytes that follow it. Pointer slots are kept as (target
block, offset). Written in the original order, nothing moves; the relocation table is rebuilt in ascending order, the public/extern
tables and the string table from the names. Display lists, vertex descriptor lists and texels are glued, so a pointer into their
middle (arena 8 piece 3, the shape-animated forest, points into a PObj's vertex descriptor list) never separates them; reads walk
across such splits.

`fk_toolkit --disc <iso> --roundtrip all [--roundtrip-groups 0,1,2,3]` (no window):

* **All 187 monster archives and all 414 event-scene and scenery archives are written back byte for byte** (601 of 601).
* Each archive is written again with **every block moved** (reverse order): every relocation of that image is checked against the
  graph (601 of 601), and the image is loaded through the converter and decoded like the viewer does (joints, rest and bind
  matrices, every primitive's vertices, normals, UVs, colours, weights and indices, materials, decoded textures, animation lengths):
  identical for 601 of 601.
* 22 of the 187 `MONSTER.MRG` records are not zero after the archive: a `0x30` ('0') byte every 1 KB (the packing tool's filler; the
  game never reads past the archive's size word). The patcher writes zeros there.

## Verification (2026-10-15)

* **Unchanged export -> import, viewer**: rendered by the viewer (HSD through Aurora, 800x600, same camera) against the original:
  silhouette IoU 0.994-1.000 and 0-190 pixels more than 8 levels off (of 19,000-97,000 model pixels) for Blue-Eyes (0), Curse of Dragon
  (5), Cosmo Queen (28), Hitotsu-Me Giant (64, IK), Dark Witch (100, IK), Dark Plant (150), Robotic Knight (129, rigid) and the three title
  Gods (184-186, DObjs on non-root joints), at the rest pose and in animation set 1 frame 12 (0, 28, 100) / set 0 frame 100 (184-186).
* **Modified models** (`tools/gltf_edit_test.py`: textures tinted, one primitive scaled 1.5-1.6x, no Blender): a red Obelisk (184, the
  title's centre model) and a green Robotic Knight (129, in the battle demo of arena 1, mission 0, army slot 1):
  * viewer: `viewer_184_red.png`, `viewer_129_orig_vs_mod.png`;
  * **Dolphin from the patched image** (only through the guarded launcher, frame dumps, no screen capture): the red Obelisk on the title
    (`title_red_obelisk_dolphin.png`) and the green knight in the steered battle demo, in different poses over the
    battle, with the battle's effects (`dolphin_demo_green_knight.png`); boot, logos, intro, title and demo battle all ran.
* **Patched image**: `fk_isotool verify`: 178 files identical, `Model/MONSTER.MRG` changed in records 129 and 184 only, no overlap, the
  boot block identical; a grown whole file (16,688 -> 40,000 bytes) was moved into the free area and verified the same way.
* **Patch files**: the two models above as one `.fkp` of 548 KB; applied to the disc they rebuild both records with matching SHA-1; a
  patch made against another disc state is refused ("differs from the disc the patch was made for").
* Refusals tried: renamed bones, `JOINTS_1`, a JPEG texture, a line primitive, a primitive without a material.

Not verified: a real Blender round trip (Blender is not installed here); the console itself (Dolphin only); every monster through the
importer (10 were); models whose glTF has several skins; a real edited mesh with new topology (only scaled and recoloured donors).

## fk_isotool

    fk_isotool info   --disc <iso>
    fk_isotool patch  --disc <iso> --out <new.iso> [--file <disc path>=<file>]... [--record <disc path>:<index>=<file>]...
                      [--patch <mod.fkp>]... [--name <text>]
    fk_isotool make-patch --disc <iso> --out <mod.fkp> [--file ...] [--record ...]
    fk_isotool mod    --disc <iso> --mod-dir <folder> [--file ...] [--record ...] [--patch <mod.fkp>]... [--name <text>]
    fk_isotool verify --disc <iso> --patched <new.iso>

* Input: a plain GameCube image of GYFEA4 (`.iso`/`.gcm`, 1,459,978,240 bytes); the game id and the SHA-1 of `main.dol` are checked
  (`info` also prints the image's SHA-1). The image is only read; `--out` must be a new
  file.
* Records of the fixed-stride archives are written in place and zero-filled to their stride (MONSTER.MRG 0x80000). A whole file that
  fits its old size is written in place (FST size updated); a larger one goes to the free area between the file system table and the
  first file (about 870 MB on the retail layout, which packs the files at the end of the disc) and its FST entry is updated. Nothing else
  moves; FST, boot block and apploader are untouched.
* `main.dol` is named `&&systemdata/main.dol` (or `main.dol`): `--file &&systemdata/main.dol=main.dol` replaces it in place; it cannot
  grow. The Text & Data tab and `fk_data` (`DATA.md`) make such a `main.dol`; nothing else changes it.
* The output image is refused when it is the disc image itself under any spelling or link (same volume and file id), and when its drive
  has less free space than the image needs; it is written as `<out>.partial` and renamed at the end, so a failed or cancelled write
  leaves nothing (since the toolkit, 2026-10-15). An `.fkp` whose entries do not all rebuild adds nothing.
* `mod` (or `patch ... --mod-dir <folder>`, also with `--no-iso`) writes the replacements as a mod folder: `mod.ini`, `files/<disc
  path>` for whole files, `files/<archive>/<index>.<ext>` for records, and for `main.dol` its table and text edits in
  `data/toolkit_edits.toml` and its cut-scene block in `data/events.bin` (README, "Patch tab", has the layout and what is refused).
  When an entry cannot go into a mod folder nothing is written and the reason is printed (status 1); with `patch` the image is
  written all the same.
* `verify` compares the file tables and every file's SHA-1 and `main.dol`, lists changed files and records, and checks placement and
  overlaps. The patched image may carry a `main.dol` that is not the retail one (it says so).

### Sharing a model (the patched image is never shared)

A `.fkp` patch holds, per replaced file or record: its path, the SHA-1 of the original bytes on the disc, the SHA-1 of the result, and a
list of COPY (a range of the original bytes, i.e. of the user's own disc) and ADD (new bytes) operations. Only ADD carries data: the
new mesh, textures and the rewritten pointer words; the donor's skeleton and animations are copied from the receiver's own disc. The red
Obelisk test patch is 88% ADD (a full-size new texture and the re-encoded mesh), the green knight 49%. A model made from scratch on a
donor's skeleton is in practice all the modder's own data plus pointer words. Applying checks the source SHA-1, so a patch only applies
to the disc it was made for, and checks the result. Share the `.fkp` (or the glTF of your own mesh), never an image, an exported donor
glTF or an imported archive (they contain the game's data).

## The game's PObj masks

The game can hide parts of a model through a 256-bit mask over its PObjs in visiting order (set from battle
placements, from event scripts and from the scene code). An imported model has different PObjs, so a mask the game
applies to that monster hides other parts. Not catalogued yet which monsters get masks.

## Files

`mv_hsdarc.c/.h` (archive graph, writer, check), `mv_arcwalk.c/.h` (model structures on the raw graph, `--arcdump`),
`mv_arctest.c` (round trip), `mv_import.c/.h` (glTF import), `mv_json.c/.h` (JSON reader), `mv_texenc.c/.h` (PNG reader, GX encoders),
`isotool/fk_iso.c/.h` (the patcher library), `isotool/fk_isotool.c` (its command line), `tk_tab_import.cpp` and
`tk_tab_patch.cpp` (the GUI tabs), `tools/gltf_edit_test.py` (test edits without Blender). Changed: `mv_model.c` (load from bytes, overrides),
`mv_core.h`, `tk_main.cpp` (formerly `mv_main.cpp`: `--roundtrip`, `--arcdump`, `--import`, `--donor`, `--import-out`, `--override`, `--tex-format`,
`--keep-matanim`).

## Stage 2

* Other archives: arena and stage scenery (`BATTLEnn`/`LOCALnn` records through the DOL offset tables, sizes change), event scenes,
  monster pictures (PICTURE.MRG TPL from PNG), minimaps.
* New skeletons (new joints, IBMs, animation sets from glTF clips: keyframe encoding of `HSD_FObj` streams) and new monsters with new ids
  .
* Larger than 0x80000: the disc needs the game's record stride changed (a DOL patch).
* Blender add-on presets (the importer panel is done: the toolkit's Import tab).
* Strip quality (smaller archives), quantised positions/UVs when a model is close to the cap, shape keys as shape animations.
* A table of which monsters get PObj masks and a way to map them onto an imported model.
* `fk_isotool` for compressed images (RVZ through nod) and a full repack when the free area is used up.

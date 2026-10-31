# The game's tables and text: reading, editing and patching them (`fk_data`, the Text & Data tab)

Most of what makes a monster, a skill card or a marshal what it is lives in the game's program file, `main.dol`: base stats, growth,
traits, passive abilities, special attacks, prices, card numbers, and all 4,791 messages of the game (names, descriptions, dialogue,
menu words). So do the scenes and the campaign: the scenery, fog and lights of the 20 battle arenas and the 27 map stages, the battle
camera, the missions of the three stories with their enemy armies, and the units each story starts with. The Text & Data tab of
`fk_toolkit` and its command-line twin `fk_data` read these from your own disc image, let you change them, and write the changed
`main.dol` into a patched copy of the image or an `.fkp` patch, as the Scripts tab does for mission scripts. The edits themselves
travel as a small text file that names every value it changes.

The engine is plain C (`data/fkd_core.c`, `fkd_tables.c`, `fkd_toml.c`; `data/fkd.h`); `fk_data` is the command-line tool
(`data/fk_data.c`) and the tab is `data/data_tab.cpp`.

## Quick start

    fk_data dump <iso> -o game_data.toml                     every value and message (your own reference: it is the game's content)
    fk_data dump <iso> --table arena --no-text               one table (or a group: arena, stage, mission)
    fk_data text <iso> 183,0x700                             messages in the toolkit's notation
    ... write my_edits.toml (below) ...
    fk_data check <iso> my_edits.toml                        read and check it; lists the changes and the text budget
    fk_data apply <iso> my_edits.toml --out-iso new.iso      a patched copy of the image
    fk_data apply <iso> my_edits.toml --out-fkp my_mod.fkp   a patch file that carries only what is new (share this)
    fk_data apply <iso> my_edits.toml --out-dol main.dol     just the edited main.dol
    fk_data diff <iso> new.iso -o edits.toml                 the edits that turn one image (or main.dol) into another
    fk_data fields --markdown                                every table and member (the reference below)
    fk_data roundtrip <iso>                                  self test: dump, re-apply, rebuild byte for byte, all text layouts

`<iso>` is a plain `.iso`/`.gcm` image of the USA game (GYFEA4) with the retail `main.dol`, or a `main.dol` file. Several edits files
can be given to `check` and `apply`; they are applied in order and a later value wins. `fk_isotool patch --disc <iso> --file
&&systemdata/main.dol=main.dol --out <new.iso>` and `fk_isotool make-patch ...` take an edited `main.dol` too, and `fk_isotool verify`
compares it. Do not share dumps or patched images: they contain the game. Share the edits file or the `.fkp`.

## The Text & Data tab

`fk_toolkit` has a **Text & Data** tab (the toolkit's `README.md`, "Text & Data tab"): a grid per table with named columns, enums shown
by name, rows named from the game's own text, a row filter and column groups; a click on a value edits it (checked against the member's
range, refused with the reason); edited cells are yellow and revert with a right click; the **Text** view lists every message with an
editor; **Find** (Ctrl+F), **Changes**, **Undo**/**Redo**, **Export edits** and **Import edits** (the file below), and **Add to patch**,
which puts the edited `main.dol` in the Patch tab's list. Its budget line shows how much of the text region the edits use. The views
are grouped in rows: the text and the card tables, then **Arenas** (Scenery, Fog, Lights, Battle camera), **Stages** (Scenery, Fog,
Lights) and **Missions** (Missions, Enemy armies, Start units, Debug duels, Mission counts). Rows of those tables carry several ids
("4.2.6" is arena 4, time 2, light 6) and the row filter takes them ("4.2" shows the eight lights of arena 4 at time 2). Floats show as
numbers with a point, masks and flag bytes in hex with their meaning beside them, colours with a swatch (a click on it opens a colour
picker; the value is kept when the mouse is let go), monsters, marshals and skill cards by name (a name can be typed too).

## What can be edited

| Table | Rows | Where |
|---|---|---|
| `monster` | 187 monsters (ids `0x00`-`0xBA`): stats, growth class, energy, speed, size, affinities, the special-attack effect module, the passive ability, the special attack, three traits, the card number, and their names and texts | `MonsterDef` x 187 at `0x80175540`, card numbers `u16` x `0xBC` at `0x80179092` |
| `skill` | 61 skill and magic cards: category, target mode, effect, values, shop price, refill price, uses, start stock, effect module, name | `SkillDef` x 61 at `0x801788BE` |
| `marshal` | 57 marshals: growth class, stats A/B/C, affinities, ability and its level, name | `MarshalDef` x 57 at `0x80177F9E` |
| `growth` | the monster level-up table: 12 classes x 20 groups of five levels | `GrowthRec` x 240 at `0x801782A0` |
| `exp` | the experience needed for levels 1 to 100 | `u16` x 100 at `0x801781D8` |
| `marshal_growth` | the marshal growth periods: 10 classes x 3 stats | `u8` x 30 at `0x80178750` |
| `affinity` | the affinity bonuses: 3 stats x 11 values x 5 buckets | `u16` x 165 at `0x8017876E` |
| `affinity_thresholds` | the five buckets of the affinity difference | `u8` x 5 at `0x801788B8` |
| `text` | the 4,791 messages (ids 4 and up; 0 to 3 are the newline, the space and the two glyph sets and cannot be edited) | `u32` x 4,791 at `0x800ECAA0`, glyph codes at `0x800F157C` (0x57940 bytes) |
| `arena_place`, `arena_fog`, `arena_light`, `arena_camera` | the 20 battle arenas: 20 scenery placements each (model, position, rotation, visibility, fog and shadow flags, part masks per time of day), the fog and the eight lights of the three times of day, the battle camera (eye positions of three cursors, allowed positions, the largest offset); in files all four are `[arena.<n>]` | `ArenaDef` x 20 at `0x8015B230` (0x990 bytes each) |
| `stage_place`, `stage_fog`, `stage_light` | the 27 map stages: the same placements, fog and lights; `[stage.<n>]` | `StageDef` x 27 at `0x80167170` (0x7A0 bytes each) |
| `mission`, `enemy` | the 53 missions of the three stories (22 Yugi, 21 Seto, 10 Joey): the stage, how many units go, which may and which must go, and the enemy army (eight units: marshal, its level, three monsters with levels and skill cards); `[mission.<story>.<n>]` | `MissionDef` (0x8E bytes) arrays at `0x80159118`, `0x80159D4C`, `0x8015A8F4` |
| `start_unit` | the ten units each story starts with (marshal, levels, monsters, skill cards); `[start_unit.<story>.<n>]` | `UnitSetup` x 3 x 10 at `0x8015B000` |
| `debug_duel` | the duels of the debug menu (an opponent unit and two debug values; not reached in normal play); `[debug_duel.<set>.<n>]` | 2 x 10 x 0x13 bytes at `0x8015AE80` |
| `mission_count` | read-only: the number of missions of each story | `u8` x 3 at `0x8015AFFC` |

All addresses are those of the USA `main.dol`; a `main.dol` with another section layout is refused. Multi-byte values are big-endian and
bit-fields are counted from the most significant bit, as the game reads them. Every member has one name, used in the files, the grid's
tooltips and the reference below; arrays and nested records are numbered from 0, so `trait.1.kind` is the second trait's kind. Members whose meaning is not known keep a neutral name (`unk9`, "Byte 09"): they can
be edited, but nobody knows yet what that does. The ranges are what the game's code tolerates where that is known (levels 0 to 99,
growth class 0 to 11, speed 0 to 4, energy 0 to 12, HP/ATK/DEF 0 to 9999, `fx_module` 0 to 310 or 4095, fog type 0 to 5, monster ids
0 to 0xB0 in units); elsewhere the member's width. Every original value lies inside them.

**Not in this version**: shops (they are in the mission scripts: the Scripts tab edits them), the event scripts, the card number of the
blank card `0xBB`, the three blank stage records behind the 27 stages (nothing reads them), adding monsters, missions or stages (the
tables have fixed sizes) and adding messages. See "Extending it".

## Scenes, missions and units

**Values.** Positions, distances and camera points are 32-bit floats: they are shown and written as numbers with a point (`-12.25`,
`450.0`, the shortest text that reads back as the same float), and only finite numbers are taken. Scenery positions and rotations are
whole numbers (signed 16 bits). Colours are four bytes, red, green, blue and alpha: the grid shows `#RRGGBBAA` with a swatch and takes
`#RRGGBB`, `#RRGGBBAA` or four numbers (`255 0 0 255`); files write `[r, g, b, a]`. Masks and flag bytes are shown and written in hex
(`0x0205`) with their meaning beside them in the grid and as a comment in files.

**Battle camera masks.** A battle puts camera cursor 0 on position 3 of row 1 (position 2 in arenas 14, 17 and 18) and steps it a few
times along the row and across the rows, each step going on until it reaches a position the masks allow; cursors 1 and 2 step the same
way over positions 0 to 4 of masks B and C. So an arena hangs every battle in it unless Mask row 1 allows a position 0 to 9, some row
allows the start position, and masks B and C each allow a position 0 to 4. An edit that would break that is refused with the arena and
the reason; an edits file is checked on the masks it leaves (its lines may set them in any order), and the arena keeps its masks when
they fail. The original masks always pass (arena 19's are all 0: no mission or duel of the game is fought there). A debug duel's scene value is
its arena, 0 to 18.

**Lights.** Each time of day of an arena or a stage has eight lights of 0x38 bytes: a flag byte whose high nibble is the light's type
(0 none, 1 ambient, 2 infinite, 3 point, 4 point with attenuation, 5 spot, 6 spot with attenuation) and whose low bits are diffuse (1),
specular (2), alpha (4) and shadow map (8), a colour, a position, a target and six 32-bit words of description. Those six words are
three different records depending on the type (point: `ref_br`, `ref_dist`, `dist_func`; spot: `cutoff`, `spot_func`, `ref_br`,
`ref_dist`, `dist_func`; with attenuation: `a0`, `a1`, `a2`, `k0`, `k1`, `k2`), so the game's tables keep them as plain words. The type
can be told apart: it is the row's own flag nibble, and the game reads the words through it. So the grid shows each word as the row's
type reads it (a float, or an integer such as `dist_func`), the tooltip names it, and a typed value is taken the same way; changing the
type changes how the words read, not their bits. Files keep the raw word (an integer, as the game stores it) and write a float word as a
float literal; on reading, a float literal sets the float's bits and an integer sets the word. On the map only lights 0, 1 and 2 are used,
always as an ambient, an infinite and a point light (their type nibble is not read), and light 2's first two words are its `ref_br` and
`ref_dist`; the grid follows that for stages.

**Times of day.** An arena or stage has three environments, `env.0` to `env.2`. A battle uses one of them for the whole battle. The map
blends from one to the next as its clock runs: they start at 07:00, 17:00 and 19:00, and the fog colour, the fog's end and the lights'
colours, positions and point-light values move to the next one during the last hour before it (the last two hours at night). The fog's
alpha and start are not blended.

**Placements.** Twenty per arena or stage; placement `i` loads its model into model slot `0x14 + i` (9999 = none). In arenas, `flags_e`
holds per time of day a "shown" bit and a "shown in one battle of ten" bit, and with `flags_f` the fog and shadow bits; `joint_mask.t`
hides parts of the model at time `t`. On the map only the time-0 bits are read (shown, fog, shadow, the first mask).

**Missions and units.** Missions are named by story and number: `[mission.0.3]` is Yugi's fourth mission (story 0 Yugi, 1 Seto, 2
Joey). `deploy_max` is how many of the player's units can go, `allowed` the units that may be picked (bit n = the player's unit n,
`0xFFFF` all) and `required` the ones that always go. Each mission's enemy army is eight units, `enemy.0` to `enemy.7`; a unit is a
marshal with a level and three monsters with a level and up to three skill cards. A marshal value of `0x39` or more (the game uses 99
and 255) leaves the slot empty, and a monster id of 255 an empty place. Enemy levels get +30 for every story the player has already
finished. The start units (`[start_unit.<story>.<n>]`) are the same records: unit n is the player's formation n.

**Units with new monsters or arenas.** A debug duel's `scene_arg` can name a mod's arena (New arenas tab), and a monster of a start unit, a mission's enemy army or a debug duel can be a new monster of the New monsters
tab with a fixed id (187 to 9999; typing an id that tab does not define is refused). The disc's tables hold a monster in one byte, so
such a value lives beside main.dol: **Add to patch** adds main.dol and a second entry, "Units with new monsters", which only **Mod
folder…** writes (as `data/mod_units.toml`, the `[start_unit.<story>.<n>]` / `[mission...]` / `[debug_duel...]` sections with
those members); the patched image and the `.fkp` refuse it. The game uses such an id when an installed mod defines the monster (else
the slot keeps its disc value, with a line in its log). `fk_data apply` refuses edits files with such ids (its outputs are disc outputs).

**Read-only: the mission counts.** The three counts (22, 21, 10) are shown but cannot be edited: the mission arrays have exactly that
many records one after the other, and each story has that many mission scripts on the disc, so a larger count would read the next
story's missions and a smaller one would cut the story short. Missions cannot be added for the same reason.

## The text

**The bank.** A message is a run of 16-bit glyph codes; the last code has bit 15 set. A table of 4,791 `u32` entries gives the start of
each message in the blob (in 16-bit units). The game reads a message only through that table (one function copies the codes up to the
end bit, clamped to its caller's buffer), so two entries may point at the same codes. Bit 14 would mark a reference node (copy a range
of another message); the retail bank uses none and the toolkit never writes one. In the retail game the messages lie one after the
other in id order and fill the region exactly: 179,360 codes, no byte to spare.

**The glyphs.** A code's low 13 bits pick a 24x24 cell of the font (two pages of 10 x 10 cells in `main.dol`), and bit 13 (`0x2000`)
draws it half-width (12 pixels). The retail text uses three kinds of codes and nothing else: the half-width ASCII set (`0x2000` + cell
0..94, almost all text), the full-width ASCII set (cells 101..195, 40 messages such as headings and PUSH START), and the newline (cell
100). Message 0 holds the newline code, 1 the space, 2 the half-width set and 3 the full-width set: the game takes its character bases
from them.

**The notation.** In the tab and on the command line a message is plain ASCII text, with:

| Write | Means |
|---|---|
| a line break (the editor's Enter), or `[100]` | the newline glyph; lists show it as `[100]`, as the Scripts tab does |
| `[n]` | glyph code `n` as it is stored (decimal or `0x..`; `8192` + cell for a half-width cell) |
| `[[` | a `[` character |
| "Full-width glyphs" (tab), `[text.wide]` (file) | the message's ASCII characters use the full-width set instead of the half-width one |

A message keeps the glyph set it had unless you switch it. Characters outside ASCII, tabs and codes outside the font's 200 cells are
refused with their position. A message has 1 to 255 glyphs (the game expands messages into buffers of 0x100 codes; a few places clip
names at 20 or 40 glyphs). The editor counts glyphs, bytes, lines and the widest line in pixels, and warns (without refusing) when a
name is longer than every original of its kind or a text has more lines than the original: the game's windows were laid out for the
originals.

**The budget.** The bank cannot grow: it sits between other data in `main.dol`'s read-only section. The output puts the messages back
into the same 358,720 bytes in one of three ways, the first that works:

1. **In place**: every unedited message stays where it is; an edited message goes into its own place when it is not longer, else into
   room freed by shorter edits (or by the old places of longer ones). Only the edited messages and their table entries change, so the
   patch is a few hundred bytes.
2. **In order**: all messages are written again one after the other in id order (the retail layout) and the table is rewritten. Fits
   as long as the edits together are not longer than the originals.
3. **Shared**: identical messages and messages that are the ending of another message are stored once and their table entries point
   into the same codes. The retail text has 21,666 codes of repeated messages, so this frees about 44,900 bytes for longer text.

What does not fit even then is refused (`fk_data` exits with an error, the tab does not add `main.dol` to the patch); the budget line
says by how many bytes. All three layouts are read back by `fk_data roundtrip`, and the shared one was run in Dolphin (see "Tested").

**Next to the cut-scenes.** The Cut-scenes tab's option "More cut-scene numbers" (`EVENTS.md`) puts the cut-scene tables at the end of
this region. In such a `main.dol` (an opened image that has it, or the Cut-scenes tab's `main.dol` waiting in the patch list) the text
keeps below them: the budget's room ends where the cut-scenes start, and while both are in one `main.dol` the text is stored with
identical messages once. Both tabs build the same `main.dol` whichever of them was added to the patch first.

**What a message is.** Many messages are addressed by a formula of an id; the tab names them ("monster 42 name"):

| Messages | What |
|---|---|
| `0xB7` + id | monster names |
| `0x172` + id | marshal names |
| `0x1AB` + id, `0x266` + id | the names of a monster's two special attacks |
| `0x321` + id x 3 + i | the names of a monster's three traits |
| `0x552` + id | skill card names |
| `0x690` + id, `0x747` + id | the descriptions of the two special attacks (ids up to `0xB6`) |
| `0x7FE` + kind | the description of a trait kind (also the name the tab shows for a trait kind) |
| `0x35`-`0x40` | the battle command menu |

The monster, marshal and skill grids show these messages as columns (`name`, `special1_name`, `trait.0.name`, ...); editing one there
edits the message.

## The edits file

Export and import use TOML: plain text that names each value, takes comments, and survives a hand edit, a diff and a merge (a CSV of
45 columns per monster would not). An export holds only what you changed:

    # Edits to Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4), made with the Falsebound Kingdom Toolkit.
    [monster.42]
    base_atk = 1500        # was 1200
    trait.0.kind = 3
    aff = [10, 20, 30]     # an array sets aff.0, aff.1, aff.2
    name = "My Dragon"     # the monster's name (message 0xB7 + 42)

    [growth.2.7]           # two ids: class 2, levels 36-40
    max = 30

    [exp]                  # one-section tables: the row is in the key
    level.5 = 220

    [text]
    2680 = "First line\nsecond line"
    2681 = [8237, 8264, 100, 8269]   # glyph codes, for text the string form cannot hold

    [text.wide]            # full-width glyphs
    21 = "PRESS START"

    [arena.4]              # one section for the arena's placements, fog, lights and camera
    place.3.pos = [0, -40, 120]
    place.3.joint_mask.1 = 0x80000001
    env.2.fog_color = [255, 0, 0, 255]
    env.2.fog_color.3 = 128       # one byte of a colour: 0 red, 1 green, 2 blue, 3 alpha
    env.2.fog_end = 1500.0
    env.2.light.6.flags = 0x51    # spot, diffuse
    env.2.light.6.desc.0 = 45.0   # cutoff: a float literal sets the word's float
    env.2.light.6.desc.4 = 2      # dist_func: an integer sets the word
    cam_max = 300.0
    cam_pos_b.4 = [10.0, 50.0, -200.0]

    [mission.0.3]          # story 0 (Yugi), mission 3
    deploy_max = 4
    required = 0x0205
    enemy.1.monster.0.id = 65
    enemy.1.monster.0.skill = [3, 255, 255]

    [start_unit.1.0]       # story 1 (Seto), unit 0
    monster.2.level = 12

* Sections are `[table.id]` (`[growth.class.group]`, `[affinity.stat.value]`; `[exp]` and `[affinity_thresholds]` have the row in the
  key). Keys are member names; an array sets consecutive members (`anim_win.0 = [5, 9]`, `level = [100 values]`). The arena and stage
  views share one section per arena or stage, and their keys carry the rest of the path (`place.3.`, `env.2.`, `env.2.light.6.`);
  missions and their enemy armies share `[mission.<story>.<n>]`. The names follow the game's own types.
* Numbers are decimal or `0x..`; `true`/`false` are 1 and 0; floats have a point or an exponent (`1.5`, `-0.0`, `1e3`), and a whole
  number given for a float member is that number (`cam_max = 300` is 300.0). Colours are `[r, g, b, a]`, `"#RRGGBBAA"` or one byte
  (`color.2 = 40`). Strings take `\n` (the newline glyph), `\"`, `\\`; a `[` in a string is the bracket character (the `[n]` notation
  is the editor's, not the file's). A message the string form cannot hold exactly is written as an array of glyph codes.
* Importing is all or nothing: a file with any error changes nothing, and every error names its line ("line 7: base_atk = 99999 is out
  of range (0 to 9999)"). A value equal to the original removes an edit. Entries of the read-only mission counts are errors.
* `fk_data dump` writes the same format for everything (every member of every row and every message), so a dump applied again changes
  nothing.

## Patching

The edited `main.dol` replaces the disc's in place: same size, same place, every section where it was; the toolkit never grows or
moves it. In the Patch tab's list and on the `fk_isotool` command line it is named `&&systemdata/main.dol` (it is not a file of the
disc's file table; `main.dol` works too). The patched image and the `.fkp` patch are written by the same code as every other
replacement; `fk_isotool verify` (and the Patch tab's Verify) compare `main.dol` too ("changed: &&systemdata/main.dol ... (N bytes
differ in M places)") and accept a patched copy whose `main.dol` is not the retail one. An `.fkp` built from the edits carries only the
changed bytes; it is checked against the receiver's retail `main.dol` (SHA-1) before it is applied.

The Patch tab's **Mod folder...** (and `fk_isotool mod`) does not copy `main.dol`: it reads the edits back out of it and writes them to
`data/toolkit_edits.toml` in the edits-file format (the members by key, as an export), every changed message as its glyph codes with the text
in a comment (`2848 = [8237, 8271, ...]  # Mod folder test`), so the folder gives the same values and the same codes. A `main.dol` that
differs anywhere else is refused for the folder (README, "Patch tab").

## Notes on what is certain

Certain: every offset, width and bit position (they are the game's own types, and every value read through them was compared with an
independent typed copy of the game's tables: 11,579 members and the 4,787 editable messages, all equal; for the scene and mission
tables 42,273 more members: 15,900 of the arenas, 18,063 of the stages, 8,310 of the missions, enemy armies, start units and debug
duels, all equal); the bank's format, and that
the game reads messages only through the start table (so sharing is safe; also run in Dolphin); the glyph sets. Known in part: what
many members do (the "What it is" column says what the game's code does with them; a member with a neutral name and label, such as
`unk9` "Byte 09", is one the game is not known to read, or whose use is not known), and how long a text a window can show. The target
modes, skill categories, effects and sub effects, the special attacks' effect kinds, the passive kinds, classes, move kinds and marshal
abilities are named in the grid (a skill card's target mode and sub effect by what they mean for that card: a permanent card's target
mode is who may equip it). The skill card member `unk0` is the level a monster needs to carry the card; its key keeps the old name, so
edits files stay readable.

## Field reference

Generated by `fk_data fields --markdown` (the table in `data/fkd_tables.c`). "Bytes" is the offset in the row (for the views of a larger
record, in the placement, the environment, the light or the arena record); bit-fields name their bits (7 is the most significant bit of
a byte, 15 of a halfword); `s16` is signed, `f32` a float, `rgba` a colour, `u32` a word. Text columns are messages of the bank.


### `monster`: Monsters

The 187 monsters (ids 0 to 0xBA): 0..0xB0 playable, 0xB4..0xB6 the Gods' second forms, the rest cut-scene and title models. Rows: 187 at `0x80175540`; sections `[monster.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `name` | Name | message | text | The monster's name (message 0xB7 + id). |
| `class_id` | Class | +0x00 bits 7-4 | 0 to 15 | High nibble of byte 0: the monster's class, 0 Dragon, 1 Spirit, 2 Beast, 3 Warrior, 4 Fiend, 5 Spellcaster, 6 Machine (its icon is index class + 0xB in the status window). The -Killer passive abilities, the class-bound cards and the class target modes test it. |
| `growth_class` | Growth class | +0x00 bits 3-0 | 0 to 11 | Row of the growth table (12 classes x 20 level groups). |
| `slot_mask` | Model and start bits | +0x01 bits 7-4 | 0 to 15 | Bit 0: the model has a walk animation (set 4), bit 1: it has a special-attack animation (set 3); without the bit the idle animation (set 0) or the basic attack (set 1) plays instead. Bit 2: the monster is owned at the start of challenge mode. |
| `energy` | Energy | +0x01 bits 3-0 | 0 to 12 | Starting energy (action points), 0 to 12. |
| `move_kind` | Move kind | +0x02 bits 7-4 | 0 to 15 | How the unit moves on the map: 0 flying, 1 walking, 2 swimming (a Navy marshal makes swimmers a speed class faster; the Aerial trait sets 0). |
| `speed` | Speed | +0x02 bits 3-0 | 0 to 4 | Map speed class, 0 (fastest) to 4 (slowest). |
| `size_class` | Size class | +0x03 | 0 to 255 | High nibble x unit scale = the unit's radius on the map. |
| `luck` | Luck | +0x04 | 0 to 255 | The luck stat (clamped 0 to 99): the attacker's critical-hit chance, and the target's chance to avoid a hit or a status (luck x 5 in 1,000, x 20 while guarding). The Lucky trait adds 10. |
| `initiative` | Initiative | +0x05 | 0 to 255 | Base of the turn order, copied to the roster entry; lower acts first. |
| `aff.0` | Affinity 0 | +0x06 | 0 to 255 | First of the three affinity values compared with the marshal's. |
| `aff.1` | Affinity 1 | +0x07 | 0 to 255 | Second affinity value. |
| `aff.2` | Affinity 2 | +0x08 | 0 to 255 | Third affinity value. |
| `unk9` | Byte 09 | +0x09 | 0 to 255 | 0 in every monster; nothing is known to read it. |
| `book_order` | Book order | +0x0A | 0 to 255 | Position in the card menu's book order (sort key 0). |
| `alpha_order` | Alphabetical order | +0x0B | 0 to 255 | Position in the card menu's alphabetical order (sort key 1). |
| `fx_module` | Special module | +0x0C (u16) bits 15-4 | 0 to 310, or 4095 (none) | Effect module of the special attack: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none. |
| `fx_arg` | Module argument | +0x0C (u16) bits 3-0 | 0 to 15 | 4-bit argument passed to the effect module. |
| `base_hp` | HP | +0x0E (u16) | 0 to 9999 | Life points at level 1. |
| `base_atk` | ATK | +0x10 (u16) | 0 to 9999 | Attack at level 1. |
| `base_def` | DEF | +0x12 (u16) | 0 to 9999 | Defense at level 1. |
| `size_x` | Size X | +0x14 (u16) | 0 to 65535 | Model width in tenths of a unit. |
| `size_y` | Size Y | +0x16 (u16) | 0 to 65535 | Model height in tenths of a unit. |
| `size_z` | Size Z | +0x18 (u16) | 0 to 65535 | Model depth in tenths of a unit. |
| `anim_win.0.0` | Window A first | +0x1A (u16) | 0 to 65535 | Battle: first animation-frame window {first, last}; the position of the model's frame in it gives how far the monster has moved. |
| `anim_win.0.1` | Window A last | +0x1C (u16) | 0 to 65535 | Last frame of the first window. |
| `anim_win.1.0` | Window B first | +0x1E (u16) | 0 to 65535 | Second window (counts back): first frame. |
| `anim_win.1.1` | Window B last | +0x20 (u16) | 0 to 65535 | Second window: last frame. |
| `pas.req_level` | Passive level | +0x22 | 0 to 99 | The passive ability is active from this level on; 0 = none. |
| `pas.kind` | Passive kind | +0x23 | 0 to 255 | The game's "Battle Art": 0 a status on hit, 1-7 +value attack against class kind - 1 (the -Killer arts), 8 raises the target's initiative value, 9 may drain energy, 10 the attacks cannot be dodged. |
| `pas.value` | Passive value | +0x24 (u16) | 0 to 65535 | Kind 0: high byte the status, low byte its chance or duration; kinds 1-7: the attack bonus. |
| `fx.req_level` | Special level | +0x26 | 0 to 99 | The special attack is usable from this level on; 0 = none. |
| `fx.target_kind` | Special effect kind | +0x27 | 0 to 255 | What the special attack does: 0 damage, 1 combination with the partners in value 2 (they must stand beside the user), 2 heal, 3 status, 4 revive (targets the fallen), 5 ATK, 6 initiative, 7 energy up or down, 8 damage that needs an equipped card with sub effect 2 (otherwise as 0). |
| `fx.target_mode` | Special target mode | +0x28 | 0 to 255 | Which monsters the special attack targets (the same codes as a skill card's target mode). |
| `fx.eff_up` | Special mode | +0x29 | 0 to 255 | Kinds 5-7: nonzero raises the stat, 0 lowers it. Kind 0: 2 subtracts the value, 1 also lowers the target's ATK by value 2. Kind 1: 0 one partner, else two. Kind 3: 0 (or an own target) always lands, else the target may resist. |
| `fx.eff_val` | Special value | +0x2A (u16) | 0 to 65535 | Kinds 0, 1, 8: added to the ATK; kind 2: the heal (value x 100 + level x 50 hundredths of a percent of the maximum HP); kind 3: the status (8 = all); kinds 5-7: the amount. |
| `fx.eff_val2` | Special value 2 | +0x2C (u16) | 0 to 65535 | Kind 0: ATK taken from the target (mode 1); kind 1: the partners' monster ids (low byte, and high byte for a second); kind 3: the status argument (0 cures). |
| `trait.0.req_level` | Trait 0 level | +0x2E | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.0.kind` | Trait 0 kind | +0x2F | 0 to 255 | Trait kind: 0 Swift, 1 Super Stamina (a status at battle start), 2 Status Guard, 3 Magic Craft (attack bonus), 4 Aerial (flies), 5 and 6 the sea monsters' land rules, 7-13 Road, Field, Wasteland, Forest, Mountain, Water and Castle Adept (on that terrain: -10 initiative, +500 ATK and DEF, +1 energy), 14 Night Adept, 15 Lucky (+10 luck), 16-20 magic level 1-5 (the magic cards the monster may carry), 21 Armor (less damage taken). The name shown is the game's description of the kind (message 0x7FE + kind). |
| `trait.0.value` | Trait 0 value | +0x30 (u16) | 0 to 65535 | Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code. |
| `trait.1.req_level` | Trait 1 level | +0x32 | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.1.kind` | Trait 1 kind | +0x33 | 0 to 255 | Trait kind: 0 Swift, 1 Super Stamina (a status at battle start), 2 Status Guard, 3 Magic Craft (attack bonus), 4 Aerial (flies), 5 and 6 the sea monsters' land rules, 7-13 Road, Field, Wasteland, Forest, Mountain, Water and Castle Adept (on that terrain: -10 initiative, +500 ATK and DEF, +1 energy), 14 Night Adept, 15 Lucky (+10 luck), 16-20 magic level 1-5 (the magic cards the monster may carry), 21 Armor (less damage taken). The name shown is the game's description of the kind (message 0x7FE + kind). |
| `trait.1.value` | Trait 1 value | +0x34 (u16) | 0 to 65535 | Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code. |
| `trait.2.req_level` | Trait 2 level | +0x36 | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.2.kind` | Trait 2 kind | +0x37 | 0 to 255 | Trait kind: 0 Swift, 1 Super Stamina (a status at battle start), 2 Status Guard, 3 Magic Craft (attack bonus), 4 Aerial (flies), 5 and 6 the sea monsters' land rules, 7-13 Road, Field, Wasteland, Forest, Mountain, Water and Castle Adept (on that terrain: -10 initiative, +500 ATK and DEF, +1 energy), 14 Night Adept, 15 Lucky (+10 luck), 16-20 magic level 1-5 (the magic cards the monster may carry), 21 Armor (less damage taken). The name shown is the game's description of the kind (message 0x7FE + kind). |
| `trait.2.value` | Trait 2 value | +0x38 (u16) | 0 to 65535 | Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code. |
| `card_number` | Card number | `0x80179092` + id x 2 | 0 to 9999 | Card number (u16 table at 0x80179092). The key to the monster's model and picture: the first monster with a card number owns the record of MONSTER.MRG / PICTURE.MRG, so two monsters with one number share model and picture. 9999 = none. |
| `special1_name` | Special 1 name | message | text | Name of the first special attack (message 0x1AB + id). |
| `special1_desc` | Special 1 text | message | text | Description of the first special attack (0x690 + id, ids up to 0xB6). |
| `special2_name` | Special 2 name | message | text | Name of the second special attack (message 0x266 + id). |
| `special2_desc` | Special 2 text | message | text | Description of the second special attack (0x747 + id, ids up to 0xB6). |
| `trait.0.name` | Trait 0 name | message | text | Name of trait 0 (message 0x321 + id * 3). |
| `trait.1.name` | Trait 1 name | message | text | Name of trait 1 (message 0x321 + id * 3 + 1). |
| `trait.2.name` | Trait 2 name | message | text | Name of trait 2 (message 0x321 + id * 3 + 2). |

### `skill`: Skill cards

The 61 skill and magic cards. Rows: 61 at `0x801788BE`; sections `[skill.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `name` | Name | message | text | The card's name (message 0x552 + id). |
| `unk0` | Level needed | +0x00 | 0 to 255 | The level a monster needs to carry the card; 0 = no monster can. Every original card has 1. |
| `category` | Category | +0x01 bits 7-4 | 0 to 15 | Who may carry the card: 0 a permanent card (equipped, adds its value to ATK), 1-3 anyone (1 healing and revival, 2 other battle items, 3 map use), 4 a transformation item, 5-9 magic of level 1-5 (needs the matching magic trait; adds the user's power). |
| `target_mode` | Target mode | +0x01 bits 3-0 | 0 to 15 | Who the card targets: 0 one own monster, 1 all own, 2 the user, 3 one enemy, 4 all enemies, 5 everyone, 6-12 every monster of class mode - 6 on both sides, 13 every Night Adept on both sides. For a permanent card (category 0): who may equip it, 0 any monster, 1-7 class mode - 1, 8 Spirit or Warrior, 9 the Harpie Ladies, 10 Basic Insect, 11 Kuriboh. |
| `effect` | Effect | +0x02 | 0 to 255 | What the card does in battle: 0 heal (value percent of the maximum HP), 1 revive a fallen monster (half HP), 2 damage (value), 3 status (value the status, value 2 its argument, 0 cures), 4 ATK up (value), 5 ATK and energy down (value, value 2), 6 combination (Polymerization), 7 God summon (value the God). 8-10 are map-use codes with no effect. |
| `sub_effect` | Sub effect | +0x03 | 0 to 255 | Permanent card: 0 a status on hit, 1 certain critical hits against class value 2 (negative: every class), 2 enables a special attack of effect kind 8, 3 the attacks cannot be dodged, 4 +1 energy and +10 luck. Heal: nonzero also cures every status. Damage: 0 adds the status in value 2 (high byte the status, low byte its argument), 6 drains value 2 energy. ATK up: 0 adds a status as damage does, 5 each other own monster gives value 2 percent of its HP to the boost, 6 adds value 2 energy. |
| `value` | Value | +0x04 (u16) | 0 to 65535 | Heal: percent of the maximum HP; damage and ATK cards: the amount (magic cards add the user's power); status: the status (8 = all); God summon: the God's monster id; permanent card: the ATK it adds. |
| `value2` | Value 2 | +0x06 (u16) | 0 to 65535 | The second value of the effect (see Sub effect and Effect). |
| `start_stock` | Start stock | +0x08 (u16) bits 15-15 | 0 to 1 | 1: three of these cards are in the stock of a new game. |
| `price` | Price | +0x08 (u16) bits 14-0 | 0 to 32767 | Shop price in gold. |
| `refill_price` | Refill price | +0x0A (u16) bits 15-3 | 0 to 8191 | Price per use to recharge. |
| `max_uses` | Uses | +0x0A (u16) bits 2-0 | 0 to 7 | Charges of the card. |
| `fx_module` | Effect module | +0x0C (u16) bits 15-4 | 0 to 310, or 4095 (none) | Effect module of the card: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none. |
| `fx_arg` | Module argument | +0x0C (u16) bits 3-0 | 0 to 15 | 4-bit argument passed to the effect module. |

### `marshal`: Marshals

The 57 marshals. Rows: 57 at `0x80177F9E`; sections `[marshal.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `name` | Name | message | text | The marshal's name (message 0x172 + id). |
| `growth_class` | Growth class | +0x00 bits 7-4 | 0 to 9 | Row of the marshal growth table (10 classes). |
| `stat_a` | Stat A | +0x00 bits 3-0 | 0 to 10 | Initial stat A (0 to 10): ATK/DEF bonus row of the affinity table. |
| `stat_b` | Stat B | +0x01 bits 7-4 | 0 to 10 | Initial stat B (0 to 10): HP bonus row. |
| `stat_c` | Stat C | +0x01 bits 3-0 | 0 to 10 | Initial stat C (0 to 10): energy bonus row. |
| `aff.0` | Affinity 0 | +0x02 | 0 to 255 | First affinity value, compared with the monsters'. |
| `aff.1` | Affinity 1 | +0x03 | 0 to 255 | Second affinity value. |
| `aff.2` | Affinity 2 | +0x04 | 0 to 255 | Third affinity value. |
| `unk5` | Byte 05 | +0x05 | 0 to 255 | Not known. |
| `ability_level` | Ability level | +0x06 | 0 to 255 | Level at which the marshal's ability becomes active; 0 = none. |
| `ability` | Ability | +0x07 | 0 to 255 | 0 Navy (swimming monsters a speed class faster), 1 Constructor (facilities cost three quarters while the marshal is in the base), 2 Discount (shop items cost three quarters), 3 Healing (+1 HP per rest tick in a base), 4 Master of the Egyptian Gods (needed for the God summon cards). The name shown is the game's (message 0x29 + ability). |
| `unk8.0` | Byte 08 | +0x08 | 0 to 255 | Not known. |
| `unk8.1` | Byte 09 | +0x09 | 0 to 255 | Not known. |

### `growth`: Monster growth

Level-up growth: 12 classes (a monster's growth class) x 20 groups of five levels. Rows: 240 at `0x801782A0`; sections `[growth.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `min` | Min | +0x00 | 0 to 255 | ATK and DEF grow by a random value in [min, max) per level of the group. |
| `max` | Max | +0x01 | 0 to 255 | Upper end of the random growth (exclusive). |
| `hp` | HP | +0x02 | 0 to 255 | HP grows by hp + the random value when max > min. |
| `unk3` | Byte 3 | +0x03 | 0 to 255 | Not read by the game. It looks like the top of an HP range, but the HP a level gives is hp + a random value below max - min. |
| `energy` | Energy | +0x04 | 0 to 255 | Energy added every fifth level (capped at 12). |

### `exp`: Experience

Experience needed for levels 1 to 100 (monsters and marshals). Rows: 100 at `0x801781D8`; sections `[exp]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `level.<n>` | Experience | +0x00 (u16) | 0 to 65535 | Experience needed for the level (the level is the highest whose threshold is reached). |

### `marshal_growth`: Marshal growth

Marshal growth: per class, the growth period of the three stats. Rows: 10 at `0x80178750`; sections `[marshal_growth.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `period.0` | Stat A | +0x00 | 0 to 255 | Growth period of stat A for the class. |
| `period.1` | Stat B | +0x01 | 0 to 255 | Growth period of stat B. |
| `period.2` | Stat C | +0x02 | 0 to 255 | Growth period of stat C. |

### `affinity`: Affinity bonus

Affinity bonuses: per stat (A = ATK/DEF, B = HP, C = energy) and stat value 0 to 10, the bonus for each of the five buckets. Rows: 33 at `0x8017876E`; sections `[affinity.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `bonus.0` | Bucket 0 | +0x00 (u16) | 0 to 65535 | Bonus when the affinity difference is in the first bucket (closest). |
| `bonus.1` | Bucket 1 | +0x02 (u16) | 0 to 65535 | Second bucket. |
| `bonus.2` | Bucket 2 | +0x04 (u16) | 0 to 65535 | Third bucket. |
| `bonus.3` | Bucket 3 | +0x06 (u16) | 0 to 65535 | Fourth bucket. |
| `bonus.4` | Bucket 4 | +0x08 (u16) | 0 to 65535 | Fifth bucket (farthest). |

### `affinity_thresholds`: Affinity thresholds

The five thresholds that bucket the difference between a monster's and its marshal's affinity values. Rows: 5 at `0x801788B8`; sections `[affinity_thresholds]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `value.<n>` | Threshold | +0x00 | 0 to 255 | Affinity differences are bucketed with these five thresholds. |

### `arena_place`: Scenery

The 20 scenery objects of each of the 20 battle arenas (arena n loads Model/BATTLEnn.MRG; placement i is model slot 0x14 + i). Rows: 400 at `0x8015B230`; sections `[arena.<id>]`, keys `place.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `model_id` | Model | +0x00 (u16) | 0 to 65535 | Model id loaded into model slot 0x14 + the placement's index (from the scene's own model archive); 9999 = no model. |
| `pos.0` | X | +0x02 (s16) | -32768 to 32767 | Position X, whole units (converted to a float). |
| `pos.1` | Y | +0x04 (s16) | -32768 to 32767 | Position Y (height). |
| `pos.2` | Z | +0x06 (s16) | -32768 to 32767 | Position Z. |
| `rot_deg.0` | Rot X | +0x08 (s16) | -32768 to 32767 | Rotation about X in whole degrees. |
| `rot_deg.1` | Rot Y | +0x0A (s16) | -32768 to 32767 | Rotation about Y in whole degrees. |
| `rot_deg.2` | Rot Z | +0x0C (s16) | -32768 to 32767 | Rotation about Z in whole degrees. |
| `flags_e` | Flags E | +0x0E | 0x0 to 0xFF | Visibility per time of day t (0 to 2): bit 2t + 1 shows the object, bit 2t + 2 shows it in one battle of ten (random); bit 0 is the fog flag of time 2 (see Flags F). |
| `flags_f` | Flags F | +0x0F | 0x0 to 0xFF | Bits 6 and 7: the object takes fog at times 0 and 1 (time 2: bit 0 of Flags E); bits 3, 4, 5: it casts shadows at times 0, 1, 2. When any object takes fog (or casts shadows), the arena's fog (shadow) setting is on for every slot. |
| `joint_mask.0` | Mask t0 | +0x10 (u32) | 0 to 0xFFFFFFFF | Time 0: bit n hides part n of the model (its first 32 polygon objects); 0 = the whole model is drawn. |
| `joint_mask.1` | Mask t1 | +0x14 (u32) | 0 to 0xFFFFFFFF | The same for time 1. |
| `joint_mask.2` | Mask t2 | +0x18 (u32) | 0 to 0xFFFFFFFF | The same for time 2. |

### `arena_fog`: Fog

The fog of each arena at its three times of day. Rows: 60 at `0x8015B460`; sections `[arena.<id>]`, keys `env.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `fog_type` | Fog type | +0x00 | 0 to 5 | 0 no fog, 1 linear, 2 exponential, 3 exponential squared, 4 reverse exponential, 5 reverse exponential squared (perspective fog of the graphics chip). Other values leave the previous fog in place. |
| `fog_color` | Fog colour | +0x01 (rgba) | a colour: #RRGGBBAA, or [r, g, b, a] in files | Fog colour, red green blue alpha (alpha is not used). |
| `fog_start` | Fog start | +0x08 (f32) | any finite number | Distance from the camera where the fog starts. |
| `fog_end` | Fog end | +0x0C (f32) | any finite number | Distance where the fog is complete. |

### `arena_light`: Lights

The eight lights of each arena at its three times of day (light slots 0 to 7 of the battle). Rows: 480 at `0x8015B470`; sections `[arena.<id>]`, keys `env.<n>.light.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `flags` | Flags | +0x00 | 0x0 to 0xFF | High nibble: the light type, 0 none, 1 ambient, 2 infinite (a direction), 3 point, 4 point with attenuation, 5 spot, 6 spot with attenuation. Low bits: 1 diffuse, 2 specular, 4 alpha, 8 casts a shadow map. |
| `color` | Colour | +0x01 (rgba) | a colour: #RRGGBBAA, or [r, g, b, a] in files | Light colour, red green blue alpha. |
| `pos.0` | Pos X | +0x08 (f32) | any finite number | Position X (types 2 and up; for an infinite light the direction it shines from). |
| `pos.1` | Pos Y | +0x0C (f32) | any finite number | Position Y. |
| `pos.2` | Pos Z | +0x10 (f32) | any finite number | Position Z. |
| `interest.0` | Target X | +0x14 (f32) | any finite number | Target X: where a spot light (types 5 and 6) points. |
| `interest.1` | Target Y | +0x18 (f32) | any finite number | Target Y. |
| `interest.2` | Target Z | +0x1C (f32) | any finite number | Target Z. |
| `desc.0` | Desc 0 | +0x20 (u32) | a 32-bit word (a float or an integer, by the light's type) | The light's description, six 32-bit words whose meaning depends on the light's type (Flags, high nibble): type 3 (point) ref_br, ref_dist, dist_func; type 5 (spot) cutoff, spot_func, ref_br, ref_dist, dist_func; types 4 and 6 (with attenuation) a0, a1, a2, k0, k1, k2; other types do not read it. The grid shows each word as the row's type reads it (a float or an integer); files keep the raw 32-bit word, and a float written there (1.5) sets the float. The game's tables declare the words as plain 32-bit values because three description types overlap here. |
| `desc.1` | Desc 1 | +0x24 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 1 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.2` | Desc 2 | +0x28 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 2 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.3` | Desc 3 | +0x2C (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 3 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.4` | Desc 4 | +0x30 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 4 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.5` | Desc 5 | +0x34 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 5 of the light's description (see desc.0: its meaning depends on the light's type). |

### `arena_camera`: Battle camera

The battle camera of each arena: the eye positions the three camera cursors step through, the positions each cursor row may use, and the largest camera offset. Rows: 20 at `0x8015B230`; sections `[arena.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `cam_pos_a.0.0.0` | P0 row 0 X | +0x7A0 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.0.0.1` | P0 row 0 Y | +0x7A4 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.0.0.2` | P0 row 0 Z | +0x7A8 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.0.1.0` | P0 row 1 X | +0x7AC (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.0.1.1` | P0 row 1 Y | +0x7B0 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.0.1.2` | P0 row 1 Z | +0x7B4 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.0.2.0` | P0 row 2 X | +0x7B8 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.0.2.1` | P0 row 2 Y | +0x7BC (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.0.2.2` | P0 row 2 Z | +0x7C0 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.1.0.0` | P1 row 0 X | +0x7C4 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.1.0.1` | P1 row 0 Y | +0x7C8 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.1.0.2` | P1 row 0 Z | +0x7CC (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.1.1.0` | P1 row 1 X | +0x7D0 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.1.1.1` | P1 row 1 Y | +0x7D4 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.1.1.2` | P1 row 1 Z | +0x7D8 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.1.2.0` | P1 row 2 X | +0x7DC (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.1.2.1` | P1 row 2 Y | +0x7E0 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.1.2.2` | P1 row 2 Z | +0x7E4 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.2.0.0` | P2 row 0 X | +0x7E8 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.2.0.1` | P2 row 0 Y | +0x7EC (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.2.0.2` | P2 row 0 Z | +0x7F0 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.2.1.0` | P2 row 1 X | +0x7F4 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.2.1.1` | P2 row 1 Y | +0x7F8 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.2.1.2` | P2 row 1 Z | +0x7FC (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.2.2.0` | P2 row 2 X | +0x800 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.2.2.1` | P2 row 2 Y | +0x804 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.2.2.2` | P2 row 2 Z | +0x808 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.3.0.0` | P3 row 0 X | +0x80C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.3.0.1` | P3 row 0 Y | +0x810 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.3.0.2` | P3 row 0 Z | +0x814 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.3.1.0` | P3 row 1 X | +0x818 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.3.1.1` | P3 row 1 Y | +0x81C (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.3.1.2` | P3 row 1 Z | +0x820 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.3.2.0` | P3 row 2 X | +0x824 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.3.2.1` | P3 row 2 Y | +0x828 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.3.2.2` | P3 row 2 Z | +0x82C (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.4.0.0` | P4 row 0 X | +0x830 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.4.0.1` | P4 row 0 Y | +0x834 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.4.0.2` | P4 row 0 Z | +0x838 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.4.1.0` | P4 row 1 X | +0x83C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.4.1.1` | P4 row 1 Y | +0x840 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.4.1.2` | P4 row 1 Z | +0x844 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.4.2.0` | P4 row 2 X | +0x848 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.4.2.1` | P4 row 2 Y | +0x84C (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.4.2.2` | P4 row 2 Z | +0x850 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.5.0.0` | P5 row 0 X | +0x854 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.5.0.1` | P5 row 0 Y | +0x858 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.5.0.2` | P5 row 0 Z | +0x85C (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.5.1.0` | P5 row 1 X | +0x860 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.5.1.1` | P5 row 1 Y | +0x864 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.5.1.2` | P5 row 1 Z | +0x868 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.5.2.0` | P5 row 2 X | +0x86C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.5.2.1` | P5 row 2 Y | +0x870 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.5.2.2` | P5 row 2 Z | +0x874 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.6.0.0` | P6 row 0 X | +0x878 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.6.0.1` | P6 row 0 Y | +0x87C (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.6.0.2` | P6 row 0 Z | +0x880 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.6.1.0` | P6 row 1 X | +0x884 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.6.1.1` | P6 row 1 Y | +0x888 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.6.1.2` | P6 row 1 Z | +0x88C (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.6.2.0` | P6 row 2 X | +0x890 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.6.2.1` | P6 row 2 Y | +0x894 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.6.2.2` | P6 row 2 Z | +0x898 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.7.0.0` | P7 row 0 X | +0x89C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.7.0.1` | P7 row 0 Y | +0x8A0 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.7.0.2` | P7 row 0 Z | +0x8A4 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.7.1.0` | P7 row 1 X | +0x8A8 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.7.1.1` | P7 row 1 Y | +0x8AC (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.7.1.2` | P7 row 1 Z | +0x8B0 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.7.2.0` | P7 row 2 X | +0x8B4 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.7.2.1` | P7 row 2 Y | +0x8B8 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.7.2.2` | P7 row 2 Z | +0x8BC (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.8.0.0` | P8 row 0 X | +0x8C0 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.8.0.1` | P8 row 0 Y | +0x8C4 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.8.0.2` | P8 row 0 Z | +0x8C8 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.8.1.0` | P8 row 1 X | +0x8CC (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.8.1.1` | P8 row 1 Y | +0x8D0 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.8.1.2` | P8 row 1 Z | +0x8D4 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.8.2.0` | P8 row 2 X | +0x8D8 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.8.2.1` | P8 row 2 Y | +0x8DC (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.8.2.2` | P8 row 2 Z | +0x8E0 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.9.0.0` | P9 row 0 X | +0x8E4 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.9.0.1` | P9 row 0 Y | +0x8E8 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.9.0.2` | P9 row 0 Z | +0x8EC (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.9.1.0` | P9 row 1 X | +0x8F0 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.9.1.1` | P9 row 1 Y | +0x8F4 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.9.1.2` | P9 row 1 Z | +0x8F8 (f32) | any finite number | Eye position, Z. |
| `cam_pos_a.9.2.0` | P9 row 2 X | +0x8FC (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_a.9.2.1` | P9 row 2 Y | +0x900 (f32) | any finite number | Eye position, Y. |
| `cam_pos_a.9.2.2` | P9 row 2 Z | +0x904 (f32) | any finite number | Eye position, Z. |
| `cam_pos_b.0.0` | B0 X | +0x908 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_b.0.1` | B0 Y | +0x90C (f32) | any finite number | Eye position, Y. |
| `cam_pos_b.0.2` | B0 Z | +0x910 (f32) | any finite number | Eye position, Z. |
| `cam_pos_b.1.0` | B1 X | +0x914 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_b.1.1` | B1 Y | +0x918 (f32) | any finite number | Eye position, Y. |
| `cam_pos_b.1.2` | B1 Z | +0x91C (f32) | any finite number | Eye position, Z. |
| `cam_pos_b.2.0` | B2 X | +0x920 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_b.2.1` | B2 Y | +0x924 (f32) | any finite number | Eye position, Y. |
| `cam_pos_b.2.2` | B2 Z | +0x928 (f32) | any finite number | Eye position, Z. |
| `cam_pos_b.3.0` | B3 X | +0x92C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_b.3.1` | B3 Y | +0x930 (f32) | any finite number | Eye position, Y. |
| `cam_pos_b.3.2` | B3 Z | +0x934 (f32) | any finite number | Eye position, Z. |
| `cam_pos_b.4.0` | B4 X | +0x938 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_b.4.1` | B4 Y | +0x93C (f32) | any finite number | Eye position, Y. |
| `cam_pos_b.4.2` | B4 Z | +0x940 (f32) | any finite number | Eye position, Z. |
| `cam_pos_c.0.0` | C0 X | +0x944 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_c.0.1` | C0 Y | +0x948 (f32) | any finite number | Eye position, Y. |
| `cam_pos_c.0.2` | C0 Z | +0x94C (f32) | any finite number | Eye position, Z. |
| `cam_pos_c.1.0` | C1 X | +0x950 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_c.1.1` | C1 Y | +0x954 (f32) | any finite number | Eye position, Y. |
| `cam_pos_c.1.2` | C1 Z | +0x958 (f32) | any finite number | Eye position, Z. |
| `cam_pos_c.2.0` | C2 X | +0x95C (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_c.2.1` | C2 Y | +0x960 (f32) | any finite number | Eye position, Y. |
| `cam_pos_c.2.2` | C2 Z | +0x964 (f32) | any finite number | Eye position, Z. |
| `cam_pos_c.3.0` | C3 X | +0x968 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_c.3.1` | C3 Y | +0x96C (f32) | any finite number | Eye position, Y. |
| `cam_pos_c.3.2` | C3 Z | +0x970 (f32) | any finite number | Eye position, Z. |
| `cam_pos_c.4.0` | C4 X | +0x974 (f32) | any finite number | Battle camera eye position, X. |
| `cam_pos_c.4.1` | C4 Y | +0x978 (f32) | any finite number | Eye position, Y. |
| `cam_pos_c.4.2` | C4 Z | +0x97C (f32) | any finite number | Eye position, Z. |
| `cursor_mask.0` | Mask row 0 | +0x980 (u16) | 0x0 to 0xFFFF | Battle camera: bit n set = position n (0 to 9) of cursor 0 is allowed in row 0. |
| `cursor_mask.1` | Mask row 1 | +0x982 (u16) | 0x0 to 0xFFFF | The same for row 1. A battle starts with cursor 0 on position 3 of row 1 (position 2 in arenas 14, 17 and 18) and steps it until it reaches an allowed position: row 1 must allow a position 0 to 9, and some row the start position, or every battle in the arena hangs as it starts. Masks that would hang it are refused; the original masks always pass. |
| `cursor_mask.2` | Mask row 2 | +0x984 (u16) | 0x0 to 0xFFFF | The same for row 2. |
| `cursor_mask_b` | Mask B | +0x986 (u16) | 0x0 to 0xFFFF | Allowed positions 0 to 4 of cursor 1. At least one must be allowed, or moving the cursor hangs the battle. |
| `cursor_mask_c` | Mask C | +0x988 (u16) | 0x0 to 0xFFFF | Allowed positions 0 to 4 of cursor 2. At least one must be allowed, or moving the cursor hangs the battle. |
| `cam_max` | Max offset | +0x98C (f32) | any finite number | Upper limit of the battle camera's offsets. |

### `stage_place`: Scenery

The 20 scenery objects of each of the 27 stages (the maps of the missions; stage n loads Model/LOCALnn.MRG). Rows: 540 at `0x80167170`; sections `[stage.<id>]`, keys `place.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `model_id` | Model | +0x00 (u16) | 0 to 65535 | Model id loaded into model slot 0x14 + the placement's index (from the scene's own model archive); 9999 = no model. |
| `pos.0` | X | +0x02 (s16) | -32768 to 32767 | Position X, whole units (converted to a float). |
| `pos.1` | Y | +0x04 (s16) | -32768 to 32767 | Position Y (height). |
| `pos.2` | Z | +0x06 (s16) | -32768 to 32767 | Position Z. |
| `rot_deg.0` | Rot X | +0x08 (s16) | -32768 to 32767 | Rotation about X in whole degrees. |
| `rot_deg.1` | Rot Y | +0x0A (s16) | -32768 to 32767 | Rotation about Y in whole degrees. |
| `rot_deg.2` | Rot Z | +0x0C (s16) | -32768 to 32767 | Rotation about Z in whole degrees. |
| `flags_e` | Flags E | +0x0E | 0x0 to 0xFF | On the map only bit 1 is read: set, the object is shown (the map never hides one). The other bits have the arenas' meaning and are not read here. |
| `flags_f` | Flags F | +0x0F | 0x0 to 0xFF | On the map: bit 6 the object takes fog, bit 3 it casts shadows (only the time-0 bits are read). |
| `joint_mask.0` | Mask | +0x10 (u32) | 0 to 0xFFFFFFFF | Bit n hides part n of the model (its first 32 polygon objects); 0 = the whole model. The map reads only this first mask. |
| `joint_mask.1` | Mask t1 | +0x14 (u32) | 0 to 0xFFFFFFFF | Not read on the map. |
| `joint_mask.2` | Mask t2 | +0x18 (u32) | 0 to 0xFFFFFFFF | Not read on the map. |

### `stage_fog`: Fog

The fog of each stage at its three times of day. The map blends from one to the next as its clock runs (they start at 07:00, 17:00 and 19:00; the colour and the end distance move to the next one in the last hour, at night the last two hours). Rows: 81 at `0x801673A0`; sections `[stage.<id>]`, keys `env.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `fog_type` | Fog type | +0x00 | 0 to 5 | 0 no fog, 1 linear, 2 exponential, 3 exponential squared, 4 reverse exponential, 5 reverse exponential squared (perspective fog of the graphics chip). Other values leave the previous fog in place. |
| `fog_color` | Fog colour | +0x01 (rgba) | a colour: #RRGGBBAA, or [r, g, b, a] in files | Fog colour, red green blue alpha (alpha is not used). |
| `fog_start` | Fog start | +0x08 (f32) | any finite number | Distance from the camera where the fog starts. |
| `fog_end` | Fog end | +0x0C (f32) | any finite number | Distance where the fog is complete. |

### `stage_light`: Lights

The lights of each stage at its three times of day. The map uses only lights 0, 1 and 2 (ambient, infinite, point) and blends their colour and position, and the point light's ref_br and ref_dist, from one time to the next. Rows: 648 at `0x801673B0`; sections `[stage.<id>]`, keys `env.<n>.light.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `flags` | Flags | +0x00 | 0x0 to 0xFF | On the map the type nibble is not read: lights 0, 1 and 2 are always an ambient, an infinite and a point light, and lights 3 to 7 are not used. Low bits: 1 diffuse, 2 specular, 4 alpha (bit 8, the shadow, is not read). |
| `color` | Colour | +0x01 (rgba) | a colour: #RRGGBBAA, or [r, g, b, a] in files | Light colour, red green blue alpha. |
| `pos.0` | Pos X | +0x08 (f32) | any finite number | Position X (lights 1 and 2: the direction of the infinite light, the place of the point light). |
| `pos.1` | Pos Y | +0x0C (f32) | any finite number | Position Y. |
| `pos.2` | Pos Z | +0x10 (f32) | any finite number | Position Z. |
| `interest.0` | Target X | +0x14 (f32) | any finite number | Not read on the map. |
| `interest.1` | Target Y | +0x18 (f32) | any finite number | Target Y. |
| `interest.2` | Target Z | +0x1C (f32) | any finite number | Target Z. |
| `desc.0` | Desc 0 | +0x20 (u32) | a 32-bit word (a float or an integer, by the light's type) | The light's description, six 32-bit words whose meaning depends on the light's type (Flags, high nibble): type 3 (point) ref_br, ref_dist, dist_func; type 5 (spot) cutoff, spot_func, ref_br, ref_dist, dist_func; types 4 and 6 (with attenuation) a0, a1, a2, k0, k1, k2; other types do not read it. The grid shows each word as the row's type reads it (a float or an integer); files keep the raw 32-bit word, and a float written there (1.5) sets the float. The game's tables declare the words as plain 32-bit values because three description types overlap here. |
| `desc.1` | Desc 1 | +0x24 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 1 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.2` | Desc 2 | +0x28 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 2 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.3` | Desc 3 | +0x2C (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 3 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.4` | Desc 4 | +0x30 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 4 of the light's description (see desc.0: its meaning depends on the light's type). |
| `desc.5` | Desc 5 | +0x34 (u32) | a 32-bit word (a float or an integer, by the light's type) | Word 5 of the light's description (see desc.0: its meaning depends on the light's type). |

### `mission`: Missions

The missions of the three stories: the stage, and which of the player's units may or must go. Rows: 53 at `0x80159118`; sections `[mission.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `stage` | Stage | +0x00 | 0 to 26 | The mission's stage: its map (terrain, scenery, lights and fog of that stage) and its mission script. Changing it plays another stage's map and script. |
| `deploy_max` | Teams | +0x01 | 0 to 10 | How many of the player's units can be sent on the mission (the "n/max" of the unit screen before the mission). |
| `allowed` | Allowed units | +0x02 (u16) | 0x0 to 0xFFFF | Bit n set: the player's unit n may be chosen; the others are greyed out. 0xFFFF = every unit. |
| `required` | Required units | +0x04 (u16) | 0x0 to 0xFFFF | Bit n set: unit n is always sent (marked GO and cannot be taken off). The debug start sends these units (all when 0). |

### `enemy`: Enemy armies

The enemy army of each mission: eight units, each a marshal and three monsters with levels and skill cards. Rows: 424 at `0x8015911E`; sections `[mission.<id>.<id>]`, keys `enemy.<n>.<member>`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `marshal_level` | Marshal level | +0x00 | 0 to 99 | The marshal's level. Both levels of an enemy unit get +30 for every story the player has already cleared. |
| `marshal` | Marshal | +0x01 | 0 to 255 | Marshal (0 to 0x38); 0x39 and up (the game uses 99 and 255) = no unit in this slot: its monsters are not read. |
| `monster.0.level` | M0 level | +0x02 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.0.id` | M0 monster | +0x03 | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.0.skill.0` | M0 card 1 | +0x04 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.0.skill.1` | M0 card 2 | +0x05 | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.0.skill.2` | M0 card 3 | +0x06 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `monster.1.level` | M1 level | +0x07 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.1.id` | M1 monster | +0x08 | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.1.skill.0` | M1 card 1 | +0x09 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.1.skill.1` | M1 card 2 | +0x0A | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.1.skill.2` | M1 card 3 | +0x0B | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `monster.2.level` | M2 level | +0x0C | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.2.id` | M2 monster | +0x0D | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.2.skill.0` | M2 card 1 | +0x0E | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.2.skill.1` | M2 card 2 | +0x0F | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.2.skill.2` | M2 card 3 | +0x10 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |

### `start_unit`: Start units

The player's ten units at the start of each story (unit n is formation n; its monsters become the player's). Rows: 30 at `0x8015B000`; sections `[start_unit.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `marshal_level` | Marshal level | +0x00 | 0 to 99 | The marshal's level at the start of the story (the monster levels get +30 per story already cleared when a further story starts). |
| `marshal` | Marshal | +0x01 | 0 to 255 | Marshal (0 to 0x38); 0x39 and up (the game uses 99 and 255) = no unit in this slot: its monsters are not read. |
| `monster.0.level` | M0 level | +0x02 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.0.id` | M0 monster | +0x03 | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.0.skill.0` | M0 card 1 | +0x04 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.0.skill.1` | M0 card 2 | +0x05 | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.0.skill.2` | M0 card 3 | +0x06 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `monster.1.level` | M1 level | +0x07 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.1.id` | M1 monster | +0x08 | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.1.skill.0` | M1 card 1 | +0x09 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.1.skill.1` | M1 card 2 | +0x0A | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.1.skill.2` | M1 card 3 | +0x0B | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `monster.2.level` | M2 level | +0x0C | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `monster.2.id` | M2 monster | +0x0D | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `monster.2.skill.0` | M2 card 1 | +0x0E | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `monster.2.skill.1` | M2 card 2 | +0x0F | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `monster.2.skill.2` | M2 card 3 | +0x10 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |

### `debug_duel`: Debug duels

The duels of the debug menu (set 0 offers entries 0 to 6, set 1 entries 0 to 9): an opponent unit and two debug values. Not reachable in normal play. Rows: 20 at `0x8015AE80`; sections `[debug_duel.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `scene_arg` | Scene value | +0x00 | 0 to 18 | The duel's battle arena (written to debug variable 3 of the scene state before the duel). Arena 19 has no camera positions and hangs the battle; there is no arena 20 or above. A mod's own arena (19 taken over, 20 to 49, New arenas tab, or one of a mod it requires) is taken too, for a mod folder only ("Units with new monsters"). |
| `variant` | Variant | +0x01 | 0 to 2 | Written as the battle variant (0 to 2; the time of day). |
| `foe.marshal_level` | Marshal level | +0x02 | 0 to 99 | The opponent marshal's level. |
| `foe.marshal` | Marshal | +0x03 | 0 to 255 | Marshal (0 to 0x38); 0x39 and up (the game uses 99 and 255) = no unit in this slot: its monsters are not read. |
| `foe.monster.0.level` | M0 level | +0x04 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `foe.monster.0.id` | M0 monster | +0x05 | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `foe.monster.0.skill.0` | M0 card 1 | +0x06 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `foe.monster.0.skill.1` | M0 card 2 | +0x07 | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `foe.monster.0.skill.2` | M0 card 3 | +0x08 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `foe.monster.1.level` | M1 level | +0x09 | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `foe.monster.1.id` | M1 monster | +0x0A | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `foe.monster.1.skill.0` | M1 card 1 | +0x0B | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `foe.monster.1.skill.1` | M1 card 2 | +0x0C | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `foe.monster.1.skill.2` | M1 card 3 | +0x0D | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |
| `foe.monster.2.level` | M2 level | +0x0E | 0 to 99 | The monster's level (it is built with the level-up rolls of its growth class). |
| `foe.monster.2.id` | M2 monster | +0x0F | 0 to 176, or 255 (none) | Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal. |
| `foe.monster.2.skill.0` | M2 card 1 | +0x10 | 0 to 60, or 255 (none) | Equipped skill card (0 to 0x3C), 255 = none. Its uses are set to the card's full charges. |
| `foe.monster.2.skill.1` | M2 card 2 | +0x11 | 0 to 60, or 255 (none) | Second equipped skill card, 255 = none. |
| `foe.monster.2.skill.2` | M2 card 3 | +0x12 | 0 to 60, or 255 (none) | Third equipped skill card, 255 = none. |

### `mission_count`: Mission counts (read-only)

How many missions each story has (22, 21, 10). Not editable: the mission arrays have exactly that many records, one story's right after the other's, and each story has that many mission scripts on the disc, so a larger count would read the next story's missions and a smaller one cuts the story short. Shown for reference. Rows: 3 at `0x8015AFFC`; not written to or read from edits files.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `count.<n>` | Missions | +0x00 | 0 to 255 | Missions of the story. |

## Tested

* `fk_data roundtrip`: all 4,791 messages go through the notation and back unchanged; no original value fails its range check, and every
  value's text in the editor reads back as the same bits; a dump of every table and message (54,832 entries) applied to a fresh copy
  changes nothing and the rebuilt `main.dol` is byte-identical; the same dump applied to a `main.dol` whose table bytes were all cleared
  (28,145 non-zero bytes) gives the original `main.dol` back byte for byte; the three text layouts are each built and read back (in
  place: 111 bytes of `main.dol` differ; in order; shared) with every message exactly as set.
* Every value read through the descriptors equals an independent typed copy of the game's tables, name by name: 11,579 members of the
  card tables, 4,787 messages, and 42,273 members of the scene and mission tables (arenas 15,900, stages 18,063, missions, enemy armies,
  start units and debug duels 8,310); the mission counts read 22, 21 and 10.
* An edit of a monster's attack and name, a skill card's value and a dialogue line: the patched image passes `fk_isotool verify`
  (179 files identical, `main.dol` changed), and `fk_data diff` of the image against the disc lists exactly those four changes. The
  tab's `.fkp` and the command line's are byte-identical, and so are the images written from them by the tab and by `fk_data`.
* An edit of a stage's fog colour and a light position, an arena's largest camera offset, a mission's team count, an enemy monster and
  a start unit's level: the patched image passes `fk_isotool verify` (179 files identical, `main.dol` changed: 11 bytes in 6 places),
  `fk_data diff` lists exactly those six changes, the image made from the `.fkp` equals the one written directly, and the tab's
  `.fkp` and image (the same edits imported) equal `fk_data`'s byte for byte.
* In Dolphin: a patched image with all 187 monster names, 40 long special-attack texts (enough to need the shared layout), the title's
  PUSH START (full-width) and the battle words MISS, GUARD and CRITICAL!! changed: the title shows the new PUSH START text and the
  attract battle the new GUARD word, read from a bank written with sharing. A patched image with the morning sun of arena 1
  (`[arena.1] env.0.light.1.color = [255, 0, 0, 255]`) and the attract battle steered to that arena and time: the battle is lit red,
  the unpatched image's normal.
* The tab through its test hooks (no clicks): values, refusals, enums typed by name, names, undo and redo, find, filter, the changes
  list, export, revert all, import, wide text, the dump, text that does not fit (Add to patch refused), Add to patch and the Patch tab's
  `.fkp`, patched image and verify; for the scene and mission tables: every view's row count, the id filter, floats (refusals of text
  and of numbers that are not finite 32-bit floats), colours in all their forms, masks, a light's description words read by its type
  (and read again when the type changes), monster names typed for ids, `none`, the read-only mission counts, undo and redo, the changes
  list and Go to, export, revert all and import, Add to patch, `.fkp`, image and verify.
* Not done by a person: real clicks and keys in the grid (Up/Down/Tab, right-click menus, the colour picker), the native file dialogs.

## Extending it

* A 3D preview of an arena or stage beside its tables (placements, lights and fog as the game shows them).
* Shops and prices of the bases (they are in the mission scripts: the Scripts tab edits them).
* A preview of a message in the game's own font (the font is in `main.dol` at `0x80148EBC`), with the windows' real widths.
* Names for the debug duels' values.
* New monsters, missions, stages and messages need larger tables than the game has: not possible by editing `main.dol` in place. They
  go into a mod folder instead: the New monsters tab, Scripts' **New mission**, the Stages tab (README, "Making a mod").

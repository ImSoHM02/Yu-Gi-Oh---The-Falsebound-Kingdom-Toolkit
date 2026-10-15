# The game's tables and text: reading, editing and patching them (`fk_data`, the Text & Data tab)

Most of what makes a monster, a skill card or a marshal what it is lives in the game's program file, `main.dol`: base stats, growth,
traits, passive abilities, special attacks, prices, card numbers, and all 4,791 messages of the game (names, descriptions, dialogue,
menu words). The Text & Data tab of `fk_toolkit` and its command-line twin `fk_data` read these from your own disc image, let you
change them, and write the changed `main.dol` into a patched copy of the image or an `.fkp` patch, as the Scripts tab does for
mission scripts. The edits themselves travel as a small text file that names every value it changes.

The engine is plain C (`data/fkd_core.c`, `fkd_tables.c`, `fkd_toml.c`; `data/fkd.h`); `fk_data` is the command-line tool
(`data/fk_data.c`) and the tab is `data/data_tab.cpp`.

## Quick start

    fk_data dump <iso> -o game_data.toml                     every value and message (your own reference: it is the game's content)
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
which puts the edited `main.dol` in the Patch tab's list. Its budget line shows how much of the text region the edits use.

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

All addresses are those of the USA `main.dol`; a `main.dol` with another section layout is refused. Multi-byte values are big-endian and
bit-fields are counted from the most significant bit, as the game reads them. Every member has one name, used in the files, the grid's
tooltips and the reference below; arrays and nested records are numbered from 0, so `trait.1.kind` is the second trait's kind. Members whose meaning is not known keep a neutral name (`unk9`, "Byte 09"): they can
be edited, but nobody knows yet what that does. The ranges are what the game's code tolerates where that is known (levels 0 to 99,
growth class 0 to 11, speed 0 to 4, energy 0 to 12, HP/ATK/DEF 0 to 9999, `fx_module` 0 to 310 or 4095); elsewhere the member's width.
Every original value lies inside them.

**Not in this version**: the arena and stage tables (lights, fog, camera, scenery placements: floats and joint masks that need their
own editor), the mission tables and start units, shops, the event scripts, the card number of the blank card `0xBB`, adding monsters
(the tables have fixed sizes) and adding messages. See "Extending it".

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

* Sections are `[table.id]` (`[growth.class.group]`, `[affinity.stat.value]`; `[exp]` and `[affinity_thresholds]` have the row in the
  key). Keys are member names; an array sets consecutive members (`anim_win.0 = [5, 9]`, `level = [100 values]`).
* Numbers are decimal or `0x..`; `true`/`false` are 1 and 0. Strings take `\n` (the newline glyph), `\"`, `\\`; a `[` in a string is
  the bracket character (the `[n]` notation is the editor's, not the file's). A message the string form cannot hold exactly is written
  as an array of glyph codes.
* Importing is all or nothing: a file with any error changes nothing, and every error names its line ("line 7: base_atk = 99999 is out
  of range (0 to 9999)"). A value equal to the original removes an edit. Sections of the arena and stage tables are skipped with a
  warning.
* `fk_data dump` writes the same format for everything (every member of every row and every message), so a dump applied again changes
  nothing.

## Patching

The edited `main.dol` replaces the disc's in place: same size, same place, every section where it was; the toolkit never grows or
moves it. In the Patch tab's list and on the `fk_isotool` command line it is named `&&systemdata/main.dol` (it is not a file of the
disc's file table; `main.dol` works too). The patched image and the `.fkp` patch are written by the same code as every other
replacement; `fk_isotool verify` (and the Patch tab's Verify) compare `main.dol` too ("changed: &&systemdata/main.dol ... (N bytes
differ in M places)") and accept a patched copy whose `main.dol` is not the retail one. An `.fkp` built from the edits carries only the
changed bytes; it is checked against the receiver's retail `main.dol` (SHA-1) before it is applied.

## Notes on what is certain

Certain: every offset, width and bit position (they are the game's own types, and every value read through them was compared with an
independent typed copy of the game's tables: 11,579 members and the 4,787 editable messages, all equal); the bank's format, and that
the game reads messages only through the start table (so sharing is safe; also run in Dolphin); the glyph sets. Known in part: what
many members do (the "What it is" column says what the game's code does with them as far as it has been read; `unk*` members are
unknown), the target modes, skill categories and effects (some values named), how long a text a window can show.

## Field reference

Generated by `fk_data fields --markdown` (the table in `data/fkd_tables.c`). "Bytes" is the offset in the row; bit-fields name their
bits (7 is the most significant bit of a byte, 15 of a halfword). Text columns are messages of the bank.

### `monster`: Monsters

The 187 monsters (ids 0 to 0xBA): 0..0xB0 playable, 0xB4..0xB6 the Gods' second forms, the rest cut-scene and title models. Rows: 187, 58 bytes each at `0x80175540`; sections `[monster.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `name` | Name | message | text | The monster's name (message 0xB7 + id). |
| `unk0_hi` | Icon class | +0x00 bits 7-4 | 0 to 15 | High nibble of byte 0: the monster's icon class (icon index - 0xB, drawn in the status window); passive abilities 1-7 give a bonus against a class. |
| `growth_class` | Growth class | +0x00 bits 3-0 | 0 to 11 | Row of the growth table (12 classes x 20 level groups). |
| `slot_mask` | Slot mask | +0x01 bits 7-4 | 0 to 15 | Bit n set: usable in unit slot n. Bit 2: the monster is given at the start of challenge mode. |
| `energy` | Energy | +0x01 bits 3-0 | 0 to 12 | Starting energy (action points), 0 to 12. |
| `move_kind` | Move kind | +0x02 bits 7-4 | 0 to 15 | Movement kind on the map. |
| `speed` | Speed | +0x02 bits 3-0 | 0 to 4 | Map speed class, 0 to 4. |
| `size_class` | Size class | +0x03 | 0 to 255 | High nibble x unit scale = the unit's radius on the map. |
| `unk4` | Byte 04 | +0x04 | 0 to 255 | Copied to a battle stat (clamped 0 to 99); meaning not known. |
| `unk5` | Byte 05 | +0x05 | 0 to 255 | Copied to the roster entry; meaning not known. |
| `aff.0` | Affinity 0 | +0x06 | 0 to 255 | First of the three affinity values compared with the marshal's. |
| `aff.1` | Affinity 1 | +0x07 | 0 to 255 | Second affinity value. |
| `aff.2` | Affinity 2 | +0x08 | 0 to 255 | Third affinity value. |
| `unk9` | Byte 09 | +0x09 | 0 to 255 | Not known. |
| `unkA` | Byte 0A | +0x0A | 0 to 255 | Used by the card screens. |
| `unkB` | Byte 0B | +0x0B | 0 to 255 | Used by the card screens (list number). |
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
| `pas.kind` | Passive kind | +0x23 | 0 to 255 | 0 status effect on hit, 1-7 attack bonus against icon class kind - 1, 8 raises the target's initiative value, 9 may drain energy. |
| `pas.value` | Passive value | +0x24 (u16) | 0 to 65535 | Value of the passive ability. |
| `fx.req_level` | Special level | +0x26 | 0 to 99 | The special attack is usable from this level on; 0 = none. |
| `fx.target_kind` | Special target kind | +0x27 | 0 to 255 | 4 = the special attack uses the second target filter. |
| `fx.target_mode` | Special target mode | +0x28 | 0 to 255 | Which monsters the special attack targets (the same codes as a skill card's target mode). |
| `fx.eff_up` | Special raises | +0x29 | 0 to 255 | Nonzero: the special effect adds its value to the target's stat; 0: subtracts. |
| `fx.eff_val` | Special value | +0x2A (u16) | 0 to 65535 | First value of the special effect. |
| `fx.eff_val2` | Special value 2 | +0x2C (u16) | 0 to 65535 | Second value of the special effect. |
| `trait.0.req_level` | Trait 0 level | +0x2E | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.0.kind` | Trait 0 kind | +0x2F | 0 to 255 | Trait kind. Seen: 0 speed -1, 1 status at battle start, 2 immune, 3 attack bonus, 4 move kind reset, 5 and 6 terrain tests, 7-13 bonus on terrain 0-6, 14 night bonus, 15 critical +10, 0x15 reduced damage taken. The name shown is the game's description of the kind (message 0x7FE + kind). |
| `trait.0.value` | Trait 0 value | +0x30 (u16) | 0 to 65535 | Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code. |
| `trait.1.req_level` | Trait 1 level | +0x32 | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.1.kind` | Trait 1 kind | +0x33 | 0 to 255 | Trait kind. Seen: 0 speed -1, 1 status at battle start, 2 immune, 3 attack bonus, 4 move kind reset, 5 and 6 terrain tests, 7-13 bonus on terrain 0-6, 14 night bonus, 15 critical +10, 0x15 reduced damage taken. The name shown is the game's description of the kind (message 0x7FE + kind). |
| `trait.1.value` | Trait 1 value | +0x34 (u16) | 0 to 65535 | Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code. |
| `trait.2.req_level` | Trait 2 level | +0x36 | 0 to 99 | The trait is active once the monster has reached this level; 0 = no trait. |
| `trait.2.kind` | Trait 2 kind | +0x37 | 0 to 255 | Trait kind. Seen: 0 speed -1, 1 status at battle start, 2 immune, 3 attack bonus, 4 move kind reset, 5 and 6 terrain tests, 7-13 bonus on terrain 0-6, 14 night bonus, 15 critical +10, 0x15 reduced damage taken. The name shown is the game's description of the kind (message 0x7FE + kind). |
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

The 61 skill and magic cards. Rows: 61, 14 bytes each at `0x801788BE`; sections `[skill.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `name` | Name | message | text | The card's name (message 0x552 + id). |
| `unk0` | Byte 00 | +0x00 | 0 to 255 | Not known. |
| `category` | Category | +0x01 bits 7-4 | 0 to 15 | 0 = permanent stat card (adds its value to ATK), 5-9 = usable attack cards that add the user's power, others usable items. |
| `target_mode` | Target mode | +0x01 bits 3-0 | 0 to 15 | Which monsters the card targets (0-13, shared with the special attacks). |
| `effect` | Effect | +0x02 | 0 to 255 | 0 heal %, 1 revive, 3 status related, 6 combination, ... |
| `sub_effect` | Sub effect | +0x03 | 0 to 255 | 4 grants +1 speed and +10 to a battle stat. |
| `value` | Value | +0x04 (u16) | 0 to 65535 | Percentage or stat amount. |
| `value2` | Value 2 | +0x06 (u16) | 0 to 65535 | Second value. |
| `start_stock` | Start stock | +0x08 (u16) bits 15-15 | 0 to 1 | 1: three of these cards are in the stock of a new game. |
| `price` | Price | +0x08 (u16) bits 14-0 | 0 to 32767 | Shop price in gold. |
| `refill_price` | Refill price | +0x0A (u16) bits 15-3 | 0 to 8191 | Price per use to recharge. |
| `max_uses` | Uses | +0x0A (u16) bits 2-0 | 0 to 7 | Charges of the card. |
| `fx_module` | Effect module | +0x0C (u16) bits 15-4 | 0 to 310, or 4095 (none) | Effect module of the card: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none. |
| `fx_arg` | Module argument | +0x0C (u16) bits 3-0 | 0 to 15 | 4-bit argument passed to the effect module. |

### `marshal`: Marshals

The 57 marshals. Rows: 57, 10 bytes each at `0x80177F9E`; sections `[marshal.<id>]`.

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
| `ability` | Ability | +0x07 | 0 to 255 | Ability kind (4 is a special case in the battle code). |
| `unk8.0` | Byte 08 | +0x08 | 0 to 255 | Not known. |
| `unk8.1` | Byte 09 | +0x09 | 0 to 255 | Not known. |

### `growth`: Monster growth

Level-up growth: 12 classes (a monster's growth class) x 20 groups of five levels. Rows: 240, 5 bytes each at `0x801782A0`; sections `[growth.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `min` | Min | +0x00 | 0 to 255 | ATK and DEF grow by a random value in [min, max) per level of the group. |
| `max` | Max | +0x01 | 0 to 255 | Upper end of the random growth (exclusive). |
| `hp` | HP | +0x02 | 0 to 255 | HP grows by hp + the random value when max > min. |
| `unk3` | Byte 3 | +0x03 | 0 to 255 | Not known. |
| `energy` | Energy | +0x04 | 0 to 255 | Energy added every fifth level (capped at 12). |

### `exp`: Experience

Experience needed for levels 1 to 100 (monsters and marshals). Rows: 100, 2 bytes each at `0x801781D8`; sections `[exp]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `level.<n>` | Experience | +0x00 (u16) | 0 to 65535 | Experience needed for the level (the level is the highest whose threshold is reached). |

### `marshal_growth`: Marshal growth

Marshal growth: per class, the growth period of the three stats. Rows: 10, 3 bytes each at `0x80178750`; sections `[marshal_growth.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `period.0` | Stat A | +0x00 | 0 to 255 | Growth period of stat A for the class. |
| `period.1` | Stat B | +0x01 | 0 to 255 | Growth period of stat B. |
| `period.2` | Stat C | +0x02 | 0 to 255 | Growth period of stat C. |

### `affinity`: Affinity bonus

Affinity bonuses: per stat (A = ATK/DEF, B = HP, C = energy) and stat value 0 to 10, the bonus for each of the five buckets. Rows: 33, 10 bytes each at `0x8017876E`; sections `[affinity.<id>.<id>]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `bonus.0` | Bucket 0 | +0x00 (u16) | 0 to 65535 | Bonus when the affinity difference is in the first bucket (closest). |
| `bonus.1` | Bucket 1 | +0x02 (u16) | 0 to 65535 | Second bucket. |
| `bonus.2` | Bucket 2 | +0x04 (u16) | 0 to 65535 | Third bucket. |
| `bonus.3` | Bucket 3 | +0x06 (u16) | 0 to 65535 | Fourth bucket. |
| `bonus.4` | Bucket 4 | +0x08 (u16) | 0 to 65535 | Fifth bucket (farthest). |

### `affinity_thresholds`: Affinity thresholds

The five thresholds that bucket the difference between a monster's and its marshal's affinity values. Rows: 5, 1 bytes each at `0x801788B8`; sections `[affinity_thresholds]`.

| Member | Column | Bytes | Range | What it is |
|---|---|---|---|---|
| `value.<n>` | Threshold | +0x00 | 0 to 255 | Affinity differences are bucketed with these five thresholds. |

## Tested

* `fk_data roundtrip`: all 4,791 messages go through the notation and back unchanged; no original value fails its range check; a dump
  of every table and message (16,366 entries) applied to a fresh copy changes nothing and the rebuilt `main.dol` is byte-identical;
  the three text layouts are each built and read back (in place: 111 bytes of `main.dol` differ; in order; shared) with every message
  exactly as set.
* Every value read through the descriptors (11,579 table members and 4,787 messages) equals an independent typed copy of the game's
  tables, name by name.
* An edit of a monster's attack and name, a skill card's value and a dialogue line: the patched image passes `fk_isotool verify`
  (179 files identical, `main.dol` changed), and `fk_data diff` of the image against the disc lists exactly those four changes. The
  tab's `.fkp` and the command line's are byte-identical, and so are the images written from them by the tab and by `fk_data`.
* In Dolphin: a patched image with all 187 monster names, 40 long special-attack texts (enough to need the shared layout), the title's
  PUSH START (full-width) and the battle words MISS, GUARD and CRITICAL!! changed: the title shows the new PUSH START text and the
  attract battle the new GUARD word, read from a bank written with sharing.
* The tab through its test hooks (no clicks): values, refusals, enums typed by name, names, undo and redo, find, filter, the changes
  list, export, revert all, import, wide text, the dump, text that does not fit (Add to patch refused), Add to patch and the Patch tab's
  `.fkp`, patched image and verify.
* Not done by a person: real clicks and keys in the grid (Up/Down/Tab, right-click menus), the native file dialogs.

## Extending it

* The arena and stage tables (scenery placements, lights, fog, the battle camera) with an editor for floats and joint masks, ideally
  with a 3D preview.
* The mission tables (three arrays of 22, 21 and 10 at `0x80159118`, `0x80159D4C`, `0x8015A8F4`) and the start units (`0x8015B000`),
  the enemy armies and their levels.
* Shops and prices of the bases (they are in the mission scripts: the Scripts tab edits them).
* A preview of a message in the game's own font (the font is in `main.dol` at `0x80148EBC`), with the windows' real widths.
* Names for more enum values as their meanings are read from the code (move kinds, icon classes, marshal abilities, skill effects).
* New monsters and new messages need larger tables than the game has: not possible by editing `main.dol` in place.

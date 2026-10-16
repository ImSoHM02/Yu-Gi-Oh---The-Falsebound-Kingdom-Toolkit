# Mission scripts: reading, editing and building them (`fk_script`)

The game's missions are small programs. Each of the 56 mission files (`y01..y23` for Yugi, `s01..s22` for Seto, `j01..j11` for Joey, all `.lsc`,
exactly 0x4130 bytes) holds a header, eight bases, sixteen starting units and 1,024 command slots of 16 bytes. The commands run dialogues, give
monsters, move the camera, spawn enemy squads, start battles and test what has happened. `fk_script` turns a mission file into text you can read
and edit, builds the text back into a file, and checks that the game can run the result. Nothing in it needs the game to run, and the edited file
goes into a patched disc copy or an `.fkp` patch with `fk_isotool` or the Patch tab. Everything here comes from reading the game's own script
interpreters (the map scene's and the story hub's).

The engine is plain C (`script/`, no Aurora); `fk_script` is the command line tool, `fks_core` the library the Scripts tab of the toolkit links.

## Quick start

    fk_script list <iso>                                    the 56 scripts of the disc
    fk_script dump <iso> --script y01 -o y01.txt            disassemble (names and message texts come from the disc's main.dol)
    ... edit y01.txt ...
    fk_script build y01.txt -o y01.lsc --iso <iso>          assemble and check; the file is only written when there are no errors
    fk_script check y01.lsc                                 check a built file (or a text file) again; --strict also lists unreachable code
    fk_isotool patch --disc <iso> --file y01.lsc=y01.lsc --out <new.iso>                    a patched disc copy (for an emulator or a console)
    fk_isotool make-patch --disc <iso> --file y01.lsc=y01.lsc --out y01.fkp                a small patch file that carries only what is new
    fk_script hexdump <iso> --script y01 --annotate -o y01_bytes.txt                       the file as a hex editor shows it, every byte explained
    fk_script bytediff <iso> y01.txt --script y01                                         the bytes an edit changes, with file and disc offsets

`--iso` is only needed for names and message texts. A script dumped without it has numbers and no comments, and assembles the same.
`fk_script dump <iso> --script all -o <dir>` writes all 56. `--no-raw` leaves out the original-bytes comments (below), `--no-comments` leaves out
slot numbers, names and message texts. `fk_script roundtrip <iso>` dumps and rebuilds every script on the disc and compares the bytes (56 of 56
identical). Game data stays yours: do not share the dumps (they contain the game's message texts); share an `.fkp` patch made with
`fk_isotool make-patch` instead of a patched disc.

## The Scripts tab

`fk_toolkit` has a **Scripts** tab that does all of the above in a window: a list of the 56 scripts (story, map, first win condition), the
disassembly in a code editor (one document with a free caret, selections, clipboard, undo, indent and comment keys, colours, line and slot
numbers in the gutter, squiggles under lines with problems, Ctrl+click on a label to jump to it, optional completion of command names,
argument names, labels and the game's names), a check that runs as you type with a clickable message list, an insert menu built from the
opcode table, Find and Replace (Ctrl+F, Ctrl+H; Find also in the bytes) and Go to a line or offset (Ctrl+G), a lookup of the game's message
texts and names, Build, Save text, Save .lsc, Revert, Undo and a list of the changes against the disc's version. **Add to patch** puts the built file in the Patch tab's list, which writes a patched image
or an `.fkp` file. The toolkit's `README.md` ("Scripts tab") describes it.

## The text format

A dump looks like this (long lines shortened):

    .header day_sounds=1 mission=1 start=1,8,0 end=3,23,59 h08=3 prices=500,500,300,400,200,200,300 h10=0
    .node 0 owner=enemy unk1=2 kind=1 facility_a=none facility_b=none value=700 unk6=255 chance=0 shop=0x11,0x13,0x1B pad=00,00,00,00,00 tag=1
    ...
    .reward skills=0x1B,0x11,0x11
    ; win condition 1: "Yugi's forces free MAKHAD."
    .messages win=0x0A64,none,none lose=0x0A65,0x0A66,none
    .place 0 tag=0,0 mode=base base=1 x=0 z=0
    ...
    .entry hub=L0071 map=L0100 tail=00,00,00,5a

    .code
        marker             mode=0                                    ; 0000  ;~ 4c6b0000 001a2d3e 20320d0a 33373a28
        skip                                                         ; 0001  ;~ ffffffff ffff3135 636f6d6d 616e6473
        ...
    L0100:
        marker             mode=4                                    ; 0100
        if_unit_down       side=player unit=55 taken=L0285 not_taken=next ; 0101  marshal: Yugi
        if_base_owner      base=3 owner=player taken=L0150 not_taken=next ; 0106
        ...
    L0150:
        marker             mode=9                                    ; 0150
        if_base_owner      base=2 owner=player taken=return not_taken=next ; 0151
        dialogue           msg=0x0A78 slot=1 kind=marshal face=8     ; 0155  "As we free the nearby villages..."

**Lines.** One line is one command slot (opcode 41 `enemy_squad` takes two). `name=value` arguments in any order, separated by spaces; lists
inside a value use commas. `;` starts a comment. A label is a name followed by a colon at the start of a line (`L0100:` is what the dump writes;
letters, digits, `_` and `.`), and may stand alone. The assembler places the command lines one after the other from slot 0, so you can insert and
delete lines freely: every jump, call and entry point is a label and is resolved at the end. `.org N` moves to slot N (it cannot go back) and
`.space N` leaves N empty slots; the dump writes `.space` only for empty slots inside the used area.

**Values.** Numbers are decimal (`30`) or hex (`0x1E`); signed ones (coordinates) may be negative. Where a value has well-known names the name works
instead of the number (`dir=in`, `owner=player`, `kind=marshal`, `slot=clear`, `mode=start_unit`, `marshal=any`, `msg=keep`, `base`/`map`, `none`;
the reference below lists them). Monsters, marshals and skill cards can also be written as the game's own name in quotes (`id="Silver Fang"`,
`mon0="Blue-Eyes Ultimate Dragon"`): the name is looked up in the disc's text bank (needs `--iso`; capitals, spaces and punctuation do not matter;
an ambiguous name is refused). Branch targets are a label, `next` (0, carry on), `return` (0xFFFF), `@N` (slot N) or a raw file offset. A
missing argument is an error, except `taken`/`not_taken`/`win`/`lose` (`next`), `lvN`/`popup`/`marshal_level` (0) and the arguments whose "none"
is 0xFF (`none`).

**The original bytes (`;~`).** Almost every command in the game's files has bytes that no opcode reads, and they are not zero: the authoring tool
left pieces of its own memory there (file names, float bit patterns). To rebuild a script byte for byte the dump keeps them in a `;~` comment at
the end of the line (the whole record in hex). The assembler takes only the bytes the opcode does not use from it. Leave them alone, or delete
them: the bytes become zero and the script runs the same (`fk_script roundtrip` checks both ways). New lines you write have none.

**Directives.** `.header`: `day_sounds` (1 = play the dawn and dusk cues at 06:15 and 18:45), `mission` (the number in its story; not read), `start`
and `end` as day,hour,minute (the clock runs from start to end: the TIME LIMIT gauge), `prices` (seven facility prices in gold, multiples of 10),
`h08`, `h10` (unknown). `.node N` (N = 0..7, the eight bases; the stage decides where they stand): `owner` (`player`, `enemy`, `other` = the
third party, `none`), `kind` (1 = headquarters), `facility_a`/`facility_b` (kinds 1..7, `none`), `value` (gold, multiple of 10), `chance` (percent
chance of the base's random event), `shop` (up to three skill cards on sale), `unk1`, `unk6`, `pad`, `tag` (bytes nothing reads), and for base 7
`reward` instead of `tag`: the **gold the mission pays** on a win (the game reads that byte, x10, for opcode 39). `.reward skills=a,b,c` is the
three skill cards a win gives. `.messages win=a,b,c lose=a,b,c` are the text bank ids of the briefing's win and lose conditions (`none` = unused).
`.place N` (N = side * 8 + unit, 16 of them): where each unit starts: `mode=base base=B` (inside base B) or `mode=map x= z=` (on the map; other modes =
unused). `.entry hub=L map=L tail=..`: see "How a script runs". `.code` starts the commands.

## How a script runs

The file is read by two interpreters that share one context (the next command, the call stack, 16 flag bytes). The **story hub** runs it first, on the
map of the campaign between missions, and the **map scene** carries on from the same place once the mission starts.

* **Hub part.** The first time the hub is entered for a mission it starts at slot 0 with mode 0. A `marker` sets the script mode; a `skip`
  is a section end. At mode 2 a skip is where the hub stops: it opens the card menu once and waits for the player (START begins the mission).
  That position is the `hub=` entry point: when the hub is entered again it resumes there without replaying the intro. The hub only knows
  opcodes 12, 13, 14, 22, 25, 27, 28, 30, 31, 35, 36, 37, 38, 40, 43 and 64 (marked "map and hub" below); any other opcode in the hub part makes
  the hub wait forever, and `fk_script check` says so.
* **Map part.** The map scene continues after that skip. The section behind the marker of mode 3 sets the mission up (enemy AI, camera, fade, the
  briefing `popup`) and ends with a `goto` to the marker of **mode 4**. From there the script is a polling loop: one condition after the other, each
  `taken=<block>` calling a block of commands; the loop ends in a `skip`, which at mode 4 jumps back to the `map=` entry point (the mode 4 marker).
  Markers of mode 4 and up change nothing; they head the blocks. In each frame the map scene runs commands one after the other until one
  waits (dialogue, fade, wait, popup, camera moves, a battle, the loop's `skip`, ...). Markers, `goto`,
  `set_flag` and every condition (with its call) run in the same frame, so a loop made only of them never gives the frame back and the game
  freezes: a jump or call to its own slot is an error in `check`.
* **Markers in blocks called from the set-up part.** A marker sets the mode only while the mode is below 4, and the set-up part runs in mode 3.
  So a block that the set-up part calls must have **no marker, or `marker mode=3`**: a `marker mode=40` there makes the mode 40 for the rest of
  the mission, the mode 4 marker no longer resets it, and the main loop's `skip` (which jumps back only in mode 4) runs on into the block
  after it instead of looping (tested with the new block placed right after the loop: the block ran a second time at once, then reached its
  `return` with no call open). `check` warns about both lines.
  Blocks called from the main loop (mode 4) can carry any marker.
* **Calls.** A condition has two targets. `next` carries on with the next command, `return` pops the call stack, anything else **calls** that label:
  the address after the condition is pushed and the block runs until `return` (opcode 30) pops it. `return_all` (31) drops the whole stack and
  returns to the first call site. `goto` jumps and pushes nothing. The stack holds **four** return addresses; a fifth open call overwrites script
  flags 0 and 1, and `check` reports it as an error.
* **Flags.** 16 flag bytes (`set_flag`, `if_flag`), zero at the start. The original scripts use them as "this event has happened" switches. The
  map starts with the flags at zero; a block that must happen once sets a flag at its top and tests it first. Flags 1 to 4 and 9 are used in y01.
* **Empty slots hang.** An empty record does nothing and the interpreter waits on it forever, so every block has to end in `return`, `return_all`,
  `goto` or `end_mission`, and the file must not run off the end of the code into the empty slots. `check` follows the control flow from the entry
  points (hub part, then map part) and reports a path that reaches an empty slot, an unknown record or the hub-only limit above.
* **Unconditional call.** There is no opcode that always calls a block. `call target=<label>` is an assembler form of opcode 63 with the same target
  for both outcomes, which calls the block whatever the answer is. The dump prints such a command as `call`.

Free space: a file has 1,024 slots; the originals use at most 305 of them (the rest is zero), so a new block fits after the last command and nothing
before it moves. `check` prints the count ("201 of 1024 command slots used"). **Binary view**: a script edited by hand in a hex editor (no
assembler) hooks a block in by overwriting one existing command with a `call` (opcode 63, both targets the new block's offset
`0x130 + 16 * slot`), writing the new block into free slots behind the last command, starting it with the replaced command and ending it with
`return`. With the assembler none of that is needed: insert the `call` line (or a condition with `taken=<label>`) where you want it, put the
block anywhere, and the labels are fixed for you. Everything that points into the file (`hub=`, `map=`, every target) is a label, so the position
of a block never matters; the only fixed rule is that the game starts the map part **three slots before** the `map=` entry on the debug and
challenge path (the briefing popup, the window opening and the `goto`), so keep those three commands in front of the mode 4 marker.

## Worked example: a recruitment event after a base is captured

Goal: when the player takes base 2 of mission 1, an ally speaks and a monster joins, **once**, and **only on a later playthrough** (after any story
has been cleared: the same idea as the super bosses of the last missions). The original script already handles capturing base 3 (slots 106 and
150 in `fk_script dump <iso> --script y01`): the main loop tests the owner and calls a block that starts with a once-only flag. The new event
copies that pattern.

1. In the polling loop (after the line `if_base_owner base=3 owner=player ...`) add one line. It calls the new block when base 2 belongs to the
   player (owner `player` = 0):

       if_base_owner      base=2 owner=player taken=RECRUIT not_taken=next

2. At the end of the file add the block (labels can be anything; `marker mode=40` is the usual block header, any mode of 4 or more is the same):

       ; ---- new: recruitment event ----
       RECRUIT:
           marker             mode=40
           if_flag            flag=14 value=1 taken=return not_taken=next     ; done already: back to the loop
           if_story_cleared   taken=next not_taken=return                     ; first playthrough: back to the loop
           set_flag           flag=14 value=1                                 ; from here on only once
           map_windows        mode=close                                      ; hide the map HUD for the dialogue
           load_model         kind=marshal id=5                               ; Mako's model and portrait
           wait               frames=0                                        ; wait until the loader is done
           dialogue           msg=0x0B20 slot=2 kind=marshal face=5           ; "I heard you were fighting, ..."
           dialogue           msg=0x0B21 slot=0 kind=marshal face=55          ; Yugi: "Thanks!"
           dialogue           msg=keep slot=clear kind=marshal face=255       ; close the windows
           give               mode=monster id="Blue-Eyes White Dragon (Azrael)" level=5 popup=1
           map_windows        mode=open
           return

   `if_story_cleared` (opcode 63) is true when any of the three stories has been completed on the save (`GameData.story_clear`); its two targets
   are the usual `taken` (yes) and `not_taken` (no). A first playthrough therefore returns at the second line. The two messages are borrowed from
   mission 5 (Mako joins Yugi); `msg=` takes any id of the game's text bank (the tools read the text bank and do not change it, so a script reuses
   the game's existing lines). The portrait of a speaker only shows when its model has been loaded with `load_model` (and the
   loader waited for with `wait frames=0`); the hub intro of y01 does that for Shimon and Yugi, the example does it for Mako.

3. `fk_script build y01.txt -o y01.lsc --iso <iso> --strict` reports 0 errors and 0 warnings (the new block uses 13 slots).
4. Put the file in a patched disc copy: `fk_isotool patch --disc <iso> --file y01.lsc=y01.lsc --out recruit.iso` (or add it to the Patch tab's
   list from the Scripts tab), start it, choose NEW GAME and STORY with a save in which one story is cleared, take base 2.

**Tested.** The same edit with the test changed to what can be reached from a fresh game was run in the game (into mission 1's map scene): with the hook on base 1 (the player's own headquarters, true at once) and the story test inverted
(`taken=return not_taken=next`), the event fires at the first loop pass: the briefing closes, Mako's portrait and "I heard you were fighting, so I
thought I'd lend you a hand!" appear, Yugi answers "Thanks!", and the window "Blue-Eyes White Dragon (Azrael) has joined your army!" shows. With
the story test as written above (later playthrough only) and the same hook, a fresh game shows nothing: the map scene opens normally. Not played:
base 2 actually captured, and a save with a cleared story.

## Worked example in the editor: a gift when the first map opens

The same kind of event as above, done step by step in the toolkit's Scripts tab, and inserted in the **middle** of `y01` instead of at the
end: when the map of mission 1 opens, before Shimon's first line, Mako greets Yugi and Blue-Eyes White Dragon (Azrael) joins the army, but
only if the player does not own it yet (so a retry does not give it again, see "Editing tips" in the toolkit's `README.md`). The new lines
push every later command back by one or eleven slots; every jump, call and entry point that pointed at them is a label and moves with them.

1. **Open** the disc image (**Open ISO...**), go to the **Scripts** tab and pick `y01.lsc` in the list. Leave **Autocomplete** ticked.
2. **Find the spot.** The call goes into the map's set-up part, right after the screen fades in: **Ctrl+F** `fade_black` (the second match),
   or **Ctrl+G** `:124` (line 124, slot 78: `fade_black dir=in frames=30`). Press **End**, then **Enter**: a new line with the same indentation.
3. **Type the call with Autocomplete.** Type `if_monster_o`: the list offers `if_monster_owned`; **Enter** takes it. Type a space and `mo`:
   the list offers the argument `monster`; **Tab** writes `monster=`. Type `"Blue-Eyes White Dragon (A` (the closing quote appears by
   itself): the list offers `"Blue-Eyes White Dragon (Azrael)"`, **Enter** takes it. Type ` tak`, **Tab** (`taken=`, and the list now offers the
   labels and `next`), `ne`, **Enter**; then ` not_taken=MOD_WELCOME`. The line is

       if_monster_owned monster="Blue-Eyes White Dragon (Azrael)" taken=next not_taken=MOD_WELCOME

   The check panel now shows one error (the label `MOD_WELCOME` does not exist yet), with a red squiggle under the line. (Instead of typing,
   **Insert command...** > Conditions > `if_monster_owned` puts a template there with the first value selected.)
4. **Add the block** after a line that ends a block: **Ctrl+G** `:161` (the `skip` that ends the main loop, slot 114 now that one line went
   in above). **End**, **Enter**, **Shift+Tab** (a label starts at the line's start), type `MOD_WELCOME:` and **Enter** (the next line is
   indented for you). Then type the block, one command per line (Esc closes the list when you do not want an item; a space never accepts
   one):

       MOD_WELCOME:
           load_model kind=marshal id=5                                    ; Mako's model and portrait
           wait frames=0                                                   ; until the loader is done
           dialogue msg=0x0B20 slot=2 kind=marshal face=5                  ; Mako
           dialogue msg=0x0B21 slot=0 kind=marshal face=55                 ; Yugi
           dialogue msg=keep slot=clear kind=marshal face=255              ; close the windows
           sound id=0x8700
           sound id=0x8701
           give mode=monster id="Blue-Eyes White Dragon (Azrael)" level=5 popup=1
           wait frames=10
           return

   Do not press Enter after `return`: the next line is the label `L0114:` of the castle lord's block. The two messages are lines the game
   already has (Mako joining Yugi in a later mission). This block is called from the set-up part, so it has no `marker` ("How a script runs").
5. **Check.** The panel says `316 of 1024 command slots used, 0 error(s), 0 warning(s)`; the header says OK. **Ctrl+click** `MOD_WELCOME` in
   the call: the caret jumps to the block; **Alt+Left** (or **Back**) returns. **Build** runs the full check once more.
6. **See what moved.** **Changes...** lists the 12 new lines. **View: Bytes** marks every changed byte and **Changes as bytes...** lists
   them: the commands behind the call moved, and 28 references were rewritten (the `map=` entry point in the header, the `goto` that ends
   the set-up part and 26 jump and call targets), each with its file and disc offset.
7. **Save text...** keeps your work (`y01.txt`; **Open text...** loads it again later). **Save .lsc...** writes the built file.
8. **Add to patch**, then in the **Patch** tab write a **.fkp patch file...** (680 bytes: share this) and a **Patched ISO...** to play.
9. **In the game:** NEW GAME, STORY, Yugi; after Team Make Up and START BATTLE, when the map fades in: Mako's portrait and her line, Yugi's
   "Thanks!", a jingle and "Blue-Eyes White Dragon (Azrael) has joined your army!", then Shimon's briefing and the rest of the mission as on
   the original disc. A retry of the mission does not give the monster again (the owned test).

**Tested.** A test run types exactly these steps into the editor (keys and characters through the toolkit's test hooks, Autocomplete on);
the saved `.lsc` is byte for byte the file of the same edit built with `fk_script build` (SHA-1 `3064d0cadd78b78d809498fe1c750579590bd1bf`),
whose patched image was played to the end of mission 1 (the gift once, in the place above, and every later event). The `;~` bytes of the
existing lines stay with them; the new lines have none, as in a text-file edit.

## The bytes (`fk_script hexdump`, `bytediff`, the Bytes view)

The command names of the text format are this tool's own; the game reads only bytes. To explain a script or a mod to someone who uses a hex
editor (HxD) or a disassembler instead, use the file's own numbers. They are given the way HxD shows them: hexadecimal, upper case, 0-based,
16 bytes per row. "Offset in the file" is what HxD shows on the extracted `y01.lsc`; "offset in the disc image" (ISO offset) is what it
shows on the whole image: **disc offset = file offset + where the file starts in the image** (`y01.lsc` starts at `0x56FFA4A0` of the USA
image; `fk_script hexdump` prints it). Every script starts at a multiple of 16 in the image, so a row of the file is a row of the image too.
A patched image can place an edited file elsewhere: ISO offsets are those of the image you opened.

| Offset (hex) | Bytes | Content (text form) |
|---|---|---|
| `0000` | 1 | day sounds (`.header day_sounds`) |
| `0001` | 1 | mission number (`mission`) |
| `0002`-`0004` | 3 | start day, hour, minute (`start`) |
| `0005`-`0007` | 3 | end day, hour, minute (`end`) |
| `0008` | 1 | `h08` |
| `0009`-`000F` | 7 | facility prices / 10 (`prices`) |
| `0010` | 1 | `h10` |
| `0011` + N * `11` | 17 | base N (`.node N`): owner, unk1, kind, facility a, facility b, value / 10, unk6, chance, 3 shop cards, 5 pad bytes, tag |
| `0098` | 1 | the last byte of base 7: the gold a win pays / 10 (`.node 7 ... reward`) |
| `0099`-`009B` | 3 | the three reward skill cards (`.reward skills`), FF = none |
| `009C`-`00A1` | 2 each | win condition messages 1-3 (`.messages win`), 16-bit, FFFF = none |
| `00A2`-`00A7` | 2 each | lose condition messages 1-3 (`.messages lose`) |
| `00A8` + P * 8 | 8 | unit placement P (`.place P`): tag a, tag b, mode, base, x (s16), z (s16) |
| `0128`, `012A` | 2 each | hub and map entry points (`.entry hub`, `map`): file offsets of a slot |
| `012C`-`012F` | 4 | `tail` (always `00 00 00 5A`) |
| `0130` + N * `10` | 16 | command slot N (N = 0 to 1023): byte +00 kind, +01 opcode, +02..+0F arguments |

In a slot, byte +00 is the record kind: `00` a command (byte +01 is its opcode: 35 = `0x23` is `give`), `4C` a marker (byte +01 is always
`6B` in the original files, the mode is the 16-bit value at +02), `FF` a section end (`skip`; the original files start it with five `FF`).
16 zero bytes are an empty slot. Arguments are at the byte offsets of the opcode reference below ("Byte"); 16-bit values are big-endian
(high byte first: message `0x0A64` is the bytes `0A 64`). A branch target or entry point is the **file offset of a slot**, `0x130 + slot *
0x10` (slot 100 is `07 70`); `00 00` = carry on, `FF FF` = return. `enemy_squad` (41 = `0x29`) uses two slots: its second slot holds
`lv2` at +00, the third monster at +01 and its skill cards at +02..+04. The other bytes of a slot are not read: the original files have leftovers of the authoring
tool there (text such as `15commands`, float bit patterns), so leave them or write anything. In all 56 originals the base tag bytes are the
base number + 1 (bases 0-6) and the placement tags are the side (0 player, 1 enemy) and the placement number; nothing reads them.

**`fk_script hexdump <iso> --script y01`** prints the file as rows (`00000090  11 13 1B 00 00 00 00 00 78 1B 11 11 0A 64 FF FF  ....`).
`--annotate` adds the layout at the top, the command of each slot after its row and one line per field under it (`+09  1B  reward card 1
= 0x1B (Monster Reborn)`; `+NN` is the position in the row); runs of empty slots are folded into one line (`00001440  ... 0x2CF0 bytes of 00
up to 0000412F: empty slots 305-1023`). `--iso-offsets` prints offsets in the disc image. A built `.lsc` or a text file works too (`--iso`
for names and the disc offset, `--script` when the file name is not the script's). `-o` writes a file. The listing holds every byte of the
file, so it can be shared with people who do not have the tool: the rows rebuild the file exactly (checked for all 56 scripts).

**`fk_script bytediff <original> <new>`** lists the bytes that differ, one row per field (a whole slot when its command changed):

    y01.lsc 0x0099 (ISO 0x56FFA539): 1B -> 2A  reward card 1: 0x1B (Monster Reborn) -> 0x2A (Polymerization)
    y01.lsc 0x009A (ISO 0x56FFA53A): 11 -> 1B  reward card 2: 0x11 (Blue Medicine) -> 0x1B (Monster Reborn)
    y01.lsc 0x009B (ISO 0x56FFA53B): 11 -> FF  reward card 3: 0x11 (Blue Medicine) -> 0xFF (none)

`<original>` is a disc image (with `--script`), an `.lsc` or a text file; `<new>` an `.lsc` or a text file (assembled first). A change
that inserts or deletes lines moves every later slot and every target behind it: the listing then says which original slots moved and by how
much, and shows each rewritten slot with its old and new bytes. Applying such an edit in a hex editor means rewriting all of those slots;
the assembler does it for you.

The **Bytes view** of the Scripts tab (`README.md`) shows the same: the build of the text as rows, the fields in colour, the meaning of a
byte on hover, the selection synced with the text, the changes against the disc's file, and the two exports.

## Checks (`fk_script build` and `check`)

Errors stop the build (the game would hang, crash or read outside its data); warnings only report.

| Check | Level |
|---|---|
| file size 0x4130; every argument fits its width; unknown arguments, missing arguments, unknown commands, duplicate or unknown labels; more commands than slots | error |
| branch target not on a command boundary, before the first or past the last slot, or on an empty slot, an unknown record or the data half of `enemy_squad`; `goto` to 0; a jump or a call to its own slot (the game freezes) | error |
| base number above 7, flag above 15, unit above 7, side above 2; message id past the text bank; skill card (give) out of range; start unit above 9; formation above 9 | error |
| a path from the hub part reaches an opcode the hub does not know; a path reaches an empty slot, an unknown record or runs off the end of the file | error |
| a fifth nested call (the stack holds four) | error |
| entry point not a command, or the map entry in the first three slots | error |
| monster, marshal or skill id outside its table; percent above 100; hour or minute out of range; end time not after the start time; `give` with level 0 or above 99 | warning |
| `fade_*` with 0 frames (a division by zero in the game) | warning |
| `dialogue kind` above 1 (the game reads an uninitialised portrait group) | warning |
| `return` or `return_all` with no call open | warning |
| a marker of mode 5 or more reached while the mode is still below 4 (a block with a marker called from the set-up part), and a `skip` of the map part reached in such a mode (it runs on instead of returning to the `map=` entry) | warning |
| `if_marshal_has` and `if_unit_near` with the quirks of "Conditions that misbehave" below | warning |
| `--strict`: command ranges that no entry point reaches (the originals have a few leftovers) | note |

The 56 original scripts pass with 0 errors; the one warning is real (`S07` command 43, below).

## Conditions that misbehave

Most conditions are `if the test holds call taken, else call not_taken` (0 = carry on). Three are not, in the interpreter as shipped:

* `if_story_cleared` (63) stores the "no" target first (`w2`) and the "yes" target second (`w4`). The text format hides that: `taken` is yes.
* `if_marshal_has` (61): with `taken` = 0 the test is ignored and `not_taken` always runs. With `taken` set and `not_taken` = 0, a true test calls the
  block and then steps over **its first command** (the two scripts that use it, `S12` and `y09`, start the block with a marker). With both set a
  true test calls both. Use it as `taken=<block starting with a marker> not_taken=next`, or avoid it: a flag set by a block, or `if_monster_owned`.
* `if_unit_near` (54) with `taken` = 0: the command steps once per matching unit and still runs `not_taken` afterwards. With `taken` set it behaves.
  `S07` command 43 has `taken` = 0 and `not_taken` = 0 (a test with no effect except stepping over commands when its marshal stands there).

## Notes on what is certain

Every opcode and argument below comes from the two interpreters; the argument names are mine. **Certain** (read from the code, several also
seen working in the game): `event`, `fade_*`, `set_flag`, `goto`, `return`, `return_all`, `wait`, `dialogue` (window slot, portrait group and
face), `give`/`remove` (all three modes), `load_model`, `map_windows`, `enemy_squad`, `end_mission`, `sound`, `popup`, `camera_*`, and all
conditions (their tests and their targets). **Read but not understood in full**: `dialogue slot` (0 is the lower window, 1 and 2 the upper ones, seen
on screen for 0 and 2), `enemy_ai kind`/`state`/`target` (kinds 0 and 1 in the originals; the game's unit AI state), `unit_place` (modes and the
walk-to target), `set_facilities` (the 0..6 numbering), `copy_hp`, `damage_unit` (no script uses it), `clock_back`, the header's `h08`/`h10`, a node's
`unk1`/`unk6`, and what the three marker/skip modes 0 and 1 sections are for (they are empty in every original). Message ids are indexes into the game's
text bank (monster names are `id + 0xB7`, marshal names `0x172 + id`, skill cards `0x552 + id`).

## Opcode reference

Generated by `fk_script ops --markdown` (the table in `script/fks_ops.c`). "map and hub" opcodes run in both interpreters. Argument "byte" is the
offset in the 16-byte command (the first two bytes are the kind and the opcode); `u16` and `s16` are big-endian halfwords. "names" are the
words that stand for a value in the text.

### Not opcodes: `marker`, `skip`, `raw`, `call`

* `marker mode=N`: kind 0x4C, the halfword at byte 2. Sets the script mode while it is below 4 (hub: always). Block header otherwise.
* `skip`: kind 0xFF, a section end. In the hub at mode 2 it waits for START; in the map at mode 4 it returns to the `map=` entry point; otherwise it
  carries on.
* `raw <32 hex digits>`: one record as it is. The dump writes it for a record the table does not know (it would hang the interpreter if reached).
* `call target=<label>`: see above.

### 12 `event` (map and hub)

play event script (cut-scene) number group*10000 + number, wait until it ends.

| Argument | Byte | Meaning |
|---|---|---|
| `group` | 2 (u16) | event script category |
| `number` | 4 (u16) | number within the category |

### 13 `fade_black` (map and hub)

fade the screen to black (dir out) or back (dir in) in `frames` frames; waits.

| Argument | Byte | Meaning |
|---|---|---|
| `dir` | 2 | 0 = fade out to black, 1 = fade back in; names: out=0, in=1 |
| `frames` | 3 | duration; the step is 128 / frames, so 0 is a division by zero |

### 14 `fade_white` (map and hub)

the same fade to white.

| Argument | Byte | Meaning |
|---|---|---|
| `dir` | 2 | 0 = fade out to white, 1 = fade back in; names: out=0, in=1 |
| `frames` | 3 | duration; 0 is a division by zero |

### 15 `nop15`

does nothing.

### 16 `nop16`

does nothing.

### 17 `nop17`

does nothing.

### 18 `set_flag_random`

flag = random number from 0 to max.

| Argument | Byte | Meaning |
|---|---|---|
| `flag` | 2 | script flag 0..15 |
| `max` | 3 | inclusive upper bound |

### 19 `clock_back`

set the mission clock back by day/hour/minute; the end time stays where it is, so the time limit gauge gains that much.

| Argument | Byte | Meaning |
|---|---|---|
| `day` | 2 |  |
| `hour` | 3 |  |
| `minute` | 4 |  |

### 20 `damage_unit`

reduce the HP of the three monsters of a unit by a percentage of their maximum (never below 1); no script on the disc uses it.

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | army slot's side; names: player=0, enemy=1, base=2 |
| `unit` | 3 | army slot index |
| `percent` | 4 |  |

### 21 `damage_base`

reduce the HP of every unit garrisoned in a base by a percentage of its maximum (never below 1).

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 2 |  |
| `percent` | 3 |  |

### 22 `dialogue` (map and hub)

show message `msg` in dialogue window `slot` with a portrait and wait until the window is done.

| Argument | Byte | Meaning |
|---|---|---|
| `msg` | 2 (u16) | text bank message id; keep (0xFFFF) continues the text already open; names: keep=65535 |
| `slot` | 4 | dialogue window 0..2; 3 or more clears all windows; names: clear=3 |
| `kind` | 5 | portrait group: 0 marshal, 1 monster (any other value is an uninitialised read in the game); names: marshal=0, monster=1 |
| `face` | 6 (u16) | portrait: marshal or monster id by `kind`; 0xFF or more = no portrait |

### 23 `camera_base`

move the map camera to a base in `frames` frames; waits.

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 8 |  |
| `frames` | 9 |  |

### 24 `camera_point`

move the map camera to a point in `frames` frames; waits.

| Argument | Byte | Meaning |
|---|---|---|
| `x` | 2 (s16) |  |
| `y` | 4 (s16) |  |
| `z` | 6 (s16) |  |
| `frames` | 14 |  |

### 25 `wait` (map and hub)

wait `frames` frames (30 per second); 0 waits until the loader is idle.

| Argument | Byte | Meaning |
|---|---|---|
| `frames` | 2 (u16) |  |

### 26 `popup`

open a popup and wait until the player closes it (mode 0: the briefing with the win and lose conditions of the file's header).

| Argument | Byte | Meaning |
|---|---|---|
| `mode` | 2 (u16) | 0 = mission briefing, other = reward page |

### 27 `goto` (map and hub)

continue at another command (nothing is pushed).

| Argument | Byte | Meaning |
|---|---|---|
| `target` | 2 (u16) | where the script continues (a jump, nothing is pushed) |

### 28 `set_flag` (map and hub)

script flag = value.

| Argument | Byte | Meaning |
|---|---|---|
| `flag` | 2 | script flag 0..15 |
| `value` | 3 |  |

### 29 `set_facilities`

set the two facility slots of a base (value 0..6 gives facility kind value+1, anything above 6 clears the slot).

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 2 |  |
| `a` | 3 | first slot |
| `b` | 4 | second slot |

### 30 `return` (map and hub)

go back to the command after the call that brought the script here (pops one level of the call stack).

### 31 `return_all` (map and hub)

go back to the command after the outermost call (the whole call stack is dropped).

### 32 `battle_marshal`

start a battle when the player's unit led by `marshal` is met by the enemy unit; afterwards `win` or `lose` is called. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `marshal` | 3 | player marshal id |
| `enemy` | 5 | enemy unit index |
| `win` | 6 (u16) | called when the player wins the battle (next = carry on, return = pop the call stack) |
| `lose` | 8 (u16) | called when the player does not win (loses or draws) |

### 33 `battle_point`

start a battle when a player unit comes within `radius` of a point (enemy unit placed there); afterwards `win` or `lose` is called. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `x` | 2 (s16) |  |
| `z` | 4 (s16) |  |
| `radius` | 6 (u16) | reach added to the unit's own radius |
| `enemy` | 10 | enemy unit index |
| `arena` | 11 | battle arena; 0xFF takes it from the terrain; names: terrain=255 |
| `win` | 12 (u16) | called when the player wins the battle (next = carry on, return = pop the call stack) |
| `lose` | 14 (u16) | called when the player does not win (loses or draws) |

### 34 `battle_base`

start a battle at a base between the first unit garrisoned there and the enemy unit; afterwards `win` or `lose` is called. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 2 |  |
| `enemy` | 4 | enemy unit index |
| `win` | 6 (u16) | called when the player wins the battle (next = carry on, return = pop the call stack) |
| `lose` | 8 (u16) | called when the player does not win (loses or draws) |

### 35 `give` (map and hub)

give the player something: a monster (created at `level`), a skill card, or the story's start unit number `id`.

| Argument | Byte | Meaning |
|---|---|---|
| `mode` | 4 | 0 monster, 1 skill card, 2 start unit; names: monster=0, skill=1, start_unit=2 |
| `id` | 2 (u16) | monster id, skill id or start unit index by mode |
| `level` | 5 | monster level (mode 0) |
| `popup` | 6 | nonzero shows the 'obtained' window (mode 0) |

### 36 `remove` (map and hub)

take a marshal out of the army (and lock it), or a monster out of every formation (and clear its owned flag).

| Argument | Byte | Meaning |
|---|---|---|
| `kind` | 2 | 0 marshal, other monster; names: marshal=0, monster=1 |
| `id` | 3 | marshal or monster id |

### 37 `icon_show` (map and hub)

show location icon `icon` on the hub's story map.

| Argument | Byte | Meaning |
|---|---|---|
| `icon` | 2 | 0..19 |

### 38 `icon_hide` (map and hub)

hide location icon `icon` on the hub's story map.

| Argument | Byte | Meaning |
|---|---|---|
| `icon` | 2 | 0..19 |

### 39 `end_mission`

end the mission: lost (result 0) or won (gold and up to three skill cards from the header, then back to the hub).

| Argument | Byte | Meaning |
|---|---|---|
| `result` | 2 | 0 lost, nonzero won; names: lost=0, won=1 |

### 40 `map_windows` (map and hub)

close (nonzero) or open (0) the map scene's windows and gauges; close before a dialogue, open after it.

| Argument | Byte | Meaning |
|---|---|---|
| `mode` | 2 | nonzero closes the windows, 0 opens them; names: open=0, close=1 |

### 41 `enemy_squad`

an enemy unit appears: marshal and up to three monsters with levels and skill cards (spans two command slots).

| Argument | Byte | Meaning |
|---|---|---|
| `unit` | 3 | enemy unit index |
| `marshal` | 5 | marshal id (0x39 = no marshal); names: none=57, none=255 |
| `marshal_level` | 4 |  |
| `mon0` | 7 | first monster (0xFF none); names: none=255 |
| `lv0` | 6 | its level |
| `sk0a` | 8 | names: none=255 |
| `sk0b` | 9 | names: none=255 |
| `sk0c` | 10 | names: none=255 |
| `mon1` | 12 | second monster; names: none=255 |
| `lv1` | 11 |  |
| `sk1a` | 13 | names: none=255 |
| `sk1b` | 14 | names: none=255 |
| `sk1c` | 15 | names: none=255 |
| `mon2` | 17 | third monster; names: none=255 |
| `lv2` | 16 | (first byte of the second slot) |
| `sk2a` | 18 | names: none=255 |
| `sk2b` | 19 | names: none=255 |
| `sk2c` | 20 | names: none=255 |

### 42 `unit_from_formation`

a player unit appears from formation `formation` of `side` (the formation's marshal and monsters).

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | formation list (0 = the player's); names: player=0, enemy=1, base=2 |
| `unit` | 3 | map unit index |
| `formation` | 4 | formation index 0..9 |

### 43 `load_model` (map and hub)

load the model of a marshal or monster so that it can be shown.

| Argument | Byte | Meaning |
|---|---|---|
| `kind` | 4 | 0 marshal, other monster; names: marshal=0, monster=1 |
| `id` | 2 (u16) | marshal or monster id |

### 44 `unit_on`

switch a map unit on (counts it).

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | names: player=0, enemy=1, base=2 |
| `unit` | 3 |  |

### 45 `unit_place`

put a unit into a base, or onto the map at a point heading for another unit.

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | names: player=0, enemy=1, base=2 |
| `unit` | 3 |  |
| `mode` | 4 | 0 into `base`, other onto the map at x,z; names: base=0, map=1 |
| `base` | 5 | mode 0 |
| `x` | 6 (s16) | mode 1 |
| `z` | 8 (s16) | mode 1 |
| `target_side` | 10 | mode 1: unit it walks towards; names: player=0, enemy=1, base=2 |
| `target_unit` | 11 |  |

### 46 `unit_remove`

remove a map unit.

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | names: player=0, enemy=1, base=2 |
| `unit` | 3 |  |

### 47 `enemy_ai`

set the computer behaviour of an enemy unit.

| Argument | Byte | Meaning |
|---|---|---|
| `unit` | 2 | enemy unit index |
| `kind` | 3 | behaviour kind |
| `state` | 4 | 0 = walking to a base, else chasing a unit |
| `target` | 5 | base or unit index |

### 48 `if_midnight`

test: the mission clock reads exactly 00:00:00. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `taken` | 2 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 4 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 49 `if_time_up`

test: the clock reads exactly the end time of the header (the time limit is up). Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `taken` | 2 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 4 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 50 `if_base_owner`

test: the base belongs to `owner`. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 2 |  |
| `owner` | 3 | 0 player, 1 enemy, 2 third party; names: player=0, enemy=1, base=2 |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 51 `if_battle_at_base`

test: a battle is running at this base. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `base` | 6 |  |
| `taken` | 2 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 4 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 52 `if_flag`

test: script flag equals value. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `flag` | 2 |  |
| `value` | 3 |  |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 53 `if_battle_between`

test: the battle that just started is between this player marshal and this enemy unit (any = 0xFF matches all). Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `marshal` | 3 | names: any=255 |
| `enemy` | 5 | names: any=255 |
| `taken` | 6 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 8 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 54 `if_unit_near`

test: a unit of `side` (led by `marshal`, or any) is within `radius` of a point. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `x` | 2 (s16) |  |
| `z` | 4 (s16) |  |
| `radius` | 6 (u16) |  |
| `side` | 8 | names: player=0, enemy=1, base=2 |
| `marshal` | 9 | names: any=255 |
| `taken` | 10 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 12 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 55 `if_garrison`

test: the base belongs to `owner` and has unit `unit` in its garrison. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `owner` | 2 | names: player=0, enemy=1, base=2 |
| `unit` | 3 |  |
| `base` | 4 |  |
| `taken` | 6 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 8 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 56 `if_base_count`

test: `side` owns exactly `count` bases. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | 0 player, 1 enemy, 2 third party; names: player=0, enemy=1, base=2 |
| `count` | 3 |  |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 57 `if_clock`

test: the clock reads exactly day/hour/minute (day 15 = any day). Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `day` | 2 | names: any=15 |
| `hour` | 3 |  |
| `minute` | 4 |  |
| `taken` | 6 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 8 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 58 `if_marshal_owned`

test: the player has this marshal unlocked. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `marshal` | 2 |  |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 59 `if_monster_owned`

test: the player owns this monster. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `monster` | 2 (u16) |  |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 60 `if_unit_down`

test: map unit has been beaten (side 0: the unit of the player's army led by marshal `unit`; else unit index). Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `side` | 2 | names: player=0, enemy=1, base=2 |
| `unit` | 3 | unit index, or the marshal id when side is 0 |
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 6 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 61 `if_marshal_has`

test: a unit of the player's army led by `marshal` contains `monster`. Misbehaves unless taken is a call and not_taken is next (SCRIPTS.md, conditions that misbehave). Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `marshal` | 2 (u16) |  |
| `monster` | 4 (u16) |  |
| `taken` | 6 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 8 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 62 `if_map_bit`

test: bit 11 of the map's state word (set by the game itself); clears it when true. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `taken` | 2 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 4 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 63 `if_story_cleared`

test: at least one story (Yugi, Seto or Joey) has been completed on this save, so this is a later playthrough. Note the byte order: not_taken is stored first. Conditional: `taken` and `not_taken` are call targets.

| Argument | Byte | Meaning |
|---|---|---|
| `taken` | 4 (u16) | called when the test is true (next = carry on, return = pop the call stack) |
| `not_taken` | 2 (u16) | called when the test is false (next = carry on, return = pop the call stack) |

### 64 `sound` (map and hub)

play sound number `id` (the sound driver ids, for example 0x1037 is the victory jingle).

| Argument | Byte | Meaning |
|---|---|---|
| `id` | 2 (u16) | sound id |

### 65 `copy_hp`

copy the HP of the three monsters of one unit to another (capped at their maximum).

| Argument | Byte | Meaning |
|---|---|---|
| `from_side` | 2 | names: player=0, enemy=1, base=2 |
| `from_unit` | 3 |  |
| `to_side` | 4 | names: player=0, enemy=1, base=2 |
| `to_unit` | 5 |  |

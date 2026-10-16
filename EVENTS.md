# Cut-scenes: reading, editing and building them (`fk_event`)

Story dialogue scenes, the endings, the god cards' appearances and every scene a mission script starts with its `event` command are
**cut-scene scripts** (event scripts): byte code in `main.dol`. The **Cut-scenes** tab and its command-line twin `fk_event` turn them into
text, check the text the way the game reads it, and build it back into `main.dol`, which the Patch tab writes into a patched image or an
`.fkp` file. A block rebuilt from unchanged text is byte for byte the original.

## Quick start

    fk_event list      <iso|main.dol>                    the 52 scripts: id, offset, size, commands, lines of dialogue, who starts them
    fk_event dump      <iso|main.dol> -o events.txt      the whole block as text (message texts in comments)
    fk_event build     events.txt -o main.dol --iso <iso>        main.dol with the new block (the rest of the file as the image has it)
    fk_event build     events.txt -o block.bin --iso <iso> --block   the block alone: the offset table, then the commands
    fk_event check     <iso|main.dol|events.txt> [--iso <iso>]
    fk_event roundtrip <iso|main.dol>                    dump, build, compare (with and without comments)
    fk_event block     <iso|main.dol> -o block.bin
    fk_event ops       [--markdown]                      the command table (the reference below is its output)
    fk_event fuzz      <iso|main.dol> [count] [seed]     damaged copies of the block: each must round-trip and go through the check

Then `fk_isotool patch --disc <iso> --out <new.iso> --file "&&systemdata/main.dol=main.dol"` (or `make-patch` for an `.fkp`). A text that
has errors is never built. The image is only read.

## Where the scripts live

| Address | What |
|---|---|
| `0x8017AF80` | the offset table: 52 big-endian 16-bit offsets. Entry 0 starts script **-1**, entry *n* + 1 starts script *n* |
| `0x8017AFE8` | the commands, a block of **24,784 bytes** (0x60D0). Offsets in the table and in `jump`, `call` and `mark` count from here |
| `0x801810B8` | the id table: 51 big-endian 32-bit ids, one per script 0..50 (script -1 has none) |

The id table follows the commands at once, so the block cannot grow. The retail scripts take 24,780 bytes (5,909 commands); the last 4
bytes are zero padding. The scripts lie one after the other in number order, and three of them (35-37, the endings) share one
subroutine at offset 0x5947 that sets up the credits windows.

**Ids.** A script's id is `group * 10000 + number`, the two values of the `event` command in a mission script (`event group=1000
number=0` plays script 2). The game looks the id up in the id table, first match wins; an id that is not there plays nothing, and the
mission script goes on at once. Some scripts are started by their number instead of an id:

| Script | Started by |
|---|---|
| -1 | the map and the story hub: closes the portrait window after a button press (2 commands) |
| 0, 1 | the map: a base's facility of kind 1 or 2 attacks a passing unit (their ids are never asked for) |
| 35, 36, 37 | the story hub: the ending of story 1, 2, 3 |
| 45, 46, 47 | a battle: the player plays the god card Obelisk, Slifer, Ra |
| 48, 49, 50 | a battle: the enemy plays Obelisk, Slifer, Ra (the last missions also play them by id) |
| all others | mission scripts (`event` command); the tab's list names the files |

The 3D pass picks special lights by the running script's id: the six god ids (9000/0 to 9000/5) have their own light set. Changing those
scripts' ids drops their lights.

## The text format

    .script 2 group=1000 number=0          ; mission scripts (event command)
        curtain        n=0 alpha=0x00 goal=0x80
        wait           mode=curtain arg=all
        load           kind=general slot=0x01 id=0x0001
        ...
        mark           target=L09B2
        talk           win=1 face=none msg=0x09CD          ; "Those who claim to control the gods are / in fact controlled by the gods. / ..."
        wait           mode=window arg=all
        wait           mode=button arg=1
        talk           win=1 face=none msg=none
    ...
    L09B2:
        curtain        n=0 alpha=0x00 goal=0x80

**Lines.** One line is one command: its name, then `name=value` arguments (any order) or plain values in the reference's order. `;` starts
a comment. A label is a name and a colon (`L09B2:`; letters, digits, `_`, `.`); the dump names a label after its offset in hex. The
assembler places the commands one after the other and works every offset out again, so lines can be inserted and deleted anywhere: every
target is a label, and the offset table is rebuilt from the `.script` lines.

**Values.** Decimal (`30`) or hex (`0x1E`); the coordinates of `window` may be negative. The names in the reference work instead of the
numbers (`mode=button`, `win=all`, `face=none`, `msg=none`, `kind=general`). Targets are labels or raw offsets. Arguments that may be left
out: `wait arg` (0), `talk face` (`none`), `effect b` and `c` (0), `picture index` (0), `anim dir` (1).

**Directives.** `.script N group=G number=M` starts script N (-1..50; `id=` gives the whole id instead; script -1 has none) and sets its
id. Every script -1..50 must appear exactly once; the order of the `.script` lines is the order of the bytes. `.script N at=0xOFF` points a
script at an offset instead of the next command (the dump writes it only for a damaged block). `.bytes 12 34 ..` puts raw bytes (the dump
writes them for bytes that are not a command the game reaches).

## How a script runs

The player runs one script at a time, from its start, command after command, until a command lets a frame pass: only `wait` does (a
mode that is done goes on at once; `mode=frame` always lets one frame pass). `end` stops the script, and the windows, pictures and models
it showed go with it. `jump` goes on elsewhere, `call` runs a piece up to `return` and comes back (4 levels; a call deeper than that is
skipped, and `return` outside a call does nothing). There are no conditions: a script always does the same.

* **Windows** (16): 0..2 are the portrait windows (bottom, middle, top left; they start there), 3..15 free ones that `window` places.
  `talk` shows a message and a portrait in a window and cross-fades from what it showed; `msg=none` clears it.
* **Portraits**: `face=N` is image group N of the window's portrait kind (`general` unless `window` set another). A script loads its
  portraits first: `load kind=general slot=N id=X` puts portrait X into group N. In story 1's opening (script 2) face 0 is Yugi, 1 Joey,
  2 Tristan, 3 Tea and 7 Bakura.
* **Dialogue rhythm**: a line of dialogue is `talk`, `wait mode=window` (until it has faded in), `wait mode=button arg=<window>` (until the
  player presses A), then `talk ... msg=none` (or the next `talk` in the same window).
* **Pictures** (10) cover the screen; **curtains** (2) are full-screen colours that fade; **models** come from the scene archive
  (`load kind=model slot=0x14..0x27 id=0..23`) and are drawn with the scene after `picture kind=model`, animated with `anim` and filmed
  with `camera`.
* **The scene arena**: scene models and event textures are read into one area of 1,900,544 bytes (0x1D0000) per script; the Look up
  window lists every member's size.

## Checks

`fk_event build`, `check` and the tab report, with the line:

* errors (nothing is built): an unknown command or argument, a value that does not fit, an unknown or doubled label, a script missing
  or given twice, the block larger than its 24,784 bytes, a byte that is not a command (opcodes 0..20; the game has no handler for the
  others), a command that runs past the end, a jump, call or start into the middle of a command, a script that runs off the end without
  `end`, a loop without a `wait` (the game freezes), `wait mode=frames arg=0` (never ends), a `load` of a scene model past 23 or an event
  texture group the game does not have (the player stops on a null command: the game crashes), a script that loads more than the scene
  arena holds, a `talk` message past the text bank's 4,791;
* warnings (built anyway): a loop that waits (the script never ends, and whatever started it waits for good), a call nested deeper than
  4 (skipped), a window, picture, curtain or effect place out of range (ignored by the game), a `load` or `wait` kind the game does not
  know (does nothing), two scripts with one id (only the first plays).

What is not checked: that a model, portrait, picture, sound or effect id names something on the disc (a wrong one is a missing picture or
sound, or an empty model slot), and the story's logic.

## Room

The block is full: 24,780 of 24,784 bytes, and the id table right after it. What can be done without touching the game's code:

* **Edit in place.** Any change that keeps the total within 24,784 bytes: change messages, portraits, timings, pictures; delete lines.
* **Grow by removing `mark` commands.** Every script has one `mark` (3 bytes): it stores a "skip to here" point that nothing in the game
  reads. Removing all 51 frees **153 bytes** (Room... > Remove every mark command). The scenes play the same.
* **Grow by shortening others.** The offsets are worked out again on every build, so bytes freed in one script are room in any other.
* **New cut-scenes.** All 52 scripts are in use (51 by id or number, one by number only), so a new scene takes the place of an existing
  one: rewrite a script and, if a mission should start it under its own id, give its `.script` line a new `group`/`number`. There is no
  free script number: more scripts need a change to the game's code (below).

**What would take a code change** (not done by the toolkit): the commands are addressed by 16-bit offsets from 0x8017AFE8, so a block of
up to 64 KB could live elsewhere, and more than 51 ids need a longer id table. The game reads the three tables in two functions only:

| Address | Instruction | What it does |
|---|---|---|
| 0x800D34F8 / 0x800D3508 | `lis r4,0x8018` / `addi r4,r4,-0x5080` | the offset table (script start) |
| 0x800D3510 / 0x800D3518 | `lis r3,0x8018` / `addi r0,r3,-0x5018` | the commands (script start) |
| 0x800D2110 / 0x800D211C, 0x800D2138 / 0x800D2148, 0x800D2074 / 0x800D2084 | `lis` / `addi ...,-0x5018` | the commands (`call`, `jump`, `mark`) |
| 0x800D34D0 | `cmpwi r29,51` | script number limit (start by number) |
| 0x800D3794 / 0x800D37A4 | `lis r4,0x8018` / `addi r4,r4,0x10B8` | the id table (start by id) |
| 0x800D37A0 | `li r0,17` | the id search runs 17 times, 3 ids each (51) |
| 0x800D37E4 | `cmpwi r5,51` | "not found" when the search reached 51 |

A longer id table placed at the end of the command block (inside the same 64 KB, so every `lis` stays 0x8018) would need only the two
`cmpwi`, the `li` (count / 3) and the two `addi` of the tables changed; the 3D pass still reads the god ids from the old table at
0x801810B8, which must keep the first 51 ids. Nothing of this has been tried on a console.

## Worked example: a changed and an added line in story 1's opening

Script 2 plays when Yugi's war campaign starts (`y01.lsc`: `event group=1000 number=0`). Its second line of dialogue is Joey's "Well, this
must be the lab mentioned in that letter you got." (`msg=0x09CE`). In the tab:

1. Select script 2 (or, in the Scripts tab, right-click y01.lsc's `event` line > Open this cut-scene).
2. Put the caret on line 31, `talk win=2 face=1 msg=0x09CE`; Look up..., search "Kaiba's company", double-click 0x09D5: the line becomes
   `msg=0x09D5` and shows "It sounds a lot like what Kaiba's company does." beside it.
3. Below Joey's closing line (`talk win=2 face=1 msg=none`, line 34) add Yugi (window 0, face 0) saying message 0x0DAF:

        talk           win=0 face=0 msg=0x0DAF
        wait           mode=window arg=all
        wait           mode=button arg=0
        talk           win=0 face=0 msg=none

4. The check says the block is 12 bytes too large (16 more than the 4 free). Room... > Remove every mark command: 141 bytes free.
5. Add to patch, then the Patch tab writes the image (or an `.fkp`). In the game, after the opening quotation, Joey says the new line and
   Yugi answers "Yugi! Wake up! Snap out of it!", then the scene goes on as before.

The same with the command line: `fk_event dump`, edit the text, `fk_event build ... -o main.dol --iso <iso>`, `fk_isotool patch`.

## Command reference

Bytes = the opcode and its operands. Values of 16 bits are big-endian.

### 0 `load` (5 bytes)

Loads something for the scene. kind=model: slot 0x14 and up takes member `id` (0..23) of Model/SCENE.MRG into model slot `slot` (read into the scene arena), a lower slot loads model `id`; kind=system..general: image group `slot` of that asset kind gets asset `id` (kind=event takes a Texture/EVENT.MRG group: id 0x17, 0x19, 0x65, 0xCA..0xCE or 0x190 only); kind=module_b / module_z: loads effect module `slot` (module_b also gives sound group `id`+1 the bank `slot`+1); kind=map: the map scene's own model (map scene only).

| argument | bytes | meaning | names |
|---|---|---|---|
| `kind` | 1 | what is loaded | `model` 0, `system` 1, `picture` 2, `minimap` 3, `event` 4, `effect` 5, `general` 6, `module_b` 7, `module_z` 8, `map` 9 |
| `slot` | 1 | model slot (kind=model), image group (pictures), module number (modules) |  |
| `id` | 2 | model id / scene member / asset id / sound group (module_b) |  |

### 1 `unload` (3 bytes)

Frees what load put somewhere: kind=model empties model slot `slot`; kind=system..general releases image group `slot` of that asset kind.

| argument | bytes | meaning | names |
|---|---|---|---|
| `kind` | 1 | model, or the asset kind | `model` 0, `system` 1, `picture` 2, `minimap` 3, `event` 4, `effect` 5, `general` 6 |
| `slot` | 1 | model slot or image group |  |

### 2 `wait` (3 bytes)

The only command that lets a frame pass. mode=frame: one frame; load: until the loads are done (arg < 10 names one queue, else all); curtain: until curtain `arg` (< 2, else both) has faded; picture: until picture `arg` (< 10, else all) has faded; window: until window `arg` (16 and up: all) is still; button: until A is pressed (window `arg` shows the button prompt; plays the confirm sound); anim: until model slot `arg` finished its animation; frames: `arg` frames (0 never ends); close: A closes the window that `button` named (portrait windows 0..2 only). Other modes do not wait.

| argument | bytes | meaning | names |
|---|---|---|---|
| `mode` | 1 | what to wait for | `frame` 0, `load` 1, `curtain` 2, `picture` 3, `window` 4, `button` 5, `anim` 6, `frames` 7, `close` 8 |
| `arg` | 1 | window, picture, curtain, queue, model slot or frame count | `all` 255 |

### 3 `picture` (5 bytes)

Shows picture `slot` (0..9): image `index` of image group `sub` of asset kind `kind`, full screen, fully visible. kind=model instead puts model slot `sub` in the scene's draw list at place `slot` (`index` is not read).

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | picture 0..9 (or draw list place) |  |
| `kind` | 1 | asset kind of the picture, or model | `model` 0, `system` 1, `picture` 2, `minimap` 3, `event` 4, `effect` 5, `general` 6 |
| `sub` | 1 | image group (or model slot for kind=model) | `none` 255 |
| `index` | 1 | image in the group |  |

### 4 `anim` (5 bytes)

Animates model slot `slot`: sets its direction `dir` (1 forward), then mode=both plays set `set` and makes it the default, default only sets the default, fade cross-fades to it (10 frames), play plays it at once, none changes only the direction.

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | model slot |  |
| `mode` | 1 | how the set is used | `both` 0, `default` 1, `fade` 2, `play` 3, `none` 4 |
| `dir` | 1 | play direction (1 forward, 0 stop at the ends) |  |
| `set` | 1 | animation set |  |

### 5 `joint` (4 bytes)

Sets (on=1) or clears (on=0) bit `bit` of model slot `slot`'s 256-bit part mask, which picks parts of the model to show or hide; bit=all sets every bit (on=1) or removes the mask (on=0).

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | model slot |  |
| `bit` | 1 | part number 0..254, or all | `all` 255 |
| `on` | 1 | 1 set the bit, 0 clear it |  |

### 6 `camera` (3 bytes)

Plays the camera animation `set` of model slot `slot` (slot=none: back to the scene's own camera).

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | model slot whose camera is used | `none` 255 |
| `set` | 1 | animation set |  |

### 7 `effect` (9 bytes)

Starts effect `kind`,`id` with `arg`, `b`, `c` in effect place `slot` (0..9). arg=stop instead stops the effect in place `slot`, or every effect when slot is 10 or more.

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | effect place 0..9 | `all` 255 |
| `kind` | 1 | module kind (0 = b modules, 1 = z modules) |  |
| `id` | 1 | module number |  |
| `arg` | 1 | argument (stop = end the effect) | `stop` 255 |
| `b` | 2 | argument b |  |
| `c` | 2 | argument c |  |

### 8 `talk` (5 bytes)

Shows message `msg` (none: no text) and portrait `face` (none: no portrait) in window `win`; the window cross-fades from what it showed. win 16 and up clears every window.

| argument | bytes | meaning | names |
|---|---|---|---|
| `win` | 1 | window 0..15 (0..2: the portrait windows) | `all` 255 |
| `face` | 1 | portrait in the window's image group | `none` 255 |
| `msg` | 2 | message id of the text bank | `none` 65535 |

### 9 `window` (10 bytes)

Opens window `win` at x,y (its top is drawn 10 pixels higher) with text colour r,g,b; `flags` bit 7 wide frame (608 pixels), bit 6 closing (slides up and goes), bit 5 word-wrap, bits 0..4 the portrait image group (31 = no frame). win 16 and up resets every window.

| argument | bytes | meaning | names |
|---|---|---|---|
| `win` | 1 | window 0..15 | `all` 255 |
| `flags` | 1 | 0x80 wide, 0x40 closing, 0x20 wrap, low 5 bits image group |  |
| `r` | 1 | text colour red (0x80 = normal) |  |
| `g` | 1 | green |  |
| `b` | 1 | blue |  |
| `x` | 2 | left edge, 640 x 480 screen |  |
| `y` | 2 | top |  |

### 10 `curtain` (4 bytes)

Sets curtain `n` (0, 1: a full-screen colour) to opacity `alpha` and fades it towards `goal` by 8 a frame (0x80 = opaque).

| argument | bytes | meaning | names |
|---|---|---|---|
| `n` | 1 | curtain 0 or 1 |  |
| `alpha` | 1 | opacity now (0..0x80) |  |
| `goal` | 1 | opacity to fade to |  |

### 11 `curtain_color` (5 bytes)

Sets the colour of curtain `n`.

| argument | bytes | meaning | names |
|---|---|---|---|
| `n` | 1 | curtain 0 or 1 |  |
| `r` | 1 | red |  |
| `g` | 1 | green |  |
| `b` | 1 | blue |  |

### 12 `picture_fade` (4 bytes)

Sets picture `slot` to opacity `alpha` and fades it towards `goal` by 8 a frame.

| argument | bytes | meaning | names |
|---|---|---|---|
| `slot` | 1 | picture 0..9 |  |
| `alpha` | 1 | opacity now (0..0x80) |  |
| `goal` | 1 | opacity to fade to |  |

### 13 `sound` (3 bytes)

Plays sound or music `id` (the sound interface's id: 0x1nnn/0x2nnn music and jingles, 0x8nbb/0x9nbb effects).

| argument | bytes | meaning | names |
|---|---|---|---|
| `id` | 2 | sound id |  |

### 14 `sound_fade` (7 bytes)

Fades sound `id` to volume `vol` over `time`; mode=stop stops it at the end, keep keeps it playing.

| argument | bytes | meaning | names |
|---|---|---|---|
| `vol` | 1 | volume |  |
| `mode` | 1 | stop or keep at the end | `stop` 0, `keep` 1 |
| `id` | 2 | sound id |  |
| `time` | 2 | fade time |  |

### 15 `jump` (3 bytes)

Goes on at `target`.

| argument | bytes | meaning | names |
|---|---|---|---|
| `target` | 2 | label |  |

### 16 `call` (3 bytes)

Runs the commands at `target` until `return`, then goes on (4 levels; a call deeper than that is skipped).

| argument | bytes | meaning | names |
|---|---|---|---|
| `target` | 2 | label |  |

### 17 `return` (1 byte)

Goes back after the last call (outside a call it does nothing).


### 18 `end` (1 byte)

The script is over: the windows, pictures and models it opened go with it.


### 19 `mark` (3 bytes)

Stores `target` as the script's skip point. Nothing in the game reads it: the command can be removed to free 3 bytes.

| argument | bytes | meaning | names |
|---|---|---|---|
| `target` | 2 | label |  |

### 20 `no_shadow` (2 bytes)

on=1 skips the shadow pass of the 3D scene while the script runs (0 draws it).

| argument | bytes | meaning | names |
|---|---|---|---|
| `on` | 1 | 1 skip shadows, 0 draw them |  |


## Notes on what is certain

Everything above is read from the game's own code (the player's 21 command handlers, its start and id lookup, the 3D pass) and checked
against the retail block: every one of the 5,909 commands decodes, every target and start is a command, every script ends, and the
dump builds back byte for byte (`fk_event roundtrip`, with and without comments). `fk_event fuzz` builds 2,000 damaged copies back byte for
byte too. Names of commands and arguments are the toolkit's own. The meaning of some operands is known only as far as the handler
shows it (what an `effect` argument does is up to the effect module; `camera` and `anim` sets are the model's own).

## Tested

* `fk_event roundtrip` and `fk_event check` on the retail image: byte-identical, 0 errors, 0 warnings; `fk_event fuzz` 2,000 damaged
  blocks: 0 round-trip failures.
* The worked example built by `fk_event` and by the tab gives the same block (the tab's Save block file, the patched image's block and
  `fk_event build --block` compare equal); the image passes the Patch tab's verify. Played (outside the toolkit): the edited block
  showed the changed and the added line at the right places, the rest of the scene unchanged, and the game went on
  through the rest of the opening into mission 1's map, with every script after it moved by the removed marks.
* The tab through test hooks: the retail block rebuilt byte for byte, message texts beside talk lines, the lookup, Insert command, every
  check refusal above (each taken back with Undo), find and replace in one or all scripts, label jumps and Back, revert, Open text,
  Save text and block file, Add to patch alone and together with a Text & Data edit (one `main.dol` with both), the patched image and
  `.fkp`; the Scripts tab's link from an `event` line. The Scripts tab's and Text & Data tab's own flows still pass.
* Not tested: the edited image on a console or in Dolphin (left to the user), real clicks and keys in the tab.

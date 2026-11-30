# Developing the Falsebound Kingdom Toolkit

For people who change the toolkit itself: test options and hooks, the test scripts, how a tab is written, the source
files and technical notes. How to build it is in `README.md`, "Build"; how to use it is in `MANUAL.md` and the other guides.

## Test options

Command-line options for checking the toolkit itself (the user options are in `MANUAL.md`, "Command line"):

| Option | What it does |
|---|---|
| `--roundtrip <ids\|all>`, `--roundtrip-groups g,g` | archive writer test: write back byte for byte, and with every block moved (no window) |
| `--arcdump <sel>` | joints, DObjs, PObjs, vertex formats and envelopes of an archive as the importer sees them |
| `--dump-joints <sel,..\|all> --dump-out <dir> [--dump-step N]` | test option: every joint's matrix as the model is drawn (after the animation and the game's matrix setup, instance copies included; not taken from the export), at the rest pose and at every Nth game frame of every animation set; `<dir>/joints_monster_042.bin`: u32 `FKJ1`, u32 joints, u32 records, u32 0, then per record i32 set (-1 = rest), i32 frame and a row-major 3x4 float matrix per joint, in the export's `joint_N` order. `all` = the 187 monsters. Opens a window while it runs |
| `--test-ui <a,..>`, `--test-ui-file <f>` | test hooks (below) |

Environment: `MV_DEBUG=1` prints the camera and viewport of the first frames.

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
    `expectpatchsummary:<text>` (the status bar's patch text contains it), `area:<id>` (as the area switcher, saved), `expectarea:<id>`,
    `expecttabs:<id,id,...>` (the tabs shown, in order; it also fails when the current tab is hidden), `expectcats:<name|name|...>` (Text
    & Data's groups in its tree, in order), `uigallery:1|0` (every component of `tk_ui.h` in one window, in the
    current theme), `expectnotice:<text>` (the status bar's message, as shown, contains it), `noticeclick` (a click on that message: View >
    Log at its line), `expectdropped:<text>` (the start screen's "Edits were not kept" banner contains it), `mouse:<x>,<y>` (the pointer
    held there, window pixels, for hover states) and `mouse:off`, `mousedown:1|0` (the left button held down at that point, for pressed
    states, and let go; move the pointer off the item first, or the release is a click), `navinfo` (logs where the keyboard focus is); the start screen: `start.applyfkp` (dialogs `start_fkp`, then
    `open_iso`), `start.guide:<0..5>` (MANUAL, SCRIPTS, EVENTS, DATA, IMPORT, STAGES; a test run only logs the path), `start.reopen:1|0`, `startcard:<area id>` (a card of
    "What do you want to work on?"), `startcards:1|0` (that question shown, as at a start with Ask at start; test runs never ask);
  * Model Viewer (`viewer.`): `select:<sel>`, `set:<n>`, `frame:<f>`, `expectmodel:<text>`, and `model`, `modeltex`, `tpl`,
    `allmonsters`, `alltextures`, `browse` (also without the `viewer.` prefix); the view with the real mouse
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
    mouse: the platform layer would put the real pointer into ImGui every frame), `ringdrag` uses the same stand-in, `ikstress:<max>`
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
    "Stages tab" below;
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
    that kind, e.g. `Enemy armies`), `opendiff`, `closepopups` (also closes those two), `gotochange:<n>`, `openmodel:<row>` (Open model under a row of the monster table), `navigate:monster:<n>|marshal:<n>|skill:<n>|message:<id>` (as
    another tab's link: `Tab::navigate` with that target selects the row or message and scrolls to it), the find actions `findopen[:<query>]`, `findquery:<text>`,
    `findcase:1|0`, `findnext`, `findprev`, `findclose`, and the checks `expectvalue:<section>:<key>=<value>`,
    `expectorig:<section>:<key>=<value>`, `expecttext:<id>=<text>` (line breaks as `[100]`), `expectchanges:<n>`, `expectfits:0|1|2`,
    `expectrefused:<text>` (the last refusal contains the text), `expectaddrefused`, `expectstale:1|0`, `expectrows:<n>`,
    `expectediting:1|0`, `expectfind:<counter>`, `expecthit:<row>:<key>|<row>:name|<id>`, `expectsel:...`.

Example (open an image through the dialog hook, import onto monster 129, add it to the pending list, write an `.fkp`):

    set TK_TEST_PICK_OPEN_ISO=<your disc image>
    set TK_TEST_PICK_PATCH_FKP_SAVE=<work folder>\green.fkp
    fk_toolkit --no-reopen --user-dir <work folder>\u --test-ui "open,expect:opened,tab:import,import.gltf:<work folder>/knight.gltf,import.donor:129,import.run,expect:Imported,import.addpatch,tab:patch,patch.writefkp,patch.expectok:1"

### Stages tab (`stages.`)

`stages.<verb>` (above): `new:blank|sample[:seed]`, `vanilla:<stage>` (New > From a game stage), `tiles:<stage>`,
`id:<n>`, `donor:<n>`, `name:<text>`, `mission:<y01|none>`, `open:<path>`, `save:<path>`, `mode:paint|height|tiles|bases`,
`tile:<x>,<z>,<square>,<turn>|<x>,<z>,auto` (a hand-picked tile), `tilebrush:<square>,<turn>|auto` (the Tiles tool's square),
`groundlook:<id>,<material>|<id>,auto`, `overview:own|stage`, `minimap:auto|own|game`, `carve`, `mapshow:kinds|ground`, the beach and
bridges (`beach:on|off`, `beachwidth:<cells>`, `bridges:on|off`, `beachbrush:leave|erase|back` (then `paint:` dabs it), `bridgeoff:<n>`,
`bridgeon:<n>`, `bridgenudge:<n>:<dx>,<dz>[,<turn>]`, `selectbridge:<n>`, `logcoast`, and the checks `expectbeach:<min>[,<max>]` (sand
cells), `expectcrossing:<min>[,<max>]` (road cells made river), `expectbridges:<min>[,<max>]` (standing), `expectbridge:<n>:<x>,<z>,<turn>,<scale>[,<tolerance>]`,
`expectpick:bridge[:<n>]`; bridges count from 1), `shape:brush|line|fill`, `kind:<id>`, `htool:raise|lower|smooth|flatten`,
`brush:<cells>`, `rate:<strength>`, `paint:<x>,<z>` (one dab at a cell), `line:<x0>,<z0>,<x1>,<z1>`, `rect:<x0>,<z0>,<x1>,<z1>`, `fill:<x>,<z>`,
`height:<x>,<z>,<amount>[,<level>]` (the height tool at a vertex), `base:<n>:<x>,<z>[,<radius>,<type>,<heading>]` (world units),
`basename:<n>:<text>`, `basedesc:<n>:<text>`, `baseoff:<n>`, `selectbase:<n>`, `piece:<n>:gen:<vground|vforest|vriver|vriver2|vsea|vsea2|vsurf|building>|file:<path>|ref:<local:S:P>|vanilla|none`, `undo`,
`redo`, `view:map|3d`, `tod:<0..2>`, `cam:<yaw deg>,<pitch deg>,<distance>`, `camtarget:<x>,<y>,<z>`, `ref:<stage>|none`, `fit`,
`addpatch`, `mapdrag:<x0>,<z0>,<x1>,<z1>` and `mapclick:<x>,<z>` (real mouse events on the map, world units; they paint, drag bases or
place them as the current tool does), `info` (logs the cell counts and the checks), and the checks `expecterrors:<n>`,
`expectwarnings:<n>`, `expectissue:<text>`, `expectnoissue:<text>`, `expectunreachable:<n>`, `expectcell:<x>,<z>,<id>`,
`expectheight:<x>,<z>,<min>,<max>` (a vertex), `expectbase:<n>:<x>,<z>|off`, `expectpreview:<pieces>` (the pieces the 3D view draws),
`expectundo:<steps>`, `expecttile:<x>,<z>,<square>[,<turn>]` (the ground's tile of a cell), `expectfallback:<min>[,<max>]` (cells the
tile set has no square for), `expectpalette:<ids>` (the palette's kinds in order, the wall last), `expectpiece:<n>:<text>` (the
placement's model in words), `expectvanilla:<stage>|none`, `expectmod:<text>` and `expectnomod:<text>` (a file of the mod folder or a
text of its stage entry), `logmod` (logs the files and the entry). `tools/vground_test.py` drives them. The 3D view: `mode:scenery`, `3d.<verb>` (the shared editor's verbs, "Test hooks" above: objects 0 to 19 are the
placements, the base models are 10 to 17), `paint3d:<x0>,<z0>[,<x1>,<z1>]` (a click or a stroke of the current tool on the surface,
world units, through the view's own input), `mapcam:<x>,<z>[,<yaw>,<pitch>,<distance>]` (degrees), `mapcambase:<n>`, `mapcamstart`, `mappointer:<x>,<z>|off` (where the pointer and its light stand; off: at the camera's point),
`look:1|0`, `mapcamshow:1|0`, `mapcamscan:1|0`, `assets:1|0`, `footprint:<x>,<z>,<hx>,<hz>,<deg>[,<id>]` (wall cells, or the id, under a box
on the ground), `footprintsel[:<id>]` (the selected object's box), `benchground:<n>` (logs how long the generated ground takes),
`logbases` (logs the bases and the moved placements), and the checks `expectmapcam:<x>,<y>,<z>` (the camera's eye, 1 unit),
`expectcamnote:1|0` (the camera's warning), `expectcamscan:<min>[,<max>]` (cells where it ends in the ground), `expectplace:<n>:<x>,<y>,<z>,<rx>,<ry>,<rz>|unset`,
`expectheading:<n>:<deg>`, `expectgroundbuilds:<min>[,<max>]`, `expectstrokes3d:<n>`. Props: `mode:props`, `ptool:place|scatter`,
`props.<verb>` on the stage shown (the New arenas tab's props verbs, "Test hooks" above, plus `blocks:<n>=0|1|auto`,
`expectblocks:<n>=0|1`, `logbox:<n>` (the prop's box at its size and whether it blocks units), `brushasset:<reference>[,<mesh>]|none`,
`brush:radius=<units>|density=<per 100 x 100>|size=<min>,<max>|turn=0|1|mode=paint|erase`, `expectstroke:<n>[,<max>]` (props the last
stroke added or removed), `expectstopped:<text>|none` (why it stopped)), `scatter3d:<x0>,<z0>[,<x1>,<z1>]` (a stroke of the brush on the
surface through the view's own input), `logfeet` (the footprint cells by row and their count), and the checks `expectfeet:<min>[,<max>]`
(wall cells of the props' footprints), `expectwall:<cx>,<cz>,0|1` (whether the cell is a wall in the terrain the mod folder gets);
`logbases` logs the bases of the stage shown (a retail one too). The 3D objects 20 on are the props. The layout ("Test hooks" above,
"The editor layout"): `dock:`, `dockkey:`, `docksize:`, `page:<tool|selected|stage>`, `checks:`, `goto:`, `gototext:`, `docklog`,
`outlfilter:<text>`, `outllog`, and the checks `expectdock:`, `expectpage:`, `expectchecks:`, `expectproblem:`, `expectgo:`,
`expectpopup:`, `expectoutl:<rows>`, `expectpick:<none|base|piece|prop|group|marker|curve>[:<id>]`; `assets:1|0` folds or opens the Assets tray. Dialog ids: `stage_open`,
`stage_save`, `stage_piece`, `props_file`. `tools/stage3d_test.py` and `tools/stageprops_test.py` drive all of it.

Curves, brushes and the map (cells: column and row, 0 to 90 across the map): `mode:curves`, `ckind:road|river|coast`, `cwidth:<cells>`,
`cland:0|1`, `ctint:0|1`, `curve:<kind>[,w=<cells>][,land]:<x,z x,z ...>` (a curve added, one undo step), `selectcurve:<i>[,<point>]|none`,
`curveclick:<x>,<z>` and `curvedblclick:<x>,<z>` (a real click or double click on the view shown, map or 3D, with the current tool),
`curvedrag:<x,z x,z ...>` (a real press at the first point, moved through the others, let go at the last), `curvekey:enter|escape|delete`,
`curvepoint:<i>,<k>,<x>,<z>`, `curvewidth:<i>,<w>`, `curvedelete:<i>`, `rough:<0..1>`, `paintrough:<x>,<z>` (one dab with the rough
edge), `brushwheel:<amount>` (Ctrl + the wheel over the view), `grid:0|1`, `logcurves`, `logwater` (the river lines and sea points the
map's Ground view draws), and the checks `expectcurves:<n>`, `expectcurve:<i>,<kind>,<points>[,<width>]` (points 0: any),
`expectcurvepoints:<i>,<min>,<max>`, `expectcurvedrawn:<i>` (drawn whole on the map and in 3D: no point cut off, no long
jump, a coast's closing line short), `expectcovered:<x>,<z>,<0|curve + 1>`, `expecthand:<x>,<z>,<id>` (the painted cell, under a curve the
kept one), `expectsel:<curve>[,<point>]`, `expectdrawing:<points>`, `expectkindcount:<id>,<min>,<max>`, `expectbrush:<min>,<max>`,
`expectmapshow:kinds|ground`, `expectgrid:0|1`, `expectshore:<gx>,<gz>,<min>,<max>` (the shore field at a grid point),
`expectriverlines:<min>[,<max>]`. `tools/paint_test.py` drives them.

## Tests

The test scripts under `tools/` drive the built programs through the test hooks and the command-line twins, on your own disc image:

    python tools/<name>_test.py <build folder> <iso>

`<build folder>` is the folder with the built programs (`fk_toolkit` and whichever twins the script names in its first lines). Each
script works in a temporary folder that it deletes afterwards, because what it writes is game content (`TK_KEEP=1` keeps it); some take
an optional third argument, a folder for the pictures they take. The docstring at the top of each script lists what it checks.

| File | What it is |
|---|---|
| `tools/arena3d_test.py` | the shared 3D editor and the New arenas tab in 3D: edits, overlays, the browser, thumbnails, the mod folder and its read-back |
| `tools/arena_check_test.py` | the checks that keep a battle from hanging or crashing at its start: terrain ids, camera masks, duel and script arenas (needs `fk_stage`, `fk_data`, `fk_script`) |
| `tools/dlmeter_test.py` | the display-list budget of props: the count per asset and per mesh, the props left out past 8 MB, the warning and Go to, both tabs |
| `tools/gltf_edit_test.py` | not a test: makes a visibly changed copy of an exported glTF without Blender, as an importer input (`<in.gltf> <out dir> [--tint R,G,B] [--tint-images 0,2] [--scale-prim I:F] [--move-prim I:X,Y,Z]`; needs numpy and Pillow) |
| `tools/gltf_prop_test.py` | props from glTF: the converter on the command line and its archives read back, Add glTF in both tabs, Re-import, the mod folder, the stage project |
| `tools/gltf_test_models.py` | writes the test models of `gltf_prop_test.py` into a folder (`python tools/gltf_test_models.py <folder>`) |
| `tools/layout_test.py` | the editor layout of the New arenas and Stages tabs: the docks, their keys, the Inspector's pages, the Checks summary |
| `tools/make_fonts.py` | not a test: makes the embedded Noto Sans subset (`third_party/fonts/noto_sans_*.inc`) from the variable font (`<NotoSans[wdth,wght].ttf> <out dir>`; needs fontTools) |
| `tools/mod_folder_test.py` | the mod-folder output (`fk_isotool mod`, the Patch tab's **Mod folder…**): each pending kind in its place (needs `fk_isotool`, `fk_script`, `fk_data`, `fk_event`) |
| `tools/new_arena_test.py` | the New arenas tab and the arena view, with three mods in one mods folder |
| `tools/new_mission_test.py` | new missions and the structure checks |
| `tools/new_monster_test.py` | the New monsters and Effect skins tabs, the picture from a PNG and `fk_script --new-monster` |
| `tools/paint_test.py` | the Stages tab's curves, round brushes and smooth map, and `fk_stage`'s curves |
| `tools/props_test.py` | props in the New arenas tab: numbering, refusals, placing, handles, groups, checks, limits, undo, the game's arena 6, the mod folder and its read-back |
| `tools/routes_test.py` | the route editor: edits, the live checks, keys, the mod folder written and read back, a hand-written file's refusals |
| `tools/script_mode_test.py` | `fk_script`'s script-mode checks (markers, the main loop's skip); its first argument is `fk_script.exe` itself |
| `tools/stage3d_test.py` | the Stages tab in 3D: strokes on the surface, bases and placements with the handles, the map camera, the mod folder and the project read back |
| `tools/stageprops_test.py` | props on map stages in the Stages tab, footprints as wall cells |
| `tools/syntax_colours_test.txt` | a `--test-ui-file` script: every syntax class of both code editors (MANUAL "Colour key") on sample lines of y01 and cut-scene 2, in the dark and the light theme; it reverts its lines and writes nothing (`fk_toolkit --disc <iso> --no-reopen --user-dir <work folder> --test-ui-file tools/syntax_colours_test.txt`) |
| `tools/testgame_test.py` | **Test in game…** in the Stages and New arenas tabs, against `tk_argrec` (needs it in the build folder); `--game <game program> --shots <folder>` runs the real game program instead |
| `tools/tk_argrec.c` | a stand-in game program for `testgame_test.py`, built next to `fk_toolkit`: appends its arguments, working folder and window variables to the file `TK_ARGREC_OUT` names |
| `tools/vground_test.py` | the Stages tab's game-tile grounds, stages started from a game stage, the beach and bridges, in the tab and in `fk_stage` (`TK_SHOTS=<folder>` keeps the pictures) |

## Making a release

A release is a zip of one folder, `fk_toolkit-<version>-windows-x64`, made from a build of the checkout the toolkit builds in
(`README.md`, "Build"), under that checkout's own release rules: `tools/package.py` loads its `tools/package.py` (the DLL and notices
checks) and its `tools/content_scan.py`.

1. Build the whole project in a fresh build folder (it builds the toolkit and the game program next to it) and run the tests the
   changes since the last release need ("Tests").
2. If the checkout's `dist/THIRD_PARTY_NOTICES.txt` changed (a library or its version did): `python tools/gen_notices.py` rewrites
   `dist/THIRD_PARTY_NOTICES.txt` here (the entries of the libraries the toolkit links and the DLLs it loads, their `In:` lines naming
   the toolkit's files, plus Cascadia Mono, Noto Sans and stb_image from `third_party/`). A new entry there stops it until it is put
   in `TAKE` or `SKIP` in the script. Review the diff and commit it.
3. Tag the version (`git tag v0.1.0`) or give it with `--version`; by default the name carries `git describe --tags --always --dirty`.
4. `python tools/package.py --build-dir <build> --out <folder> --dol <the disc's main.dol> --disc <image> --zip`. It copies
   `fk_toolkit.exe`, `fk_isotool.exe`, `fk_script.exe`, `fk_data.exe`, `fk_event.exe`, `fk_stage.exe`, the DLLs they load (from
   their import tables, plus `dxcompiler.dll` and `dxil.dll`, which Dawn loads at run time for the D3D12 backend), `fonts/` (Cascadia
   Mono and its licence), `guides/` (every tracked top-level `*.md` but `DESIGN.md`, `PRODUCT.md` and `DEVELOPING.md`; Help > Guides
   opens them there), a copy of `README.md` at the top (its links to the guides pointing into `guides/`), `THIRD_PARTY_NOTICES.txt`
   and the six `.pdb` files (`--no-pdb` leaves them out), and nothing else. The texts get Windows line ends. The folder is
   `<out>/fk_toolkit-<version>-windows-x64`; the zip, next to it, holds its files at the top level. It fails
   * on a DLL import that is neither shipped nor a part of Windows or the Visual C++ runtime;
   * on a shipped DLL or a linked library without a notices entry, on a third-party library linked into a command-line tool (the
     notices say those have only the toolkit's own code), and on notices older than what `gen_notices.py` writes;
   * on a guide the Help menu names (`k_guides` in `tk_app.cpp`) that is not shipped, and on any other file in the folder;
   * on game data from the disc that the content scan finds in the programs, the DLLs, the fonts or the symbols. `--disc` also scans
     for the tables in host layout, written by the game program of the same build folder into a temporary folder that is deleted.
5. Unzip it into an empty folder, start `fk_toolkit.exe` from there once with a disc and a scratch `--user-dir`, and run each
   command-line tool's `--help`.

The toolkit has no starter pipeline cache: its shaders are compiled on first use and kept in its cache folder. A release needs the
Visual C++ Redistributable (x64) on the user's PC and is not signed.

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
| `stage/stage_tab.cpp`, `stage/stage3d.inc`, `stage/tk_tab.cmake` | Stages tab (painter on the map view, bases, pieces, checks; links `fkst_core`); `stage3d.inc` is its 3D view (the host of the shared editor: the terrain painted on the surface, bases and scenery moved, the map camera) |
| `stage/fkst_coast.c/.h`, `stage/stage_coast.inc` | the automatic sand beach and the bridges where roads cross rivers: the derived terrain, the crossings, the bridges' place and props, their checks and project lines (`fkst_coast`, in `fkst_core`); the tab's side (the Stage page's settings, the beach brush, the bridges on the map, in 3D, in the outliner and under Selected, test hooks) |
| `stage/fkst*.c/.h` | the stage engine: terrain, painting, checks, generated scenery and minimap, the stage entry, the mod folder's files, the `.fkstage` project file (`fkst_core`, plain C, no disc); `stage/fk_stage.c` is the command-line tool; `STAGES.md` |
| `scene/scene_tab.cpp`, `scene/tk_tab.cmake` | Scene tab (models, posing, backgrounds, captures, scene files, presets) |
| `scene3d/s3d_editor.cpp/.h`, `scene3d/s3d_browser.cpp`, `scene3d/s3d_test.cpp`, `scene3d/s3d_math.h`, `scene3d/tk_tab.cmake` | the shared 3D editor: the picture, camera, picking, handles, snapping, undo, outliner, fields, scenery meter; the asset browser and its cached thumbnails; its `3d.` test hooks |
| `scene3d/s3d_arcinfo.cpp/.h` | a model archive read as a prop's asset (header, model sets, joints, meshes numbered as a prop's `part`, which meshes can stand alone) |
| `scene3d/s3d_props.cpp/.h`, `scene3d/s3d_props_ui.cpp` | props: the document and `data/props.toml`, the game's checks and the meters; props in the 3D editor, the Props frame, the selected prop, the `props.` test hooks |
| `tk_limits.h` | what the game allows a mod folder's place: the 32 MB scene buffer and the props limits (one place for the arena and stage engines and the editor) |
| `mv_gltfprop.c/.h` | props from glTF: a `.gltf`/`.glb` into a static model archive of the mod (joints, lit materials, textures, the limits, the report) |
| `mv_gltf.c/.h` | glTF reading shared by the importer and the prop converter (the file, its buffers, node matrices, accessors, images) and the triangle strips |
| `scene3d/s3d_gfx.c/.h` | its C side: a model's triangles in model space and its single meshes (DObjs) numbered with their boxes, a ray against them, drawing one mesh alone (`s3d_gfx`, on `mv_core`) |
| `arena/arenas_tab.cpp`, `arena/arena3d.inc` | New arenas tab; `arena3d.inc` is its 3D view (the host of the shared editor, the overlays and their frames) |
| `scene/sc_doc.cpp/.h` | scene files (`.fkscene`) and pose presets (`.fkpose`) |
| `scene/sc_ik.cpp/.h`, `scene/scene_ik_anim.inc` | IK solvers (two bones, joint by joint); the tab's IK and animated-capture parts |
| `scene/sc_animenc.cpp/.h` | animated capture writers: APNG, GIF (median cut, LZW) and PNG frames |
| `scene/sc_readback.cpp/.h` | GPU read-back of the 3D picture for captures (Aurora's encoder-task extension point and one of its internal headers) |
| `scene/sc_image.c/.h`, `third_party/stb/` | background images through stb_image v2.29 (public domain or MIT, `third_party/stb/LICENSE`) |
| `mv_stage.c/.h`, `mv_pose.c` | drawing several models in one picture (camera tiles, backgrounds, the viewer's or a game place's lights and fog), the game's arena and stage tables, joint edits on a pose |
| `mv_census.c/.h` | the animation census (`--anim-census`) |
| `tk_docks.cpp/.h` | the three-dock layout of the New arenas and Stages tabs |
| `tk_testgame.cpp/.h` | **Test in game…**: the test folder, the game program and its arguments |
| `tk_modelpane.cpp/.h` | a model in the view (camera, light, animation, view options), shared by the viewer and the import preview |
| `tk_options.h` | the command-line options |
| `isotool/fk_iso.c/.h` | the disc patcher library; `isotool/fk_isotool.c` its command-line front end |
| `mv_*.c/.h` | the viewer and importer core (disc, catalogue, model, HSD drawing, export, archive graph and writer, glTF import, texture codecs) |

The files under `tools/` are listed in "Tests".

## Technical notes

* HSD's camera sets the viewport with `GXSetViewportJitter(left, top, w, h, 0, 1, VIGetNextField())` for the interlaced render mode. With
  field 0 Aurora's version shifts the top by -0.5 and nothing is drawn under the native viewport policy; the toolkit's VI shim returns 1.
* GX keeps the scissor box in 11-bit fields with an offset of 342, so no scissor edge can lie past pixel 1705. HSD's camera scissors to
  its viewport; in a window wider or taller than that (maximized or fullscreen on a 1080p screen) the box would wrap and leave the 3D view
  empty. There the toolkit sets the render mode to the framebuffer divided by a whole factor and lets Aurora's stretch policy map those
  units onto the framebuffer (`mv_model.c`); smaller windows use pixel coordinates.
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
* The model importer's next steps (`IMPORT.md`, "Not supported yet"), more tabs (a block graph for the Scripts tab), drag and drop
  of files onto the window, a texture atlas view, HD texture packs by texture hash.

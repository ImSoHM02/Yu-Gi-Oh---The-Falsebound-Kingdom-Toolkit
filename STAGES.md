# Making map stages

The **Stages** tab makes a new map stage: the ground a mission is played on, with its terrain, heights, bases and scenery. You paint
it, the tab checks it the way the game reads it, and **Add to patch** puts it in the Patch tab's list. A new stage goes into a **mod
folder** only (Patch tab, **Mod folder…**): a patched disc has no room for a new map stage (its stage, base and minimap tables are full), so a patched image or an `.fkp` file
cannot carry one and refuses it with that reason.

The tab also places **props** (any model, as many as the limits allow, with a scatter brush and footprints that stop units) on a new
stage and on the game's own stages 0 to 22 ("Props" below).

`fk_stage` is the command-line twin (below).

Nothing of the game goes into a new stage. The terrain starts blank or generated; the scenery is generated, a model of your own, or a
reference such as `local:0:19` (stage 0's piece 19), which the game reads from your disc when it plays. A retail stage can be shown on
the map for reference (from your disc, read only), never copied.

## What a stage is

| Part | What it does |
|---|---|
| Id | 27 and 28 are free. 23 to 26 are stages the game has but never uses; a new stage with one of those ids replaces it. |
| Lights and fog | Copied from a retail stage (the donor): its lights and fog at the three times of day. |
| Terrain | 90 x 90 cells of 32 world units (the map runs from -1440 to 1440 on x and z) and 91 x 91 vertex heights. |
| Bases | Up to 8: position, radius, node type, heading. The list ends at the first unused slot. |
| Scenery | 20 placements with fixed jobs (below). |
| Minimap | 90 x 90 pixels, one per cell, made from the terrain. |
| Base names | A name and a description per base, shown in the map's status window, base list and popups. Without them the game names the bases "Base 1" to "Base 8" with no description. |

A mission is played on a stage when its table entry names it. **Try it with** (in the Stage frame) adds that entry for one mission
(`y01` is Yugi's first), to try the stage out.

### Terrain kinds

A cell's id is the arena a battle in the open on that cell is fought in; the wall stops units.

| Kind | Id | In the game |
|---|---|---|
| Road | 0 | arena 0, a road |
| Forest | 1 | arena 1, a forest; falling leaves over it on the map |
| Water | 2 | arena 2, water; splashes over it, the unit rings stay at height 0 |
| Wasteland | 4 | arena 4, a wasteland |
| Mountain | 5 | arena 5, the mountains; sparks of rock over it |
| Castle or town | 6 | arena 6, a castle courtyard |
| Field | 16 | arena 16, a field |
| Wall | 99 | no unit stands on it: a move that would put a unit's middle on it is refused |

**Other id** paints any id. Ids 0 to 18 are arenas (17 is fought as 3); any other id but the wall stops the game when a battle starts
on it: arena 19 has no camera positions, so the battle hangs, and there is no arena 20 or above, so the battle crashes. Checks shows
those cells as errors, and the stage is not written while they are there. Water does not stop units; only the wall does.

**The mod's own arenas.** Arenas made in the New arenas tab (19 taken over, new ones 20 to 49) and those of the mods it requires are
listed under the kinds, each with the arena it behaves like ("Arena 20 (like 1)", "Arena 21 (like 3, ArenaPack)"), and can be painted;
Checks then accepts their cells. An arena another mod folder beside it defines is listed greyed, with the hint: add that mod as
required in the New arenas tab (its folder name goes into `mod.ini`'s `requires`). Any other id stays an error, as the game would refuse
the whole terrain file.

### Bases

| Type | Battle at the base in arena | Defenders |
|---|---|---|
| 0 | 13 | -20 initiative, +500 ATK and DEF |
| 1 | 7 | -10, +400 |
| 2 | 6 | -5, +200 |
| 3 | 11 | +100 ATK and DEF |
| 4 | 8 | -5, +200 |
| 5 | 9 | none |
| 6 | 12 | none |
| 7, 9 | 14 | none |
| 8 | 10 | none |

The radius is in tens of world units. The mission script decides who owns each base and who is garrisoned there.

### Scenery placements

| Placement | Job |
|---|---|
| 0 | the ground |
| 1-8 | more scenery, where the placement puts it |
| 9 | the sky (scaled 2, 3, 2; it follows the clock) |
| 10-17 | the model of base 0-7: the map moves it to the base and turns it by the base's heading |
| 18 | nothing |
| 19 | the map's pointer (the white glove) |

Every piece can be **Generated** (the ground from your terrain, the sky, a fort sized by the base's radius), **Your file** (an HSD
model archive, such as one the Import tab saved) or **From the disc** (`local:<stage>:<piece>` or `battle:<arena>:<piece>`, read by
the game from your disc). The scenery is drawn at scale 2: one model unit is two world units. All the pieces of a stage together may
take at most 32 MB (0x2000000 bytes; each rounded up to 32).

The generated ground is one quad per cell over your heights, split along the same diagonal the game walks on, coloured by terrain kind,
with blocks for walls and trees on most forest cells.

## The tab

* **The map** (left): the terrain coloured by kind and shaded by height, the border (the map's edge, and dashed, the line units stay
  inside), the bases. The wheel zooms about the pointer, a right or middle drag pans, `0` fits the whole map. Cells no unit can reach
  are tinted red. Under the map: what is under the pointer, or the legend.
* **3D** (View): the stage in 3D, edited with the same tools (below, "The 3D view"). Map and 3D are two views of one stage: switch
  whenever you like; undo covers both.
* **Reference**: a retail stage on the map, read only, with its bases; in 3D its pieces, bases and terrain, read only but for props on
  stages 0 to 22 ("Props" below). **None: your stage** returns to yours.
* **Checks**: every problem the game would have, as you paint:
  * an error for a base on a wall, a base outside the area units walk, an unused base slot before a used one, a stage without bases,
    cells whose id is neither an arena that can hold a battle (0 to 18) nor the wall (one error per id, with the first cell);
  * a warning for bases that walls cut off from the others, bases that overlap, wall cells that meet only at a corner (a unit moving
    diagonally can slip through);
  * a note for open ground no unit can reach, and walls on the outer ring of cells (units never stand there).
  A click on a check shows the place. Add to patch is refused while there are errors.
* **Tool**:
  * **Terrain**: pick a kind, then **Brush** (paints while you drag), **Line** (from where you press to where you let go; a line of
    one cell's width is 4-connected, so a wall drawn with it has no corner gaps) or **Fill** (the connected area of one kind).
  * **Height**: **Raise**, **Lower**, **Smooth**, **Flatten** (to the height where the stroke starts) on the vertices under the brush,
    with a soft edge. **Strength** sets how fast.
  * **Bases**: drag a base on the map. Select an unused slot in the list, then click the map to place it. In 3D: click a base's model
    and drag it on the ground, turn it with the vertical ring.
  * **Scenery** (3D): move and turn placements 1 to 8.
  * **Props** (3D): any model on the stage, as many as the limits allow ("Props" below): **Place** puts one from Assets, **Scatter**
    paints many with a brush.
  * **Brush**: its radius in cells.
* **Bases**: the eight slots; the selected one's position, height (from the terrain), type, radius, heading, name and description
  (plain letters, digits and punctuation; Checks warns about other characters).
* **Scenery**: the twenty placements and what fills each one.
* **Stage**: the id, the mod's name, the donor, **Try it with**, trees, the seed of the generated colours and trees, the minimap.
* **Toolbar**: **New** (a blank stage, or a generated landscape from the seed: hills, a river, forests, roads, a walled compound with a
  gate, four bases), **Open…**, **Save** (`Ctrl+S`), **Save as…**, Undo and Redo (`Ctrl+Z`, `Ctrl+Y`; every stroke and change is one
  step, in the map and in 3D), Map or 3D, and the patch slot.

### The 3D view

The stage as the map draws it: the ground, the scenery of placements 1 to 8, the sky and the base models, every piece at scale 2 (the
sky at 2, 3, 2), lit by the donor's lights with its fog. **Day**, **Evening** and **Night** (the view's row) are the donor's three clock
keys, 07:00, 17:00 and 19:00 (the view opens on Day). The view's row also has the editor's tool (select, move, turn; scale for props), snapping and its camera: right drag orbits
(or looks around in Fly), W A S D with the right button held, middle drag pans, the wheel zooms, F frames the selection.

* **Painting on the ground.** With **Terrain** or **Height** the left button paints on the surface under the pointer: the terrain's own
  heights, the ground units walk on. A ring on the ground shows the brush; the Line tool draws its line on the ground while you drag.
  The generated ground follows every stroke as you paint. Each stroke is one undo step.
* **Bases.** With **Bases** a click on a base's model selects it. The move handle (W) drags it on the ground, the turn ring (E, only the
  vertical one) turns its heading, in whole units and degrees; its model follows, standing on the terrain. Every base's radius is drawn
  as a ring on the ground, with a line for the way it faces. Checks follow every move.
* **Scenery 1 to 8.** With **Scenery** a click selects a piece of placements 1 to 8; the handles or the fields move and turn it (whole
  units and degrees; there is no scale: the map draws every piece at 2). The stage writes the moved placements as
  `place.<n>.pos.<k>` and `place.<n>.rot_deg.<k>`; a placement you have not moved keeps the donor's place. The ground (placement 0)
  and the sky (9) stay where the donor has them; the base models (10 to 17) go where the bases are. **Assets** (under the view) opens
  the browser: a piece of the disc goes into the selected placement, or the first empty one of 1 to 8 (double-click, **Place**, or drop
  it on the ground). With **Ground** snapping on (the default here) a moved piece stands on the surface under it.
* **Map camera.** The game's camera on the map, looking at a point you choose: drag the diamond in the view, type the point, or pick a
  base. Its turn, pitch and distance start where every map starts (turn 180: from the south, looking north; pitch -60.2 degrees;
  distance 500), and go as far as the player can take them (pitch -80.2 to -5.7, distance 100 to 700). The game keeps the eye inside
  the map and 1 unit above the ground under it. **Look through it** shows what the player sees: the game's field of view (41.5 degrees
  vertically) and its 4:3 picture. The frame warns when the ground under the eye is higher than the eye (the game puts the eye inside the
  hill) or a rise stands between the eye and the point; **Too near the ground** tints every place where this camera, looking there,
  would end up inside the ground. The pointer's own light (white, 40 units above the pointer) is drawn at the camera's point, where the
  pointer starts; the game also tints whatever stands under the pointer (a pulsing gold on a base), which the view leaves out.
  A mission's map starts with the camera on a base (Yugi's first mission: the player's base, with
  the start values above), so **Base** under Map camera shows the opening picture of the map.

### Props

The **Props** tool (3D) puts models on the stage beyond its twenty placements: arena and stage pieces, single meshes of them, base
buildings, cut-scene models, monsters (playing their idle) or model files of your own, each with a position, a turn and a scale per axis,
in groups. The game builds each group into one model that fills one free placement of the stage (on a map 0 to 8 and 18: 9 is the sky,
10 to 17 the base buildings, 19 the pointer), so twenty copies of a house cost one house. Positions are world units; a prop at scale 1
is drawn at the map's size, as the stage's own pieces are (the map draws scenery at 2).

* **Place.** Double-click an asset, **Place**, or drag it into the view: the bottom middle of its box stands on the ground where it
  drops. Move, turn and scale it with the handles or the fields under **Selected** (free values; the scale field is the prop's own,
  the map's 2 left out), several at once, Ctrl+D, Delete; the stage's own placements stay as they are. The **Props** frame lists the
  groups with the placement each fills, and the meters under the view count the props, monsters, meshes and joints against the
  place's limits (512, 16, 2,048, 8,192) and the scenery against the scene buffer, as in the New arenas tab ("Props" in the README).
* **Scatter.** A brush that paints props on the ground: put one or a few assets on it (select one in Assets, **Add the selected
  asset**; one is picked at random for each prop), set the radius, the density (props per 100 x 100 world units: every prop keeps
  about that spacing from every other), the size range and **Random turn**, then drag on the ground. Each prop stands on the terrain
  with the bottom of its box. **Erase** takes out the brush's assets inside the ring (every prop when the brush has none). One stroke
  is one undo step; the meters follow it. Past a limit the stroke keeps what fits and stops, with the reason under the brush (the
  props, monsters, meshes, joints, or the scene buffer, as the game counts them).
* **Blocks units.** A prop that blocks units turns its footprint (the box of its model or mesh, at its place, size and turn about the
  vertical) into wall cells of the terrain, so units walk round it. On by default for the game's buildings: every base building model
  (the Buildings group of Assets: fortress, castle, base, fort, capital, town, village, terminal, machine core), whole or one of its
  meshes; off for everything else (trees, rocks, torches, monsters, cut-scene models, arena pieces: an arena's castle and its ring of
  trees are the same size, so size cannot tell them apart). **Blocks units** under Selected switches it per prop (**Default** goes back).
  The cells are tinted in the view and drawn as walls on the map; they follow the prop when it moves, turns, grows or goes, and undo
  brings them back. They are not painted into the stage: the terrain file the mod folder gets has them, the generated ground and the
  minimap are made from what you painted (no wall block stands inside a house). Checks and the walk check see them (a house on the
  straight line between two bases: "the straight line between them crosses a wall").
* **The game's stages.** With **Reference** on a retail stage 0 to 22, the 3D view shows it as the map draws it (its pieces, the base
  buildings at its bases, its terrain, lights and fog), read only, and the Props tool places props on it: written as
  `[props.stage.<n>]`, the free placements are the stage's own (stage 3: 2, 4, 8, 18). Its terrain is the disc's, which a mod folder
  cannot change today, so **Blocks units** is shown unavailable there. The tab's primary slot then adds the props alone.
* **One file.** The New arenas tab and the Stages tab edit one set of props: one mod folder, one `data/props.toml` (both tabs' entries
  write the same file; when the props change, both entries are out of date and the Patch tab's **Update all** rebuilds them). Each tab's
  undo covers its own places. The New arenas tab's **Open mod folder…** reads a folder's stage props too.

### The stage project

**Save** writes a `.fkstage` file: a text file with the id, donor, bases, pieces, the placements moved in 3D (`[place.<n>]` with
`pos` and `rot`) and the whole terrain (90 rows of ids in hex, 91 rows of heights). It holds only your own work. The stage's props
follow at the end as comment lines (`#@ ` and the lines of `data/props.toml`; `#@file <path in the mod> = <the file it came from>` for a
model file of your own, read again from there when the project opens); `fk_stage` skips them.

## The mod folder

Add to patch puts one entry in the Patch tab's list, "New stage 27 (mod folder only)", and when the stage has props a second one,
"Props (mod folder only)". **Mod folder…** writes:

    <mod folder>/
      mod.ini
      data/stage27.toml                  the stage entry: donor, scenery pieces, bases, placement flags (and the Try it with mission)
      data/props.toml                    the props of every place: [props.stage.27], [props.stage.3], [props.arena.20] ...
      props/<name>                       model files of your own that props use
      files/map027_map_027.dat           the terrain (41,248 bytes), with the footprints of the props that block units as wall cells
      files/MAP027W.DAT                  1,236 zero bytes, a file the game reads with every mission
      files/Texture/MINIMAP.MRG/027.tpl  the minimap (a 90 x 90 CMPR texture of 4,672 bytes)
      stage27/ground.dat ...             the generated pieces and your own

The entry in `data/stage27.toml`:

    [new_stage.27]
    donor = 0
    scenery.0 = "stage27/ground.dat"
    scenery.1 = "local:0:10"           # a piece of the disc (a building) in placement 1
    scenery.9 = "stage27/sky.dat"
    scenery.10 = "stage27/fort_large.dat"
    scenery.19 = "local:0:19"
    place.1.pos.0 = 340                # placement 1 moved and turned in 3D (with scenery.1 = "local:0:10" above)
    place.1.pos.1 = 10
    place.1.pos.2 = 180
    place.1.rot_deg.0 = 0
    place.1.rot_deg.1 = 30
    place.1.rot_deg.2 = 0
    place.9.flags_f = 0
    place.19.flags_e = 0
    place.19.flags_f = 0
    base.0.x = 450.00        # half the world position
    base.0.z = -450.00
    base.0.y = 4.50          # the terrain's height there
    base.0.radius = 13
    base.0.type = 5
    base.0.heading = 0
    base.0.name = "Iron Keep"
    base.0.desc = "The enemy's last stronghold."
    base.4.type = 255        # no base 4

    [mission.0.0]            # Try it with y01
    stage = 27

And in `data/props.toml` (README, "Props"; `# prop.<n>.blocks` is the toolkit's own note of a prop whose **Blocks units** differs
from the default, read back by the toolkit, skipped by the game):

    [props.stage.27]
    # group.0 = "Village"
    prop.0.asset = "local:0:10"
    prop.0.pos = [-100, 0, 805]
    prop.0.rot = [0, 37, 0]
    prop.0.scale = 0.6
    prop.1.asset = "monster:24"
    prop.1.pos = [-300, 0, -600]
    # prop.1.blocks = true

## fk_stage

    fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--mission y01] [--name NAME]
    fk_stage check <file.fkstage> [--arenas <mod folder> [--iso <iso>]] [--console]
    fk_stage mod <file.fkstage> --mod-dir <folder> [--name NAME]
    fk_stage export <file.fkstage> --out <folder>

`new` writes a blank stage project, or with `--sample` the generated landscape. `check` prints every check and ends with status 1 when
there are errors. `mod` writes the mod folder (the same files as the tab, and `mod.ini` when the folder has none); `export` writes the
files without `mod.ini`. No disc is needed. `--arenas` judges the terrain's ids by a mod folder's arenas (its `data/*.toml`
`[new_arena]` entries and those of the mods its `mod.ini` requires, found beside it); `--iso` reads the donors' camera masks from the
disc (without it a donor's masks count as passing). `mod` judges by the folder it writes into. `--console` adds the console's walk
check (open ground on the two sides of a wall within 220 units; "Painting a stage that plays well").

## Test hooks

`stages.<verb>` (README, "Test hooks"): `new:blank|sample[:seed]`, `id:<n>`, `donor:<n>`, `name:<text>`, `mission:<y01|none>`,
`open:<path>`, `save:<path>`, `mode:paint|height|bases`, `shape:brush|line|fill`, `kind:<id>`, `htool:raise|lower|smooth|flatten`,
`brush:<cells>`, `rate:<strength>`, `paint:<x>,<z>` (one dab at a cell), `line:<x0>,<z0>,<x1>,<z1>`, `rect:<x0>,<z0>,<x1>,<z1>`, `fill:<x>,<z>`,
`height:<x>,<z>,<amount>[,<level>]` (the height tool at a vertex), `base:<n>:<x>,<z>[,<radius>,<type>,<heading>]` (world units),
`basename:<n>:<text>`, `basedesc:<n>:<text>`, `baseoff:<n>`, `selectbase:<n>`, `piece:<n>:gen:<ground|sky|fort|fort_large|fort_small>|file:<path>|ref:<local:S:P>|none`, `undo`,
`redo`, `view:map|3d`, `tod:<0..2>`, `cam:<yaw deg>,<pitch deg>,<distance>`, `camtarget:<x>,<y>,<z>`, `ref:<stage>|none`, `fit`,
`addpatch`, `mapdrag:<x0>,<z0>,<x1>,<z1>` and `mapclick:<x>,<z>` (real mouse events on the map, world units; they paint, drag bases or
place them as the current tool does), `info` (logs the cell counts and the checks), and the checks `expecterrors:<n>`,
`expectwarnings:<n>`, `expectissue:<text>`, `expectnoissue:<text>`, `expectunreachable:<n>`, `expectcell:<x>,<z>,<id>`,
`expectheight:<x>,<z>,<min>,<max>` (a vertex), `expectbase:<n>:<x>,<z>|off`, `expectpreview:<pieces>` (the pieces the 3D view draws),
`expectundo:<steps>`. The 3D view: `mode:scenery`, `3d.<verb>` (the shared editor's verbs, README "Test hooks": objects 0 to 19 are the
placements, the base models are 10 to 17), `paint3d:<x0>,<z0>[,<x1>,<z1>]` (a click or a stroke of the current tool on the surface,
world units, through the view's own input), `mapcam:<x>,<z>[,<yaw>,<pitch>,<distance>]` (degrees), `mapcambase:<n>`, `mapcamstart`, `mappointer:<x>,<z>|off` (where the pointer and its light stand; off: at the camera's point),
`look:1|0`, `mapcamshow:1|0`, `mapcamscan:1|0`, `assets:1|0`, `footprint:<x>,<z>,<hx>,<hz>,<deg>[,<id>]` (wall cells, or the id, under a box
on the ground), `footprintsel[:<id>]` (the selected object's box), `benchground:<n>` (logs how long the generated ground takes),
`logbases` (logs the bases and the moved placements), and the checks `expectmapcam:<x>,<y>,<z>` (the camera's eye, 1 unit),
`expectcamnote:1|0` (the camera's warning), `expectcamscan:<min>[,<max>]` (cells where it ends in the ground), `expectplace:<n>:<x>,<y>,<z>,<rx>,<ry>,<rz>|unset`,
`expectheading:<n>:<deg>`, `expectgroundbuilds:<min>[,<max>]`, `expectstrokes3d:<n>`. Props: `mode:props`, `ptool:place|scatter`,
`props.<verb>` on the stage shown (the New arenas tab's props verbs, README "Test hooks", plus `blocks:<n>=0|1|auto`,
`expectblocks:<n>=0|1`, `logbox:<n>` (the prop's box at its size and whether it blocks units), `brushasset:<reference>[,<mesh>]|none`,
`brush:radius=<units>|density=<per 100 x 100>|size=<min>,<max>|turn=0|1|mode=paint|erase`, `expectstroke:<n>[,<max>]` (props the last
stroke added or removed), `expectstopped:<text>|none` (why it stopped)), `scatter3d:<x0>,<z0>[,<x1>,<z1>]` (a stroke of the brush on the
surface through the view's own input), `logfeet` (the footprint cells by row and their count), and the checks `expectfeet:<min>[,<max>]`
(wall cells of the props' footprints), `expectwall:<cx>,<cz>,0|1` (whether the cell is a wall in the terrain the mod folder gets);
`logbases` logs the bases of the stage shown (a retail one too). The 3D objects 20 on are the props. Dialog ids: `stage_open`,
`stage_save`, `stage_piece`, `props_file`. `tools/stage3d_test.py` and `tools/stageprops_test.py` drive all of it.

## Painting a stage that plays well

Found by playing painted stages; **Checks** warns about the first two (the walk check; warnings, never errors):

* **Units walk in straight lines** between where they are and where they are sent. A gate in a wall must lie on the straight line
  between the bases on either side of it, or units bump into the wall and stay there (an enemy stood at a compound's corner for a whole
  mission). Checks names every pair of bases whose straight line crosses a wall, and the first wall cell on it. Where a gate cannot
  lie on that line, give the mission's enemy units routes through it (the Scripts tab's Map view, **Enemy routes**: a point just inside
  and one just outside the gate, each in its middle); player teams are steered by the player.
* **Keep heights below about 150 units.** The map camera looks down from a fixed height: on ground about 200 units high it ends up inside
  the hill. Checks counts the points above 150 and shows the highest; in 3D, **Map camera** shows it from the player's eye and tints the
  places where it happens.
* **Walls stop units, not fights.** Two teams pressed against the two faces of a wall can touch through it (their radii reach 110 units
  each), and the battle takes the point between them. On the PC the game moves that point off the wall, so a wall of any thickness is
  safe. On the console the original game crashes when that point is a wall cell: a terrain meant for a patched disc needs open ground on
  the two sides of a wall more than 220 units apart. The toolkit writes new stages to mod folders (PC only), so the Stages tab does not
  show this one; `fk_stage check --console` does.
* **Bases**: a blank stage starts with two bases (so the "stage without bases" error cannot come from **New > Blank**), and generated
  forts in all eight scenery slots of the bases. The scenery choice **fort** is written as `fort_large` or `fort_small` by the base's
  radius.
* **Placing a new mission's units on a new stage**: the Scripts tab's Map view shows the Stages tab's stage of that number (or the
  stage of the mod folder the missions were read from), with its bases, so units can be dropped into them.
* **Bases a script sets up**: give each base an owner, an attitude and its gold. Retail bases in play are `owner=other` (or a side)
  with an attitude of 1 to 5 (garrison healing depends on 0 to 5). In the Map view a base that gets an owner also gets attitude 2 and
  kind 0 when its line had none, and its attitude and gold (`value`) can be set beside the map; the check warns about a base in play
  whose attitude is outside 0 to 5.

## Limits

* Two new ids (27, 28) and the four unused ones (23-26): six stages at most.
* The generated scenery is coloured by its vertices, without textures.
* Battles in the open use the retail arenas the terrain ids name; new arenas are not part of a stage.
* Props that block units do so only on new stages: a retail stage's terrain is the disc's.
* The 3D view can draw only so much geometry a frame: some twenty copies of a heavy model (a whole arena piece such as arena 1's ring
  of trees, 400 KB) close the toolkit (also in the New arenas tab). Scatter light models, single meshes, or fewer copies.

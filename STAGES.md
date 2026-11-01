# Making map stages

The **Stages** tab makes a new map stage: the ground a mission is played on, with its terrain, heights, bases and scenery. You paint
it, the tab checks it the way the game reads it, and **Add to patch** puts it in the Patch tab's list. A new stage goes into a **mod
folder** only (Patch tab, **Mod folder…**): a patched disc has no room for a new map stage (its stage, base and minimap tables are full), so a patched image or an `.fkp` file
cannot carry one and refuses it with that reason.

The tab also places **props** (any model, as many as the limits allow, with a scatter brush and footprints that stop units) on a new
stage and on the game's own stages 0 to 22 ("Props" below).

`fk_stage` is the command-line twin (below).

A new stage looks like the game's own maps: its ground is made from a game stage's **tiles** by the rule the game's grounds follow, with
the game's forests, rivers and sea over it, the game's sky, pointer and base buildings. Every one of them is a **reference**: the mod
names a piece or an image of your disc (`local:3:5`, stage 3's ground), and the game reads it from your disc when it plays. Nothing of
the game goes into the mod folder; the pictures the tab shows of them (the palette's swatches, the map's ground, the 3D view) are read from
your disc and stay in memory. A stage can also **start from one of the game's stages** (New > From a game stage), keeping only your
changes ("A stage started from a game stage" below).

## What a stage is

| Part | What it does |
|---|---|
| Id | 27 and 28 are free. 23 to 26 are stages the game has but never uses; a new stage with one of those ids replaces it. |
| Tiles | The game stage (0 to 22 but 16 and 17, whose grounds are modelled corridors) whose ground tiles, forest, river and sea the ground is made with. |
| Lights and fog | Copied from a retail stage (the donor): its lights and fog at the three times of day. It starts as the tiles' stage. |
| Terrain | 90 x 90 cells of 32 world units (the map runs from -1440 to 1440 on x and z) and 91 x 91 vertex heights. You paint the cells with round brushes, or draw roads, rivers and coasts as curves whose cells follow from them ("Curves"); the game reads the cells. |
| Bases | Up to 8: position, radius, node type, heading. The list ends at the first unused slot. |
| Scenery | 20 placements with fixed jobs (below). |
| Minimap | 90 x 90 pixels, one per cell, made from the terrain in the game's minimap colours. |
| Base names | A name and a description per base, shown in the map's status window, base list and popups. Without them the game names the bases "Base 1" to "Base 8" with no description. |

A mission is played on a stage when its table entry names it. **Try it with** (in the Stage frame) adds that entry for one mission
(`y01` is Yugi's first), to try the stage out. **Test in game…** in the toolbar starts the game program on the stage's map
through that mission (README "Test in game").

### Terrain kinds

A cell's id is the arena a battle in the open on that cell is fought in; the wall stops units. The palette (Tool: Terrain) offers the
kinds the chosen tile set has a look for, each with the set's own square as its swatch:

| Kind | Id | In the game | Its look |
|---|---|---|---|
| Field | 16 | arena 16, a field | the set's field square |
| Road | 0 | arena 0, a road | the set's road square |
| Wasteland | 4 | arena 4, a wasteland | the set's sand square |
| Mountain | 5 | arena 5, the mountains; sparks of rock over it | the set's rock square |
| Barren earth | 15 | arena 15 | the set's earth square |
| Forest | 1 | arena 1, a forest; falling leaves over it on the map | the forest floor under the game's canopy and trunks |
| River | 17 | arena 3, the forest river | the game's river water over grass (the game's rivers lie on cells of 17 and 3) |
| Water | 2 | arena 2, water; splashes over it, the unit rings stay at height 0 | the game's sea and surf (no ground) |
| Blocks units | 99 | no unit stands on it: a move that would put a unit's middle on it is refused | none of its own: the ground of its neighbours |

A kind the set has no square for is left out: wasteland on a set without it, field and road on the desert sets (6 and 19), and the castle
(6) on every set. **Blocks units** is a layer over the ground, as the walls on the game's maps are models standing on the ground: its
cells show the ground round them. A visible wall is a prop (a model that blocks units, "Props" below).

**Other id** paints any id. An id the set has no square for (a mod's arena, the castle, arenas 7 to 14...) is a battle layer too: the cells
keep their id (the arena the game fights there) and show a **Ground look** of the set picked beside it (Automatic: the look of the arena
it is like when the set has it, else field). Ids 0 to 18 are arenas (17 is fought as 3); any other id but the wall stops the game when a battle starts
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

On the game's stages placements 0 to 8 have fixed jobs: 0 the surf, 1 and 3 the sea, 2 and 4 the river, 5 the ground, 6 the forests, 7
walls, 8 bridges. A new stage puts its pieces at the same places.

Every piece is the game's or your own: **the game's** (the pieces made from the tile set, below; the game's building of the base's node
type), **From the disc** (`local:<stage>:<piece>` or `battle:<arena>:<piece>`, read by the game from your disc) or **Your file** (an HSD
model archive, such as one the Import tab saved). A new stage starts with the ground, forest, river and sea made from the tiles at 5, 6,
2 and 4, 1 and 3, and 0; the tiles' stage's sky (`local:3:9`) and pointer (`local:3:19`); and at each base the game's building of its node
type, from a game stage that has a base of that type (the tiles' stage first), which follows the type when it changes. A forest, river or
sea piece with nothing to cover (no cells of its kind) writes nothing and leaves its placement free. The scenery is drawn at scale 2:
one model unit is two world units. All the pieces of a stage together may take at most 32 MB (0x2000000 bytes; each rounded up to 32).

### The ground: the game's tiles

The ground is made the way the game's own are: one quad per land cell over your heights; each grid point's material is the material most
of its four cells have (a forest cell counts as the set's choice, usually field; water is not counted, or counts as the beach on stages 0
and 4; a tie goes by the set's priority); each cell shows the square of the tile set whose four corners hold those materials, turned to
fit, with the UVs the set's stage uses. The squares and turns are read from that stage's own ground and terrain on your disc. Forest cells
show the forest floor; water cells have no ground (the sea lies there). The game's forests are always ringed by field: a forest cell next
to another ground (a road painted against a forest) shows that ground's transition instead of the forest floor, so the road's edge meets
a matching edge rather than a hard line.

* **Patterns the set lacks.** A cell whose corners the set has no square for (two materials corner to corner, three materials at one
  cell, two materials the set has no edge between, such as wasteland against mountain on stage 3) shows a plain square and looks blocky.
  Checks warns with the count and the first cell; widen one region by a cell, or pick the tile by hand.
* **Tiles by hand** (Tool: **Tiles**): the set's atlas, read from your disc; click a square, pick a turn, and paint it on cells with the
  brush. **Automatic** paints the rule's own square back. The map's **Ground** view marks hand-picked cells with a yellow frame. The
  picks are saved in the `.fkstage` and drawn into the mod's ground.
* **The overview** (Stage: **Overview**): the ground's second texture, a painting of the whole map that gives half its colour. **Made from
  the terrain** paints your own the way the game's look: the tiles' colours softly blurred with a grain, forests darker (their canopy's
  shadow), river beds grey-brown, the sea as the beach, a dark spot under each base; it is the mod's own picture (256 x 256, in the
  ground's file). **The stage's own** takes the tiles' stage's by reference, which suits a stage started from it.

### Forests, rivers and the sea

Each is the game's piece of that job, made over your cells, with the textures of a game stage's piece by reference (the tiles' stage's
when it has one, else the nearest look: stage 3's forest, stage 7's river, stage 0's sea), that piece's materials and texture settings,
and its material animations read from your disc and written again with the same values:

The shapes follow the game's own, measured on its stages: smooth lines over the cell grid, not the cells' stairs.

* **Forest** (placement 6): a canopy over the forest cells (8 model units over the ground inside) with a smooth outline slightly inside
  the forest's cells, as the game's, and a skirt of trunks along it.
* **River** (placements 2 and 4): the game's two layers, the added ripples and the water body with its banks faded, as a strip along the
  smooth middle line of the river cells, with a cross-section about every cell square to it; the strip is a little narrower than the
  river cells (the game's are: the outer river cells show their ground at the banks). Where a river forks, the arms meet in one piece,
  closed with a fan. A road painted across a river gets a bridge and the river runs on under it ("Beaches and bridges" below); a river
  that ends on the map narrows at its end. They scroll as the game's do. The
  game's rivers lie in a bed 8 units below their banks, so their water sits between the banks: **Carve river beds** (Tool: Height)
  lowers the ground along the river's middle line that way, and Checks warns where a river's middle lies as high as its banks (its
  water floats over the ground). A river takes the brightness of the stage's lights: next to stage 7's look it takes stage 7's (Lights,
  fog).
* **Sea and shore**, as the game's sea stages have them: a smooth shoreline round the land cells (touching their outer corners,
  bridging the notches between them); the ground goes past the land cells to it and on to a line a cell further out, sunk under the
  sea's upper layer (the ground shows through the surf); the **sea** (placements 1 and 3) begins on that line; the **surf** (placement
  0) is a band three quads wide from the shoreline to three cells out, with the game's scrolling foam and its fade, which makes the
  water lighter near the coast and darker further out. The sand along the coast is the automatic beach (below); water also counts as
  the beach in the tile rule of stages 0 and 4. A narrow inlet (under about six cells) fills with surf from both sides.

### Beaches and bridges

Both as the game's own stages have them, both on for a new stage (Stage page, **Beaches and bridges**; a project of an earlier version
opens with both off).

* **Sand beach.** The game's beaches are wasteland cells along the sea: on stages 0, 3 and 10 almost every coastal cell is sand, the band
  is 1 to 5 cells deep (most often 2 or 3) and its inner edge wanders; it meets only field (or barren earth), never a road or a forest.
  The beach does the same along every coast: field cells within the **Width** of the smooth shoreline (in cells, 2.5 by default: the
  game's stage 3 averages 2.6) become wasteland, with the edge wandering by up to about a cell, every coastal field cell included. Cells
  of another kind stay as you painted them, and no sand is put beside a road, a mountain or another kind the tiles have no edge to
  sand for. **The sand plays as wasteland**: a battle on it is fought in arena 4 (the desert dunes) with the wasteland terrain for the
  traits (units walk it as any open cell). The ground shows the tile set's sand square and its edges, the overview and the minimap paint
  it sand. It is made from your cells, not painted into them: the map, 3D view, ground, minimap, checks and terrain file show it, and
  switching it off gives your field back. The Terrain tool's **Sand beach** brush **Erase** takes the sand off the cells under the brush
  (they keep what you painted), **Give back** returns it. On a stage started from a game stage only the coast you changed gets sand.
  A tile set without a sand square (stages 1, 2, 6 to 9, 11 to 14, 18, 19, 21, 22) makes no beach, with a note under Checks.
* **Bridges.** Wherever a road you paint crosses a river, the game's own bridge stands over it: stage 14's piece 8 (`local:14:8`, by
  reference: one joint with its deck and sides, the same bridge as stages 7, 11 and 13), one per crossing. It is turned along the road,
  stretched along its length to reach a cell past each bank (the game's own are 1 to 1.5 times long; never shorter, at most twice) and
  stands at the banks' height. The road's cells between the banks become river cells, as the game's cells under its bridges are (id 17,
  fought as arena 3, the river's colour on the minimap), so the river runs on under the bridge with no taper; units cross rivers anywhere
  in the game, the bridge is a look. **Checks** warns about a crossing more than 30 degrees from square (the game's bridges all cross
  square: the deck's ends stand over the water on one side), a bridge stretched past 1.5 times, and a river too wide for it at twice.
  Bridges are listed in the outliner under **Bridges**; **Selected** shows one (its crossing, the river's width and angle, its length
  and height) with **Nudge x, z** and **Turn** fields, **Remove** (the river still runs on) or **Put back**, and **Reset**. In 3D the
  Scenery and Props tools pick them: the move handle slides one on the ground, the turn ring turns it, Delete removes it. A nudge, turn or
  removal is kept with the crossing (found again by its place) as you paint on. The bridges are props of the stage: the stage's own
  entry writes them (`[props.stage.<id>]`, group 19 in placement 8 when it is free, props 4032 on), so your own props keep their
  numbers below 4032 and groups below 19. On a stage started from a game stage only crossings you painted get one (the game's own bridges
  stay its piece 8).

### Curves

The game reads a map as a grid of cells, but roads, rivers and coasts are drawn as **curves** (Tool: **Curves**): smooth lines through
points you place, saved in the project as your own data. The cells under them follow from them, and the river and the sea are made
from the lines themselves.

* **Road**: a line of road cells, its **width** in cells (2 to 6, 3 by default). The ground shows the tile set's road squares there, as
  the game's roads are tile-based; a road shows about a cell narrower than its cells (each grid point takes the material most of its
  four cells have), so it needs two cells at least.
* **River**: the game's river water along the line, its **width** the water's (1 to 9 cells). Its cells reach a little wider (the water
  is 0.82 of them, as on the game's stages, so the outer cells show their ground at the banks). The strip follows the drawn middle line
  and width, with a cross-section a cell apart square to it. A river that ends on another (its end within the other's water and a
  cell) makes a fork, closed with a fan; one that runs into the sea or a lake keeps its width and ends a cell past the shore (the surf
  covers the joint), taking no cells in the water; one that ends on dry land narrows.
* **Coast**: a closed shape of sea or lake, or of land (**Island**): its line is the shoreline. The surf's first line lies on it and the
  sea's edge, the sunk ground's rim and the surf's outer edge a cell, a cell and three cells out, as on the game's coasts. A sea that
  meets the map's edge is a shape that runs past it: points may lie up to 8 cells beyond the edge, and only the line inside the map
  makes a shore. A closed shape reads better than an open shoreline with a sea side: its inside is never in doubt, and an island or a
  lake is the same tool.

**Drawing.** Click points on the map or on the ground in 3D, then Enter or a double click (Esc cancels; clicking a coast's first point
closes it); or drag freehand: the stroke is simplified to a few points of a smooth line. A road's or river's end placed within a cell of the map's edge goes onto the edge (it runs off the map). **Editing.** Click a curve's line to select it
(the Inspector shows it under Selected: its kind, width or inside, its cells and points): drag its points, double-click its line to
add a point, Delete removes the selected point (or the curve when none is selected). Every edit is one undo step. While a curve is
drawn or selected the cells it takes are tinted (**Show the cells a curve takes**).

**Curves and painted cells.** A curve's cells are those whose middle lies inside the coast's shape, or within half the road's or river's
cell width of its line (made 4-connected: a diagonal step takes the cell nearer the line). They sit over the painted cells, in this order:
coasts (water), islands (land: the painted ground comes back, or field over painted water), rivers (never in the water), roads on top (a
road across a river takes those cells; with **Bridges** on, the crossing goes back to river cells under the game's bridge, as on the
game's stages, and the drawn river's water runs on under it). **A wall painted by hand stays a wall** under any curve. The painted cell
under a curve is kept: painting there changes the kept cell (the curve's stays shown), and it comes back when the curve moves away or
goes. Fill fills the cells as shown and stops at curves. The automatic sand beach follows a drawn coast as it follows a painted one.
Cell-painted rivers and coasts (no curves) are made as before, from their cells.

### A stage started from a game stage

**New > From a game stage…** (0 to 22) opens that stage as the new one: its terrain, bases (with their names and descriptions, shown as
the name fields' hints), pieces, lights and fog, all read from your disc. The mod writes `vanilla = <stage>` and only what you change:

| You change | The mod writes |
|---|---|
| cells (painted, filled, a prop's footprint that blocks units) | `terrain.cells`: the changed rectangles, `[row, column, id]` or `[row0, column0, row1, column1, id]` |
| heights | `terrain.heights`: the changed grid points (world units) |
| a base (moved, its type, radius, heading; removed) | its `base.<n>.*` (`y` from the patched terrain) |
| a base's name or description | `base.<n>.name`, `base.<n>.desc` (empty: the game's own) |
| a piece | `scenery.<n>` (**Stage N's own** keeps the game's) |
| the ground under changed cells or heights | the ground made again: the rule with the stage's tiles where you changed it, and everywhere else the stage's own squares, turns and modelled polygons (its cut cells and coasts), with its own overview (by reference); the forest, river or sea made again when the changes touch them |
| props | `[props.stage.<id>]`, as on any new stage |

**Minimap**: Automatic keeps the game stage's minimap until you change cells, then writes one made from the changed terrain in the game's
colours; **The stage's own** keeps the game's (Checks warns that it does not show the changed cells). The project file keeps only the
changes (`vanilla = 5` and the changed cells, heights and bases); opening it reads the stage from your disc. Lights and fog are the
stage's own; its tile set too.

## The tab

The tab has the toolkit's editor layout (README, "Editor layout"): the view bar across the top, the **Scene** dock on the left, the map
or the 3D view in the middle with the **Assets** tray under it, and the **Inspector** on the right with its pages **Tool**, **Selected**
and **Stage**. Each dock folds to a thin rail (`[`, `]` and `\`, or the chevrons) and keeps its size and state between runs.

* **The map** (the middle): the ground as the game draws it (the toolbar's **Ground**, the default: each cell's tile, the sea up to the
  shoreline the pieces use with a light line on it, the river strips along their lines, the forests darker inside the canopy's outline,
  the cells that block units darker), or the terrain coloured by kind and shaded by height (**Kinds**); with the Curves tool the curves (white lines, the
  selected one yellow with its points), the brush (a circle, or its rough outline), the border (the map's edge, and dashed, the line
  units stay inside), the bases. **Grid** draws the cell grid over either view (every cell when cells are 5 pixels or more, else every
  tenth). The wheel zooms about the pointer (Ctrl + the wheel sizes the brush), a right or middle drag pans, `0` fits the whole map.
  Cells no unit can reach are tinted red. Under the map: what is under the pointer, or the legend.
* **3D** (View): the stage in 3D, edited with the same tools (below, "The 3D view"). Map and 3D are two views of one stage, wrapped by
  the same docks: switch whenever you like; undo covers both.
* **Scene** (the left dock): **Reference**, a retail stage on the map, read only, with its bases; in 3D its pieces, bases and terrain,
  read only but for props on stages 0 to 22 ("Props" below); **None: your stage** returns to yours. Under it the outliner: the twenty
  placements and what fills each, the eight bases with their names, the bridges, the curves (when there are any; a click takes the
  Curves tool),
  and the props under their groups, with a filter. A click selects
  (the Inspector shows it under Selected; in 3D the object too, when the active tool lets it be picked), a double click shows it on the
  map or frames it in 3D.
* **Checks** (the summary at the right end of the view bar: "No problems", or the count of errors and warnings with their icon; a click
  lists them): every problem the game would have, as you paint:
  * an error for a base on a wall, a base outside the area units walk, an unused base slot before a used one, a stage without bases,
    cells whose id is neither an arena that can hold a battle (0 to 18) nor the wall (one error per id, with the first cell);
  * a warning for bases that walls cut off from the others, bases that overlap, wall cells that meet only at a corner (a unit moving
    diagonally can slip through);
  * a note for open ground no unit can reach, and walls on the outer ring of cells (units never stand there);
  * the props' checks ("Props" below).
  **Go to** on a line shows its place: the base (selected), the cell (marked on the map), the prop or the group. Add to patch is refused
  while there are errors.
* **Tool** (the Inspector's first page):
  * **Terrain**: pick a kind (its swatch is the tile set's square, the game's water and river, the forest's canopy), then **Brush**
    (a round brush that paints while you drag: a cell is painted when its middle lies inside the circle; **Rough edge** makes its
    outline wander like the game's own field and forest edges, the same noise along a stroke so dabs join), **Line** (from where you
    press to where you let go; a line of one cell's width is 4-connected, so a wall drawn with it has no corner gaps) or **Fill** (the
    connected area of one kind as shown; it stops at curves). **Sand beach** (with the beach on): **Leave** (the brush paints kinds),
    **Erase** or **Give back** the automatic sand under the brush.
  * **Curves**: **Road**, **River** or **Coast**, its width (roads and rivers) or **Water** | **Island** (coasts), **Show the cells a
    curve takes**, and the list of curves ("Curves" above).
  * **Height**: **Raise**, **Lower**, **Smooth**, **Flatten** (to the height where the stroke starts) on the vertices under the brush,
    with a soft edge. **Strength** sets how fast. **Carve river beds** lowers the river cells' ground into a bed.
  * **Tiles**: the tile set's squares by hand ("The ground: the game's tiles").
  * **Bases**: drag a base on the map. Select an unused base in the Scene list (or the Bases list under Stage), then click the map to
    place it. In 3D: click a base's model and drag it on the ground, turn it with the vertical ring.
  * **Scenery** (3D): move and turn placements 1 to 8.
  * **Props** (3D): any model on the stage, as many as the limits allow ("Props" below): **Place** puts one from Assets, **Scatter**
    paints many with a brush; the **Props** frame with the groups follows.
  * **Brush**: its radius in cells (0.5 to 12, fractional; Ctrl + the wheel over the map or the 3D view), for Terrain, Height and Tiles.
  * **Map camera** (3D, "The 3D view" below).
  When the Inspector is narrow the seven tools (and the other wide switches) become a drop-down.
* **Selected** (the second page): the selected base (its position, height from the terrain, type, radius, heading, name and description:
  plain letters, digits and punctuation; Checks warns about other characters), the selected placement (what fills it; in 3D placements
  1 to 8 also their place and turn), the selected bridge, the selected prop, the selected group, or the selected curve (Road | River or
  Water | Island, its
  width, its cells, its points with the selected one's column and row, **Delete point**, **Delete curve**).
* **Stage** (the third page): the id, the mod's name, the donor (on a stage started from a game stage: that stage and a count of your
  changes), the **Tiles**, the **Overview**, **Try it with**, the seed of New > Generated landscape, the minimap (Automatic, Made from
  the terrain or the stage's own on a stage started from a game stage); **Beaches and bridges** (the sand beach and its width, what it
  plays as, the bridges and how many stand); then **Bases**, the eight slots with their names, types and radii (a click shows one under
  Selected).
* **Assets** (the tray under the view): the asset browser in 3D, and the meters on its top line (scenery bytes, props, monsters,
  meshes, joints), which stay when the tray is folded.
* **Toolbar**: **New** (a blank stage; a generated landscape from the seed: hills, a river in its bed, forests, roads, a walled compound
  with a gate, four bases; or **From a game stage…**), **Open…**, **Save** (`Ctrl+S`), **Save as…**, Undo and Redo (`Ctrl+Z`, `Ctrl+Y`;
  every stroke and change is one step, in the map and in 3D), Map or 3D, on the map **Kinds** or **Ground** (the default) and **No
  grid** or **Grid**, and the patch slot.

### The 3D view

The stage as the map draws it: the ground, the scenery of placements 1 to 8, the sky and the base models, every piece at scale 2 (the
sky at 2, 3, 2), lit by the donor's lights with its fog. The pieces made from the tiles are drawn with their textures filled from your disc,
as the game fills them; they follow every stroke (the ground while you paint, the forest, river and sea when the stroke ends). **Day**, **Evening** and **Night** (the view's row) are the donor's three clock
keys, 07:00, 17:00 and 19:00 (the view opens on Day). The view bar also has the editor's tool (select, move, turn; scale for props), snapping and its camera: right drag orbits
(or looks around in Fly), W A S D with the right button held, middle drag pans, the wheel zooms, F frames the selection.

* **Painting on the ground.** With **Terrain** or **Height** the left button paints on the surface under the pointer: the terrain's own
  heights, the ground units walk on. A ring on the ground shows the brush; the Line tool draws its line on the ground while you drag.
  The ground follows every stroke as you paint. Each stroke is one undo step. **Curves** are drawn and edited on the ground the same
  way as on the map (their lines and points on the surface, the cells a curve takes tinted).
* **Bases.** With **Bases** a click on a base's model selects it. The move handle (W) drags it on the ground, the turn ring (E, only the
  vertical one) turns its heading, in whole units and degrees; its model follows, standing on the terrain. Every base's radius is drawn
  as a ring on the ground, with a line for the way it faces. Checks follow every move.
* **Scenery 1 to 8.** With **Scenery** a click selects a piece of placements 1 to 8; the handles or the fields move and turn it (whole
  units and degrees; there is no scale: the map draws every piece at 2). The stage writes the moved placements as
  `place.<n>.pos.<k>` and `place.<n>.rot_deg.<k>`; a placement you have not moved keeps the donor's place. The ground (placement 0)
  and the sky (9) stay where the donor has them; the base models (10 to 17) go where the bases are. **Assets** (the tray under the
  view) holds the browser: a piece of the disc goes into the selected placement, or the first empty one of 1 to 8 (double-click, **Place**, or drop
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
  the start values above), so **Base** under Map camera (on the Tool page) shows the opening picture of the map.

### Props

The **Props** tool (3D) puts models on the stage beyond its twenty placements: arena and stage pieces, single meshes of them, base
buildings, cut-scene models, monsters (playing their idle) or model files of your own, each with a position, a turn and a scale per axis,
in groups. The game builds each group into one model that fills one free placement of the stage (on a map 0 to 8 and 18: 9 is the sky,
10 to 17 the base buildings, 19 the pointer), so twenty copies of a house cost one house. Positions are world units; a prop at scale 1
is drawn at the map's size, as the stage's own pieces are (the map draws scenery at 2).

* **Place.** Double-click an asset, **Place**, or drag it into the view: the bottom middle of its box stands on the ground where it
  drops. Move, turn and scale it with the handles or the fields under **Selected** (free values; the scale field is the prop's own,
  the map's 2 left out), several at once, Ctrl+D, Delete; the stage's own placements stay as they are. The **Props** frame lists the
  groups with the placement each fills (on the Tool page), and the meters on the Assets tray's top line count the props, monsters, meshes and joints against the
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
  `[props.stage.<n>]`, the free placements are the stage's own (stage 3: 2, 4, 8, 18). Its terrain is the disc's, so **Blocks units** is
  shown unavailable there; to change a game stage's terrain, start a new stage from it (New > From a game stage): its props block units
  through the patch. The tab's primary slot then adds the props alone.
* **One file.** The New arenas tab and the Stages tab edit one set of props: one mod folder, one `data/props.toml` (both tabs' entries
  write the same file; when the props change, both entries are out of date and the Patch tab's **Update all** rebuilds them). Each tab's
  undo covers its own places. The New arenas tab's **Open mod folder…** reads a folder's stage props too.

### The stage project

**Save** writes a `.fkstage` file: a text file with the id, donor, tile set, overview and minimap choices, bases, pieces, the placements
moved in 3D (`[place.<n>]` with `pos` and `rot`), the ground looks of battle ids (`[look]`), the hand-picked tiles (`[tiles]`, `cell = row
column square turn`), the beach and bridges (`[coast]`: `beach`, `beach_width`, `bridges`, the erased sand as `no_beach = row column0
column1`, each bridge changed by hand as `bridge = x z removed dx dz turn`, x and z its automatic middle), the curves (`[curve.<n>]` with
`kind = road|river|coast`, `width` or `land`, `points = column,row ...` in cells)
and the whole terrain (90 rows of ids in hex: the painted cells, the curves' cells follow from the curves; 91 rows of heights). Projects
without curves open and save as before. A stage started from a game stage keeps only its
changes there (`cell = row column id`, `height = row column value`) and its changed bases. It holds only your own work. Projects of
earlier versions open with their generated pieces (coloured ground, generated sky and forts) replaced by the game's, with a note in the
log. The stage's props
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
      stage27/ground.dat                 the ground made from the tiles (its atlas by reference, its overview the mod's own picture)
      stage27/forest.dat, river.dat, river_body.dat, sea.dat, sea_lower.dat, surf.dat
                                         the forest, river and sea pieces (their textures by reference), when there are cells to cover
      stage27/piece05_<file> ...         your own files

A piece made from the tiles is an HSD model archive whose textures are **texture references**: a slot of zeros of the image's size and
format, and a table (public symbol `texture_refs`) naming the image of the disc it takes (`local:3:5`, image 0); the game fills the slot
from your disc when it reads the archive.

A stage started from a game stage writes only `data/stage27.toml` (and the files of what you replaced, and a minimap of its own once cells
change).

The entry in `data/stage27.toml`:

    [new_stage.27]
    donor = 3
    scenery.1 = "local:0:10"           # a piece of the disc (a building) in placement 1
    scenery.2 = "stage27/river.dat"
    scenery.4 = "stage27/river_body.dat"
    scenery.5 = "stage27/ground.dat"
    scenery.6 = "stage27/forest.dat"
    scenery.9 = "local:3:9"            # stage 3's sky
    scenery.10 = "local:3:10"          # the game's building of base 0's type
    scenery.19 = "local:3:19"
    place.1.pos.0 = 340                # placement 1 moved and turned in 3D (with scenery.1 = "local:0:10" above)
    place.1.pos.1 = 10
    place.1.pos.2 = 180
    place.1.rot_deg.0 = 0
    place.1.rot_deg.1 = 30
    place.1.rot_deg.2 = 0
    place.5.pos.0 = 0                  # a piece made from the tiles: at the middle, unturned, shown at every time with fog
    place.5.flags_e = 43
    place.5.flags_f = 192
    place.5.joint_mask.0 = 0           # (the same for each such piece)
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

A stage started from stage 5:

    [new_stage.28]
    vanilla = 5
    scenery.5 = "stage28/ground.dat"   # the ground made again under the changed cells
    base.1.x = -100.00
    base.1.z = -450.00
    base.1.y = 0.00
    base.1.radius = 7
    base.1.type = 6
    base.1.heading = 0
    terrain.cells = [[40, 40, 41, 42, 4], [62, 52, 63, 55, 99]]

With bridges the entry ends with the stage's own props section (the game reads props from any of a mod's `data/*.toml`):

    [props.stage.27]
    # group.19 = "Bridges"
    group.19.place = 8
    prop.4032.asset = "local:14:8"
    prop.4032.pos = [-709.64, -1.75, -1009.38]   # the model's origin: the bridge's middle lies at (93.7, 505.2)
    prop.4032.rot = [0, -22, 0]                  # along the road
    prop.4032.scale = [1.128, 1, 1]              # stretched to reach the banks
    prop.4032.group = 19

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

    fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--tiles S] [--vanilla S --iso <iso>] [--mission y01] [--name NAME]
    fk_stage check <file.fkstage> [--iso <iso>] [--arenas <mod folder>] [--console]
    fk_stage mod <file.fkstage> --mod-dir <folder> --iso <iso> [--name NAME]
    fk_stage export <file.fkstage> --out <folder> --iso <iso>

`new` writes a blank stage project, with `--sample` the generated landscape, with `--tiles` another tile set, with `--vanilla` a stage
started from a game stage. `check` prints every check and ends with status 1 when there are errors (with `--iso`, the tile checks too);
with curves it counts them and the cells they take, and checks them: a point more than 8 cells past the map's edge (an error), a curve
wholly off the map, a road or river ending less than 1.5 cells short of the edge, a curve crossing itself, two rivers crossing without
a fork, a river turning tighter than its water's half-width. `mod` and `export` make the curves' cells, rivers and coasts as the tab does.
with the beach or bridges on it first prints `coast:` (the sand, crossing and bridge counts) and a line per bridge (where it stands, its
turn and length, the river's width and angle).
`mod` writes the mod folder (the same files as the tab, and `mod.ini` when the folder has none); `export` writes the files without
`mod.ini`. The pieces made from the tiles, the game's buildings and a stage started from a game stage are read from your disc: `--iso`
names it (`mod` without it refuses them). `--arenas` judges the terrain's ids by a mod folder's arenas (its `data/*.toml`
`[new_arena]` entries and those of the mods its `mod.ini` requires, found beside it); `--iso` reads the donors' camera masks from the
disc (without it a donor's masks count as passing). `mod` judges by the folder it writes into. `--console` adds the console's walk
check (open ground on the two sides of a wall within 220 units; "Painting a stage that plays well").

## Test hooks

`stages.<verb>` (README, "Test hooks"): `new:blank|sample[:seed]`, `vanilla:<stage>` (New > From a game stage), `tiles:<stage>`,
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
text of its stage entry), `logmod` (logs the files and the entry). `tools/vground_test.py` drives them. The 3D view: `mode:scenery`, `3d.<verb>` (the shared editor's verbs, README "Test hooks": objects 0 to 19 are the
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
`logbases` logs the bases of the stage shown (a retail one too). The 3D objects 20 on are the props. The layout (README "Test hooks",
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
* **Bases**: a blank stage starts with two bases (so the "stage without bases" error cannot come from **New > Blank**), each with the
  game's building of its node type; a base put in later, or given another type, gets the building of its type again.
* **Placing a new mission's units on a new stage**: the Scripts tab's Map view shows the Stages tab's stage of that number (or the
  stage of the mod folder the missions were read from), with its bases, so units can be dropped into them.
* **Bases a script sets up**: give each base an owner, an attitude and its gold. Retail bases in play are `owner=other` (or a side)
  with an attitude of 1 to 5 (garrison healing depends on 0 to 5). In the Map view a base that gets an owner also gets attitude 2 and
  kind 0 when its line had none, and its attitude and gold (`value`) can be set beside the map; the check warns about a base in play
  whose attitude is outside 0 to 5.

## Limits

* Two new ids (27, 28) and the four unused ones (23-26): six stages at most.
* The ground follows the game's rule, not the game's hand work: the modellers turned some plain squares. The coasts, forests and rivers
  follow the rules measured on the game's own (shorelines within about a tenth of a cell of the game's, canopy outlines within 0.1 to
  0.2 cells), not their exact hand-cut outlines; a fork is closed with a fan of the toolkit's own.
* Stages 16 and 17 have no tiles (their grounds are modelled corridors); a stage started from them keeps their ground.
* Battles in the open use the retail arenas the terrain ids name; new arenas are not part of a stage.
* The beach covers field cells only; the game's hand-painted bands have a few deeper bays (up to 10 cells on stage 0) the width setting
  does not make. Lakes get sand like the sea (the game's one lake, on stage 13, has none): erase it there.
* Bridges: one model (the game's has one bridge); a crossing is found where a road up to 10 cells wide cuts a river into two ends that
  face each other, or a road's cells have river on both sides along the river's own direction; a road along a river, one through a fork's
  middle, or water other than a river (the sea, a lake) gets none. A bridge stands at the higher bank's height: on banks of very
  different heights one end floats or sinks.
* Props that block units do so only on new stages (a stage started from a game stage is one: its patch carries them); a retail stage
  shown as the Reference keeps the disc's terrain.
* The 3D view can draw only so much geometry a frame: some twenty copies of a heavy model (a whole arena piece such as arena 1's ring
  of trees, 400 KB) close the toolkit (also in the New arenas tab). Scatter light models, single meshes, or fewer copies.

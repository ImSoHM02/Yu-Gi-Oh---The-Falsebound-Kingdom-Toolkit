/*
 * The map view: a top-down picture of a map stage with zoom and pan, for any tab that places things on a map (the Scripts tab's
 * placement editor; a terrain painter and a stage editor later). It draws, in this order:
 *
 *   - the 90 x 90 cells, coloured by terrain kind (fkm_kind_of) and shaded by height (the slope lit from the upper left, plus the
 *     height itself), walls (id 0x63) dark;
 *   - cell lines when zoomed in far enough (Layers::cell_lines);
 *   - the border: the map's edge at +-1440 (the camera stops there) and, dashed, the unit limit at +-1408;
 *   - the stage's base slots (FkmStage::base, read-only): a ring of the base's radius and the base number, coloured by Options::base_fill;
 *   - the caller's markers, in the order given (the last one on top), with pick, hover and drag.
 *
 * World axes: x grows to the right, z grows downward (row z of the terrain grid is row z of the picture, as in the minimap).
 *
 * Use (immediate mode, like the rest of the UI):
 *
 *     static mapview::State view;                     // one per view, kept across frames (zoom, pan, the drag in progress)
 *     std::vector<mapview::Marker> mk = ...;           // this frame's markers, rebuilt from your data every frame
 *     mapview::Result r = mapview::draw("##map", view, &stage, mk, ImVec2(0, 0), opts);
 *     if (r.dragging >= 0) { move your item r.dragging to (r.drag_x, r.drag_z); }   // every frame of a drag; r.drag_ended at the end
 *     if (r.clicked_marker >= 0) select(r.clicked_marker);
 *     // extra overlays: draw into r.dl with mapview::to_screen(view, x, z), clipped to r.rect_min..r.rect_max
 *
 * Mouse: wheel = zoom about the pointer; right or middle drag = pan; left drag on a draggable marker = move it; left drag on the
 * ground = pan (Options::left = LeftGround::Pan) or the caller's tool (LeftGround::Tool: Result::tool_*; a painter). Keys while the
 * view is hovered: + and - zoom, 0 fits the whole map. Double-click on the ground fits as well (LeftGround::Pan only).
 *
 * The colours of the picture (terrain kinds, side colours) are fixed in both themes, like the overlays of a 3D viewport; the frame
 * around it and the hover readout follow the theme.
 */
#ifndef TK_MAP_VIEW_H
#define TK_MAP_VIEW_H

#include <imgui.h>

#include <functional>
#include <string>
#include <vector>

#include "fkm.h"

namespace tk::mapview {

enum class Shape { Circle, Square, Diamond, Triangle };

struct Marker {
    int id = 0;                 /* the caller's id, returned in Result */
    float x = 0, z = 0;         /* world position */
    float radius = 0;           /* world units: also draws a thin ring of this radius (0 = none) */
    float size = 7;             /* the marker's own size, CSS px (scaled with the text size) */
    Shape shape = Shape::Circle;
    ImU32 fill = 0;             /* 0 = side_color(0) */
    ImU32 outline = 0;          /* 0 = a dark outline */
    std::string label;          /* short text beside the marker ("P3"); drawn when there is room */
    std::string tooltip;        /* hover text (several lines allowed) */
    bool draggable = false;
    bool selected = false;      /* drawn with a selection ring */
    bool dim = false;           /* drawn faint (an item that is not in play) */
};

struct Layers {
    bool terrain = true;        /* cell colours; off = a plain ground */
    bool heights = true;        /* height shading */
    bool cell_lines = true;     /* lines between cells once a cell is at least 9 px */
    bool border = true;
    bool bases = true;
    bool base_numbers = true;
    bool labels = true;         /* the markers' labels */
};

enum class LeftGround { Pan, Tool, None };

struct Options {
    Layers layers;
    LeftGround left = LeftGround::Pan;
    float snap = 0;             /* dragged positions are rounded to this many world units (0 = none) */
    bool clamp_to_unit_limit = true; /* dragged positions stay inside +-(1408 - marker radius) */
    bool ctrl_wheel_free = false; /* Ctrl + the wheel does not zoom (the caller takes it: the Stages tab sizes its brush) */
    ImU32 base_fill[FKM_BASES] = {};  /* per base slot: 0 = the neutral base colour */
    std::string base_label[FKM_BASES]; /* text beside a base ("enemy, headquarters"), empty = none */
    int selected_base = -1;
    bool bases_pickable = true; /* clicks and hovers on bases are reported (Result::clicked_base) */
    std::function<void(ImDrawList*)> under; /* drawn over the cells and under the border, the bases and the markers (the Stages tab's ground) */
    float label_min_px = 1100; /* marker labels show once the whole map is drawn at least this many CSS px wide (a selected
                                  marker always shows its label) */
};

struct Result {
    bool hovered = false;       /* the pointer is over the view */
    float mx = 0, mz = 0;       /* world point under the pointer (when hovered) */
    int cell_x = -1, cell_z = -1, cell_id = -1; /* the cell under the pointer (-1 outside the map) */
    int hover_marker = -1;      /* marker id under the pointer */
    int hover_base = -1;
    int clicked_marker = -1;    /* left press and release on a marker without moving */
    int clicked_base = -1;
    int double_clicked_marker = -1;
    bool clicked_ground = false;
    int dragging = -1;          /* marker id being dragged this frame */
    float drag_x = 0, drag_z = 0;
    bool drag_started = false, drag_ended = false;
    bool tool_pressed = false, tool_held = false, tool_released = false; /* LeftGround::Tool on the ground */
    ImDrawList* dl = nullptr;   /* the window's draw list, for overlays after draw() */
    ImVec2 rect_min, rect_max;  /* the view's rectangle (screen pixels) */
};

/* The view's state across frames. Set zoom to 0 to fit the map at the next draw. Members after `zoom` are the view's own. */
struct State {
    float cx = 0, cz = 0;       /* world point at the centre of the view */
    float zoom = 0;             /* screen pixels per world unit; 0 = fit */
    ImVec2 rmin, rsize;         /* the last frame's rectangle (to_screen / to_world) */
    int drag_id = -1;
    float grab_dx = 0, grab_dz = 0;
    ImVec2 press_pos;
    bool moved = false;
    int press_marker = -1, press_base = -1;
    bool panning = false, tool_down = false;
};

/* Draws the view in the current window at the cursor. size 0 = fill the available width / height. `stage` may be NULL or have no
 * terrain (a plain ground is drawn). `markers` may be empty. */
Result draw(const char* id, State& st, const FkmStage* stage, const std::vector<Marker>& markers, ImVec2 size = ImVec2(0, 0),
            const Options& o = Options());

/* World <-> screen with the last drawn frame's rectangle and zoom. */
ImVec2 to_screen(const State& st, float x, float z);
void to_world(const State& st, ImVec2 p, float& x, float& z);
/* Pixels per world unit at the current zoom. */
float scale(const State& st);
/* Fits the whole map at the next draw, or centres on a point (keeping the zoom). */
void fit(State& st);
void center_on(State& st, float x, float z);

/* The fixed colours of the picture. */
ImU32 kind_color(FkmKind k);
/* Side colours for markers and bases: 0 player, 1 enemy, 2 other (third party), 3 none (neutral). */
ImU32 side_color(int side);
/* The colour a cell is drawn in (kind, shading). */
ImU32 cell_color(const FkmStage* s, int cx, int cz, const Layers& l);

/* One line about the pointer: "x 448, z -320 · cell 59, 35 · arena 5, mountains · height 12.5". Empty when not hovered. */
std::string hover_text(const Result& r, const FkmStage* s);
/* A one-row legend of the terrain kinds the stage uses (swatch and name), drawn with the UI's caption font. */
void legend(const FkmStage* s);

} // namespace tk::mapview

#endif

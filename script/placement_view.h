/*
 * The Scripts tab's Map view: the script's sixteen unit placements (`.place`) and its eight bases (`.node`) on the map view
 * (map/map_view.h) of the mission's stage. Placements are dragged on the map (into a base, or anywhere on the ground), a base's owner
 * and kind are set beside it; every edit is a change of the script's text lines, which the tab applies as one Undo step.
 */
#ifndef TK_PLACEMENT_VIEW_H
#define TK_PLACEMENT_VIEW_H

#include <string>
#include <vector>

#include "code_edit.h"
#include "fks.h"
#include "map_view.h"

namespace tk {

/* What the view asks the tab to do with the text: line `line` gets `body` (line < 0: a new line after `after`). `begin` comes with
 * the first edit of a gesture (push one Undo step), `commit` with its last one (rebuild and check). */
struct PlaceEdit {
    int line = -1;
    int after = -1;
    std::string body;
};

struct PlaceOut {
    std::vector<PlaceEdit> edits;
    bool begin = false, commit = false;
    int goto_line = -1; /* show this line in the text */
};

/* A `.place` or `.node` line of the text, parsed. */
struct PlaceRow {
    int line = -1;
    int mode = 0, base = 0, x = 0, z = 0;
};
struct NodeRow {
    int line = -1;
    int owner = 0xFF, attitude = 0xFF, kind = 0xFF, value = 0;
};

class PlacementView {
public:
    /* Draws the view in a width x height area. `stage` may be NULL (no terrain known: a plain ground). `enemy_present[i]` (may be
     * NULL) says whether enemy unit i exists in the mission's army (an absent one is drawn faint). */
    void draw(const std::vector<sted::Line>& lines, const FkmStage* stage, int stage_id, const std::string& stage_note,
              const FksNames* names, const bool* enemy_present, float width, float height, PlaceOut& out);
    /* Test hooks: the placement or base selected, and a drag as the user makes it (world position). */
    void select_place(int i) { sel_place = i; sel_base = -1; }
    void select_base(int i) { sel_base = i; sel_place = -1; }
    /* Another script: no selection, and the whole map fits again. */
    void reset() { sel_place = sel_base = -1; dragging = false; drag_place = -1; mapview::fit(view); }
    /* Moves placement i to a world point the way a drop on the map does (into a base when the point is inside one). */
    void drop_place(const std::vector<sted::Line>& lines, const FkmStage* stage, int i, float x, float z, PlaceOut& out);
    /* Sets a base's owner (0 player, 1 enemy, 2 other, 0xFF none; a base coming into play gets attitude 2 and kind 0 where it has none),
     * kind, attitude or value (its gold). */
    void set_node(const std::vector<sted::Line>& lines, int base, const char* key, int value, PlaceOut& out);
    mapview::State& view_state() { return view; }

    static void parse(const std::vector<sted::Line>& lines, PlaceRow place[FKS_PLACE_COUNT], NodeRow node[FKS_NODE_COUNT]);
    /* The line with `key=value` set (replaced where the line has the key, else added before any comment). */
    static std::string set_key(const std::string& body, const char* key, const std::string& value);

private:
    mapview::State view;
    int sel_place = -1, sel_base = -1;
    bool dragging = false;
    bool xz_editing = false;
    int drag_place = -1;
    mapview::Layers layers;
};

} // namespace tk

#endif

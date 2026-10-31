/*
 * The Scripts tab's route editor (the Map view's Routes mode): the enemy routes of the open mission (routes.h) on the map view
 * (map/map_view.h) of its stage. A unit is picked in the list beside the map; a click on the ground adds a point to its selected route
 * (a click on one of the route's lines inserts one there), points are dragged (into a base: snapped to it as "base:<n>"), Delete removes
 * the selected point. The checks run live and are drawn on the map: refused points, lines through walls, bases a line passes close
 * enough to take the team in, and what each base point does (walked through, garrisoned, entered).
 *
 * The view edits a copy of the mission's routes and hands it back (RouteOut); the tab keeps the set, the Undo steps and the pending
 * entry.
 */
#ifndef TK_ROUTE_VIEW_H
#define TK_ROUTE_VIEW_H

#include <string>
#include <vector>

#include "map_view.h"
#include "routes.h"

namespace tk {

/* What the tab tells the view about the mission. */
struct RouteCtx {
    std::string section;        /* the mission's name in the file ("y04", a new mission's key); empty: it cannot have routes */
    std::string no_routes_why;  /* why it cannot (the story's ending, a new mission without a key) */
    bool offer_key = false;     /* a new mission without a key: offer "Set a key" */
    std::string unit_name[RT_UNITS]; /* "Kaiba (level 30)" or empty */
    std::string stage_note;
    int patch_state = 0;        /* 0 not in the patch, 1 in it, 2 out of date */
    bool can_undo = false, can_redo = false;
    int other_missions = 0;     /* missions of the set besides this one that have routes */
};

struct RouteOut {
    bool changed = false;       /* `edited` is the mission's new routes */
    bool begin = false;         /* the first change of a gesture: one Undo step */
    routes::Mission edited;
    bool add_to_patch = false, set_key = false, open_folder = false, undo = false, redo = false;
};

class RouteView {
public:
    void draw(const routes::Mission& m, const routes::MissionInfo& mi, const RouteCtx& rc, mapview::State& view, float width, float height,
              RouteOut& out);

    int sel_unit = -1, sel_route = 0, sel_point = -1;
    bool snap_bases = true;

    /* The edits, on a mission (also the test hooks'). Each returns false when it is refused (limits, no such route or point). */
    static bool add_route(routes::Mission& m, int unit, int& route_out);
    static bool delete_route(routes::Mission& m, int unit, int route);
    static bool add_point(routes::Mission& m, int unit, int route, const routes::Point& p, int at = -1);
    static bool move_point(routes::Mission& m, int unit, int route, int k, const routes::Point& p);
    static bool delete_point(routes::Mission& m, int unit, int route, int k);
    /* A point for a world position: the base it is in ("base:<n>") when snapping and inside a base's ring (or within `reach` of its mark),
     * else [x, z] rounded and kept within +-1408. */
    static routes::Point point_at(const FkmStage* stage, float x, float z, bool snap, float reach = 0);
    /* The route's line nearest to a world point within `within` world units: the index to insert at (k + 1), or -1. */
    static int insert_index(const routes::Route& r, const routes::MissionInfo& mi, float x, float z, float within, float* px = nullptr,
                            float* pz = nullptr);

    /* The fixed colour of route r (the map picture's colours). */
    static ImU32 route_color(int r);

private:
    bool dragging = false;
    int drag_id = -1;
    ImVec2 press_pos;
    bool pressed = false;
    int show_levels = 0x7;      /* the checks list: refused, game warnings, toolkit warnings */
    bool weight_editing = false;
    bool xz_editing = false;
};

} // namespace tk

#endif

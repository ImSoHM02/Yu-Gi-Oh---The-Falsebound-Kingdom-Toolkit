/*
 * Enemy routes: lists of points an enemy team of a mission walks through in straight lines, several weighted routes a unit, one chosen
 * at random when the mission starts. Only a mod folder carries them (data/routes.toml). This file is the model, the TOML text the mod
 * folder gets and reads back, and the checks; the Scripts tab's Map view draws and edits them (route_view.h). No ImGui here.
 *
 * The file, per mission and enemy unit:
 *
 *     [enemy_route.y23.1]
 *     route.0.points = [[912, -700], [912, -560], "base:1"]   # [x, z] in world units, or "base:<n>": that base's position
 *     route.0.weight = 2                                       # 1..1000, the route's share of the random choice (default 1)
 *     route.0.after = "loop"                                   # "ai" (default), "stay" or "loop": after the last point
 *     route.0.start = "mission"                                # "ai" (default) or "mission": when the route starts
 *
 * <mission> is the script's name (y01..y38, s01..s37, j01..j26: the story's mission by number, new missions after the retail ones) or a
 * new mission's key; <unit> is the enemy unit 0..7. Limits: 8 routes a unit, 32 points a route, points within +-1408.
 */
#ifndef TK_ROUTES_H
#define TK_ROUTES_H

#include <map>
#include <string>
#include <vector>

#include "fkm.h"

namespace tk::routes {

#define RT_UNITS 8
#define RT_MAX_ROUTES 8
#define RT_MAX_POINTS 32
#define RT_LIMIT 1408.0f
#define RT_WEIGHT_MAX 1000
#define RT_FILE "data/routes.toml"

enum After { AFTER_AI = 0, AFTER_STAY, AFTER_LOOP };
enum Start { START_AI = 0, START_MISSION };

const char* after_word(int a);  /* "ai", "stay", "loop" */
const char* start_word(int s);  /* "ai", "mission" */

struct Point {
    int base = -1;              /* >= 0: "base:<n>" (the base's position when the team walks to it); x and z are then unused */
    float x = 0, z = 0;
    bool operator==(const Point& o) const { return base == o.base && (base >= 0 || (x == o.x && z == o.z)); }
};

struct Route {
    std::vector<Point> pts;
    int weight = 1;
    int after = AFTER_AI;
    int start = START_AI;
    bool operator==(const Route& o) const { return pts == o.pts && weight == o.weight && after == o.after && start == o.start; }
};

struct Unit {
    std::vector<Route> routes;  /* in number order (route.0, route.1, ...; the file may skip numbers, the routes keep their order) */
    bool operator==(const Unit& o) const { return routes == o.routes; }
};

struct Mission {
    Unit unit[RT_UNITS];
    bool empty() const;
    bool operator==(const Mission& o) const;
};

/* The whole set: mission identity -> its routes. The identity is the caller's (the Scripts tab: the script's file, or "?<name>" for
 * a section whose mission is not open, written back as read). Missions without routes are dropped by prune(). */
struct Doc {
    std::map<std::string, Mission> m;
    void prune();
    bool operator==(const Doc& o) const { return m == o.m; }
    bool operator!=(const Doc& o) const { return !(m == o.m); }
};

/* "912", "-700", "12.5": whole numbers as integers. */
std::string num_text(float v);
/* "[912, -700]" or "\"base:1\"" */
std::string point_text(const Point& p);

/* The TOML text of the set. `sections` gives each mission identity's section name ("y04", "Riverlands-y23"); an identity it maps to ""
 * is left out. Sections in story order (y, s, j by number), then keys in alphabetical order. */
std::string to_toml(const Doc& d, const std::map<std::string, std::string>& sections);

/* One [enemy_route.<mission>.<unit>] entry read from a file. */
struct Entry {
    std::string mission;        /* as written: "y23", "Riverlands-y23" */
    int unit = -1;
    int line = 0;               /* the first line of the entry */
    Unit routes;
};
/* Reads the enemy_route entries of a TOML text (other sections are ignored). A refused entry is left out with a message
 * ("data/routes.toml line 4: ..."), as the game refuses it when it scans the mod: a section without mission or unit, a unit outside
 * 0-7, a route outside 0-7, a member other than points, weight, after, start, a bad point, more than 32 points, a coordinate past
 * +-1408, a weight outside 1-1000, a bad after or start word. Entries set twice: the last one wins. */
void from_toml(const std::string& text, const std::string& file_label, std::vector<Entry>& out, std::vector<std::string>& refused);
/* Whether a name can name a mission in a section: yNN/sNN/jNN (story 0..2, index = NN - 1) or a key (1 to 47 letters, digits, '_' and
 * '-'; story -1). */
bool parse_mission_name(const std::string& name, int& story, int& index);

/* ---- the checks ------------------------------------------------------------------------------------------------------------ */

/* What the toolkit knows of the mission: its stage, which enemy units exist, the bases' owners at the start (the script's .node lines),
 * where each enemy unit starts (the script's .place 8 + u) and each team's radius (10 x its first monster's size class). */
struct MissionInfo {
    const FkmStage* stage = nullptr;
    int stage_id = -1;
    bool present_known = false;
    bool present[RT_UNITS] = { true, true, true, true, true, true, true, true };
    int owner[FKM_BASES] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }; /* 0 player, 1 enemy, 2 other, 0xFF none */
    int start_mode[RT_UNITS] = { -1, -1, -1, -1, -1, -1, -1, -1 };          /* 0 in a base, 1 on the map, else not placed */
    int start_base[RT_UNITS] = {};
    float start_x[RT_UNITS] = {}, start_z[RT_UNITS] = {};
    float team_radius[RT_UNITS] = { 50, 50, 50, 50, 50, 50, 50, 50 };
    bool radius_known[RT_UNITS] = {};
};

enum Level {
    LV_REFUSED = 0, /* the game refuses it (the route, or the unit's routes) */
    LV_GAME_WARN,   /* the game warns about it when it reads the mod */
    LV_WARN,        /* the game does not check it: the toolkit warns */
    LV_INFO         /* how the game will play it */
};

struct Diag {
    int level = LV_INFO;
    int unit = -1, route = -1;
    int point = -1;             /* the point it is about, or -1 */
    int seg = -1;               /* a segment: from point seg to seg + 1 (-1 none; RT_SEG_START from the unit's start to point 0; the last
                                   point to point 0 of a loop: seg = n - 1) */
    bool has_xy = false;
    float x = 0, z = 0;         /* where to mark it on the map */
    std::string msg;            /* one sentence, without the unit (the caller names it) */
};
#define RT_SEG_START (-2)

/* What a base point (or a line passing a base) does with the team, for the map. */
enum MarkKind {
    MK_PASS = 0,     /* its own side's base that is its current point: walked through */
    MK_GARRISON,     /* its own side's base as the last point: garrisoned there */
    MK_ENTER,        /* a player, third-party or neutral base: entered (a battle or a capture) */
    MK_TAKEN,        /* a base the line passes close to without naming it: the team would be taken in */
    MK_MISSING       /* a base point whose base the stage does not have: skipped */
};
struct Mark {
    int unit = -1, route = -1, point = -1, base = -1;
    int kind = MK_PASS;
    float x = 0, z = 0;
};

/* The world position of a route point (a base point: the base's position; false when the stage has no such base). */
bool point_pos(const Point& p, const FkmStage* stage, float& x, float& z);
/* The unit's start position (its base's position or its placement), false when unknown. */
bool start_pos(const MissionInfo& mi, int unit, float& x, float& z);
/* Every check of one mission's routes, live: refusals and the warning the game gives, the warnings it does not give and how it will
 * play the base points. */
void check(const Mission& m, const MissionInfo& mi, std::vector<Diag>& out, std::vector<Mark>& marks);
/* The first point on a segment where the game's sampling (every 4 units, the cell under each sample) meets a wall cell. */
bool segment_wall(const FkmStage* s, float ax, float az, float bx, float bz, float* wx, float* wz);
/* Counts per level over a diag list. */
void count_levels(const std::vector<Diag>& d, int counts[4]);

} // namespace tk::routes

#endif

/*
 * Props: models placed on a battle arena or a map stage with a position, a turn and a scale per axis, in groups, written to a mod
 * folder as data/props.toml (README "Props"). Any place tab can use them:
 *
 *   - PropsDoc holds every place's props and groups and the mod's own model files; it writes data/props.toml (prop numbers stay as
 *     they were made) and reads it back from a mod folder;
 *   - props_check() makes the checks the game makes when it loads them (an unknown asset or mesh, a mesh that cannot stand alone, a
 *     group without a free placement or on an occupied or fixed one, the limits per place, the scene buffer) and counts the meters;
 *   - PropsEdit (s3d_props_ui.cpp) puts a place's props into the shared 3D editor as objects next to the tab's own, takes the editor's
 *     moves, turns and scales back, places assets from the browser, and draws the Props frame (groups), the selected prop's fields and
 *     the meters. The host tab keeps a PropsEdit, calls it from its s3d::Host methods and adds PropsDoc::snapshot to its own undo text.
 *
 * Positions are world units of the place: on an arena one unit is one model unit; on a map stage the game draws every scenery piece at
 * scale 2, so a prop at scale 1 is drawn at the map's size and the host passes world_scale 2 (the editor's object then has twice the
 * prop's scale).
 */
#ifndef S3D_PROPS_H
#define S3D_PROPS_H

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "../tk_limits.h"
#include "s3d_editor.h"

namespace tk::s3d {

/* ---- the document ---------------------------------------------------------------------------------------------------------------- */

struct PropGroup {
    int id = 0;                /* group.<id>, 0 to 19 */
    std::string name;          /* the toolkit's label ("# group.1 = \"Torches\"" in data/props.toml; the game reads no name) */
    int place = -1;            /* the placement it asks for; -1 the first free one */
    bool replace = false;      /* it may take a placement that holds a piece */
    bool show[3] = { true, true, true }; /* per time of day */
    bool fog = true;
    bool shadow = false;
};

struct Prop {
    int id = 0;                /* prop.<id>, 0 to 4095: kept across edits */
    std::string asset;         /* battle:<arena>:<piece>, local:<stage>:<piece>, scene:<n>, monster:<id>, or a file of the mod */
    int part = -1;             /* one mesh (DObj) of the asset, -1 the whole model */
    float pos[3] = { 0, 0, 0 };
    float rot[3] = { 0, 0, 0 };    /* degrees, X Y Z as the placements */
    float scale[3] = { 1, 1, 1 };
    int group = 0;
};

struct PropsPlace {
    bool battle = true;        /* props.arena.<id>, else props.stage.<id> */
    int id = 0;
    std::vector<PropGroup> groups; /* by id */
    std::vector<Prop> props;       /* by id */

    std::string key() const;   /* "props.arena.6" */
    PropGroup* group(int g);
    const PropGroup* group(int g) const;
    PropGroup& need_group(int g);
    Prop* prop(int id);
    const Prop* prop(int id) const;
    int new_prop_id() const;   /* the next number (one above the highest), -1 when none is left */
    int new_group_id() const;  /* the lowest free group number, -1 when all 20 exist */
    void tidy();               /* sorted, and every group a prop names exists */
    bool empty() const { return props.empty() && groups.empty(); }
};

struct PropsDoc {
    std::vector<PropsPlace> places;
    std::map<std::string, std::vector<uint8_t>> files; /* the mod's own model files: their path in the mod ("props/rock.dat") -> bytes */
    std::map<std::string, std::string> file_from;      /* path in the mod -> the file it was read from (shown) */

    PropsPlace* find(bool battle, int id);
    const PropsPlace* find(bool battle, int id) const;
    PropsPlace& get(bool battle, int id);
    void remove_place(bool battle, int id);
    void move_place(bool battle, int from, int to);
    int count() const;         /* props in every place */
    bool empty() const { return count() == 0; }
    void clear();
    /* data/props.toml (empty when there are no props) */
    std::string toml() const;
    /* the [props.*] sections of a TOML text (other sections skipped); a place read replaces the one held. Problems ("file: line n:
     * ...") go to `problems`; their entries are left out, as the game leaves them out. Returns the number of places read. */
    int read_toml(const std::string& text, const std::string& file, std::vector<std::string>& problems);
    /* every data/*.toml of a mod folder, and the model files its props name (copied in) */
    int read_mod(const std::string& dir, std::vector<std::string>& problems);
    /* a model file of the mod's own: kept as props/<name> (a new name when that is taken by other bytes); returns its path */
    std::string add_file(const std::string& from, const std::vector<uint8_t>& bytes);
    /* the files props use (what the mod folder writes) */
    std::vector<std::string> used_files() const;
    /* undo: everything but the files' bytes (kept) */
    std::string snapshot() const;
    void restore(const std::string& s);
};

/* The reference rules the game's scan applies to `asset` (the disc's ranges, a path inside the mod). False and why when refused. */
bool props_asset_ok(const std::string& asset, std::string& why);

/* ---- the placements a group can fill --------------------------------------------------------------------------------------------- */

struct PropsBase {
    bool battle = true;
    int id = 0;
    int like = -1;             /* an arena: the retail arena it behaves like (14, 17, 18 tint placements 0 and 1) */
    bool piece[20] = {};       /* the placement holds a piece of the place */
    uint32_t piece_size[20] = {};
};

/* May a group fill placement i? False and why (placement 19 of a battle, arena 10's screens, a God-summon tint, a map's fixed jobs). */
bool props_placement_usable(const PropsBase& b, int i, std::string* why);
/* The free placements as text ("5-18", "2, 4, 7, 8, 18"). */
std::string props_free_text(const PropsBase& b);

/* ---- the checks and the meters --------------------------------------------------------------------------------------------------- */

struct PropsReport {
    struct Line {
        int level = 1;         /* 1 warning, 2 error */
        std::string text;
        int prop = -1, group = -1;
    };
    std::vector<Line> lines;
    int props = 0, monsters = 0, meshes = 0, joints = 0; /* what the game keeps */
    uint64_t scene = 0;        /* the place's scenery: its pieces and the groups (each rounded up to 32) */
    uint64_t pieces = 0;       /* of which the place's own pieces */
    std::map<int, int> placement;      /* group -> the placement it fills, -1 left out */
    std::map<int, uint64_t> group_bytes; /* group -> its combined model's bytes (estimated) */
    std::map<int, int> group_props;    /* group -> the props it keeps */
    std::vector<int> left_out;         /* props the game would leave out */
    int errors() const;
    int warnings() const;
};

/* What a prop's asset is (the editor's ArcInfo); NULL with why when it cannot be read. */
using PropsInfoFn = std::function<const ArcInfo*(const std::string& asset, std::string& why)>;
void props_check(const PropsPlace* pl, const PropsBase& base, const PropsInfoFn& info, PropsReport& out);

/* ---- props in the 3D editor (s3d_props_ui.cpp) ------------------------------------------------------------------------------------ */

enum { kPropTag = 0x100000 }; /* Object::tag of a prop: kPropTag + its number */

class PropsEdit {
public:
    PropsDoc doc;
    float world_scale = 1.0f;  /* 2 on a map stage (s3d_props.h) */
    /* the host's undo and version: `changing` before a panel edit (push the editor's undo), `changed` after it */
    std::function<void()> changing, changed;

    static bool is_prop(const Object& o) { return o.tag >= kPropTag; }
    /* the place's props as editor objects, appended after the host's own; the outliner's headings (one per group) */
    void fill(Editor& ed, Context& ctx, const PropsPlace* pl, const PropsReport* rep);
    /* the editor's moves, turns and scales into the props; true when one changed */
    bool take_edits(const Editor& ed, PropsPlace& pl) const;
    /* the checks for the place (props_check with the editor's archive reads) */
    void check(Editor& ed, Context& ctx, const PropsPlace* pl, const PropsBase& base, PropsReport& out);
    /* placing from the browser: "" when the place can take the asset as a prop, else the reason */
    std::string refuse(Editor& ed, Context& ctx, const Asset& a, int part);
    /* a prop of the asset, its foot at `at` (a ground point; null: the ground under the middle of the view), in the active group */
    bool place(Editor& ed, Context& ctx, PropsPlace& pl, const Asset& a, int part, const float* at, std::string& why);
    /* the selected props copied beside themselves (the copies selected), or removed */
    bool duplicate(Editor& ed, PropsPlace& pl, const std::vector<int>& sel, std::string& why);
    bool remove(Editor& ed, PropsPlace& pl, const std::vector<int>& sel);
    /* a model file of the mod's own (read from `path`) as a prop: false and why when it is not a prop's archive */
    bool add_file(Editor& ed, Context& ctx, PropsPlace& pl, const std::string& path, std::string& why);
    /* the props' own files for the editor's Mod group, and their bytes */
    void mod_assets(std::vector<AssetItem>& out) const;
    bool asset_bytes(const Asset& a, std::vector<uint8_t>& out) const;

    /* the Props frame: free placements, the groups (make, rename, remove, select, move props into one; placement, times of day, fog,
     * shadow) and the meters; `can_edit` false shows it read only */
    void frame(Context& ctx, Editor& ed, PropsPlace& pl, const PropsBase& base, const PropsReport& rep, bool* fold, bool can_edit);
    /* the selected prop's settings (inside the host's Selected frame): asset, mesh, group, place, turn and scale */
    void selected(Context& ctx, Editor& ed, PropsPlace& pl, const Prop& p, const PropsReport& rep);
    /* one line of meters: props, monsters, meshes, joints against the place's limits */
    void meters(const PropsReport& rep, float width);
    /* "props.<verb>" test actions (the host passes the verb without "props."); false for an unknown verb */
    bool test_action(Context& ctx, Editor& ed, PropsPlace& pl, const PropsBase& base, const std::string& verb, const std::string& arg);

    int group_for_new(const Editor& ed, const PropsPlace& pl) const;
    static std::string group_label(const PropGroup& g);

private:
    char name_buf[64] = "";
    int name_edit = -1;
    void edit(const std::function<void()>& f);  /* a panel's edit: changing, f, changed */
    void apply(const std::function<void()>& f); /* an edit the editor already put on its undo list: f, changed */
};

} // namespace tk::s3d

#endif

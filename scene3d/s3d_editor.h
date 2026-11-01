/*
 * The 3D scene editor the place tabs share (New arenas now, with props; the Stages tab next). It knows nothing about arenas or stages:
 * a tab (the host) gives it objects (an asset, an optional single mesh, a free transform), markers (points it may drag: lights, camera
 * positions), models to stand in the view (decor), the place's lights and fog for the time of day and the scenery bytes against the
 * budget; the editor draws them with the game's model library, picks, moves, turns and scales with handles, snaps, keeps an undo list,
 * lists the objects (outliner) and offers the disc's assets in a browser with thumbnails. Every edit goes back to the host through
 * Host::edited, which writes it into the tab's own data.
 *
 * Main thread only; everything that draws or loads calls HSD, so nothing runs while Context::engine_busy().
 *
 * Mouse in the view: left click selects (Ctrl or Shift adds or removes), a drag on a handle moves, turns or scales; right drag looks
 * around (Fly) or orbits round the target (Orbit), with W A S D (Q and E down and up, Shift faster) while the right button is held;
 * middle drag pans; the wheel moves in and out. Keys over the view: Q select, W move, E turn, R scale, F frame the selection,
 * Delete, Ctrl+D duplicate, Ctrl+Z / Ctrl+Y undo and redo.
 */
#ifndef S3D_EDITOR_H
#define S3D_EDITOR_H

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>

#include "mv_stage.h"
#include "s3d_arcinfo.h"
#include "s3d_gfx.h"
#include "s3d_math.h"
#include "tk_modelpane.h"
#include "tk_tab.h"

namespace tk::ui {
struct Meter;
}

namespace tk::s3d {

/* ---- assets -------------------------------------------------------------------------------------------------------------------- */

/* What an object shows: a model of the disc by reference, or a file of the mod (the host keeps its bytes). */
struct Asset {
    enum Kind { None = 0, Battle, Local, Scene, Monster, File };
    int kind = None;
    int a = 0, p = 0;          /* Battle: arena, piece; Local: stage, piece; Scene: model number (a); Monster: id (a) */
    std::string file;          /* File: its path in the mod folder ("arena/20/piece5.dat") */

    /* "battle:6:2", "local:0:10", "scene:4", "monster:24", or the file's path */
    std::string key() const;
    static bool parse(const std::string& s, Asset& out);
    bool operator==(const Asset& o) const { return kind == o.kind && a == o.a && p == o.p && file == o.file; }
    bool operator!=(const Asset& o) const { return !(*this == o); }
    bool scenery() const { return kind == Battle || kind == Local || kind == File; }
};

/* The asset browser's groups. */
enum Category { CatArena = 0, CatStage, CatBuildings, CatScene, CatMonsters, CatMod, CatCount };

struct AssetItem {
    Asset asset;
    std::string label;
    std::string short_label;   /* under the thumbnail */
    uint32_t size = 0;         /* bytes in the scene buffer (the archive's size) */
};

/* ---- the scene ----------------------------------------------------------------------------------------------------------------- */

struct Object {
    Asset asset;
    int part = -1;             /* one mesh (DObj) of the asset, -1 the whole model */
    float pos[3] = { 0, 0, 0 };
    float rot[3] = { 0, 0, 0 };    /* degrees */
    float scale[3] = { 1, 1, 1 };
    int tag = -1;              /* the host's own number (a placement) */
    int group = -1;            /* a group of objects (props) */
    std::string name;          /* the outliner's label */
    bool shown = true;         /* drawn at the current time of day */
    bool fog = false;          /* takes the place's fog */
    uint32_t pobj_mask = 0;    /* hidden polygon objects at the current time of day */
    bool selectable = true;
    int anim_set = 0;          /* the animation set it plays (the scenery's water and scrolls), -1 the rest pose */
    /* per object (props next to placements in one view) */
    bool whole = true;         /* Rules::whole_units and whole_degrees apply to it (false: free values, as props have) */
    bool scalable = true;      /* it can be scaled where Rules::scale allows (a placement cannot) */
    bool locked = false;       /* selectable to look at, but not moved, turned, scaled or removed (a retail place's own pieces) */
    float pivot[3] = { 0, 0, 0 }; /* model-space point the handles stand on and turns go round (props: the middle of the model's box) */
    float foot[3] = { 0, 0, 0 };  /* model-space point that stands on the ground (a drop, ground snapping; props: the box's bottom middle) */
    float scale_unit = 1.0f;      /* the Scale fields show scale / scale_unit (a map stage's prop: 2, the map's own scale, left out) */
    /* the world axes the handles offer when it is the main selection (bit 0 x, 1 y, 2 z): move arrows along them (the ground square
     * needs x and z), turn rings about them; a map's base moves on the ground (5) and turns about the vertical (2) */
    uint8_t move_axes = 7, turn_axes = 7;
};

/* A heading of the outliner: the objects whose `group` is `id` are listed under it (props in their groups). */
struct OutlinerGroup {
    int id = 0;
    std::string label;
    std::string note;          /* dim text after the label ("placement 5") */
    bool dim = false;          /* not drawn at the view's time of day */
};

/* A point the host shows and may let the user drag (a light, a camera position, where a monster stands). */
struct Marker {
    enum Shape { Dot = 0, Diamond, Camera, Disc, Sun };
    int kind = 0, id = 0;      /* the host's */
    float pos[3] = { 0, 0, 0 };
    float to[3] = { 0, 0, 0 };
    bool has_to = false;       /* a line to `to` (where a camera or spot light looks) */
    ImU32 color = IM_COL32(255, 255, 255, 255);
    int shape = Dot;
    float radius = 0;          /* Disc: radius in world units */
    std::string label;
    bool movable = true;
};

/* What the host allows. */
struct Rules {
    bool whole_units = false;  /* positions are whole units */
    bool whole_degrees = false;/* turns are whole degrees */
    bool scale = true;         /* objects can be scaled */
    bool read_only = false;    /* nothing can be edited (a retail place shown for reference) */
    bool reverse_order = false;/* the last object is drawn first (the battle's scenery order) */
    bool keep_scale = false;   /* with scale off: objects keep the scale the host gives them (the map draws its scenery at 2) */
    bool host_undo = false;    /* the host keeps the one undo list: push_undo asks Host::snapshot to take a step, the editor's Ctrl+Z and
                                * Ctrl+Y and its undo()/redo() leave it to the host (the Stages tab, whose strokes share the list) */
};

class Editor;

class Host {
public:
    virtual ~Host() = default;
    /* the bytes of a File asset */
    virtual bool asset_bytes(const Asset&, std::vector<uint8_t>&) { return false; }
    /* the editor moved, turned or scaled objects (done: the drag or the typed edit is over) */
    virtual void edited(Editor&, bool done) {}
    /* undo: the host's whole state as text, and back */
    virtual std::string snapshot() { return std::string(); }
    virtual void restore(Editor&, const std::string&) {}
    /* Rules::host_undo: the step the last snapshot took was not used (a refused drop or duplicate) */
    virtual void drop_snapshot() {}
    /* a marker was dragged to `pos` */
    virtual void marker_moved(Editor&, int index, const float pos[3], bool done) {}
    /* put an asset into the scene (the browser's Place, a double click or a drop at `at`, a ground point or null). False and `why`
     * when it cannot. */
    virtual bool place_asset(Editor&, const Asset&, int part, const float* at, std::string& why) { return false; }
    virtual bool duplicate(Editor&, const std::vector<int>& sel, std::string& why) { return false; }
    /* many objects at once (Editor::add_many: a scatter brush, a paste): one undo step; false and `why` when the host cannot take them */
    virtual bool add_objects(Editor&, const std::vector<Object>& objs, std::string& why)
    {
        why = "This view cannot take new objects.";
        return false;
    }
    virtual bool remove(Editor&, const std::vector<int>& sel, std::string& why) { return false; }
    /* whether the browser may place this asset ("" when it may) */
    virtual std::string refuse_asset(const Asset&, int part) { return std::string(); }
    /* the browser's Mod group: the host's own line over its grid (Add glTF…), and lines of its own under a picked file of the mod (its
     * source, Re-import, a report) within `width` */
    virtual void mod_actions(Editor&, Context&) {}
    virtual bool has_mod_actions() const { return false; }
    virtual void mod_item(Editor&, Context&, const Asset&, float width) {}
    /* buttons of its own on the picked file's Place row (Re-import) */
    virtual void mod_item_actions(Editor&, Context&, const Asset&) {}
    /* a tool of the host's own (a terrain brush): while it returns true the left button in the view goes to tool_input instead of
     * selecting and the handles; the camera keeps the right and middle buttons and Alt */
    virtual bool tool_active(Editor&) { return false; }
    /* phase 0 press, 1 held (every frame), 2 release, 3 hover (no button); window pixels; Editor::viewproj() turns them into a ray */
    virtual void tool_input(Editor&, int phase, float sx, float sy) {}
    /* Ctrl + the wheel while the host's tool is active (a brush's size): true when the host took it (the camera does not zoom then) */
    virtual bool tool_wheel(Editor&, float wheel) { return false; }
    /* the host's own lines on the picture (brush rings, radius rings), after the markers; draw_line3d clips at the eye */
    virtual void overlay(Editor&, ImDrawList*) {}
};

/* A line between two world points on the picture, clipped in front of the eye. */
void draw_line3d(ImDrawList* dl, const ViewProj& vp, V3 a, V3 b, ImU32 col, float thickness);

/* ---- the editor ---------------------------------------------------------------------------------------------------------------- */

enum Tool { ToolSelect = 0, ToolMove, ToolTurn, ToolScale };

class Editor {
public:
    Editor();
    ~Editor();
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void set_host(Host* h) { host = h; }
    /* `name` keys the editor's settings ("arenas" -> arenas_3d_*) */
    void set_name(const std::string& n) { name = n; }
    void disc_opened(Context& ctx);
    void disc_closing();

    /* ---- what the host fills in (every frame or when its data changes) ---- */
    std::vector<Object> objs;
    std::vector<Object> decor;      /* drawn after the objects, far to near; never selected */
    std::vector<Marker> markers;
    std::vector<AssetItem> mod_assets; /* the mod's own files (the Mod category) */
    std::vector<OutlinerGroup> groups; /* outliner headings; objects with group -1 come first, ungrouped */
    int active_group = -1;          /* the group whose heading was clicked last, or the main selected object's group (the host reads it) */
    Rules rules;
    MvEnv env{};                    /* the place's lights and fog at `time` */
    bool has_env = false;
    int time = 0;                   /* 0 day, 1 evening, 2 night (the toolbar's switch, opening on the game's day; the host reads it) */
    const char* const* time_labels = nullptr; /* the switch's three names (null: Day, Evening, Night); the map's say their clock keys */
    const char* time_tip = nullptr;
    uint64_t budget_used = 0, budget_limit = 0; /* the scenery bytes and the host's budget (0: no meter); the arena host passes FKA_SCENE_MAX */
    std::string place_label;        /* "Arena 20" (the status line) */

    /* ---- view settings ---- */
    bool env_lights = true, env_fog = true, show_grid = true, animate = true;
    Camera cam;
    int cam_mode = 0;               /* 0 orbit, 1 fly */
    /* look through a fixed camera (the battle camera): the view becomes that camera, with a frame of `look_aspect` */
    bool look_through = false;
    float look_eye[3] = { 0, 0, 0 }, look_at[3] = { 0, 0, 0 };
    float look_fov = 41.53f, look_aspect = 4.0f / 3.0f;

    /* ---- selection and tools ---- */
    std::vector<int> sel;           /* objects, the first is the main one */
    unsigned picks = 0;             /* bumped by every pick of the user in the view or the outliner (the Inspector shows Selected) */
    int marker_sel = -1;
    int tool = ToolMove;
    bool snap_grid = true, snap_ground = false, snap_angle = true;
    float grid = 10.0f, angle_step = 15.0f;

    /* ---- the panels (call from the tab's draw_panel) ---- */
    /* the view's hole: input and the place the picture goes */
    void view(Context& ctx, const char* id, ImVec2 size);
    /* the Edit cluster (undo, redo) for the tab's toolbar row (call from Tab::toolbar) */
    void toolbar(Context& ctx);
    /* the view's own row above it: Tool, Snap, Time, Camera (call right before view()) */
    void view_bar(Context& ctx);
    /* its natural width with the clusters' captions, or without them (below that the clusters turn into drop-downs) */
    float view_bar_width(bool captions) const;
    /* the objects as a list (multi-select with Ctrl and Shift), under the host's group headings (a heading's click selects its objects) */
    void outliner(Context& ctx, ImVec2 size, const char* filter = nullptr); /* filter: names or references holding it (any case) */
    /* select every object of a group (add: keep the selection) */
    void select_group(int group, bool add = false);
    /* the asset browser: categories, filter, thumbnails, the selected asset's meshes and a preview */
    void browser(Context& ctx, ImVec2 size);
    /* the selected object's place, turn and scale as fields (in a property sheet) */
    bool transform_fields(Context& ctx);
    /* the scenery memory meter (one line) */
    void budget_meter(float width = 0);
    /* the same as a meter of the editor layout's tray line (tk_docks.h); nothing without a budget */
    void budget_meter_item(std::vector<ui::Meter>& out) const;

    /* ---- the tab's hooks ---- */
    void viewport_ui(Context& ctx);   /* Tab::draw_viewport_ui */
    void render(Context& ctx, int x, int y, int w, int h); /* Tab::render */
    void frame(Context& ctx);         /* Tab::frame */
    bool idle() const;
    /* "3d.<verb>" test actions (the tab passes the verb without "3d."); false for an unknown verb */
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg);
    void status(std::vector<std::string>& parts) const;

    /* ---- operations ---- */
    void push_undo();
    bool undo();
    bool redo();
    bool can_undo() const { return !undo_stack.empty(); }
    bool can_redo() const { return !redo_stack.empty(); }
    void select_only(int i);
    void frame_all();
    void frame_selection();
    void frame_box(const V3& lo, const V3& hi);
    bool duplicate_selected(Context& ctx);
    bool delete_selected(Context& ctx);
    /* hands many objects to the host at once (Host::add_objects) as one undo step; false and the reason in the status line */
    bool add_many(Context& ctx, const std::vector<Object>& v);
    /* `count` objects of one asset spread over a disc round `centre` (radius in world units), each turned at random about the vertical
     * and sized at random between scale_min and scale_max, standing on the surface under it; the same seed gives the same spread.
     * Nothing is added: hand the result to add_many (the scatter brush of a later tab). */
    std::vector<Object> scatter(Context& ctx, const Asset& a, int part, const V3& centre, float radius, int count, uint32_t seed, float scale_min = 1.0f,
                                float scale_max = 1.0f);

    /* models and their triangles (loaded once per asset and kept until the disc closes); NULL when it cannot be loaded */
    MvModel* model(Context& ctx, const Asset& a);
    const S3dMesh* mesh(Context& ctx, const Asset& a);
    /* the catalogue entry of a disc asset (nullptr for files and unknown ones) */
    const MvEntry* entry(Context& ctx, const Asset& a) const;
    /* drops a loaded model (a file of the mod that changed) */
    void forget_model(const Asset& a);
    /* the bytes an asset takes in the scenery buffer (32-byte boundaries not added) */
    uint32_t asset_size(Context& ctx, const Asset& a);
    /* the asset's archive as the game reads a prop's asset (its meshes numbered and checked; s3d_arcinfo.h); cached until forget_model.
     * NULL (and why) when it cannot be read; a refused archive gives its ArcInfo with ok false. */
    const ArcInfo* arc_info(Context& ctx, const Asset& a, std::string* why = nullptr);
    /* the raw bytes of an asset (a disc member as stored, a file of the mod from the host) */
    bool asset_raw(Context& ctx, const Asset& a, std::vector<uint8_t>& out);
    /* the world position of a model-space point of an object (its transform) */
    static V3 world_point(const Object& o, const float local[3]);
    static V3 world_pivot(const Object& o) { return world_point(o, o.pivot); }
    /* the ground under the middle of the view (the nearest object triangle, else y = 0) */
    bool ground_at_center(Context& ctx, V3& out);
    /* the model-space box of an object's model (or of its part) */
    bool object_box(Context& ctx, const Object& o, V3& lo, V3& hi);
    /* the ground point under a window pixel (the nearest object triangle, else the plane y = 0) */
    bool ground_at(Context& ctx, float sx, float sy, V3& out);
    /* the picture's camera (look-through or the free camera) */
    ViewProj viewproj() const { return vp; }
    void current_camera(V3& eye, V3& at, float& fov) const;

    /* the browser's lists (built when the disc opens) */
    const std::vector<AssetItem>& items(int cat) const;
    void set_category(int c) { browse_cat = c; }
    int browser_selection_count() const;
    /* the asset selected in the browser and its chosen mesh (-1 the whole); false when none is selected */
    bool browser_asset(Asset& a, int& part) const;

private:
    struct ModelSlot {
        MvModel* m = nullptr;
        S3dMesh* mesh = nullptr;
        bool failed = false;
        std::string err;
        int lens0 = 0;
    };
    struct Snap {
        std::vector<Object> objs;
        std::string host;
    };

    Host* host = nullptr;
    std::string name = "s3d";
    Context* ctx_ = nullptr;
    std::map<std::string, ModelSlot> models;
    struct InfoSlot {
        bool read = false;
        ArcInfo info;
        std::string err;
    };
    std::map<std::string, InfoSlot> infos;
    std::vector<AssetItem> cats[CatCount];
    std::vector<Snap> undo_stack, redo_stack;

    ViewHole hole;
    ViewProj vp;
    int vp_fb[4] = { 0, 0, 0, 0 };
    float anim_time = 0;
    double last_time = 0;

    /* dragging */
    int drag = 0;               /* 0 none, 1 move axis, 2 move plane, 3 turn ring, 4 scale axis, 5 scale uniform, 6 marker */
    int drag_axis = -1;
    V3 drag_origin, drag_hit0;
    float drag_t0 = 0, drag_a0 = 0, drag_sign = 1, drag_cx = 0, drag_cy = 0;
    std::vector<Object> drag_start;
    float drag_marker0[3] = { 0, 0, 0 };
    float last_value = 0;       /* the drag's readout */
    bool cam_drag = false;
    int cam_button = -1;
    int hover_handle = -1;
    bool host_tool_down = false; /* the host's tool has the left button */
    uint8_t handle_axes(int t) const;
    void cancel_undo();
    /* a test's stand-in mouse (the platform layer puts the real pointer into ImGui every frame while the window has the focus) */
    bool tm_on = false, tm_down = false, tm_prev = false, tm_clicked = false;
    ImVec2 tm_pos;
    MouseScript mouse;
    std::deque<std::function<void()>> tq; /* test steps, one per frame (stand-in mouse drags) */
    bool wait_thumbs = false;  /* test: idle() waits for the thumbnail queue */
    /* a picture of the view (3d.capture): 1 asked, 2 read in flight */
    std::string cap_path;
    int cap_state = 0, cap_w = 0, cap_h = 0, cap_done = 0;
    bool cap_ok = false;
    bool fly_keys[6] = { false, false, false, false, false, false }; /* test: W A S D Q E held */

    /* the browser */
    int browse_cat = CatArena;
    char filter[64] = "";
    int browse_sel = -1;        /* index in the current category */
    int browse_part = -1;       /* a mesh of the selected asset, -1 the whole */
    bool browse_scroll = false; /* scroll the grid to the selected entry */
    std::string msg;            /* the last refusal or note (shown under the browser) */

    /* thumbnails */
    struct Thumb {
        ImTextureID tex = (ImTextureID)0;
        int state = 0;          /* 0 not asked, 1 queued, 2 ready, 3 failed */
        float cam[7] = { 0, 0, 0, 0, 0, 0, 0 }; /* eye, target, fov of the picture (to mark a mesh on it) */
    };
    std::map<std::string, Thumb> thumbs;
    std::vector<std::string> thumb_queue;
    std::map<std::string, std::pair<Asset, int>> thumb_req; /* key -> the asset and mesh it shows */
    std::string thumb_busy;     /* the key being read back */
    std::string thumb_free_after; /* a model loaded only for the thumbnail in flight */
    std::map<std::string, int> thumb_retry; /* blank pictures drawn again */
    int thumb_wait = 0;
    int thumb_size = 128;
    int thumbs_made = 0;

    /* helpers */
    void sync_models(Context& ctx);
    void draw_objects(Context& ctx, const V3& eye, const V3& at, bool for_thumb);
    void input(Context& ctx);
    void camera_input(Context& ctx, bool inside);
    bool handle_input(Context& ctx, bool inside);
    int pick(Context& ctx, float sx, float sy, float* dist_out = nullptr);
    int pick_marker(float sx, float sy) const;
    int pick_handle(float sx, float sy, float& param) const;
    V3 pivot() const;
    float handle_len() const;
    void apply_snap_pos(Object& o) const;
    void apply_rules(Object& o) const;
    bool editable(int i) const { return i >= 0 && i < (int)objs.size() && !objs[(size_t)i].locked; }
    void drop_to_ground(Context& ctx, Object& o);
    void draw_handles(ImDrawList* dl) const;
    void draw_markers(ImDrawList* dl) const;
    void draw_selection(Context& ctx, ImDrawList* dl);
    ImVec2 mpos() const { return tm_on ? tm_pos : ImGui::GetIO().MousePos; }
    bool mdown() const { return tm_on ? tm_down : ImGui::IsMouseDown(ImGuiMouseButton_Left); }
    bool mclicked() const { return tm_on ? tm_clicked : ImGui::IsMouseClicked(ImGuiMouseButton_Left); }
    std::string thumb_key(const Asset& a, int part) const;
    std::string thumb_path(Context& ctx, const std::string& key) const;
    Thumb& thumb(Context& ctx, const Asset& a, int part);
    void thumb_render(Context& ctx);
    void thumb_poll(Context& ctx);
    void thumb_camera(Context& ctx, const Asset& a, int part, float out[7]);
    void build_items(Context& ctx);
    void set_status(const std::string& s) { msg = s; }
    friend struct EditorTest;
};

} // namespace tk::s3d

#endif

/*
 * The Stages tab: makes a new map stage (STAGES.md). A terrain painter and height editor on the map view (map/map_view.h), the eight
 * bases, the scenery pieces, the donor stage the lights and fog come from, live checks, the stage in 3D (stage3d.inc: the shared editor
 * of scene3d/ with the terrain painted on its surface, the bases and scenery 1-8 moved and turned, the game's map camera), and Add to patch: one mod-only entry ("mod:stageNN") with every file of the stage, written by the Patch tab's
 * mod folder output (the patched image and the .fkp refuse it: a patched disc has no room for a new map stage).
 *
 * Nothing of a retail stage goes into a new one: the ground is made from a game stage's tiles and pieces by reference (fkst_vg.h; the
 * swatches, the map's ground and the 3D view decode them from the user's disc into memory only), the pieces of the disc are named by
 * reference (local:S:P), and a stage started from a game stage keeps only its changes (a patch on the game's terrain, read at load).
 *
 * The stage engine is stage/fkst.h (plain C, also fk_stage.exe).
 */
#include "tk_tab.h"

#include "fkst.h"
#include "fkst_vg.h"
#include "fkst_coast.h"
#include "map/map_view.h"
#include "mv_stage.h"
#include "s3d_editor.h"
#include "s3d_props.h"
#include "tk_docks.h"
#include "tk_testgame.h"
#include "tk_modelpane.h"
#include "tk_ui.h"

#include <aurora/imgui.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace tk;
namespace fs = std::filesystem;

enum Mode { MODE_PAINT = 0, MODE_HEIGHT, MODE_TILES, MODE_BASES, MODE_SCENERY, MODE_PROPS, MODE_CURVES };
enum Shape { SHAPE_BRUSH = 0, SHAPE_LINE, SHAPE_FILL };

/* the placements' jobs on the game's stages (0-8 scenery: the surf, the sea, the river, the ground, the forest; 7 and 8 walls and bridges) */
const char* const k_job[FKST_PIECES] = {
    "0 Surf",  "1 Sea",  "2 River", "3 Sea",  "4 River", "5 Ground", "6 Forest", "7 Scenery", "8 Scenery", "Sky",
    "Base 0",  "Base 1", "Base 2",  "Base 3", "Base 4",  "Base 5",   "Base 6",   "Base 7",    "Unused",    "Pointer",
};
const char* const k_job_tip[FKST_PIECES] = {
    "Placement 0: on the game's stages the surf along the coast",
    "Placement 1: on the game's stages the sea (its upper layer)", "Placement 2: on the game's stages the river's ripples",
    "Placement 3: on the game's stages the sea (its lower layer)", "Placement 4: on the game's stages the river's water",
    "Placement 5: the ground", "Placement 6: on the game's stages the forests",
    "Placement 7: more scenery (the walls on the game's stages)", "Placement 8: more scenery (the bridges on the game's stages)",
    "Placement 9: the sky (scaled 2, 3, 2; its animation frame follows the clock)",
    "Placement 10: the model of base 0 (the map moves it to the base and turns it by the base's heading)",
    "Placement 11: the model of base 1", "Placement 12: the model of base 2", "Placement 13: the model of base 3",
    "Placement 14: the model of base 4", "Placement 15: the model of base 5", "Placement 16: the model of base 6",
    "Placement 17: the model of base 7",
    "Placement 18: the map does nothing with it",
    "Placement 19: the map's pointer (the white glove), moved to the pointer every frame",
};
const char* const k_gen_label[FKST_GEN_COUNT] = { "Coloured ground (earlier versions)", "Generated sky (earlier versions)", "Generated fort (earlier versions)",
                                                    "Generated fort (earlier versions)", "Generated fort (earlier versions)", "Ground made from the tiles",
                                                    "The game's forest", "The game's river: ripples", "The game's river: water", "The game's sea",
                                                    "The game's sea: lower layer", "The game's surf", "The game's building of the base's type" };

/* the vanilla-style piece of a placement (its job on the game's stages), -1 when it has none */
int role_of(int i)
{
    switch (i) {
    case 0: return FKST_GEN_VSURF;
    case 1: return FKST_GEN_VSEA;
    case 2: return FKST_GEN_VRIVER;
    case 3: return FKST_GEN_VSEA2;
    case 4: return FKST_GEN_VRIVER2;
    case 5: return FKST_GEN_VGROUND;
    case 6: return FKST_GEN_VFOREST;
    default: return i >= 10 && i <= 17 ? FKST_GEN_BUILDING : -1;
    }
}

/* node types: defence tier and base arena (what the property sheet shows) */
const char* const k_type_note[10] = {
    "arena 13, defenders -20 initiative +500 ATK/DEF", "arena 7, -10 initiative +400", "arena 6, -5 initiative +200", "arena 11, +100 ATK/DEF",
    "arena 8, -5 initiative +200", "arena 9, no defence bonus", "arena 12, no defence bonus", "arena 14, no defence bonus",
    "arena 10 (the corridor arena), no defence bonus", "arena 14, no defence bonus",
};

std::string u8(const fs::path& p)
{
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path from_u8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

bool read_text(const std::string& path, std::string& out)
{
    std::ifstream f(from_u8(path), std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool write_bytes(const std::string& path, const void* p, size_t n)
{
    std::ofstream f(from_u8(path), std::ios::binary | std::ios::trunc);
    if (!f) {
        return false;
    }
    f.write((const char*)p, (std::streamsize)n);
    return (bool)f;
}

uint8_t* read_local(const char* path, size_t* n)
{
    return fk_read_local(path, n);
}

/* ---- the disc for the vanilla-style pieces (fkst_vg.h): u is the open disc's MvDisc ---------------------------------------------- */

uint8_t* vg_piece_cb(void* u, const char* src, size_t* n)
{
    MvDisc* d = (MvDisc*)u;
    int a, p;
    char kind[16], path[40];
    uint32_t tab;
    if (std::sscanf(src, "%15[a-z]:%d:%d", kind, &a, &p) != 3 || p < 0 || p > 19 || a < 0) {
        return nullptr;
    }
    if (std::strcmp(kind, "local") == 0 && a < 30) {
        std::snprintf(path, sizeof path, "Model/LOCAL%02d.MRG", a);
        tab = mv_dol_u32(d, 0x8018C0C4u + 4u * (uint32_t)a);
    } else if (std::strcmp(kind, "battle") == 0 && a < 20) {
        std::snprintf(path, sizeof path, "Model/BATTLE%02d.MRG", a);
        tab = mv_dol_u32(d, 0x8018B69Cu + 4u * (uint32_t)a);
    } else {
        return nullptr;
    }
    uint32_t s0 = mv_dol_u32(d, tab + 4u * (uint32_t)p), s1 = mv_dol_u32(d, tab + 4u * (uint32_t)p + 4u);
    if (tab == 0 || s1 <= s0 || (int64_t)s1 > mv_disc_file_size(d, path)) {
        return nullptr;
    }
    uint8_t* b = (uint8_t*)std::malloc(s1 - s0);
    if (b == nullptr || mv_disc_read(d, path, s0, b, s1 - s0) != (int64_t)(s1 - s0)) {
        std::free(b);
        return nullptr;
    }
    *n = s1 - s0;
    return b;
}

uint8_t* vg_file_cb(void* u, const char* path, int record, size_t* n)
{
    MvDisc* d = (MvDisc*)u;
    int64_t size = mv_disc_file_size(d, path);
    uint32_t stride = record >= 0 ? fk_record_stride(path) : 0;
    if (size <= 0 || (record >= 0 && (stride == 0 || (int64_t)(record + 1) * stride > size))) {
        return nullptr;
    }
    size_t len = record >= 0 ? stride : (size_t)size;
    uint8_t* b = (uint8_t*)std::malloc(len + 1);
    if (b == nullptr || mv_disc_read(d, path, record >= 0 ? (uint64_t)record * stride : 0, b, len) != (int64_t)len) {
        std::free(b);
        return nullptr;
    }
    *n = len;
    return b;
}

int vg_dol_cb(void* u, uint32_t addr, void* dst, size_t n)
{
    const uint8_t* q = mv_dol_at((MvDisc*)u, addr, n);
    if (q == nullptr) {
        return 0;
    }
    std::memcpy(dst, q, n);
    return 1;
}

int vg_text_cb(void* u, int id, char* out, size_t n)
{
    return mv_text_message((MvDisc*)u, id, out, n);
}

class StagesTab : public Tab, public s3d::Host {
public:
    StagesTab();
    ~StagesTab() override;
    const char* id() const override { return "stages"; }
    const char* title() const override { return "Stages"; }
    bool wants_viewport() const override { return view_mode == 1; }
    bool full_body() const override { return true; }
    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void edit_menu(Context& ctx) override;
    void view_menu(Context& ctx) override;
    void tools_menu(Context& ctx) override { test_game_menu(ctx); }
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    void draw_viewport_ui(Context& ctx) override;
    void render(Context& ctx, int x, int y, int w, int h) override;
    void frame(Context& ctx) override;
    bool idle() const override { return !mouse.busy() && ed.idle(); }
    bool patch_version(Context& ctx, const std::string& disc_path, int record, uint64_t& version) override;
    bool patch_rebuild(Context& ctx, const std::string& disc_path, int record) override;
    std::string patch_stale_note(Context& ctx, const std::string& disc_path, int record) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    /* s3d::Host (stage3d.inc): the 3D view's edits go into the stage */
    bool asset_bytes(const s3d::Asset& a, std::vector<uint8_t>& out) override;
    void edited(s3d::Editor& e, bool done) override;
    std::string snapshot() override;
    void drop_snapshot() override;
    void marker_moved(s3d::Editor& e, int index, const float pos[3], bool done) override;
    bool place_asset(s3d::Editor& e, const s3d::Asset& a, int part, const float* at, std::string& why) override;
    bool add_objects(s3d::Editor& e, const std::vector<s3d::Object>& v, std::string& why) override;
    bool duplicate(s3d::Editor& e, const std::vector<int>& sel, std::string& why) override;
    bool remove(s3d::Editor& e, const std::vector<int>& sel, std::string& why) override;
    std::string refuse_asset(const s3d::Asset& a, int part) override;
    /* the browser's Mod group: Add glTF (a prop when the Props tool is on), and a picked glTF file's options, Re-import and report */
    void mod_actions(s3d::Editor& e, Context& c) override { pe.mod_actions(c, e, props_mode() ? props_place(true) : nullptr); }
    bool has_mod_actions() const override { return true; }
    void mod_item(s3d::Editor& e, Context& c, const s3d::Asset& a, float w) override { pe.mod_item(c, e, a, w); }
    void mod_item_actions(s3d::Editor& e, Context& c, const s3d::Asset& a) override { pe.mod_item_actions(c, e, a); }
    bool tool_active(s3d::Editor& e) override;
    void tool_input(s3d::Editor& e, int phase, float sx, float sy) override;
    bool tool_wheel(s3d::Editor& e, float w) override;
    void overlay(s3d::Editor& e, ImDrawList* dl) override;
    /* "stage_version": the stage's id and version; "stage_map": the map view's form of the stage for other tabs (the Scripts tab's
     * Map view): id, version, terrain (the terrain file, hex) and base.<n> = "x y z radius type heading" */
    void link_values(Context&, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override
    {
        if (st == nullptr) {
            return;
        }
        if (what == "stage_version") {
            if (version > 1) { /* the untouched blank stage of a fresh start is nobody's map */
                out.emplace_back(std::to_string(st->id), std::to_string(version));
            }
            return;
        }
        if (what != "stage_map") {
            return;
        }
        sync_view();
        out.emplace_back("id", std::to_string(st->id));
        out.emplace_back("version", std::to_string(version));
        std::vector<uint8_t> t(FKM_TERRAIN_SIZE);
        fkm_terrain_write(view.get(), t.data());
        static const char hx[] = "0123456789abcdef";
        std::string h;
        h.reserve(t.size() * 2);
        for (uint8_t b : t) {
            h += hx[b >> 4];
            h += hx[b & 15];
        }
        out.emplace_back("terrain", h);
        for (int i = 0; i < FKM_BASES; i++) {
            const FkmBase& b = view->base[i];
            char line[160];
            std::snprintf(line, sizeof line, "%.3f %.3f %.3f %d %d %d", b.x, b.y, b.z, b.radius, b.type, b.heading);
            out.emplace_back("base." + std::to_string(i), line);
        }
    }

private:
    std::unique_ptr<FkstStage> st;
    /* one undo step: the stage and the stages' props (the arenas' props are the New arenas tab's own undo) */
    struct Step {
        std::unique_ptr<FkstStage> st;
        std::string props;
    };
    std::vector<Step> undo_, redo_;
    uint64_t version = 1, saved_version = 1, check_version = 0, view_version = 0, edits = 0;
    FkstCheck chk{};
    std::unique_ptr<FkmStage> view; /* the map view's form of the stage */
    std::unique_ptr<FkmStage> ref;  /* a retail stage, for reference */
    int ref_stage = -1;
    std::string ref_msg;
    mapview::State mv;
    MouseScript mouse;
    std::string path; /* the project file */
    std::string last_hover;

    int mode = MODE_PAINT, shape = SHAPE_BRUSH, kind = FKST_FIELD, htool = FKST_RAISE;
    float brush = 1.5f, rate = 60.0f, flatten_to = 0.0f;
    bool stroke = false;
    int line_x = -1, line_z = -1, line_x1 = -1, line_z1 = -1;
    int sel_base = 0, sel_piece = 0, sel_issue = -1;
    int view_mode = 0; /* 0 the map, 1 the 3D view */
    bool base_drag = false;
    char other_id[8] = "10";
    /* the New arenas tab's arena view (link_values "arena_view"): which ids a battle can use, their labels, why not */
    std::string arena_ver;
    bool a_have = false;
    std::vector<unsigned char> a_ok = std::vector<unsigned char>(256, 0);
    std::vector<std::string> a_why = std::vector<std::string>(256), a_label = std::vector<std::string>(256);
    bool arena_paintable(int id, std::string& why) const;
    char mission_buf[8] = "";
    char ref_buf[32] = "";

    /* the 3D view (stage3d.inc) */
    s3d::Editor ed;
    Context* ctx_ = nullptr;
    uint64_t synced = 0;
    bool frame_after_sync = true, snap_pushed = false;
    MvEnvDef envdef{};
    bool env_ok = false;
    int env_donor = -2;
    std::map<std::string, std::vector<uint8_t>> gen_bytes; /* the generated pieces' archives, by their file name in the view */
    uint64_t ground_hash = 0, rest_hash = 0;
    double ground_time = 0;
    int ground_builds = 0, strokes3d = 0, hover_frame = -1;
    float hover_pt[3] = { 0, 0, 0 }, stroke_pt[2] = { 0, 0 };
    /* the game's map camera (map.c): the point it looks at, yaw, pitch (radians), distance */
    bool mc_on = false, mc_show = true, mc_scan = false;
    float mc_focus[2] = { 0, 0 }, mc_yaw = 3.1415927f, mc_pitch = -1.05f, mc_dist = 500.0f;
    bool mc_ptr_set = false;      /* the pointer moved off the camera's point (test hook mappointer): its light goes with it */
    float mc_ptr[2] = { 0, 0 };

    /* props (scene3d/s3d_props.h; the document is shared with the New arenas tab: one data/props.toml): [props.stage.<id>] on the new
     * stage, or on the retail stage shown (0-22, read only but for its props) */
    s3d::PropsEdit pe;
    s3d::PropsReport prep;
    s3d::PropsBase pbase;
    bool fold_props = true;
    /* the layout (tk_docks.h): Scene on the left, the Inspector on the right, Assets under the view */
    ui::Docks docks{ "stages", "Scene", "Inspector", "Assets", 300, 340, 240, false }; /* Assets folded at first: the map opens */
    bool docks_loaded = false;
    bool fold_tool = true, fold_stage = true, fold_baselist = true, fold_mapcam = true, fold_selected = true;
    char outl_filter[64] = "";
    int outl_rows = 0;      /* the outliner's rows and how long it took to draw them (test hook outllog) */
    double outl_us = 0;
    /* what the Inspector's Selected page shows: the last thing picked in the Scene list, on the map, in the bases list or in 3D */
    enum { PICK_NONE = 0, PICK_BASE, PICK_PIECE, PICK_PROP, PICK_GROUP, PICK_MARKER, PICK_CURVE, PICK_BRIDGE };
    int pick_kind = PICK_NONE, pick_prop = -1, pick_group = -1;
    unsigned picks = 0, ed_picks_seen = 0;
    struct GoTo {
        int issue = -1, base = -1, cx = -1, cz = -1, prop = -1, group = -1;
    };
    std::vector<GoTo> go_list; /* the Checks list as last drawn (Go to) */
    void go_to(int n);
    void pick(int kind, int id, bool frame);
    void center_on_world(float x, float z);
    void draw_scene(Context& ctx);
    void page_tool(Context& ctx);
    void page_selected(Context& ctx);
    void page_stage(Context& ctx);
    void frame_base_sheet(Context& ctx);
    void frame_piece_sheet(Context& ctx);
    void frame_selected_prop(Context& ctx);
    int props_tool = 0;           /* in Props: 0 place and edit, 1 the scatter brush */
    bool scatter_stroke = false;  /* the brush has the left button */
    uint32_t stroke_seed = 1;
    uint64_t props_fp = 0;        /* the stages' props at the last look (another tab may have read a mod folder) */
    bool props_seen = false;
    std::unique_ptr<FkstStage> refst; /* the retail stage shown, as a stage (its heights, cells and bases) */
    MvEnvDef ref_env{};
    bool ref_env_ok = false;
    /* "blocks units": the cells the props' footprints make walls (90 x 90, 1 = wall), and the stage with them (what the checks, the map
     * view and the terrain file use; the generated ground is made from the painted cells, so no wall block stands inside a building) */
    std::vector<uint8_t> feet = std::vector<uint8_t>(FKST_CELLS * FKST_CELLS, 0);
    uint64_t feet_key = 0, eff_ver = 0, eff_feet = ~0ull;
    int feet_cells = 0, feet_props = 0;
    std::unique_ptr<FkstStage> eff{ new FkstStage };
    const FkstStage* shown() const { return ref_stage >= 0 && refst != nullptr ? refst.get() : st.get(); }
    int props_id() const { return ref_stage >= 0 && refst != nullptr ? ref_stage : st->id; }
    /* why the shown place takes no props ("" when it does) */
    std::string props_refusal() const
    {
        if (ref_stage >= 0 && refst != nullptr && ref_stage > 22) {
            return "Stages 23 to 26 are the game's unused stages: props on one come with a new stage of that id.";
        }
        return std::string();
    }
    s3d::PropsPlace* props_place(bool make)
    {
        if (!props_refusal().empty()) {
            return nullptr;
        }
        return make ? &pe.doc.get(false, props_id()) : pe.doc.find(false, props_id());
    }
    bool props_mode() const { return mode == MODE_PROPS || (ref_stage >= 0 && refst != nullptr); }
    void props_base(Context& ctx, s3d::PropsBase& b);
    void sync_feet(Context& ctx);
    const FkstStage* effective();
    /* the automatic sand beach and bridges (fkst_coast.h, stage_coast.inc): the painted stage with the beach and the crossings, what the
     * pieces, the minimap, the checks and the terrain file are made from */
    std::unique_ptr<FkstCoastOut> coast_{ new FkstCoastOut() };
    std::unique_ptr<FkstStage> der_{ new FkstStage };
    FkstBridgeModel bmodel_{};
    int bmodel_state = 0;          /* 1: the bridge model was read from the disc (ok or not) */
    uint64_t der_ver = 0, der_stamp = 0, eff_der = ~0ull;
    double der_time = -1.0;
    bool der_has = false, fold_coast = true;
    int pick_bridge = -1;
    int beach_brush = 0;           /* the Terrain tool's brush: 0 paints kinds, 1 erases the automatic beach, 2 gives it back */
    void sync_coast();
    const FkstStage* derived();
    const FkstStage* derived_c() const { return der_has ? der_.get() : st.get(); }
    int bridges_standing() const;
    bool bridge_edit(int k, const std::function<void(FkstBridgeEdit&)>& f, bool undo);
    int carve_rivers();
    void frame_coast(Context& ctx);
    void frame_beach_brush(Context& ctx);
    void draw_bridges_map(ImDrawList* dl);
    void coast_objects(Context& ctx);
    bool coast_edited(const s3d::Object& o);
    void frame_selected_bridge(Context& ctx);
    bool coast_test(Context& ctx, const std::string& verb, const std::string& arg);
    bool add_props_to_patch(Context& ctx);
    std::string props_patch_path() const { return std::string(FK_MODONLY_PREFIX) + "props"; }
    void frame_props(Context& ctx);

    std::string patch_path() const { return std::string(FK_MODONLY_PREFIX) + "stage" + std::to_string(st->id); }
    void bump();
    void push_undo();
    void do_undo(Context& ctx);
    void do_redo(Context& ctx);
    void set_stage(std::unique_ptr<FkstStage> s);
    void sync_view();
    void sync_checks();
    void begin_stroke(float x, float z);
    void apply_at(float x, float z, float dt);
    void end_stroke(float x, float z);
    bool add_to_patch(Context& ctx);
    void test_in_game(Context& ctx);
    bool save_to(Context& ctx, const std::string& p);
    bool open_from(Context& ctx, const std::string& p);
    void save_as(Context& ctx);
    void open_dialog(Context& ctx);
    void new_stage(Context& ctx, bool sample, int seed);
    void load_ref(Context& ctx, int stage);
    void sync_editor(Context& ctx);
    void refresh_ground(bool force);
    s3d::Asset piece_asset(int piece) const;
    int free_placement() const;
    bool terrain_hit(float sx, float sy, float out[3]) const;
    void ground_ring(ImDrawList* dl, float x, float z, float r, ImU32 col, float th) const;
    void map_cam_eye(float eye[3], float at[3], int* pushed) const;
    std::string map_cam_note() const;
    int map_cam_scan(std::vector<uint8_t>* flags) const;
    int footprint_walls(Context& ctx, const s3d::Object& o, int id);
    void draw_view3d(Context& ctx, ImVec2 size);
    void frame_mapcam(Context& ctx);
    bool test_3d(Context& ctx, const std::string& verb, const std::string& arg);

    /* the vanilla-style pieces and starts (fkst_vg.h): read from the open disc, only while no engine job runs */
    FkstVg* vg_ = nullptr;
    FkstVg* vgx(Context& ctx) { return vg_ != nullptr && !ctx.engine_busy() ? vg_ : nullptr; }
    std::map<int, std::pair<ImTextureID, int>> atlas_; /* tile set -> its atlas as a texture (columns in the int), never written anywhere */
    std::map<std::string, ImTextureID> role_tex_;     /* "sea", "river", "forest": the palette's swatches of the game's textures */
    ImTextureID atlas_tex(int stage, int* cols, int* rows);
    ImTextureID role_tex(const std::string& role);
    void swatch(ImDrawList* dl, ImVec2 a, ImVec2 b, int id);
    std::vector<int> palette_ids();
    void frame_tiles(Context& ctx);
    void draw_ground_tiles(Context& ctx, ImDrawList* dl);
    std::string piece_text(int i);
    void set_tiles(Context& ctx, int stage);
    bool new_from_game(Context& ctx, int stage);
    bool tile_auto = false;
    int tile_sq = 9, tile_ori = 0;
    int map_ground = 1;              /* the map shows the ground's tiles (1) or the kinds' colours (0) */
    std::vector<FkstTile> tiles_;    /* the ground's tiles of the stage shown on the map */
    uint64_t tiles_ver = 0;
    std::string pending_note;        /* a note of the last open (pieces of an earlier version replaced) */

    void draw_map(Context& ctx, ImVec2 size);
    void frame_stage(Context& ctx);

    /* curves and the smooth map (stage_curves.inc) */
    int ckind = FKST_CURVE_RIVER;   /* the kind a new curve takes */
    float cwidth[FKST_CURVE_KINDS] = { 3.0f, 2.5f, 0.0f };
    int cland = 0;                  /* a new coast: water (0) or an island (1) */
    int sel_curve = -1, sel_point = -1;
    bool cdraw = false;             /* a curve being drawn point by point */
    std::vector<float> cpts;        /* its points (cells) */
    bool cpress = false, cfree = false;
    float cpress_px[2] = { 0, 0 };
    std::vector<float> cstroke;     /* a freehand stroke (cells) */
    int cdrag = -1;                 /* the selected curve's point being dragged */
    bool cdrag_moved = false;
    bool chover_on = false;
    float chover[2] = { 0, 0 };
    bool ctint = true;              /* the cells of the curve being edited, tinted */
    float rough = 0.0f;             /* the terrain brush's rough edge (0..1) */
    int map_grid = 0;               /* the cell grid over the map */
    std::unique_ptr<FkstWaterView> wview;
    uint64_t wview_ver = 0;
    double wview_time = 0;
    std::vector<uint8_t> tint_cells;
    uint64_t tint_key = ~0ull;
    float curve_reach(float px_per_cell) const { return std::max(0.25f, 9.0f / std::max(1e-3f, px_per_cell)); }
    void curve_input(int phase, float wx, float wz, float sx, float sy, float px_per_cell, bool dbl);
    void curve_finish();
    void curve_cancel();
    void curve_keys();
    void curve_select(int i, int point);
    bool curve_temp(FkstCurve& c) const;
    const uint8_t* curve_tint();
    void draw_curves_map(ImDrawList* dl);
    void draw_curves_3d(ImDrawList* dl);
    void draw_ground_smooth(ImDrawList* dl);
    const FkstWaterView* water_view();
    void draw_grid(ImDrawList* dl);
    void frame_curves(Context& ctx);
    void frame_curve_sheet(Context& ctx);
    bool brush_wheel(float w);
    bool test_curves(Context& ctx, const std::string& verb, const std::string& arg);
    void frame_tool(Context& ctx);
    void frame_base_list(Context& ctx);
    bool cell_arg(const std::string& a, float* v, int n);
};

StagesTab::StagesTab()
{
    ed.set_host(this);
    ed.set_name("stages");
    ed.time = 0;           /* the map's day key */
    ed.show_grid = false;  /* the terrain is the ground */
    ed.snap_ground = true; /* moved scenery stands on the surface */
    st.reset(new FkstStage);
    fkst_init_blank(st.get(), 27);
    view.reset(new FkmStage);
    pe.world_scale = 2.0f; /* the map draws scenery at 2; positions stay world units */
    pe.changing = [this]() { push_undo(); };
    pe.changed = [this]() {
        bump();
        synced = 0;
        if (ctx_ != nullptr && !ctx_->engine_busy() && view_mode == 1) {
            sync_editor(*ctx_);
        }
    };
    pe.ground = [this](float x, float z, float& y) {
        y = fkst_height_at(shown(), x, z);
        return true;
    };
}

StagesTab::~StagesTab()
{
    fkst_check_free(&chk);
    fkst_vg_free(vg_);
}

void StagesTab::on_disc_opened(Context& ctx)
{
    env_donor = -2;
    synced = 0;
    ed.disc_opened(ctx);
    FkstDisc d{};
    d.u = ctx.disc().mv;
    d.piece = vg_piece_cb;
    d.file = vg_file_cb;
    d.dol = vg_dol_cb;
    d.text = vg_text_cb;
    fkst_vg_free(vg_);
    vg_ = fkst_vg_new(&d);
    gen_bytes.clear();
    ground_hash = rest_hash = 0;
    tiles_ver = 0;
    check_version = 0;
    bmodel_state = 0; /* the bridge model is read from this disc */
    der_ver = 0;
    if (st->vanilla >= 0 && !st->have_retail) {
        char why[300] = "";
        if (!fkst_vg_vanilla_resolve(vg_, st.get(), why, sizeof why)) {
            ctx.log(Level::Error, "Stages: %s.", why);
        }
        bump();
    }
}

void StagesTab::on_disc_closing(Context&)
{
    ed.disc_closing();
    synced = 0;
    fkst_vg_free(vg_);
    vg_ = nullptr;
    gen_bytes.clear();
    ref.reset();
    refst.reset();
    ref_stage = -1;
    env_ok = false;
    env_donor = -2;
    feet_key = 0; /* the footprints are measured again from the next disc's models */
    bmodel_state = 0;
    bmodel_ = FkstBridgeModel{};
    der_ver = 0;
}

/* ---- edits, undo ------------------------------------------------------------------------------------------------------------- */

void StagesTab::bump()
{
    version++;
    edits++;
}

void StagesTab::push_undo()
{
    undo_.push_back(Step{ std::unique_ptr<FkstStage>(new FkstStage(*st)), pe.doc.snapshot(2) });
    if (undo_.size() > 80) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
}

void StagesTab::do_undo(Context& ctx)
{
    if (undo_.empty()) {
        return;
    }
    redo_.push_back(Step{ std::move(st), pe.doc.snapshot(2) });
    st = std::move(undo_.back().st);
    pe.doc.restore(undo_.back().props, 2);
    undo_.pop_back();
    bump();
    synced = 0;
    ed.sel.clear();
    ctx.log(Level::Info, "Stages: undone.");
}

void StagesTab::do_redo(Context& ctx)
{
    if (redo_.empty()) {
        return;
    }
    undo_.push_back(Step{ std::move(st), pe.doc.snapshot(2) });
    st = std::move(redo_.back().st);
    pe.doc.restore(redo_.back().props, 2);
    redo_.pop_back();
    bump();
    synced = 0;
    ed.sel.clear();
    ctx.log(Level::Info, "Stages: redone.");
}

void StagesTab::set_stage(std::unique_ptr<FkstStage> s)
{
    st = std::move(s);
    undo_.clear();
    redo_.clear();
    bump();
    saved_version = version;
    curve_cancel();
    sel_curve = sel_point = -1;
    sel_base = 0;
    sel_piece = 0;
    sel_issue = -1;
    char m[8];
    fkst_mission_name(st->mission, m);
    std::snprintf(mission_buf, sizeof(mission_buf), "%s", st->mission >= 0 ? m : "");
    mapview::fit(mv);
}

void StagesTab::sync_view()
{
    if (view_version == version) {
        return;
    }
    view_version = version;
    fkm_stage_init(view.get(), st->id);
    std::memcpy(view->height, st->h, sizeof(view->height));
    std::memcpy(view->cell, effective()->ids, sizeof(view->cell)); /* the props' footprints as walls */
    view->has_terrain = 1;
    fkm_stage_height_range(view.get());
    view->has_bases = 1;
    for (int i = 0; i < FKST_BASES; i++) {
        const FkstBase& b = st->base[i];
        view->base[i].x = b.x;
        view->base[i].z = b.z;
        view->base[i].y = fkst_height_at(st.get(), b.x, b.z);
        view->base[i].radius = b.radius;
        view->base[i].type = b.used ? b.type : 0xFF;
        view->base[i].heading = b.heading;
    }
    fkm_stage_count_bases(view.get());
}

void StagesTab::sync_checks()
{
    if (check_version == version) {
        return;
    }
    check_version = version;
    if (a_have) {
        const char* why[256];
        for (int i = 0; i < 256; i++) {
            why[i] = a_why[(size_t)i].c_str();
        }
        fkst_check_arenas(effective(), a_ok.data(), why, &chk);
    } else {
        fkst_check(effective(), &chk);
    }
    if (ctx_ != nullptr) {
        fkst_vg_check(vgx(*ctx_), effective(), &chk);
    }
    if (fkst_coast_any(st.get())) {
        sync_coast();
        fkst_coast_check(st.get(), coast_.get(), bmodel_state ? &bmodel_ : nullptr, &chk); /* the bridges' and the beach's */
    }
    if (sel_issue >= chk.n) {
        sel_issue = -1;
    }
}

/* ---- the tools --------------------------------------------------------------------------------------------------------------- */

static float cell_coord(float w)
{
    return (w + 1440.0f) / 32.0f;
}

void StagesTab::begin_stroke(float x, float z)
{
    push_undo();
    stroke = true;
    flatten_to = fkst_height_at(st.get(), x, z);
    int cx, cz;
    fkst_cell_of(x, z, &cx, &cz);
    line_x = line_x1 = cx;
    line_z = line_z1 = cz;
}

void StagesTab::apply_at(float x, float z, float dt)
{
    int n = 0;
    float fx = cell_coord(x), fz = cell_coord(z);

    if (mode == MODE_PAINT && beach_brush != 0 && st->coast.beach) {
        n = fkst_coast_paint(st.get(), fx, fz, brush, beach_brush == 1); /* the automatic beach erased or given back */
    } else if (mode == MODE_PAINT) {
        if (shape == SHAPE_BRUSH) {
            n = fkst_paint_rough(st.get(), fx, fz, brush, rough, st->seed, kind);
        } else if (shape == SHAPE_LINE) {
            fkst_cell_of(x, z, &line_x1, &line_z1);
        } else if (shape == SHAPE_FILL && line_x >= 0) {
            n = fkst_fill(st.get(), line_x, line_z, kind);
            line_x = -1;
        }
    } else if (mode == MODE_HEIGHT) {
        float amount = htool == FKST_RAISE || htool == FKST_LOWER ? rate * dt : std::min(1.0f, rate / 120.0f * dt * 4.0f);
        n = fkst_height_tool(st.get(), htool, fx, fz, brush, amount, flatten_to);
    } else if (mode == MODE_TILES) {
        /* hand-picked tiles on the cells under the brush (Automatic clears them) */
        uint16_t v = tile_auto ? 0 : FKST_TILE_OV(tile_sq, tile_ori);
        for (int z = 0; z < FKST_CELLS; z++) {
            for (int x = 0; x < FKST_CELLS; x++) {
                float dx = (float)x + 0.5f - fx, dz = (float)z + 0.5f - fz;
                if (dx * dx + dz * dz <= brush * brush && st->tile_ov[z][x] != v) {
                    st->tile_ov[z][x] = v;
                    n++;
                }
            }
        }
    }
    if (n > 0) {
        bump();
    }
}

void StagesTab::end_stroke(float x, float z)
{
    if (mode == MODE_PAINT && shape == SHAPE_LINE && line_x >= 0 && !(beach_brush != 0 && st->coast.beach)) {
        fkst_cell_of(x, z, &line_x1, &line_z1);
        if (fkst_paint_line(st.get(), line_x, line_z, line_x1, line_z1, std::max(0.5f, brush), kind) > 0) {
            bump();
        }
    }
    stroke = false;
    line_x = -1;
}

/* ---- files ------------------------------------------------------------------------------------------------------------------- */

bool StagesTab::save_to(Context& ctx, const std::string& p)
{
    FkstBuf b{};
    fkst_save_text(st.get(), &b);
    std::string text(b.p != nullptr ? (const char*)b.p : "", b.n);
    fkst_buf_free(&b);
    /* the stage's props after it, as comment lines the stage reader skips ("#@ " and the line of data/props.toml; "#@file <path in the
     * mod> = <the file it was read from>" for a model file of your own, read again from there) */
    if (const s3d::PropsPlace* pl = pe.doc.find(false, st->id)) {
        s3d::PropsDoc one;
        one.places.push_back(*pl);
        std::string t = one.toml();
        if (!t.empty()) {
            text += "\n# the stage's props (the Stages tab reads them back)\n";
            size_t q = 0;
            while (q < t.size()) {
                size_t nl = t.find('\n', q);
                text += "#@ " + t.substr(q, nl - q) + "\n";
                q = nl == std::string::npos ? t.size() : nl + 1;
            }
            for (const s3d::Prop& pr : pl->props) {
                /* a model file made from a glTF: its source and options ("#@ # gltf ..."), converted again when the project is read */
                auto gs = pe.doc.gltf.find(pr.asset);
                if (gs != pe.doc.gltf.end()) {
                    std::string gl = "#@ " + s3d::gltf_source_line(pr.asset, gs->second, true) + "\n"; /* the project keeps the path */
                    if (text.find(gl) == std::string::npos) {
                        text += gl;
                    }
                    continue;
                }
                auto fr = pe.doc.file_from.find(pr.asset);
                if (fr != pe.doc.file_from.end() && text.find("#@file " + pr.asset + " =") == std::string::npos) {
                    text += "#@file " + pr.asset + " = " + fr->second + "\n";
                }
            }
        }
    }
    bool ok = write_bytes(p, text.data(), text.size());
    if (!ok) {
        ctx.log(Level::Error, "Stages: %s could not be written.", p.c_str());
        return false;
    }
    path = p;
    saved_version = version;
    ctx.set_setting("stages_dir", u8(from_u8(p).parent_path()));
    ctx.log(Level::Info, "Stages: saved the stage project %s.", p.c_str());
    return true;
}

bool StagesTab::open_from(Context& ctx, const std::string& p)
{
    std::string text;
    char why[300] = "";
    if (!read_text(p, text)) {
        ctx.log(Level::Error, "Stages: %s cannot be read.", p.c_str());
        return false;
    }
    std::unique_ptr<FkstStage> s(new FkstStage);
    int lr = fkst_load_text(s.get(), text.data(), text.size(), why, sizeof(why));
    if (!lr) {
        ctx.log(Level::Error, "Stages: %s is not a stage project: %s.", p.c_str(), why);
        return false;
    }
    if (lr == 2) {
        ctx.log(Level::Info, "Stages: %s", why);
        pending_note = why;
    }
    if (s->vanilla >= 0) {
        char w2[300] = "";
        if (vgx(ctx) == nullptr || !fkst_vg_vanilla_resolve(vg_, s.get(), w2, sizeof w2)) {
            ctx.log(Level::Error, "Stages: %s starts from stage %d, which is read from the disc: %s.", p.c_str(), s->vanilla,
                    w2[0] ? w2 : "the disc is busy, try again");
            return false;
        }
    }
    /* the stage's props ("#@ " lines) replace the ones held for that stage */
    std::string ptoml;
    std::vector<std::pair<std::string, std::string>> pfiles;
    for (size_t q = 0; q < text.size();) {
        size_t nl = text.find('\n', q);
        std::string line = text.substr(q, nl == std::string::npos ? std::string::npos : nl - q);
        q = nl == std::string::npos ? text.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("#@ ", 0) == 0) {
            ptoml += line.substr(3) + "\n";
        } else if (line.rfind("#@file ", 0) == 0) {
            size_t eq = line.find(" = ");
            if (eq != std::string::npos) {
                pfiles.emplace_back(line.substr(7, eq - 7), line.substr(eq + 3));
            }
        }
    }
    int sid = s->id;
    set_stage(std::move(s));
    pe.doc.remove_place(false, sid);
    if (!ptoml.empty()) {
        std::vector<std::string> problems;
        pe.doc.read_toml(ptoml, p, problems);
        for (const std::string& pr : problems) {
            ctx.log(Level::Warn, "Stages: %s", pr.c_str());
        }
        /* the model files made from glTF files: converted again from their sources */
        if (const s3d::PropsPlace* rp = pe.doc.find(false, sid)) {
            for (const s3d::Prop& pr : rp->props) {
                if (pe.doc.gltf.count(pr.asset) != 0 && pe.doc.files.count(pr.asset) == 0) {
                    std::string why;
                    if (!pe.reimport(ed, ctx, pr.asset, why, true)) {
                        ctx.log(Level::Warn, "Stages: the prop file %s cannot be made from %s (%s); its props are left out.", pr.asset.c_str(),
                                pe.doc.gltf[pr.asset].src.c_str(), why.c_str());
                    }
                }
            }
        }
        for (const auto& f : pfiles) {
            std::vector<uint8_t> bytes;
            std::string t;
            if (read_text(f.second, t)) {
                bytes.assign(t.begin(), t.end());
                std::string got = pe.doc.add_file(f.second, bytes);
                if (got != f.first) {
                    ctx.log(Level::Warn, "Stages: the prop file %s was read from %s as %s.", f.first.c_str(), f.second.c_str(), got.c_str());
                }
            } else {
                ctx.log(Level::Warn, "Stages: the prop file %s (from %s) cannot be read; its props are left out.", f.first.c_str(), f.second.c_str());
            }
        }
    }
    path = p;
    ctx.set_setting("stages_dir", u8(from_u8(p).parent_path()));
    const s3d::PropsPlace* pl = pe.doc.find(false, st->id);
    ctx.log(Level::Info, "Stages: opened %s (stage %d, %d prop%s).", p.c_str(), st->id, pl != nullptr ? (int)pl->props.size() : 0,
            pl != nullptr && pl->props.size() == 1 ? "" : "s");
    return true;
}

void StagesTab::save_as(Context& ctx)
{
    std::string start = path.empty() ? ctx.setting("stages_dir") : path;
    ctx.save_file_dialog("stage_save", "Save the stage project", { { "Stage project", "fkstage" } }, start,
                         [this](Context& c, const std::string& p) {
                             std::string q = p;
                             if (from_u8(q).extension().empty()) {
                                 q += ".fkstage";
                             }
                             save_to(c, q);
                         });
}

void StagesTab::open_dialog(Context& ctx)
{
    ctx.open_file_dialog("stage_open", "Open a stage project", { { "Stage project", "fkstage" } }, ctx.setting("stages_dir"),
                         [this](Context& c, const std::string& p) { open_from(c, p); });
}

void StagesTab::set_tiles(Context& ctx, int stage)
{
    push_undo();
    int old = st->tiles;
    st->tiles = stage;
    char sky[32], ptr[32];
    std::snprintf(sky, sizeof sky, "local:%d:9", old);
    std::snprintf(ptr, sizeof ptr, "local:%d:19", old);
    /* the sky and the pointer follow the tile set when they were its stage's */
    if (st->piece[9].kind == FKST_PIECE_REF && std::strcmp(st->piece[9].ref, sky) == 0) {
        std::snprintf(st->piece[9].ref, sizeof st->piece[9].ref, "local:%d:9", stage);
    }
    if (st->piece[19].kind == FKST_PIECE_REF && std::strcmp(st->piece[19].ref, ptr) == 0) {
        std::snprintf(st->piece[19].ref, sizeof st->piece[19].ref, "local:%d:19", stage);
    }
    if (st->donor == old) {
        st->donor = stage;
    }
    bump();
    ctx.log(Level::Info, "Stages: the ground is made with stage %d's tiles.", stage);
}

bool StagesTab::new_from_game(Context& ctx, int stage)
{
    std::unique_ptr<FkstStage> s(new FkstStage);
    fkst_init_blank(s.get(), st->id);
    std::snprintf(s->name, sizeof s->name, "Stage%dFrom%d", st->id, stage);
    char why[300] = "";
    if (vgx(ctx) == nullptr || !fkst_vg_load_vanilla(vg_, s.get(), stage, why, sizeof why)) {
        ctx.log(Level::Error, "Stages: stage %d cannot be started from: %s.", stage, why[0] ? why : "the disc is busy");
        return false;
    }
    int id = st->id;
    set_stage(std::move(s));
    pe.doc.remove_place(false, id);
    path.clear();
    ctx.log(Level::Info, "Stages: a new stage %d started from the game's stage %d (its terrain, bases and pieces by reference; your changes are kept as a patch).",
            id, stage);
    return true;
}

void StagesTab::new_stage(Context& ctx, bool sample, int seed)
{
    int id = st->id, tiles = st->vanilla < 0 ? st->tiles : 3;
    std::unique_ptr<FkstStage> s(new FkstStage);
    if (sample) {
        fkst_init_sample(s.get(), id, seed);
    } else {
        fkst_init_blank(s.get(), id);
    }
    if (tiles != s->tiles && fkst_vg_tiles_usable(tiles)) {
        s->tiles = tiles;
        s->donor = tiles;
        fkst_default_pieces(s.get());
    }
    set_stage(std::move(s));
    pe.doc.remove_place(false, id); /* a new stage starts without props */
    path.clear();
    ctx.log(Level::Info, sample ? "Stages: a new stage %d from a generated landscape (seed %d)." : "Stages: a new blank stage %d.", id, seed);
}

/* The props entry: data/props.toml (every place's props: the New arenas tab writes the same file from the same document) and the model
 * files of your own they name. */
bool StagesTab::add_props_to_patch(Context& ctx)
{
    std::string t = pe.doc.toml();
    if (t.empty()) {
        ctx.log(Level::Error, "Stages: no place has props.");
        return false;
    }
    if (ctx_ != nullptr && !ctx.engine_busy()) {
        sync_editor(ctx);
    }
    if (prep.errors() > 0) {
        ctx.log(Level::Error, "Stages: the props are not added: %d error%s (see Props).", prep.errors(), prep.errors() == 1 ? "" : "s");
        return false;
    }
    std::vector<std::pair<std::string, const std::vector<uint8_t>*>> fl;
    std::vector<uint8_t> tb(t.begin(), t.end());
    fl.emplace_back("data/props.toml", &tb);
    for (const std::string& f : pe.doc.used_files()) {
        fl.emplace_back(f, &pe.doc.files[f]);
    }
    std::vector<uint8_t> b = { 'F', 'K', 'M', 'B' };
    auto put32 = [&](uint32_t v) {
        for (int s = 24; s >= 0; s -= 8) {
            b.push_back((uint8_t)(v >> s));
        }
    };
    put32((uint32_t)fl.size());
    for (const auto& f : fl) {
        b.push_back((uint8_t)(f.first.size() >> 8));
        b.push_back((uint8_t)f.first.size());
        b.insert(b.end(), f.first.begin(), f.first.end());
        put32((uint32_t)f.second->size());
        b.insert(b.end(), f.second->begin(), f.second->end());
    }
    int n = pe.doc.count();
    char src[160];
    std::snprintf(src, sizeof(src), "Stages: %d prop%s (data/props.toml)", n, n == 1 ? "" : "s");
    bool ok = ctx.add_pending(props_patch_path(), -1, b.data(), b.size(), src);
    if (ok) {
        ctx.log(Level::Info, "Stages: %d prop%s in the patch: write them with the Patch tab's Mod folder output.", n, n == 1 ? "" : "s");
    }
    return ok;
}

bool StagesTab::add_to_patch(Context& ctx)
{
    if (ref_stage >= 0 && refst != nullptr) {
        return add_props_to_patch(ctx); /* a retail stage takes props only */
    }
    if (ctx_ != nullptr && !ctx.engine_busy()) {
        sync_feet(ctx);
    }
    sync_checks();
    if (chk.errors > 0) {
        ctx.log(Level::Error, "Stages: not added: the stage has %d error%s (see Checks).", chk.errors, chk.errors == 1 ? "" : "s");
        return false;
    }
    FkstOutput o{};
    char why[400] = "";
    /* the terrain the mod gets has the props' footprints as wall cells (the ground and its tiles stay as painted) */
    if (!fkst_build_vg(st.get(), effective(), read_local, vgx(ctx), &o, why, sizeof(why))) {
        ctx.log(Level::Error, "Stages: not added: %s.", why);
        return false;
    }
    if (pe.doc.find(false, st->id) != nullptr && !pe.doc.find(false, st->id)->props.empty() && !add_props_to_patch(ctx)) {
        fkst_output_free(&o);
        return false;
    }
    FkstBuf b{};
    fkst_bundle(&o, &b);
    char src[160];
    std::snprintf(src, sizeof(src), "Stages: stage %d \"%s\" (%d files)", st->id, st->name, o.n);
    bool ok = ctx.add_pending(patch_path(), -1, b.p, b.n, src);
    fkst_buf_free(&b);
    fkst_output_free(&o);
    if (ok) {
        ctx.log(Level::Info, "Stages: stage %d is in the patch: write it with the Patch tab's Mod folder output.", st->id);
    }
    return ok;
}

/* Test in game (tk_testgame.h): a new stage is started on its map through its Try it with mission, the briefing and Team Make Up skipped
 * (the program's --start-mission <m>,map=1) */
void StagesTab::test_in_game(Context& ctx)
{
    GameTest t;
    bool retail = ref_stage >= 0 && refst != nullptr;
    t.place = "stage " + std::to_string(retail ? ref_stage : st->id);
    t.start_opt = "--start-mission";
    if (retail) {
        t.refusal = "a game stage is played through its own missions; Test in game starts a new stage through its Try it with mission";
    } else if (st->mission < 0) {
        t.refusal = "stage " + std::to_string(st->id) + " has no Try it with mission (under Stage): name the mission to play it in";
    } else {
        char m[8];
        fkst_mission_name(st->mission, m);
        t.start_value = std::string(m) + ",map=1";
    }
    sync_checks();
    t.errors = retail ? prep.errors() : chk.errors;
    t.add_to_patch = [this](Context& c) { return add_to_patch(c); };
    test_game_start(ctx, t);
}

bool StagesTab::patch_version(Context&, const std::string& disc_path, int, uint64_t& v)
{
    if (disc_path == props_patch_path()) {
        v = pe.doc.fingerprint();
        return true;
    }
    if (disc_path != patch_path()) {
        return false;
    }
    v = version;
    return true;
}

bool StagesTab::patch_rebuild(Context& ctx, const std::string& disc_path, int)
{
    if (disc_path == props_patch_path()) {
        return add_props_to_patch(ctx);
    }
    if (disc_path != patch_path()) {
        ctx.log(Level::Error, "Stages: %s is not the stage open in the tab (stage %d).", disc_path.c_str(), st->id);
        return false;
    }
    return add_to_patch(ctx);
}

std::string StagesTab::patch_stale_note(Context&, const std::string& disc_path, int)
{
    if (disc_path == props_patch_path()) {
        return "The props have newer changes";
    }
    return "Stages has newer changes to the stage";
}

/* ---- the reference ------------------------------------------------------------------------------------------------------------- */

void StagesTab::load_ref(Context& ctx, int stage)
{
    ref.reset();
    refst.reset();
    ref_stage = -1;
    ref_msg.clear();
    synced = 0;
    ed.sel.clear();
    ed.marker_sel = -1;
    if (stage < 0) {
        return;
    }
    if (!ctx.has_disc() || ctx.engine_busy()) {
        ref_msg = "the disc is busy";
        return;
    }
    char name[40];
    fkm_terrain_name(stage, name, sizeof(name));
    std::vector<uint8_t> b(FKM_TERRAIN_SIZE);
    std::unique_ptr<FkmStage> s(new FkmStage);
    fkm_stage_init(s.get(), stage);
    char why[200] = "";
    if (mv_disc_read(ctx.disc().mv, name, 0, b.data(), b.size()) != (int64_t)b.size() || !fkm_terrain_parse(s.get(), b.data(), b.size(), why, sizeof(why))) {
        ref_msg = std::string("the disc has no terrain ") + name;
        return;
    }
    const uint8_t* row = stage < FKM_RETAIL_STAGES ? mv_dol_at(ctx.disc().mv, FKM_BASE_TABLE + (uint32_t)stage * 0x80u, 0x80) : nullptr;
    if (row != nullptr) {
        for (int i = 0; i < FKM_BASES; i++) {
            const uint8_t* p = row + i * 16;
            auto f = [](const uint8_t* q) {
                uint32_t u = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3];
                float v;
                std::memcpy(&v, &u, 4);
                return v;
            };
            s->base[i].x = 2.0f * f(p);
            s->base[i].y = f(p + 4);
            s->base[i].z = 2.0f * f(p + 8);
            s->base[i].radius = p[12];
            s->base[i].type = p[13];
            s->base[i].heading = (int16_t)(p[14] << 8 | p[15]);
        }
        s->has_bases = 1;
        fkm_stage_count_bases(s.get());
    }
    /* the same stage as a stage of the painter (its heights, cells and bases): the 3D view's surface, rings and map camera */
    refst.reset(new FkstStage);
    fkst_init_blank(refst.get(), stage);
    for (int z = 0; z < FKST_VERTS; z++) {
        for (int x = 0; x < FKST_VERTS; x++) {
            refst->h[z][x] = s->height[z * FKST_VERTS + x];
        }
    }
    std::memcpy(refst->ids, s->cell, sizeof refst->ids);
    for (int i = 0; i < FKST_BASES; i++) {
        FkstBase& b = refst->base[i];
        b = FkstBase{};
        b.used = s->has_bases && i < s->base_count && s->base[i].type != 0xFF;
        b.x = s->base[i].x, b.z = s->base[i].z;
        b.radius = s->base[i].radius, b.type = s->base[i].type, b.heading = s->base[i].heading;
    }
    ref_env_ok = mv_env_read(ctx.disc().mv, 1, stage, &ref_env) != 0;
    ref = std::move(s);
    ref_stage = stage;
    mapview::fit(mv);
}

void StagesTab::render(Context& ctx, int x, int y, int w, int h)
{
    ctx_ = &ctx;
    if (view_mode == 1) {
        ed.render(ctx, x, y, w, h);
    }
}

void StagesTab::draw_viewport_ui(Context& ctx)
{
    ctx_ = &ctx;
    if (view_mode == 1) {
        ed.viewport_ui(ctx);
    }
}

/* ---- toolbar, menus, status -------------------------------------------------------------------------------------------------- */

void StagesTab::toolbar(Context& ctx)
{
    bool dlg = ctx.dialog_open();
    ui::toolbar_cluster("Stage");
    static const char* const news[] = { "Blank stage", "Generated landscape", "From a game stage" TK_ELLIPSIS };
    int nv = ui::split_button("New", news, 3, "A blank stage, a generated landscape, or one of the game's stages to change", !dlg);
    if (nv == 0 || nv == 1 || nv == 2) {
        new_stage(ctx, nv == 2, st->seed);
    } else if (nv == 3) {
        ImGui::OpenPopup("##fromgame");
    }
    if (ImGui::BeginPopup("##fromgame")) {
        ui::text_dim("Start from the game's stage");
        for (int v = 0; v <= FKST_VANILLA_LAST; v++) {
            char l[32];
            std::snprintf(l, sizeof l, "Stage %d", v);
            if (ImGui::Selectable(l)) {
                new_from_game(ctx, v);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ui::button("Open" TK_ELLIPSIS, 0, nullptr, "Open a stage project (.fkstage)", !dlg)) {
        open_dialog(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save", 0, "Ctrl+S", "Save the stage project", !dlg)) {
        if (path.empty()) {
            save_as(ctx);
        } else {
            save_to(ctx, path);
        }
    }
    ImGui::SameLine();
    if (ui::button("Save as" TK_ELLIPSIS, 0, nullptr, "Save the stage project under another name", !dlg)) {
        save_as(ctx);
    }
    ui::toolbar_cluster("Edit");
    if (ui::icon_button("##undo", ui::Icon::Undo, "Undo (Ctrl+Z)", !undo_.empty())) {
        do_undo(ctx);
    }
    ImGui::SameLine();
    if (ui::icon_button("##redo", ui::Icon::Redo, "Redo (Ctrl+Y)", !redo_.empty())) {
        do_redo(ctx);
    }
    ui::toolbar_cluster("View");
    static const char* const views[] = { "Map", "3D" };
    ui::segmented("##viewmode", &view_mode, views, 2);
    if (ImGui::IsItemHovered()) {
        ui::tooltip("The map (precise painting) or the stage in 3D (the same tools on the surface, the bases and scenery moved by hand, the map camera)");
    }
    if (view_mode == 0) {
        ImGui::SameLine();
        static const char* const shows[] = { "Kinds", "Ground" };
        ui::segmented("##mapshow", &map_ground, shows, 2);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The map shows the terrain kinds in flat colours, or the ground as the game draws it (each cell's tile of the tile set, "
                        "the sea to its shoreline, the river strips and the forests' outlines)");
        }
        ImGui::SameLine();
        static const char* const grids[] = { "No grid", "Grid" };
        ui::segmented("##mapgrid", &map_grid, grids, 2);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The cell grid over the map: the cells the game reads (terrain kinds, walls, the ground's squares)");
        }
    }
    ui::toolbar_right();
    if (test_game_button(ctx, "Put the stage in the patch, write the mod to a test folder and start the game program on the stage's map, "
                              "through its Try it with mission (the program is chosen once; Tools has the settings)")) {
        test_in_game(ctx);
    }
    ImGui::SameLine();
    bool retail = ref_stage >= 0 && refst != nullptr; /* a retail stage shown: the slot adds its props */
    PatchState ps = ctx.patch_state(this, retail ? props_patch_path() : patch_path(), -1);
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    sync_checks();
    bool can = retail ? !pe.doc.empty() && prep.errors() == 0 : chk.errors == 0;
    std::string tip = retail ? (pe.doc.empty() ? "Place props first" : prep.errors() > 0 ? "Fix the errors under Props first"
                                                                                           : "Put the props in the Patch tab's list (data/props.toml, Mod folder output only)")
                    : chk.errors > 0 ? "Fix the errors under Checks first"
                                     : "Put the stage and its props in the Patch tab's list (for its Mod folder output: a new stage exists only in a mod folder)";
    if (ui::primary_slot(slot, tip.c_str(), can && ctx.disc().iso != nullptr)) {
        add_to_patch(ctx);
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S) && !dlg) {
        if (path.empty()) {
            save_as(ctx);
        } else {
            save_to(ctx, path);
        }
    }
    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
            do_undo(ctx);
        } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)) {
            do_redo(ctx);
        }
    }
}

void StagesTab::edit_menu(Context& ctx)
{
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !undo_.empty())) {
        do_undo(ctx);
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !redo_.empty())) {
        do_redo(ctx);
    }
}

void StagesTab::view_menu(Context&)
{
    if (ImGui::MenuItem("Map", nullptr, view_mode == 0)) {
        view_mode = 0;
    }
    if (ImGui::MenuItem("3D", nullptr, view_mode == 1)) {
        view_mode = 1;
    }
    if (ImGui::MenuItem("Look through the map camera", nullptr, mc_on)) {
        mc_on = !mc_on;
        view_mode = 1;
    }
    if (ImGui::MenuItem("Fit the map", "0")) {
        mapview::fit(mv);
    }
}

void StagesTab::status(Context&, std::vector<std::string>& parts)
{
    parts.push_back("**Stage " + std::to_string(st->id) + "** " + st->name + (version != saved_version ? " (not saved)" : ""));
    if (!last_hover.empty()) {
        parts.push_back(last_hover);
    }
    sync_checks();
    parts.push_back(std::to_string(chk.errors) + " errors, " + std::to_string(chk.warnings) + " warnings");
}

/* ---- the body ---------------------------------------------------------------------------------------------------------------- */

void StagesTab::frame(Context& ctx)
{
    ctx_ = &ctx;
    mouse.step();
    /* the curves: a drawing stops with its tool; a selection follows undo; their keys (Enter, Esc, Delete) */
    if (mode != MODE_CURVES && (cdraw || cpress || cfree || cdrag >= 0)) {
        curve_cancel();
    }
    if (sel_curve >= st->n_curves || (ref_stage >= 0 && sel_curve >= 0)) {
        curve_select(-1, -1);
    }
    if (mode == MODE_CURVES && !ed.sel.empty()) {
        ed.sel.clear(); /* Delete is the curve's here, not the 3D view's */
    }
    curve_keys();
    ed.frame(ctx);
    /* the stages' props changed elsewhere too (the New arenas tab reads a mod folder's props): the view, the walls and the entry follow */
    std::string ps = pe.doc.snapshot(2);
    uint64_t fp = 1469598103934665603ull;
    for (char c : ps) {
        fp = (fp ^ (uint8_t)c) * 1099511628211ull;
    }
    if (fp != props_fp) {
        props_fp = fp;
        synced = 0;
        if (props_seen) {
            bump();
        }
    }
    props_seen = true;
    if (!ctx.engine_busy() && ctx.has_disc()) {
        sync_feet(ctx);
    }
    /* the arena view of the New arenas tab (the mod's own arenas, those of the mods it requires): the painter's ids and the checks */
    std::vector<std::pair<std::string, std::string>> v;
    Tab* t = ctx.find_tab("arenas");
    if (t == nullptr) {
        return;
    }
    t->link_values(ctx, "arena_version", v);
    if (v.empty() || v[0].first == arena_ver) {
        return;
    }
    arena_ver = v[0].first;
    v.clear();
    t->link_values(ctx, "arena_view", v);
    for (const auto& kv : v) {
        int id = std::atoi(kv.first.c_str());
        size_t a = kv.second.find('|'), b = a == std::string::npos ? a : kv.second.find('|', a + 1);
        if (id < 0 || id > 255 || b == std::string::npos) {
            continue;
        }
        a_ok[(size_t)id] = kv.second[0] == '1';
        a_label[(size_t)id] = kv.second.substr(a + 1, b - a - 1);
        a_why[(size_t)id] = kv.second.substr(b + 1);
    }
    a_have = true;
    check_version = 0;
}

bool StagesTab::arena_paintable(int id, std::string& why) const
{
    if (id == FKST_WALL || id <= 18 || !a_have) {
        return true; /* the retail ids; without the New arenas tab the checks say what a battle would do */
    }
    if (a_ok[(size_t)id]) {
        return true;
    }
    why = a_why[(size_t)id];
    return false;
}

/* ---- the game's pictures in the tab (decoded from your disc into textures; never written anywhere) ------------------------------- */

ImTextureID StagesTab::atlas_tex(int stage, int* cols, int* rows)
{
    auto it = atlas_.find(stage);
    if (it != atlas_.end()) {
        *cols = it->second.second & 0xFF;
        *rows = it->second.second >> 8;
        return it->second.first;
    }
    *cols = *rows = 0;
    FkstVg* v = ctx_ != nullptr ? vgx(*ctx_) : nullptr;
    uint8_t* rgba = nullptr;
    int w = 0, h = 0, c = 0, r = 0;
    if (v == nullptr || !fkst_vg_atlas(v, stage, &rgba, &w, &h, &c, &r)) {
        return (ImTextureID)0;
    }
    ImTextureID t = aurora_imgui_add_texture((uint32_t)w, (uint32_t)h, rgba);
    std::free(rgba);
    atlas_[stage] = { t, c | r << 8 };
    *cols = c;
    *rows = r;
    return t;
}

ImTextureID StagesTab::role_tex(const std::string& role)
{
    std::string key = role + ":" + std::to_string(st->tiles);
    auto it = role_tex_.find(key);
    if (it != role_tex_.end()) {
        return it->second;
    }
    FkstVg* v = ctx_ != nullptr ? vgx(*ctx_) : nullptr;
    if (v == nullptr) {
        return (ImTextureID)0;
    }
    char src[32] = "";
    fkst_vg_source(v, st.get(), role == "sea" ? FKST_GEN_VSEA2 : role == "river" ? FKST_GEN_VRIVER : FKST_GEN_VFOREST, src);
    uint8_t* rgba = nullptr;
    int w = 0, h = 0;
    ImTextureID t = (ImTextureID)0;
    if (src[0] && fkst_vg_piece_image(v, src, 0, &rgba, &w, &h)) {
        /* the water's ripples are added to its material's colour (0x4C6666) in the game: the swatch shows the sum */
        bool water = role != "forest";
        for (int i = 0; i < w * h; i++) {
            static const int base[3] = { 0x4C, 0x66, 0x66 };
            for (int c = 0; water && c < 3; c++) {
                rgba[i * 4 + c] = (uint8_t)std::min(255, base[c] + (role == "river" ? rgba[i * 4 + c] / 2 : rgba[i * 4 + c]));
            }
            rgba[i * 4 + 3] = 255;
        }
        t = aurora_imgui_add_texture((uint32_t)w, (uint32_t)h, rgba);
    }
    std::free(rgba);
    role_tex_[key] = t;
    return t;
}
/* The map's Ground view: each cell's square of the tile set, turned, as the game draws it (the picture's colours are the game's), drawn
 * under the bases and markers. */
void StagesTab::draw_ground_tiles(Context& ctx, ImDrawList* dl)
{
    int cols = 0, rows = 0;
    ImTextureID atl = atlas_tex(st->tiles, &cols, &rows);
    FkstVg* v = vgx(ctx);
    if (atl == (ImTextureID)0 || v == nullptr || cols <= 0 || rows <= 0) {
        return;
    }
    const FkstStage* ds = derived(); /* with the automatic beach and the crossings */
    if (tiles_ver != version || tiles_.size() != (size_t)(FKST_CELLS * FKST_CELLS)) {
        tiles_.assign((size_t)(FKST_CELLS * FKST_CELLS), FkstTile{});
        fkst_vg_tiles(v, ds, (FkstTile(*)[FKST_CELLS])tiles_.data());
        tiles_ver = version;
    }
    ImVec2 cmin = dl->GetClipRectMin(), cmax = dl->GetClipRectMax();
    for (int cz = 0; cz < FKST_CELLS; cz++) {
        for (int cx = 0; cx < FKST_CELLS; cx++) {
            const FkstTile& t = tiles_[(size_t)(cz * FKST_CELLS + cx)];
            ImVec2 q[4] = { mapview::to_screen(mv, fkst_world(cx), fkst_world(cz)), mapview::to_screen(mv, fkst_world(cx + 1), fkst_world(cz)),
                            mapview::to_screen(mv, fkst_world(cx + 1), fkst_world(cz + 1)), mapview::to_screen(mv, fkst_world(cx), fkst_world(cz + 1)) };
            if (q[2].x < cmin.x || q[0].x > cmax.x || q[2].y < cmin.y || q[0].y > cmax.y) {
                continue;
            }
            auto tile = [&](const FkstTile& tt) {
                float u0 = (float)(tt.square % cols) / (float)cols, v0 = (float)(tt.square / cols) / (float)rows;
                float u1 = u0 + 1.0f / (float)cols, v1 = v0 + 1.0f / (float)rows;
                ImVec2 ic[4] = { ImVec2(u0, v0), ImVec2(u1, v0), ImVec2(u1, v1), ImVec2(u0, v1) };
                const uint8_t* o = fkst_vg_orient[tt.orient & 7];
                dl->AddImageQuad(atl, q[0], q[1], q[2], q[3], ic[o[0]], ic[o[1]], ic[o[2]], ic[o[3]]);
            };
            if (!(t.flags & FKST_TILE_DRAWN)) {
                if (ds->ids[cz][cx] != FKST_WATER) {
                    continue; /* the game stage's own polygons there (a stage started from it) */
                }
                /* water: the ground of a land neighbour under it (the part on the land side of the shoreline shows it), the sea over it in
                 * draw_ground_smooth */
                static const int nb[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
                for (int k = 0; k < 8; k++) {
                    int nx = cx + nb[k][0], nz = cz + nb[k][1];
                    if (nx >= 0 && nz >= 0 && nx < FKST_CELLS && nz < FKST_CELLS && (tiles_[(size_t)(nz * FKST_CELLS + nx)].flags & FKST_TILE_DRAWN) &&
                        !(tiles_[(size_t)(nz * FKST_CELLS + nx)].flags & FKST_TILE_FOREST)) {
                        tile(tiles_[(size_t)(nz * FKST_CELLS + nx)]);
                        break;
                    }
                }
                continue;
            }
            tile(t);
            if (effective()->ids[cz][cx] == FKST_WALL) {
                dl->AddRectFilled(q[0], q[2], IM_COL32(20, 20, 20, 120)); /* blocks units */
            }
            if (t.flags & FKST_TILE_HAND) {
                dl->AddRect(q[0], q[2], IM_COL32(255, 220, 60, 200));
            }
        }
    }
    draw_ground_smooth(dl); /* the sea, the rivers and the forests without squares */
}
void StagesTab::draw_map(Context& ctx, ImVec2 size)
{
    sync_view();
    sync_checks();
    bool showing_ref = ref_stage >= 0 && ref != nullptr;
    const FkmStage* shown = showing_ref ? ref.get() : view.get();
    mapview::Options o;
    o.left = showing_ref || mode == MODE_BASES ? mapview::LeftGround::Pan : mapview::LeftGround::Tool;
    o.bases_pickable = showing_ref;
    o.layers.bases = showing_ref || mode != MODE_BASES;
    o.selected_base = showing_ref ? -1 : sel_base;
    std::vector<mapview::Marker> mk;
    if (!showing_ref && mode == MODE_BASES) {
        for (int i = 0; i < FKST_BASES; i++) {
            const FkstBase& b = st->base[i];
            if (!b.used) {
                continue;
            }
            mapview::Marker m;
            m.id = i;
            m.x = b.x;
            m.z = b.z;
            m.radius = 10.0f * (float)b.radius;
            m.size = 8;
            m.shape = mapview::Shape::Square;
            m.fill = mapview::side_color(3);
            m.label = fkst_base_shown_name(st.get(), i)[0] ? std::string(fkst_base_shown_name(st.get(), i)) : "Base " + std::to_string(i);
            m.tooltip = "Base " + std::to_string(i) + (b.name[0] ? std::string(" (") + b.name + ")" : std::string()) + ": type " + std::to_string(b.type) + ", radius " + std::to_string(b.radius);
            m.draggable = true;
            m.selected = i == sel_base;
            mk.push_back(m);
        }
    }
    if (!showing_ref && (map_ground || mode == MODE_TILES)) {
        o.under = [this, &ctx](ImDrawList* d) { draw_ground_tiles(ctx, d); };
    }
    o.layers.cell_lines = false; /* the grid is an overlay of its own (Grid) */
    o.ctrl_wheel_free = true;    /* Ctrl + the wheel sizes the brush */
    mapview::Result r = mapview::draw("##stagemap", mv, shown, mk, size, o);
    last_hover = mapview::hover_text(r, shown);
    float dt = ImGui::GetIO().DeltaTime;
    if (r.hovered && !showing_ref) {
        brush_wheel(ImGui::GetIO().MouseWheel);
    }

    if (!showing_ref && mode == MODE_CURVES) {
        /* the curves: drawn, selected and edited on the picture */
        ImVec2 m = ImGui::GetIO().MousePos;
        float pxc = 32.0f * mapview::scale(mv);
        bool dbl = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (r.tool_pressed) {
            curve_input(0, r.mx, r.mz, m.x, m.y, pxc, dbl);
        } else if (r.tool_held) {
            curve_input(1, r.mx, r.mz, m.x, m.y, pxc, false);
        } else if (r.tool_released) {
            curve_input(2, r.mx, r.mz, m.x, m.y, pxc, false);
        } else if (r.hovered) {
            curve_input(3, r.mx, r.mz, m.x, m.y, pxc, false);
        } else {
            chover_on = false;
        }
    } else if (!showing_ref) {
        /* the painter */
        if (r.tool_pressed) {
            begin_stroke(r.mx, r.mz);
            apply_at(r.mx, r.mz, dt);
        } else if (r.tool_held && stroke) {
            apply_at(r.mx, r.mz, dt);
        }
        if (r.tool_released && stroke) {
            end_stroke(r.mx, r.mz);
        }
    }
    if (!showing_ref) {
        /* bases */
        if (r.drag_started) {
            push_undo();
        }
        if (r.dragging >= 0 && r.dragging < FKST_BASES) {
            st->base[r.dragging].x = std::round(r.drag_x);
            st->base[r.dragging].z = std::round(r.drag_z);
            sel_base = r.dragging;
            bump();
        }
        if (r.clicked_marker >= 0) {
            pick(PICK_BASE, r.clicked_marker, false);
        }
        if (mode == MODE_BASES && r.clicked_ground && !st->base[sel_base].used) {
            push_undo();
            st->base[sel_base].used = 1;
            st->piece[10 + sel_base].kind = FKST_PIECE_GEN; /* the game's building of its type */
            st->piece[10 + sel_base].gen = FKST_GEN_BUILDING;
            st->base[sel_base].x = std::round(r.mx);
            st->base[sel_base].z = std::round(r.mz);
            bump();
            ctx.log(Level::Info, "Stages: base %d placed.", sel_base);
        }
    }

    /* overlays (on the picture: fixed colours) */
    ImDrawList* dl = r.dl;
    if (dl != nullptr) {
        dl->PushClipRect(r.rect_min, r.rect_max, true);
        float z = mapview::scale(mv);

        draw_grid(dl);
        if (!showing_ref) {
            draw_curves_map(dl);
            for (int cz = 0; cz < FKST_CELLS; cz++) {
                for (int cx = 0; cx < FKST_CELLS; cx++) {
                    if (chk.reach[cz][cx] == 0) {
                        ImVec2 a = mapview::to_screen(mv, fkst_world(cx), fkst_world(cz)), b = mapview::to_screen(mv, fkst_world(cx + 1), fkst_world(cz + 1));
                        dl->AddRectFilled(a, b, IM_COL32(230, 40, 40, 90));
                    }
                }
            }
            if (sel_issue >= 0 && sel_issue < chk.n && chk.v[sel_issue].cx >= 0) {
                const FkstIssue& is = chk.v[sel_issue];
                ImVec2 c = mapview::to_screen(mv, fkst_world(is.cx) + 16.0f, fkst_world(is.cz) + 16.0f);
                dl->AddCircle(c, std::max(10.0f, 40.0f * z), IM_COL32(255, 220, 60, 255), 32, 2.5f);
            }
            if (r.hovered && mode != MODE_BASES && mode != MODE_CURVES && mode != MODE_SCENERY && mode != MODE_PROPS) {
                /* the brush: a smooth circle, with a rough edge its own outline (the noise where the outline lies) */
                ImVec2 c = ImGui::GetIO().MousePos;
                float rad = (shape == SHAPE_FILL && mode == MODE_PAINT ? 0.5f : brush) * 32.0f * z;
                bool rough_on = mode == MODE_PAINT && shape == SHAPE_BRUSH && rough > 0.0f;
                if (rough_on) {
                    ImVec2 q[72];
                    float fx = cell_coord(r.mx), fz = cell_coord(r.mz);
                    for (int k = 0; k < 72; k++) {
                        float a = (float)k / 72.0f * 6.2831853f, ca = std::cos(a), sa = std::sin(a);
                        float f = fkst_rough_scale(fx + ca * brush, fz + sa * brush, rough, st->seed);
                        q[k] = ImVec2(c.x + ca * rad * f, c.y + sa * rad * f);
                    }
                    dl->AddPolyline(q, 72, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 3.0f);
                    dl->AddPolyline(q, 72, IM_COL32(255, 255, 255, 220), ImDrawFlags_Closed, 1.5f);
                } else {
                    dl->AddCircle(c, std::max(3.0f, rad) + 1.5f, IM_COL32(0, 0, 0, 160), 64, 1.0f);
                    dl->AddCircle(c, std::max(3.0f, rad), IM_COL32(255, 255, 255, 220), 64, 1.5f);
                }
            }
            draw_bridges_map(dl);
            if (stroke && mode == MODE_PAINT && shape == SHAPE_LINE && line_x >= 0) {
                ImVec2 a = mapview::to_screen(mv, fkst_world(line_x) + 16.0f, fkst_world(line_z) + 16.0f);
                ImVec2 b = mapview::to_screen(mv, fkst_world(line_x1) + 16.0f, fkst_world(line_z1) + 16.0f);
                dl->AddLine(a, b, IM_COL32(255, 255, 255, 230), std::max(2.0f, brush * 2.0f * 32.0f * z));
            }
        }
        dl->PopClipRect();
    }
}

void StagesTab::frame_stage(Context& ctx)
{
    std::string ssub = "stage " + std::to_string(st->id);
    if (!begin_fold("Stage", &fold_stage, ssub.c_str())) {
        end_fold();
        return;
    }
    const bool van = st->vanilla >= 0;
    if (ui::begin_props("##stageprops", 80)) {
        ui::prop_label("Id");
        char cur[40];
        std::snprintf(cur, sizeof(cur), "%d%s", st->id, st->id >= 27 ? " (free)" : " (replaces an unused stage)");
        if (ui::begin_combo("##id", cur, ImGui::GetContentRegionAvail().x)) {
            static const int ids[] = { 27, 28, 23, 24, 25, 26 };
            for (int v : ids) {
                char l[60];
                std::snprintf(l, sizeof(l), "%d%s", v, v >= 27 ? " (free)" : " (replaces the retail game's unused stage)");
                if (ImGui::Selectable(l, v == st->id) && v != st->id) {
                    push_undo();
                    pe.doc.move_place(false, st->id, v); /* its props go with it */
                    st->id = v;
                    bump();
                }
            }
            ImGui::EndCombo();
        }
        ui::prop_label("Mod name");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        char nm[64];
        std::snprintf(nm, sizeof(nm), "%s", st->name);
        if (ImGui::InputText("##name", nm, sizeof(nm))) {
            std::snprintf(st->name, sizeof(st->name), "%s", nm);
            bump();
        }
        if (van) {
            /* a vanilla start: the game stage it starts from, and what the mod changes on it */
            ui::prop_label("Starts from");
            ui::text_fit("Stage " + std::to_string(st->vanilla) + " (read from your disc)");
            if (ImGui::IsItemHovered()) {
                ui::tooltip("Its terrain, bases, base names, pieces, lights and fog come from the game stage by reference; the mod keeps only your "
                            "changes (the changed cells and heights, moved bases, pieces you replace, props).");
            }
            int nc = 0, nh = 0;
            if (st->have_retail) {
                for (int z = 0; z < FKST_CELLS; z++) {
                    for (int x = 0; x < FKST_CELLS; x++) {
                        nc += effective()->ids[z][x] != st->rids[z][x];
                    }
                }
                for (int z = 0; z < FKST_VERTS; z++) {
                    for (int x = 0; x < FKST_VERTS; x++) {
                        nh += st->h[z][x] != st->rh[z][x];
                    }
                }
            }
            int nb = 0;
            for (int b = 0; b < FKST_BASES; b++) {
                nb += st->have_retail && fkst_base_changed(st.get(), b);
            }
            ui::prop_label("Changes");
            ui::text_fit(std::to_string(nc) + " cells, " + std::to_string(nh) + " heights, " + std::to_string(nb) + " bases", 0, ui::pal().dim);
        } else {
            ui::prop_label("Lights, fog");
            char dn[40];
            std::snprintf(dn, sizeof(dn), st->donor >= 0 ? "From stage %d" : "None", st->donor);
            if (ui::begin_combo("##donor", dn, ImGui::GetContentRegionAvail().x)) {
                for (int v = -1; v <= 26; v++) {
                    char l[40];
                    std::snprintf(l, sizeof(l), v >= 0 ? "From stage %d" : "None (an empty stage record)", v);
                    if (ImGui::Selectable(l, v == st->donor) && v != st->donor) {
                        push_undo();
                        st->donor = v;
                        bump();
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The retail stage the new one starts as a copy of: the lights and fog of its three times of day (read by the game from "
                            "your disc). Its bases are replaced by yours. A river or the sea next to a game stage's look takes that stage's lights.");
            }
        }
        ui::prop_label("Tiles");
        char tl[48];
        std::snprintf(tl, sizeof(tl), "Stage %d", st->tiles);
        if (van) {
            ui::text_fit(std::string(tl) + (st->tiles == st->vanilla ? " (its own)" : " (the stage has no tiles of its own)"));
        } else if (ui::begin_combo("##tiles", tl, ImGui::GetContentRegionAvail().x)) {
            for (int v = 0; v <= FKST_VANILLA_LAST; v++) {
                if (!fkst_vg_tiles_usable(v)) {
                    continue;
                }
                char l[40];
                std::snprintf(l, sizeof(l), "Stage %d", v);
                if (ImGui::Selectable(l, v == st->tiles) && v != st->tiles) {
                    set_tiles(ctx, v);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The game stage whose ground tiles, forest, river and sea the ground is made with (by reference: the game reads them from "
                        "your disc). The sky and the pointer follow it.");
        }
        ui::prop_label("Overview");
        int ov = st->overview_mode;
        static const char* const ovs[] = { "Made from the terrain", "The stage's own" };
        if (ui::segmented_fit("##ov", &ov, ovs, 2) && ov != st->overview_mode) {
            push_undo();
            st->overview_mode = ov;
            bump();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The painted picture over the whole ground (half of its colour): made from your terrain (the tile colours blurred, forests "
                        "darker, river beds grey-brown, a dark spot under each base), or the tile set's stage's own by reference (it shows that "
                        "stage's terrain, so it suits a stage started from it)");
        }
        ui::prop_label("Try it with");
        ImGui::SetNextItemWidth(std::min(ui::px(70), ImGui::GetContentRegionAvail().x));
        if (ImGui::InputTextWithHint("##mission", "y01", mission_buf, sizeof(mission_buf))) {
            int m = mission_buf[0] ? fkst_parse_mission(mission_buf) : -1;
            if (m >= 0 || mission_buf[0] == 0) {
                st->mission = m;
                bump();
            }
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Optional: a mission that is played on this stage (y01..y23, s01..s22, j01..j11), for trying it out. Empty: none.");
        }
        ImGui::SameLine();
        if (mission_buf[0] && fkst_parse_mission(mission_buf) < 0) {
            ui::status(ui::Status::Error, "not a mission");
        } else {
            ui::text_dim(st->mission >= 0 ? "is played here" : "no mission");
        }
        ui::prop_label("Seed");
        int seed = st->seed;
        if (ui::slider_int("##seed", &seed, 1, 99, "%d", ImGui::GetContentRegionAvail().x) && seed != st->seed) {
            st->seed = seed;
            bump();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The landscape of New > Generated landscape");
        }
        ui::prop_label("Minimap");
        if (van) {
            int mm = st->minimap_mode;
            static const char* const mms[] = { "Automatic", "Made from the terrain", "The stage's own" };
            if (ui::segmented_fit("##mm", &mm, mms, 3) && mm != st->minimap_mode) {
                push_undo();
                st->minimap_mode = mm;
                bump();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("Automatic: the game stage's own minimap until you change cells, then one made from the changed terrain in the game's "
                            "colours. The stage's own keeps the game's (a warning when cells changed: it does not show them).");
            }
            ui::prop_label("");
        }
        {
            float side = std::min(ui::px(135), ImGui::GetContentRegionAvail().x);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float k = side / 90.0f;
            static uint8_t rgb[96 * 96 * 3];
            fkst_vg_minimap_rgb(vgx(ctx), effective(), rgb);
            for (int cz = 0; cz < FKST_CELLS; cz++) {
                for (int cx = 0; cx < FKST_CELLS; cx++) {
                    const uint8_t* c = rgb + (cz * 96 + cx) * 3;
                    dl->AddRectFilled(ImVec2(p.x + cx * k, p.y + cz * k), ImVec2(p.x + (cx + 1) * k, p.y + (cz + 1) * k), IM_COL32(c[0], c[1], c[2], 255));
                }
            }
            dl->AddRect(p, ImVec2(p.x + side, p.y + side), ui::pal().line);
            ImGui::Dummy(ImVec2(side, side));
            if (ImGui::IsItemHovered()) {
                ui::tooltip(van && !fkst_vg_own_minimap(effective())
                                ? "The game stage's own minimap is used (the colours here show your terrain)"
                                : "The minimap the game shows: 90 x 90 pixels, one per cell, in the game's minimap colours for each kind");
            }
        }
        ui::end_props();
    }
    end_fold();
}

/* A swatch of a terrain kind: the tile set's own square (the game's tiles, read from your disc), the game's water and river textures, the
 * forest's canopy; a wall is the ground of its neighbours with a crossed frame (it blocks units). */
void StagesTab::swatch(ImDrawList* dl, ImVec2 a, ImVec2 b, int id)
{
    int cols = 0, rows = 0;
    ImTextureID tex = atlas_tex(st->tiles, &cols, &rows);
    int look = id;
    if (vg_ != nullptr && id != FKST_WALL && id != FKST_WATER && id != FKST_FOREST && !(id == FKST_RIVER || id == 3)) {
        look = fkst_vg_look_of(vg_, st.get(), id);
    }
    if (id == FKST_WATER || id == FKST_RIVER || id == 3 || id == FKST_FOREST) {
        static const char* srcs[3] = { "sea", "river", "forest" };
        int k = id == FKST_WATER ? 0 : id == FKST_FOREST ? 2 : 1;
        ImTextureID t = role_tex(srcs[k]);
        if (t != (ImTextureID)0) {
            dl->AddImage(t, a, b, ImVec2(0, 0), ImVec2(k == 1 ? 0.5f : 1.0f, k == 1 ? 0.5f : 1.0f), k == 1 ? IM_COL32(150, 140, 120, 255) : IM_COL32_WHITE);
            dl->AddRect(a, b, IM_COL32(0, 0, 0, 120));
            return;
        }
    }
    int sq = look >= 0 && vg_ != nullptr ? fkst_vg_square_of(vg_, st->tiles, id == FKST_WALL ? FKST_FIELD : look) : -1;
    if (tex != (ImTextureID)0 && sq >= 0 && cols > 0 && rows > 0) {
        ImVec2 u0((float)(sq % cols) / (float)cols, (float)(sq / cols) / (float)rows), u1((float)(sq % cols + 1) / (float)cols, (float)(sq / cols + 1) / (float)rows);
        dl->AddImage(tex, a, b, u0, u1, id == FKST_WALL ? IM_COL32(150, 150, 150, 255) : IM_COL32_WHITE);
    } else {
        dl->AddRectFilled(a, b, mapview::kind_color(fkm_kind_of(id)));
    }
    if (id == FKST_WALL) {
        dl->AddLine(a, b, IM_COL32(20, 20, 20, 230), ui::px(1.5f));
        dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), IM_COL32(20, 20, 20, 230), ui::px(1.5f));
    }
    dl->AddRect(a, b, IM_COL32(0, 0, 0, 120));
}

/* The kinds the palette offers: the terrain kinds the tile set has a look for, the game's water and river, the wall as a layer that
 * blocks units. A kind the set has no square for (the castle on every set, wasteland on a set without it) is left out. */
std::vector<int> StagesTab::palette_ids()
{
    static const int order[] = { FKST_FIELD, FKST_ROAD, FKST_WASTE, FKST_MOUNTAIN, 15, FKST_FOREST, FKST_RIVER, FKST_WATER };
    std::vector<int> v;
    for (int id : order) {
        bool have = id == FKST_WATER || id == FKST_RIVER;
        if (!have && vg_ != nullptr && ctx_ != nullptr && !ctx_->engine_busy()) {
            have = fkst_vg_square_of(vg_, st->tiles, id) >= 0;
        }
        if (have) {
            v.push_back(id);
        }
    }
    return v;
}

static const char* palette_name(int id)
{
    switch (id) {
    case FKST_FIELD: return "Field";
    case FKST_ROAD: return "Road";
    case FKST_WASTE: return "Wasteland";
    case FKST_MOUNTAIN: return "Mountain";
    case 15: return "Barren earth";
    case FKST_FOREST: return "Forest";
    case FKST_RIVER: return "River";
    case FKST_WATER: return "Water";
    case FKST_WALL: return "Blocks units";
    default: return "Other";
    }
}

static const char* palette_what(int id)
{
    switch (id) {
    case FKST_FIELD: return "Arena 16, a field.";
    case FKST_ROAD: return "Arena 0, a road.";
    case FKST_WASTE: return "Arena 4, a wasteland.";
    case FKST_MOUNTAIN: return "Arena 5, the mountains; sparks of rock over it on the map.";
    case 15: return "Arena 15, barren earth.";
    case FKST_FOREST: return "Arena 1, a forest: the game's canopy and trunks over it, falling leaves on the map.";
    case FKST_RIVER: return "Arena 3, the forest river: the game's river water runs along these cells (lower them with Carve river beds).";
    case FKST_WATER: return "Arena 2, water: the game's sea and surf; splashes over it on the map. Water does not stop units.";
    case FKST_WALL: return "No unit stands on it. It has no look of its own: its cells show the ground of their neighbours, as the walls on the game's maps "
                           "do (the game's walls are models standing on the ground).";
    default: return "";
    }
}

void StagesTab::frame_tool(Context& ctx)
{
    static const char* const mode_names[] = { "Terrain", "Height", "Tiles", "Bases", "Scenery", "Props", "Curves" };
    if (!begin_fold("Tool", &fold_tool, mode_names[std::clamp(props_mode() ? (int)MODE_PROPS : mode, 0, 6)])) {
        end_fold();
        return;
    }
    bool retail = ref_stage >= 0 && refst != nullptr;
    if (!retail) {
        /* shown in the order Terrain, Curves, Height, Tiles, Bases, Scenery, Props */
        static const char* const modes[] = { "Terrain", "Curves", "Height", "Tiles", "Bases", "Scenery", "Props" };
        static const int order[] = { MODE_PAINT, MODE_CURVES, MODE_HEIGHT, MODE_TILES, MODE_BASES, MODE_SCENERY, MODE_PROPS };
        int shown_mode = (int)(std::find(order, order + 7, mode) - order);
        if (ui::segmented_fit("##mode", &shown_mode, modes, 7)) { /* a drop-down when the Inspector is narrow */
            mode = order[std::clamp(shown_mode, 0, 6)];
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Terrain paints kinds with a round brush; Curves draws roads, rivers and coasts as smooth lines; Height shapes the ground; "
                        "Tiles picks the ground's square of a cell by hand; Bases drags the bases; Scenery moves and turns placements 1-8 (in 3D); "
                        "Props places any model on the stage, as many as the limits allow (in 3D)");
        }
    }
    if (mode == MODE_CURVES && !retail) {
        frame_curves(ctx);
        end_fold();
        return;
    }
    if (props_mode()) {
        static const char* const ptools[] = { "Place", "Scatter" };
        ui::segmented("##ptool", &props_tool, ptools, 2);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Place: put one prop from Assets (double-click, Place or drag into the view), then move, turn and scale it with the handles. "
                        "Scatter: paint props of the brush's assets on the ground (Erase takes them out); one undo step per stroke.");
        }
        if (view_mode != 1) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::pal().dim);
            ImGui::TextWrapped("%s", "Props are placed in the 3D view (View: 3D). The map shows the wall cells of the props that block units.");
            ImGui::PopStyleColor();
        }
        if (props_tool == 1) {
            pe.brush_panel(ctx, ed, [this](s3d::Asset& a, int& part) { return ed.browser_asset(a, part); });
        } else if (retail) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::pal().dim);
            ImGui::TextWrapped("The game's stage %d is shown read only: its pieces and terrain stay as they are; props placed on it go into the mod "
                               "folder's [props.stage.%d].",
                               ref_stage, ref_stage);
            ImGui::PopStyleColor();
        }
        end_fold();
        return;
    }
    if (mode == MODE_PAINT) {
        static const char* const shapes[] = { "Brush", "Line", "Fill" };
        ui::segmented("##shape", &shape, shapes, 3);
        std::vector<int> ids = palette_ids();
        ids.push_back(FKST_WALL);
        float row = std::max(ImGui::GetTextLineHeightWithSpacing(), ui::px(26));
        if (ui::begin_well("##kinds", ImVec2(0, row * ((float)ids.size() + 0.3f)))) {
            for (int id : ids) {
                ImGui::PushID(id);
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##k", kind == id, 0, ImVec2(0, row - ImGui::GetStyle().ItemSpacing.y))) {
                    kind = id;
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip(palette_what(id));
                }
                float hh = row - ImGui::GetStyle().ItemSpacing.y;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                swatch(dl, ImVec2(p.x + ui::px(4), p.y + ui::px(2)), ImVec2(p.x + ui::px(4) + hh - ui::px(4), p.y + hh - ui::px(2)), id);
                ImGui::SameLine(ui::px(4) + hh + ui::px(6));
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (hh - ImGui::GetTextLineHeight()) * 0.5f);
                ImGui::TextUnformatted(palette_name(id));
                ImGui::SameLine();
                ui::text_mono("%d", id);
                ImGui::PopID();
            }
        }
        ui::end_well();
        frame_beach_brush(ctx);
        if (kind == FKST_WALL) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::pal().dim);
            ImGui::TextWrapped("%s", "Blocks units: a layer over the ground. The cells keep the look of the ground round them; units cannot stand on them.");
            ImGui::PopStyleColor();
        }
        /* the mod's arenas (New arenas tab): its own 19-49 and those of the mods it requires; another mod's are shown unavailable */
        bool any = false;
        for (int id = 19; a_have && id <= 49; id++) {
            any = any || a_ok[(size_t)id] || a_why[(size_t)id].find("add requires") != std::string::npos;
        }
        if (any && ui::begin_well("##arenaids", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 3.3f))) {
            for (int id = 19; id <= 49; id++) {
                bool ok = a_ok[(size_t)id];
                if (!ok && a_why[(size_t)id].find("add requires") == std::string::npos) {
                    continue;
                }
                ImGui::PushID(1000 + id);
                if (!ok) {
                    ImGui::BeginDisabled();
                }
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (ui::selectable_row("##a", kind == id)) {
                    kind = id;
                }
                if (!ok) {
                    ImGui::EndDisabled();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ui::tooltip(ok ? "A battle on these cells is fought in this arena of the mod; the ground looks as chosen under Ground look"
                                   : a_why[(size_t)id].c_str());
                }
                float hh = ImGui::GetTextLineHeight();
                swatch(ImGui::GetWindowDrawList(), ImVec2(p.x + ui::px(4), p.y + hh * 0.1f), ImVec2(p.x + ui::px(4) + hh * 0.8f, p.y + hh * 0.9f), id);
                ImGui::SameLine(ui::px(26));
                ui::text_fit(a_label[(size_t)id], 0, ok ? 0 : ui::pal().dim);
                ImGui::PopID();
            }
        }
        if (any) {
            ui::end_well();
        }
        if (ui::begin_props("##otherid", 80)) {
            ui::prop_label("Other id");
            ImGui::SetNextItemWidth(ui::px(54));
            ImGui::InputText("##oid", other_id, sizeof(other_id), ImGuiInputTextFlags_CharsDecimal);
            ImGui::SameLine();
            if (ui::button("Use", ui::Button_Small, nullptr,
                           "Paint any terrain id (the arena a battle on the cell is fought in: 0 to 18, the mod's own arenas 19 to 49): a battle layer "
                           "over a ground look of the tile set")) {
                int v = std::atoi(other_id);
                std::string why;
                if (v >= 0 && v <= 255 && arena_paintable(v, why)) {
                    kind = v;
                } else if (v >= 0 && v <= 255) {
                    ctx.log(Level::Warn, "Stages: id %d cannot be painted: %s.", v, why.c_str());
                }
            }
            bool layer = kind != FKST_WALL && std::find(ids.begin(), ids.end(), kind) == ids.end();
            if (layer) {
                /* a battle id the set has no square for: the game reads the id, the ground shows the chosen look */
                ui::prop_label("Ground look");
                int cur = st->look[kind] != 0xFF ? st->look[kind] : -1;
                int shown_look = vg_ != nullptr ? fkst_vg_look_of(vg_, st.get(), kind) : FKST_FIELD;
                std::string pv = cur < 0 ? std::string("Automatic (") + palette_name(shown_look) + ")" : palette_name(cur);
                if (ui::begin_combo("##look", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                    if (ImGui::Selectable("Automatic", cur < 0) && cur >= 0) {
                        push_undo();
                        st->look[kind] = 0xFF;
                        bump();
                    }
                    for (int id : palette_ids()) {
                        if (id == FKST_WATER || id == FKST_RIVER) {
                            continue;
                        }
                        if (ImGui::Selectable(palette_name(id), cur == id) && cur != id) {
                            push_undo();
                            st->look[kind] = (uint8_t)id;
                            bump();
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip("Which of the tile set's grounds cells of this id show. Automatic: the look of the arena it is like when the set has "
                                "it, else field. The cells keep their id: battles there are fought in that arena.");
                }
            }
            ui::prop_label("Painting");
            if (kind >= 19 && kind <= 49 && a_have && a_ok[(size_t)kind]) {
                ui::text_fit(a_label[(size_t)kind] + ": battles in the open here are fought in this arena of the mod");
            } else if (!layer || kind == FKST_WALL) {
                ui::text_fit(std::string(palette_name(kind)) + ": " + palette_what(kind));
            } else {
                ui::text_fit("Id " + std::to_string(kind) + ": " + fkst_kind(kind)->what);
            }
            ui::end_props();
        }
    } else if (mode == MODE_HEIGHT) {
        static const char* const tools[] = { "Raise", "Lower", "Smooth", "Flatten" };
        ui::segmented_fit("##htool", &htool, tools, 4);
        if (ui::button("Carve river beds", 0, nullptr,
                       "Lowers the ground under the river cells into a bed 8 units below the banks, as the game's rivers lie, so the river's water "
                       "sits between its banks")) {
            push_undo();
            int n = carve_rivers();
            bump();
            ctx.log(Level::Info, "Stages: %d grid point%s lowered into the river beds.", n, n == 1 ? "" : "s");
        }
    } else if (mode == MODE_TILES) {
        frame_tiles(ctx);
    }
    if (mode != MODE_BASES && mode != MODE_SCENERY && ui::begin_props("##brush", 80)) {
        ui::prop_label("Brush");
        ui::slider_float("##brushr", &brush, 0.5f, 12.0f, "%.1f cells", ImGui::GetContentRegionAvail().x);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The brush's radius in cells (Ctrl + the wheel over the view); a cell is painted when its middle lies inside");
        }
        if (mode == MODE_PAINT && shape == SHAPE_BRUSH) {
            ui::prop_label("Rough edge");
            ui::slider_float("##rough", &rough, 0.0f, 1.0f, rough > 0.0f ? "%.2f" : "Off", ImGui::GetContentRegionAvail().x);
            if (ImGui::IsItemHovered()) {
                ui::tooltip("A wandering outline instead of a circle, like the game's own field and forest edges (the same noise along a stroke, so "
                            "dabs join)");
            }
        }
        if (mode == MODE_HEIGHT) {
            ui::prop_label("Strength");
            ui::slider_float("##rate", &rate, 5.0f, 240.0f, "%.0f", ImGui::GetContentRegionAvail().x);
            if (ImGui::IsItemHovered()) {
                ui::tooltip("Raise and lower: world units a second at the brush's middle; smooth and flatten: how fast they pull");
            }
        }
        ui::end_props();
    }
    if (mode == MODE_BASES || mode == MODE_SCENERY) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::pal().dim);
        ImGui::TextWrapped("%s", mode == MODE_SCENERY
                                     ? "In 3D, click a piece of placements 1-8 and move or turn it with the handles (whole units and degrees; the map draws "
                                       "it at scale 2). The sky (9) stays where the donor has it; 10-17 follow the bases."
                                 : view_mode == 1 ? "In 3D, click a base's model and drag it on the ground; Turn (E) turns its heading. The ring is its radius."
                                                  : "Drag a base on the map. Select an unused base in the Scene list (or under Stage), then click the map "
                                                    "to place it.");
        ImGui::PopStyleColor();
    }
    end_fold();
}

/* Tiles: the atlas of the tile set (the game's squares, read from your disc), a turn, and Automatic (the rule's square again). */
void StagesTab::frame_tiles(Context&)
{
    int cols = 0, rows = 0;
    ImTextureID tex = atlas_tex(st->tiles, &cols, &rows);
    if (tex == (ImTextureID)0 || cols <= 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::pal().dim);
        ImGui::TextWrapped("%s", "The tile set is read from the disc.");
        ImGui::PopStyleColor();
        return;
    }
    ui::checkbox("Automatic", &tile_auto, "Paint the rule's own square back on the cells (the hand-picked tiles under the brush are cleared)");
    if (!tile_auto) {
        float avail = ImGui::GetContentRegionAvail().x;
        float cell = std::floor(std::min(ui::px(40), avail / (float)cols));
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImGui::InvisibleButton("##atlas", ImVec2(cell * (float)cols, cell * (float)rows));
        if (ImGui::IsItemClicked()) {
            ImVec2 m = ImGui::GetIO().MousePos;
            int c = (int)((m.x - p.x) / cell), r = (int)((m.y - p.y) / cell);
            if (c >= 0 && c < cols && r >= 0 && r < rows) {
                tile_sq = r * cols + c;
            }
        }
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                ImVec2 a(p.x + (float)c * cell, p.y + (float)r * cell), b(a.x + cell - 1, a.y + cell - 1);
                dl->AddImage(tex, a, b, ImVec2((float)c / (float)cols, (float)r / (float)rows), ImVec2((float)(c + 1) / (float)cols, (float)(r + 1) / (float)rows));
                if (r * cols + c == tile_sq) {
                    dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), ui::pal().accent, 0, 0, ui::px(2));
                }
            }
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip(("Stage " + std::to_string(st->tiles) + "'s tiles: click a square, then paint it on the cells").c_str());
        }
        static const char* const turns[] = { "0", "90", "180", "270" };
        int t = tile_ori & 3;
        ui::text_dim("Turn");
        ImGui::SameLine();
        if (ui::segmented("##turn", &t, turns, 4)) {
            tile_ori = t;
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The square's turn on the cell (0: as the plain squares lie)");
        }
    }
    int hand = 0;
    for (int z = 0; z < FKST_CELLS; z++) {
        for (int x = 0; x < FKST_CELLS; x++) {
            hand += st->tile_ov[z][x] != 0;
        }
    }
    ui::text_dim("%d cell%s picked by hand", hand, hand == 1 ? "" : "s");
}

void StagesTab::frame_base_list(Context&)
{
    int used = 0;
    for (const FkstBase& b : st->base) {
        used += b.used;
    }
    char sub[16];
    std::snprintf(sub, sizeof(sub), "%d", used);
    if (!begin_fold("Bases", &fold_baselist, sub)) {
        end_fold();
        return;
    }
    bool bw = ui::begin_well("##basesw", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 9.6f));
    if (bw && ui::begin_table("##bases", 4)) {
        ImGui::TableSetupColumn("Base", ImGuiTableColumnFlags_WidthFixed, ui::px(44));
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, ui::px(38));
        ImGui::TableSetupColumn("Radius", ImGuiTableColumnFlags_WidthFixed, ui::px(46));
        static const char* const names[] = { "Base", "Name", "Type", "Radius" };
        static const bool right[] = { false, false, true, true };
        ui::table_headers(names, 4, right);
        for (int i = 0; i < FKST_BASES; i++) {
            const FkstBase& b = st->base[i];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::PushID(i);
            if (ui::selectable_row("##b", pick_kind == PICK_BASE && sel_base == i)) {
                pick(PICK_BASE, i, true);
            }
            if (ImGui::IsItemHovered() && b.used) {
                char t[64];
                std::snprintf(t, sizeof(t), "Base %d at %.0f, %.0f", i, b.x, b.z);
                ui::tooltip(t);
            }
            ImGui::SameLine(0, 0);
            ui::text_mono("%d", i);
            ImGui::TableSetColumnIndex(1);
            if (b.used) {
                std::string nm;
                bool own = false;
#if FKST_BASE_TEXTS
                own = b.name[0] != 0;
                nm = own ? std::string(b.name)
                         : st->vanilla >= 0 && st->have_retail && st->rbase[i].name[0] ? std::string(st->rbase[i].name) : "Base " + std::to_string(i + 1);
#else
                nm = "Base " + std::to_string(i + 1);
#endif
                ui::text_fit(nm, 0, own ? 0 : ui::pal().dim);
                ImGui::TableSetColumnIndex(2);
                char t[8];
                std::snprintf(t, sizeof(t), "%d", b.type);
                ui::cell_right(t, ui::Font::Mono);
                ImGui::TableSetColumnIndex(3);
                std::snprintf(t, sizeof(t), "%d", b.radius);
                ui::cell_right(t, ui::Font::Mono);
            } else {
                ui::text_dim("not used");
            }
            ImGui::PopID();
        }
        ui::end_table();
    }
    ui::end_well();
    ui::text_dim("A click shows the base under Selected.");
    end_fold();
}

/* The selected base's settings (the Inspector's Selected page). */
void StagesTab::frame_base_sheet(Context&)
{
    std::string bsub = "base " + std::to_string(sel_base);
    if (!begin_fold("Selected", &fold_selected, bsub.c_str())) {
        end_fold();
        return;
    }
    FkstBase& b = st->base[sel_base];
    if (ui::begin_props("##baseprops", 80)) {
        ui::prop_label("Used");
        bool u = b.used != 0;
        if (ui::checkbox("In the stage", &u, "The game's list of bases ends at the first unused slot")) {
            push_undo();
            b.used = u ? 1 : 0;
            if (u) {
                st->piece[10 + sel_base].kind = FKST_PIECE_GEN; /* a new base gets the game's building of its type */
                st->piece[10 + sel_base].gen = FKST_GEN_BUILDING;
            }
            bump();
        }
        if (b.used) {
            float pos[2] = { b.x, b.z };
            ui::prop_label("Position");
            if (ui::drag_floatn("##pos", pos, 2, 4.0f, -1376.0f, 1376.0f, "%.0f", ImGui::GetContentRegionAvail().x)) {
                b.x = pos[0];
                b.z = pos[1];
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            ui::prop_label("Height");
            ui::text_mono("%.1f", fkst_height_at(st.get(), b.x, b.z));
            ImGui::SameLine();
            ui::text_dim("(from the terrain)");
            ui::prop_label("Type");
            char t[64];
            std::snprintf(t, sizeof(t), "%d", b.type);
            if (ui::begin_combo("##type", t, ImGui::GetContentRegionAvail().x)) {
                for (int v = 0; v < 10; v++) {
                    char l[96];
                    std::snprintf(l, sizeof(l), "%d: %s", v, k_type_note[v]);
                    if (ImGui::Selectable(l, v == b.type) && v != b.type) {
                        push_undo();
                        b.type = v;
                        st->piece[10 + sel_base].kind = FKST_PIECE_GEN; /* the game's building of the new type */
                        st->piece[10 + sel_base].gen = FKST_GEN_BUILDING;
                        bump();
                    }
                }
                ImGui::EndCombo();
            }
            ui::prop_label("");
            ui::text_fit(k_type_note[std::clamp(b.type, 0, 9)], 0, ui::pal().dim);
            ui::prop_label("Radius");
            int rad = b.radius;
            if (ui::slider_int("##rad", &rad, 3, 30, "%d", ImGui::GetContentRegionAvail().x) && rad != b.radius) {
                b.radius = rad;
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("Times 10 world units: the base's ring, and how far a team counts as in the base");
            }
            ui::prop_label("Heading");
            int hd = b.heading;
            if (ui::slider_int("##hd", &hd, -180, 180, "%d deg", ImGui::GetContentRegionAvail().x) && hd != b.heading) {
                b.heading = hd;
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
#if FKST_BASE_TEXTS
            ui::prop_label("Name");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            char hint[64];
            if (st->vanilla >= 0 && st->have_retail && st->rbase[sel_base].name[0]) {
                std::snprintf(hint, sizeof(hint), "%s", st->rbase[sel_base].name); /* the game's own name, shown until you give one */
            } else {
                std::snprintf(hint, sizeof(hint), "Base %d", sel_base + 1);
            }
            if (ImGui::InputTextWithHint("##bname", hint, b.name, sizeof(b.name))) {
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The base's name on the map: the status window, the base list and the popups. Empty: \"Base <n>\"");
            }
            ui::prop_label("Description");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (ImGui::InputTextWithHint("##bdesc", st->vanilla >= 0 && st->have_retail && st->rbase[sel_base].desc[0] ? st->rbase[sel_base].desc : "none", b.desc,
                                         sizeof(b.desc))) {
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The base's description in the status and base windows. Empty: none");
            }
#endif
        }
        ui::end_props();
    }
    end_fold();
}

/* What a placement holds, in words (the table and the selected piece). */
std::string StagesTab::piece_text(int i)
{
    const FkstPiece& p = st->piece[i];
    char src[32] = "";
    FkstVg* v = ctx_ != nullptr ? vgx(*ctx_) : nullptr;
    switch (p.kind) {
    case FKST_PIECE_VANILLA: {
        FkstPiece res;
        char ref[32];
        if (v != nullptr) {
            fkst_vg_piece(v, st.get(), i, &res, ref);
            if (res.kind == FKST_PIECE_GEN) {
                return std::string(k_gen_label[res.gen]) + " (where you changed it)";
            }
        }
        return "Stage " + std::to_string(st->vanilla) + "'s own";
    }
    case FKST_PIECE_GEN:
        if (p.gen == FKST_GEN_BUILDING) {
            FkstPiece res;
            char ref[32];
            if (v != nullptr) {
                fkst_vg_piece(v, st.get(), i, &res, ref);
                if (res.kind == FKST_PIECE_REF) {
                    return std::string("The game's building: ") + res.ref;
                }
            }
            return k_gen_label[p.gen];
        }
        if (FKST_GEN_IS_VANILLA(p.gen)) {
            if (fkst_piece_empty_gen(st.get(), i)) {
                return std::string(k_gen_label[p.gen]) + ": nothing to cover";
            }
            if (v != nullptr) {
                fkst_vg_source(v, st.get(), p.gen, src);
            }
            return std::string(k_gen_label[p.gen]) + (src[0] ? std::string(" (") + src + ")" : std::string());
        }
        return std::string(k_gen_label[p.gen]);
    case FKST_PIECE_FILE:
        return u8(from_u8(p.path).filename());
    case FKST_PIECE_REF:
        return std::string(p.ref) + " (from the disc)";
    default:
        return "none";
    }
}

/* The selected placement's model (the Inspector's Selected page); in 3D, placements 1-8 also get their place and turn as fields. */
void StagesTab::frame_piece_sheet(Context& ctx)
{
    std::string psub = std::string("placement ") + std::to_string(sel_piece) + ": " + k_job[sel_piece];
    if (!begin_fold("Selected", &fold_selected, psub.c_str())) {
        end_fold();
        return;
    }
    const bool van = st->vanilla >= 0;
    ui::text_dim("%s", k_job_tip[sel_piece]);
    FkstPiece& p = st->piece[sel_piece];
    if (ui::begin_props("##pieceprops", 80)) {
        ui::prop_label("Model");
        /* the choices: the game's (made from the tile set, or the stage's own on a vanilla start), a piece of the disc, a file of your own */
        const int role = role_of(sel_piece);
        std::vector<std::pair<int, std::string>> ch;
        ch.emplace_back(FKST_PIECE_NONE, "None");
        if (van) {
            ch.emplace_back(FKST_PIECE_VANILLA, "Stage " + std::to_string(st->vanilla) + "'s own");
        }
        if (role >= 0) {
            ch.emplace_back(100 + role, k_gen_label[role]);
        }
        ch.emplace_back(FKST_PIECE_REF, "From the disc");
        ch.emplace_back(FKST_PIECE_FILE, "Your file");
        int curk = p.kind == FKST_PIECE_GEN ? 100 + p.gen : p.kind;
        std::string pv = "?";
        for (const auto& c : ch) {
            if (c.first == curk) {
                pv = c.second;
            }
        }
        if (p.kind == FKST_PIECE_GEN && pv == "?") {
            pv = k_gen_label[p.gen];
        }
        if (ui::begin_combo("##pkind", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
            for (const auto& c : ch) {
                if (ImGui::Selectable(c.second.c_str(), c.first == curk) && c.first != curk) {
                    push_undo();
                    if (c.first >= 100) {
                        p.kind = FKST_PIECE_GEN;
                        p.gen = c.first - 100;
                    } else {
                        p.kind = c.first;
                    }
                    if (p.kind == FKST_PIECE_REF && p.ref[0] == 0) {
                        std::snprintf(p.ref, sizeof(p.ref), "local:%d:%d", st->tiles, sel_piece);
                    }
                    bump();
                }
            }
            ImGui::EndCombo();
        }
        if (p.kind == FKST_PIECE_GEN || p.kind == FKST_PIECE_VANILLA) {
            ui::prop_label("");
            ui::text_fit(piece_text(sel_piece), 0, ui::pal().dim);
        } else if (p.kind == FKST_PIECE_FILE) {
            ui::prop_label("File");
            ui::text_fit(p.path[0] ? p.path : "(none chosen)", ImGui::GetContentRegionAvail().x - ui::button_width("Choose" TK_ELLIPSIS, ui::Button_Small) - ui::px(8));
            ImGui::SameLine();
            if (ui::button("Choose" TK_ELLIPSIS, ui::Button_Small, nullptr, "An HSD model archive of your own (.dat), such as one from the Import tab", !ctx.dialog_open())) {
                int piece = sel_piece;
                ctx.open_file_dialog("stage_piece", "Choose a model archive", { { "Model archive", "dat" } }, ctx.setting("stages_piece_dir"),
                                     [this, piece](Context& c, const std::string& f) {
                                         push_undo();
                                         std::snprintf(st->piece[piece].path, sizeof(st->piece[piece].path), "%s", f.c_str());
                                         c.set_setting("stages_piece_dir", u8(from_u8(f).parent_path()));
                                         bump();
                                     });
            }
        } else if (p.kind == FKST_PIECE_REF) {
            ui::prop_label("Piece");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (ImGui::InputText("##ref", p.ref, sizeof(p.ref))) {
                bump();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("local:<stage>:<piece> or battle:<arena>:<piece>: the game reads that piece from your disc (nothing of it goes into the mod)");
            }
        }
        ui::end_props();
    }
    if (view_mode == 1 && sel_piece >= FKST_PLACE_FIRST && sel_piece <= FKST_PLACE_LAST && !ed.sel.empty() && ed.sel[0] == sel_piece &&
        ui::begin_props("##piecexf", 80)) {
        ed.transform_fields(ctx);
        ui::end_props();
    }
    end_fold();
}

/* ---- test hooks -------------------------------------------------------------------------------------------------------------- */

bool StagesTab::cell_arg(const std::string& a, float* v, int n)
{
    int k = 0;
    const char* p = a.c_str();
    while (k < n && *p) {
        char* e;
        v[k] = std::strtof(p, &e);
        if (e == p) {
            return false;
        }
        k++;
        p = e;
        while (*p == ',' || *p == ' ' || *p == ':') {
            p++;
        }
    }
    return k == n;
}

#include "stage3d.inc" /* the 3D view: the host side of the shared editor, the map camera, its panel and test verbs */
#include "stage_curves.inc" /* the curves, the smooth Ground view, the brush on the wheel */
#include "stage_coast.inc" /* the automatic sand beach and bridges */

bool StagesTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    float v[6];
    ctx_ = &ctx;
    if (verb == "testgame") {
        test_in_game(ctx);
        return true;
    }
    {
        std::string msg;
        int r = docks.test_action(verb, arg, msg);
        if (r == -1) {
            ctx.test_fail("stages." + verb + ": " + msg);
            return true;
        }
        if (r == 2) {
            ctx.log(Level::Info, "[test-ui] %s", msg.c_str());
        }
        if (r != 0) {
            return true;
        }
    }
    if (coast_test(ctx, verb, arg)) { /* the beach and bridges (stage_coast.inc) */
        return true;
    }
    if (verb == "outlfilter") { /* the Scene list's filter */
        std::snprintf(outl_filter, sizeof outl_filter, "%s", arg.c_str());
        return true;
    }
    if (verb == "outllog") {
        ctx.log(Level::Info, "[test-ui] outliner rows %d, drawn in %.0f us", outl_rows, outl_us);
        return true;
    }
    if (verb == "expectoutl") { /* expectoutl:<rows> */
        if (outl_rows != std::atoi(arg.c_str())) {
            ctx.test_fail("stages.expectoutl: " + std::to_string(outl_rows) + " rows");
        }
        return true;
    }
    if (verb == "expectpick") { /* expectpick:<none|base|piece|prop|group|marker>[:<id>]: what the Selected page shows */
        static const char* const kinds[] = { "none", "base", "piece", "prop", "group", "marker", "curve", "bridge" };
        std::string k = arg.substr(0, arg.find(':'));
        int id = arg.find(':') == std::string::npos ? -1 : std::atoi(arg.substr(arg.find(':') + 1).c_str());
        int have = pick_kind == PICK_BASE ? sel_base : pick_kind == PICK_PIECE ? sel_piece : pick_kind == PICK_PROP ? pick_prop
                 : pick_kind == PICK_GROUP ? pick_group : pick_kind == PICK_CURVE ? sel_curve : pick_kind == PICK_BRIDGE ? pick_bridge : -1;
        if (k != kinds[pick_kind] || (id >= 0 && id != have)) {
            ctx.test_fail("stages.expectpick: " + std::string(kinds[pick_kind]) + ":" + std::to_string(have));
        }
        return true;
    }
    if (verb.rfind("3d.", 0) == 0) {
        sync_editor(ctx);
        bool r = ed.test_action(ctx, verb.substr(3), arg);
        synced = 0;
        return r;
    }
    if (test_3d(ctx, verb, arg)) {
        return true;
    }
    if (test_curves(ctx, verb, arg)) {
        return true;
    }
    if (verb == "new") { /* blank | sample[:seed] */
        int seed = 1;
        if (arg.rfind("sample", 0) == 0) {
            if (arg.size() > 7) {
                seed = std::atoi(arg.c_str() + 7);
            }
            new_stage(ctx, true, seed);
        } else {
            new_stage(ctx, false, 1);
        }
    } else if (verb == "id") {
        int id = std::atoi(arg.c_str());
        if (id < 23 || id > 28) {
            ctx.test_fail("stages.id: 23 to 28");
            return true;
        }
        pe.doc.move_place(false, st->id, id);
        st->id = id;
        bump();
    } else if (verb == "donor") {
        st->donor = std::atoi(arg.c_str());
        bump();
    } else if (verb == "name") {
        std::snprintf(st->name, sizeof(st->name), "%s", arg.c_str());
        bump();
    } else if (verb == "mission") {
        st->mission = arg == "none" ? -1 : fkst_parse_mission(arg.c_str());
        std::snprintf(mission_buf, sizeof(mission_buf), "%s", st->mission >= 0 ? arg.c_str() : "");
        bump();
    } else if (verb == "open") {
        open_from(ctx, arg);
    } else if (verb == "save") {
        save_to(ctx, arg);
    } else if (verb == "mode") {
        mode = arg == "height"    ? MODE_HEIGHT
             : arg == "tiles"   ? MODE_TILES
             : arg == "bases"   ? MODE_BASES
             : arg == "scenery" ? MODE_SCENERY
             : arg == "props"   ? MODE_PROPS
             : arg == "curves"  ? MODE_CURVES
                                : MODE_PAINT;
    } else if (verb == "shape") {
        shape = arg == "line" ? SHAPE_LINE : arg == "fill" ? SHAPE_FILL : SHAPE_BRUSH;
    } else if (verb == "kind") {
        kind = (int)std::strtol(arg.c_str(), nullptr, 0);
    } else if (verb == "htool") {
        htool = arg == "lower" ? FKST_LOWER : arg == "smooth" ? FKST_SMOOTH : arg == "flatten" ? FKST_FLATTEN : FKST_RAISE;
    } else if (verb == "brush") {
        brush = std::strtof(arg.c_str(), nullptr);
    } else if (verb == "rate") { /* the height tools' strength (5 to 240) */
        rate = std::clamp(std::strtof(arg.c_str(), nullptr), 5.0f, 240.0f);
    } else if (verb == "paint") { /* x,z cell coordinates: one dab of the brush with the current kind */
        if (!cell_arg(arg, v, 2)) {
            return false;
        }
        push_undo();
        if (beach_brush != 0 && st->coast.beach) {
            fkst_coast_paint(st.get(), v[0] + 0.5f, v[1] + 0.5f, brush, beach_brush == 1); /* the beach brush */
        } else {
            fkst_paint(st.get(), v[0] + 0.5f, v[1] + 0.5f, brush, kind);
        }
        bump();
    } else if (verb == "line") { /* x0,z0,x1,z1 cells */
        if (!cell_arg(arg, v, 4)) {
            return false;
        }
        push_undo();
        fkst_paint_line(st.get(), (int)v[0], (int)v[1], (int)v[2], (int)v[3], brush, kind);
        bump();
    } else if (verb == "rect") { /* x0,z0,x1,z1 cells, inclusive */
        if (!cell_arg(arg, v, 4)) {
            return false;
        }
        push_undo();
        for (int z = (int)std::min(v[1], v[3]); z <= (int)std::max(v[1], v[3]); z++) {
            for (int x = (int)std::min(v[0], v[2]); x <= (int)std::max(v[0], v[2]); x++) {
                fkst_set_cell(st.get(), x, z, kind);
            }
        }
        bump();
    } else if (verb == "fill") { /* x,z */
        if (!cell_arg(arg, v, 2)) {
            return false;
        }
        push_undo();
        fkst_fill(st.get(), (int)v[0], (int)v[1], kind);
        bump();
    } else if (verb == "height") { /* x,z,amount[,level]: the current height tool at a vertex, brush radius */
        if (!cell_arg(arg, v, 3)) {
            return false;
        }
        float level = 0;
        if (cell_arg(arg, v, 4)) {
            level = v[3];
        }
        push_undo();
        fkst_height_tool(st.get(), htool, v[0], v[1], brush, v[2], level);
        bump();
    } else if (verb == "base") { /* n:x,z[,radius,type,heading] world units */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_BASES || c == std::string::npos) {
            return false;
        }
        std::string rest = arg.substr(c + 1);
        int k = cell_arg(rest, v, 5) ? 5 : cell_arg(rest, v, 2) ? 2 : 0;
        if (k == 0) {
            return false;
        }
        push_undo();
        FkstBase& b = st->base[n];
        if (!b.used || (k == 5 && (int)v[3] != b.type)) {
            st->piece[10 + n].kind = FKST_PIECE_GEN; /* a new base, or another type: the game's building of its type */
            st->piece[10 + n].gen = FKST_GEN_BUILDING;
        }
        b.used = 1;
        b.x = v[0];
        b.z = v[1];
        if (k == 5) {
            b.radius = (int)v[2];
            b.type = (int)v[3];
            b.heading = (int)v[4];
        }
        sel_base = n;
        bump();
    } else if (verb == "basename" || verb == "basedesc") { /* n:text */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_BASES || c == std::string::npos) {
            return false;
        }
        push_undo();
        FkstBase& b = st->base[n];
        if (verb == "basename") {
            std::snprintf(b.name, sizeof(b.name), "%s", arg.c_str() + c + 1);
        } else {
            std::snprintf(b.desc, sizeof(b.desc), "%s", arg.c_str() + c + 1);
        }
        bump();
    } else if (verb == "baseoff") {
        int n = std::atoi(arg.c_str());
        if (n < 0 || n >= FKST_BASES) {
            return false;
        }
        push_undo();
        st->base[n].used = 0;
        bump();
    } else if (verb == "selectbase") {
        sel_base = std::clamp(std::atoi(arg.c_str()), 0, FKST_BASES - 1);
    } else if (verb == "piece") { /* n:gen:<ground|sky|fort|fort_large|fort_small> | n:file:<path> | n:ref:<local:S:P> | n:none */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_PIECES || c == std::string::npos) {
            return false;
        }
        std::string rest = arg.substr(c + 1);
        FkstPiece& p = st->piece[n];
        push_undo();
        if (rest.rfind("gen:", 0) == 0) {
            static const char* const g[FKST_GEN_COUNT] = { "ground", "sky", "fort", "fort_large", "fort_small", "vground", "vforest",
                                                           "vriver", "vriver2", "vsea",  "vsea2", "vsurf", "building" };
            p.kind = FKST_PIECE_GEN;
            p.gen = -1;
            for (int i = 0; i < FKST_GEN_COUNT; i++) {
                if (rest.substr(4) == g[i]) {
                    p.gen = i;
                }
            }
            if (p.gen < 0) {
                return false;
            }
        } else if (rest.rfind("file:", 0) == 0) {
            p.kind = FKST_PIECE_FILE;
            std::snprintf(p.path, sizeof(p.path), "%s", rest.c_str() + 5);
        } else if (rest.rfind("ref:", 0) == 0) {
            p.kind = FKST_PIECE_REF;
            std::snprintf(p.ref, sizeof(p.ref), "%s", rest.c_str() + 4);
        } else if (rest == "none") {
            p.kind = FKST_PIECE_NONE;
        } else if (rest == "vanilla") {
            p.kind = FKST_PIECE_VANILLA;
        } else {
            return false;
        }
        bump();
    } else if (verb == "undo") {
        do_undo(ctx);
    } else if (verb == "redo") {
        do_redo(ctx);
    } else if (verb == "view") {
        view_mode = arg == "3d" ? 1 : 0;
    } else if (verb == "tod") {
        ed.time = std::clamp(std::atoi(arg.c_str()), 0, 2);
    } else if (verb == "cam") { /* yaw deg, pitch deg, distance: the 3D view's own camera */
        if (!cell_arg(arg, v, 3)) {
            return false;
        }
        frame_after_sync = false;
        ed.look_through = mc_on = false;
        ed.cam.yaw = v[0] * 3.14159265f / 180.0f;
        ed.cam.pitch = v[1] * 3.14159265f / 180.0f;
        ed.cam.dist = v[2];
    } else if (verb == "camtarget") {
        if (!cell_arg(arg, v, 3)) {
            return false;
        }
        frame_after_sync = false;
        ed.cam.target = s3d::V3(v);
    } else if (verb == "ref") {
        load_ref(ctx, arg == "none" ? -1 : std::atoi(arg.c_str()));
    } else if (verb == "fit") {
        mapview::fit(mv);
    } else if (verb == "addpatch") {
        add_to_patch(ctx);
    } else if (verb == "mapdrag" || verb == "mapclick") { /* world x0,z0[,x1,z1]: real mouse events on the map view (one per frame) */
        int need = verb == "mapdrag" ? 4 : 2;
        if (!cell_arg(arg, v, need) || view_mode != 0) {
            return false;
        }
        ImVec2 a = mapview::to_screen(mv, v[0], v[1]);
        if (verb == "mapclick") {
            mouse.click(a, 0);
        } else {
            mouse.drag(a, mapview::to_screen(mv, v[2], v[3]), 0, 16);
        }
    } else if (verb == "expecterrors" || verb == "expectwarnings") {
        sync_checks();
        int want = std::atoi(arg.c_str()), got = verb == "expecterrors" ? chk.errors : chk.warnings;
        if (got != want) {
            std::string all;
            for (int i = 0; i < chk.n; i++) {
                all += std::string(" | ") + chk.v[i].text;
            }
            ctx.test_fail(verb + ": " + std::to_string(got) + ", expected " + arg + all);
        }
    } else if (verb == "expectissue" || verb == "expectnoissue") {
        sync_checks();
        bool found = false;
        for (int i = 0; i < chk.n; i++) {
            found = found || std::strstr(chk.v[i].text, arg.c_str()) != nullptr;
        }
        if (found != (verb == "expectissue")) {
            ctx.test_fail(verb + ": " + arg);
        }
    } else if (verb == "expectunreachable") {
        sync_checks();
        if (chk.unreachable != std::atoi(arg.c_str())) {
            ctx.test_fail("expectunreachable: " + std::to_string(chk.unreachable) + ", expected " + arg);
        }
    } else if (verb == "expectcell") { /* x,z,id */
        if (!cell_arg(arg, v, 3)) {
            return false;
        }
        int got = st->ids[(int)v[1]][(int)v[0]];
        if (got != (int)v[2]) {
            ctx.test_fail("expectcell " + arg + ": the cell holds " + std::to_string(got));
        }
    } else if (verb == "expectheight") { /* x,z,min,max (vertex) */
        if (!cell_arg(arg, v, 4)) {
            return false;
        }
        float h = st->h[(int)v[1]][(int)v[0]];
        if (h < v[2] || h > v[3]) {
            ctx.test_fail("expectheight " + arg + ": the vertex is at " + std::to_string(h));
        }
    } else if (verb == "expectbase") { /* n:x,z (within 1 unit) or n:off */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_BASES || c == std::string::npos) {
            return false;
        }
        const FkstBase& b = st->base[n];
        if (arg.substr(c + 1) == "off") {
            if (b.used) {
                ctx.test_fail("expectbase " + arg + ": the base is used");
            }
        } else if (!cell_arg(arg.substr(c + 1), v, 2) || !b.used || std::fabs(b.x - v[0]) > 1.0f || std::fabs(b.z - v[1]) > 1.0f) {
            ctx.test_fail("expectbase " + arg + ": the base is at " + std::to_string(b.x) + ", " + std::to_string(b.z) + (b.used ? "" : " (not used)"));
        }
    } else if (verb == "expectpreview") { /* the 3D view's drawn pieces (loaded models of the shown placements) */
        sync_editor(ctx);
        int n = 0;
        std::string why;
        for (const s3d::Object& o : ed.objs) {
            if (!o.shown) {
                continue;
            }
            if (ed.model(ctx, o.asset) != nullptr) {
                n++;
            } else if (why.empty()) {
                why = o.name + " does not load";
            }
        }
        if (n != std::atoi(arg.c_str()) || !why.empty()) {
            ctx.test_fail("expectpreview: " + std::to_string(n) + " pieces, expected " + arg + (why.empty() ? "" : " (" + why + ")"));
        }
    } else if (verb == "expectundo") {
        if ((int)undo_.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("expectundo: " + std::to_string(undo_.size()) + ", expected " + arg);
        }
    } else if (verb == "tiles") { /* <stage>: the tile set */
        int v2 = std::atoi(arg.c_str());
        if (!fkst_vg_tiles_usable(v2)) {
            ctx.test_fail("stages.tiles: a game stage 0 to 22 but 16 and 17");
            return true;
        }
        set_tiles(ctx, v2);
    } else if (verb == "vanilla") { /* <stage>: New > From a game stage */
        if (!new_from_game(ctx, std::atoi(arg.c_str()))) {
            ctx.test_fail("stages.vanilla " + arg + " failed");
        }
    } else if (verb == "tile") { /* x,z,square,orientation | x,z,auto: a hand-picked tile on one cell */
        float t[4];
        push_undo();
        if (arg.find("auto") != std::string::npos && cell_arg(arg, t, 2)) {
            st->tile_ov[(int)t[1]][(int)t[0]] = 0;
        } else if (cell_arg(arg, t, 4)) {
            st->tile_ov[(int)t[1]][(int)t[0]] = FKST_TILE_OV((int)t[2], (int)t[3]);
        } else {
            return false;
        }
        bump();
    } else if (verb == "tilebrush") { /* square,orientation | auto: the Tiles tool's square */
        float t[2];
        if (arg == "auto") {
            tile_auto = true;
        } else if (cell_arg(arg, t, 2)) {
            tile_auto = false;
            tile_sq = (int)t[0];
            tile_ori = (int)t[1];
        } else {
            return false;
        }
    } else if (verb == "groundlook") { /* id,material | id,auto: the ground look of a battle id */
        int id = std::atoi(arg.c_str());
        size_t c = arg.find(',');
        if (id < 0 || id > 255 || c == std::string::npos) {
            return false;
        }
        push_undo();
        st->look[id] = arg.substr(c + 1) == "auto" ? 0xFF : (uint8_t)std::atoi(arg.c_str() + c + 1);
        bump();
    } else if (verb == "overview") {
        push_undo();
        st->overview_mode = arg == "stage" ? FKST_OVERVIEW_RETAIL : FKST_OVERVIEW_OWN;
        bump();
    } else if (verb == "minimap") {
        push_undo();
        st->minimap_mode = arg == "own" ? FKST_MINIMAP_OWN : arg == "game" ? FKST_MINIMAP_RETAIL : FKST_MINIMAP_AUTO;
        bump();
    } else if (verb == "carve") {
        push_undo();
        int n = carve_rivers();
        bump();
        ctx.log(Level::Info, "[test-ui] carve: %d grid points lowered", n);
    } else if (verb == "mapshow") {
        map_ground = arg == "kinds" ? 0 : 1;
    } else if (verb == "expecttile") { /* x,z,square[,orientation]: the ground's tile of a cell */
        float t[4];
        int n = cell_arg(arg, t, 4) ? 4 : cell_arg(arg, t, 3) ? 3 : 0;
        FkstVg* v = vgx(ctx);
        if (n == 0 || v == nullptr) {
            ctx.test_fail("expecttile " + arg + ": no disc or a bad argument");
            return true;
        }
        static FkstTile tl[FKST_CELLS][FKST_CELLS];
        fkst_vg_tiles(v, derived(), tl);
        const FkstTile& e = tl[(int)t[1]][(int)t[0]];
        if (!(e.flags & FKST_TILE_DRAWN) || e.square != (int)t[2] || (n == 4 && e.orient != (int)t[3])) {
            ctx.test_fail("expecttile " + arg + ": the cell shows square " + std::to_string(e.square) + " turned " + std::to_string(e.orient) +
                          ((e.flags & FKST_TILE_DRAWN) ? "" : " (not drawn)"));
        }
    } else if (verb == "expectfallback") { /* min[,max]: cells whose pattern the tile set lacks */
        int lo = 0, hi = 1 << 30;
        std::sscanf(arg.c_str(), "%d,%d", &lo, &hi);
        FkstVg* v = vgx(ctx);
        static FkstTile tl[FKST_CELLS][FKST_CELLS];
        int n = v != nullptr ? fkst_vg_tiles(v, derived(), tl) : -1;
        if (n < lo || n > hi) {
            ctx.test_fail("expectfallback: " + std::to_string(n) + ", expected " + arg);
        }
    } else if (verb == "expectpalette") { /* the palette's kinds in order, comma separated (the wall last) */
        std::string got;
        for (int id : palette_ids()) {
            got += std::to_string(id) + ",";
        }
        got += "99";
        if (got != arg) {
            ctx.test_fail("expectpalette: " + got + ", expected " + arg);
        }
    } else if (verb == "expectpiece") { /* n:text: the placement's model, in words, holds the text */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_PIECES || c == std::string::npos) {
            return false;
        }
        std::string t = piece_text(n);
        if (t.find(arg.substr(c + 1)) == std::string::npos) {
            ctx.test_fail("expectpiece " + arg + ": " + t);
        }
    } else if (verb == "expectvanilla") {
        int want = arg == "none" ? -1 : std::atoi(arg.c_str());
        if (st->vanilla != want) {
            ctx.test_fail("expectvanilla: " + std::to_string(st->vanilla));
        }
    } else if (verb == "expectmod" || verb == "expectnomod") { /* text: a file path or a line of the stage entry the mod folder gets */
        FkstOutput o{};
        char why[400] = "";
        if (ctx_ != nullptr) {
            sync_feet(ctx);
        }
        if (!fkst_build_vg(st.get(), effective(), read_local, vgx(ctx), &o, why, sizeof why)) {
            ctx.test_fail(verb + ": the mod cannot be built: " + why);
            return true;
        }
        bool found = false;
        for (int i = 0; i < o.n; i++) {
            found = found || arg == o.f[i].path ||
                    (std::strcmp(o.f[i].path, o.toml_name) == 0 && std::string((const char*)o.f[i].data, o.f[i].size).find(arg) != std::string::npos);
        }
        std::string list;
        for (int i = 0; i < o.n; i++) {
            list += std::string(" ") + o.f[i].path;
        }
        fkst_output_free(&o);
        if (found != (verb == "expectmod")) {
            ctx.test_fail(verb + ": " + arg + " (files:" + list + ")");
        }
    } else if (verb == "logmod") { /* logs the mod folder's files and the stage entry */
        FkstOutput o{};
        char why[400] = "";
        if (!fkst_build_vg(st.get(), effective(), read_local, vgx(ctx), &o, why, sizeof why)) {
            ctx.log(Level::Info, "[test-ui] logmod: %s", why);
            return true;
        }
        for (int i = 0; i < o.n; i++) {
            ctx.log(Level::Info, "[test-ui] file %s (%zu bytes)", o.f[i].path, o.f[i].size);
            if (std::strcmp(o.f[i].path, o.toml_name) == 0) {
                std::string t((const char*)o.f[i].data, o.f[i].size);
                size_t q = 0;
                while (q < t.size()) {
                    size_t nl = t.find('\n', q);
                    ctx.log(Level::Info, "[test-ui]   %s", t.substr(q, nl == std::string::npos ? std::string::npos : nl - q).c_str());
                    q = nl == std::string::npos ? t.size() : nl + 1;
                }
            }
        }
        fkst_output_free(&o);
    } else if (verb == "info") {
        sync_checks();
        int cnt[256] = {};
        for (int z = 0; z < FKST_CELLS; z++) {
            for (int x = 0; x < FKST_CELLS; x++) {
                cnt[st->ids[z][x]]++;
            }
        }
        std::string s;
        for (int i = 0; i < 256; i++) {
            if (cnt[i]) {
                s += " " + std::to_string(i) + ":" + std::to_string(cnt[i]);
            }
        }
        ctx.log(Level::Info, "[test-ui] stage %d: cells%s; %d errors, %d warnings, %d unreachable", st->id, s.c_str(), chk.errors, chk.warnings,
                chk.unreachable);
        for (int i = 0; i < chk.n; i++) {
            ctx.log(Level::Info, "[test-ui]   %s", chk.v[i].text);
        }
    } else {
        return false;
    }
    return true;
}

/* ---- the layout: Scene, the view, Assets, the Inspector (tk_docks.h) -------------------------------------------------------------- */

void StagesTab::center_on_world(float x, float z)
{
    if (view_mode == 0) {
        mapview::center_on(mv, x, z);
    } else {
        float y = fkst_height_at(shown(), x, z);
        ed.frame_box(s3d::V3(x - 96, y - 24, z - 96), s3d::V3(x + 96, y + 72, z + 96));
    }
}

/* A pick in the Scene list, on the map or in the bases list: what the Selected page shows; in 3D also the editor's selection (when the
 * active tool lets that object be picked). frame: show it (the map centres on it, the 3D view frames it). */
void StagesTab::pick(int kind, int id, bool frame)
{
    picks++;
    pick_kind = kind;
    const bool retail = ref_stage >= 0 && refst != nullptr;
    float wx = 0, wz = 0;
    bool at = false;
    s3d::PropsPlace* pl = props_refusal().empty() ? props_place(false) : nullptr;
    if (kind == PICK_BASE && id >= 0 && id < FKST_BASES) {
        sel_base = id;
        const FkstBase& b = shown()->base[id];
        wx = b.x, wz = b.z, at = b.used != 0;
    } else if (kind == PICK_PIECE && id >= 0 && id < FKST_PIECES) {
        sel_piece = id;
        if (!retail && id >= 10 && id <= 17) {
            const FkstBase& b = st->base[id - 10];
            wx = b.x, wz = b.z, at = b.used != 0;
        } else if (!retail && st->place_set[id]) {
            wx = (float)st->place_pos[id][0], wz = (float)st->place_pos[id][2], at = true;
        } else if (!retail && env_ok && id < 10) {
            wx = envdef.place[id].pos[0], wz = envdef.place[id].pos[2], at = true;
        }
    } else if (kind == PICK_PROP) {
        pick_prop = id;
        if (const s3d::Prop* p = pl != nullptr ? pl->prop(id) : nullptr) {
            wx = p->pos[0], wz = p->pos[2], at = true;
        }
    } else if (kind == PICK_GROUP) {
        pick_group = id;
    } else if (kind == PICK_BRIDGE && id >= 0 && id < coast_->nb) {
        pick_bridge = id;
        wx = coast_->b[id].px, wz = coast_->b[id].pz, at = true;
    }
    if (view_mode == 1) {
        int obj = kind == PICK_BASE ? 10 + id : kind == PICK_PIECE ? id : -1;
        if (kind == PICK_PROP || kind == PICK_BRIDGE) {
            int want = kind == PICK_PROP ? s3d::kPropTag + id : st3d::kBridgeTag + id;
            for (int i = FKST_PIECES; i < (int)ed.objs.size(); i++) {
                obj = ed.objs[(size_t)i].tag == want ? i : obj;
            }
        }
        ed.marker_sel = -1;
        if (kind == PICK_GROUP) {
            if (props_mode()) {
                ed.select_group(id);
            } else {
                ed.sel.clear();
            }
        } else if (obj >= 0 && obj < (int)ed.objs.size() && ed.objs[(size_t)obj].selectable) {
            ed.sel.assign(1, obj);
        } else {
            ed.sel.clear();
        }
        if (frame) {
            if (!ed.sel.empty()) {
                ed.frame_selection();
            } else if (at) {
                center_on_world(wx, wz);
            }
        }
    } else if (frame && at) {
        center_on_world(wx, wz);
    }
}

/* Go to (the Checks popup): the problem's base, cell, prop or group */
void StagesTab::go_to(int n)
{
    if (n < 0 || n >= (int)go_list.size()) {
        return;
    }
    const GoTo g = go_list[(size_t)n];
    if (g.issue >= 0) {
        sel_issue = g.issue;
    }
    if (g.prop >= 0) {
        pick(PICK_PROP, g.prop, true);
    } else if (g.group >= 0) {
        pick(PICK_GROUP, g.group, true);
    } else if (g.base >= 0) {
        pick(PICK_BASE, g.base, true);
    } else if (g.cx >= 0) {
        center_on_world(fkst_world(g.cx) + 16.0f, fkst_world(g.cz) + 16.0f);
    }
}

/* The left dock: the reference picker and the outliner (placements, bases, prop groups and props) with a filter; only the rows in sight
 * are drawn, so hundreds of props stay quick. */
void StagesTab::draw_scene(Context& ctx)
{
    auto t0 = std::chrono::steady_clock::now();
    const bool retail = ref_stage >= 0 && refst != nullptr;
    if (ui::begin_props("##refprops", 80)) {
        ui::prop_label("Reference");
        char cur[48];
        std::snprintf(cur, sizeof(cur), ref_stage >= 0 ? "Retail stage %d (read only)" : "None: your stage", ref_stage);
        if (ui::begin_combo("##ref", cur, ImGui::GetContentRegionAvail().x)) {
            if (ImGui::Selectable("None: your stage", ref_stage < 0)) {
                load_ref(ctx, -1);
            }
            for (int v = 0; v <= 25; v++) {
                char l[40];
                std::snprintf(l, sizeof(l), "Retail stage %d", v);
                if (ImGui::Selectable(l, v == ref_stage)) {
                    load_ref(ctx, v);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Show one of the game's stages, read only, for reference (props can be placed on stages 0 to 22)");
        }
        ui::end_props();
    }
    const s3d::PropsPlace* pl = props_refusal().empty() ? props_place(false) : nullptr;
    size_t nprops = pl != nullptr ? pl->props.size() : 0;
    std::string sub = "20 placements, 8 bases" + (nprops > 0 ? ", " + std::to_string(nprops) + " props" : std::string());
    ui::FrameOpts fo;
    fo.sub = sub.c_str();
    fo.height = -1;
    if (ui::begin_frame("Outliner", fo)) {
        ui::input_filter("##stoutlf", "Filter", outl_filter, sizeof outl_filter);
        if (ui::begin_well("##stoutl", ImVec2(0, ImGui::GetContentRegionAvail().y))) {
            enum { R_HEAD_PLACE, R_PLACE, R_HEAD_BASE, R_BASE, R_GROUP, R_PROP, R_HEAD_CURVE, R_CURVE, R_HEAD_BRIDGE, R_BRIDGE };
            struct Row {
                int kind, id;
            };
            std::string f = outl_filter;
            auto holds = [&](const std::string& t) {
                if (f.empty()) {
                    return true;
                }
                auto it = std::search(t.begin(), t.end(), f.begin(), f.end(),
                                      [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
                return it != t.end();
            };
            auto base_name = [&](int b) -> std::string {
                const FkstStage* s = shown();
                if (!s->base[b].used) {
                    return "not used";
                }
#if FKST_BASE_TEXTS
                if (s->base[b].name[0]) {
                    return s->base[b].name;
                }
                if (s->vanilla >= 0 && s->have_retail && s->rbase[b].name[0]) {
                    return s->rbase[b].name;
                }
#endif
                return "Base " + std::to_string(b + 1);
            };
            auto place_text = [&](int i) { return retail ? std::string("the game's") : piece_text(i); };
            auto prop_text = [&](const s3d::Prop& p) { return p.asset + (p.part >= 0 ? " mesh " + std::to_string(p.part) : std::string()); };
            std::vector<Row> rows;
            rows.reserve(32 + nprops + (pl != nullptr ? pl->groups.size() : 0));
            rows.push_back({ R_HEAD_PLACE, 0 });
            for (int i = 0; i < FKST_PIECES; i++) {
                if (f.empty() || holds(k_job[i]) || holds(place_text(i))) {
                    rows.push_back({ R_PLACE, i });
                }
            }
            rows.push_back({ R_HEAD_BASE, 0 });
            for (int b = 0; b < FKST_BASES; b++) {
                if (f.empty() || holds("Base " + std::to_string(b)) || holds(base_name(b))) {
                    rows.push_back({ R_BASE, b });
                }
            }
            auto curve_text = [&](int i) {
                const FkstCurve& c = st->curve[i];
                return c.kind == FKST_CURVE_COAST ? std::string(c.land ? "island" : "coast") : std::string(fkst_curve_kind_name(c.kind));
            };
            if (!retail && st->n_curves > 0) {
                size_t at = rows.size();
                rows.push_back({ R_HEAD_CURVE, 0 });
                for (int i = 0; i < st->n_curves; i++) {
                    if (f.empty() || holds("Curve " + std::to_string(i)) || holds(curve_text(i))) {
                        rows.push_back({ R_CURVE, i });
                    }
                }
                if (rows.size() == at + 1) {
                    rows.pop_back();
                }
            }
            if (!retail && st->coast.bridges && coast_->nb > 0) {
                /* the automatic bridges (fkst_coast.h): one row each */
                rows.push_back({ R_HEAD_BRIDGE, 0 });
                for (int b = 0; b < coast_->nb; b++) {
                    if (f.empty() || holds("Bridge " + std::to_string(b + 1)) || holds("bridges")) {
                        rows.push_back({ R_BRIDGE, b });
                    }
                }
            }
            if (pl != nullptr) {
                for (const s3d::PropGroup& g : pl->groups) {
                    bool head = holds(s3d::PropsEdit::group_label(g));
                    size_t at = rows.size();
                    rows.push_back({ R_GROUP, g.id });
                    for (const s3d::Prop& p : pl->props) {
                        if (p.group == g.id && (head || holds("Prop " + std::to_string(p.id)) || holds(prop_text(p)))) {
                            rows.push_back({ R_PROP, p.id });
                        }
                    }
                    if (!head && rows.size() == at + 1) {
                        rows.pop_back();
                    }
                }
            }
            /* what is selected: the Selected page's pick, and in 3D every selected prop */
            std::vector<int> sel_props;
            if (view_mode == 1) {
                for (int i : ed.sel) {
                    if (i >= 0 && i < (int)ed.objs.size() && s3d::PropsEdit::is_prop(ed.objs[(size_t)i])) {
                        sel_props.push_back(ed.objs[(size_t)i].tag - s3d::kPropTag);
                    }
                }
            } else if (pick_kind == PICK_PROP) {
                sel_props.push_back(pick_prop);
            }
            outl_rows = (int)rows.size();
            ImGuiListClipper clip;
            clip.Begin((int)rows.size());
            while (clip.Step()) {
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                    const Row& row = rows[(size_t)r];
                    ImGui::PushID(r);
                    if (row.kind == R_HEAD_CURVE) {
                        ui::FontScope fs(ui::Font::CaptionBold);
                        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", "Curves");
                        ImGui::PopID();
                        continue;
                    }
                    if (row.kind == R_CURVE) {
                        if (ui::selectable_row("##r", pick_kind == PICK_CURVE && sel_curve == row.id)) {
                            mode = MODE_CURVES; /* a curve is edited with its tool */
                            curve_select(row.id, -1);
                        }
                        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && st->curve[row.id].n > 0) {
                            const FkstCurve& c = st->curve[row.id];
                            center_on_world(-1440.0f + 32.0f * c.p[c.n / 2][0], -1440.0f + 32.0f * c.p[c.n / 2][1]);
                        }
                        ImGui::SameLine();
                        float wl = ImGui::GetContentRegionAvail().x * 0.42f;
                        ui::text_fit("Curve " + std::to_string(row.id), wl);
                        ImGui::SameLine(0, ui::px(8));
                        ui::text_fit(curve_text(row.id) + ", " + std::to_string(st->curve[row.id].n) + " points", ImGui::GetContentRegionAvail().x, ui::pal().dim);
                        ImGui::PopID();
                        continue;
                    }
                    if (row.kind == R_HEAD_PLACE || row.kind == R_HEAD_BASE || row.kind == R_HEAD_BRIDGE) {
                        ui::FontScope fs(ui::Font::CaptionBold);
                        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", row.kind == R_HEAD_PLACE ? "Placements" : row.kind == R_HEAD_BASE ? "Bases" : "Bridges");
                        ImGui::PopID();
                        continue;
                    }
                    if (row.kind == R_BRIDGE) {
                        const FkstBridge& bb = coast_->b[row.id];
                        if (ui::selectable_row("##r", pick_kind == PICK_BRIDGE && pick_bridge == row.id)) {
                            pick(PICK_BRIDGE, row.id, false);
                        }
                        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            pick(PICK_BRIDGE, row.id, true);
                        }
                        ImGui::SameLine();
                        ui::text_fit("Bridge " + std::to_string(row.id + 1), ImGui::GetContentRegionAvail().x * 0.42f);
                        ImGui::SameLine(0, ui::px(8));
                        char note[64];
                        std::snprintf(note, sizeof note, bb.off ? "removed" : "cell %d, %d", bb.cx, bb.cz);
                        ui::text_fit(note, ImGui::GetContentRegionAvail().x, bb.off ? ui::pal().dim : (bb.warn ? ui::pal().warn : ui::pal().dim));
                        ImGui::PopID();
                        continue;
                    }
                    bool on = row.kind == R_PLACE   ? pick_kind == PICK_PIECE && sel_piece == row.id
                            : row.kind == R_BASE    ? pick_kind == PICK_BASE && sel_base == row.id
                            : row.kind == R_GROUP   ? pick_kind == PICK_GROUP && pick_group == row.id
                                                    : std::find(sel_props.begin(), sel_props.end(), row.id) != sel_props.end();
                    if (row.kind == R_PROP) {
                        ImGui::Indent(ui::px(18));
                    }
                    if (ui::selectable_row("##r", on)) {
                        pick(row.kind == R_PLACE ? PICK_PIECE : row.kind == R_BASE ? PICK_BASE : row.kind == R_GROUP ? PICK_GROUP : PICK_PROP, row.id, false);
                    }
                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        pick(row.kind == R_PLACE ? PICK_PIECE : row.kind == R_BASE ? PICK_BASE : row.kind == R_GROUP ? PICK_GROUP : PICK_PROP, row.id, true);
                    }
                    if (row.kind == R_PLACE && ImGui::IsItemHovered()) {
                        ui::tooltip(k_job_tip[row.id]);
                    }
                    ImGui::SameLine();
                    float wl = ImGui::GetContentRegionAvail().x * 0.42f;
                    if (row.kind == R_PLACE) {
                        bool dead = !retail && row.id >= 10 && row.id <= 17 && !st->base[row.id - 10].used;
                        bool dim = retail || dead || st->piece[row.id].kind == FKST_PIECE_NONE || st->piece[row.id].kind == FKST_PIECE_VANILLA ||
                                   fkst_piece_empty_gen(st.get(), row.id);
                        ui::text_fit(k_job[row.id], wl);
                        ImGui::SameLine(0, ui::px(8));
                        ui::text_fit(place_text(row.id) + (dead ? ", no base" : ""), ImGui::GetContentRegionAvail().x, dim ? ui::pal().dim : 0);
                    } else if (row.kind == R_BASE) {
                        ui::text_fit("Base " + std::to_string(row.id), wl);
                        ImGui::SameLine(0, ui::px(8));
                        ui::text_fit(base_name(row.id), ImGui::GetContentRegionAvail().x, shown()->base[row.id].used ? 0 : ui::pal().dim);
                    } else if (row.kind == R_GROUP) {
                        const s3d::PropGroup* g = pl->group(row.id);
                        ui::draw_icon(ImGui::GetWindowDrawList(), ui::Icon::ChevronDown, ImGui::GetCursorScreenPos(), ImGui::GetTextLineHeight(), ui::pal().dim);
                        ImGui::Dummy(ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
                        ImGui::SameLine(0, ui::px(4));
                        {
                            ui::FontScope fs(ui::Font::BodyBold);
                            ui::text_fit(g != nullptr ? s3d::PropsEdit::group_label(*g) : std::string("Group"), ImGui::GetContentRegionAvail().x * 0.6f);
                        }
                        auto it = prep.placement.find(row.id);
                        if (it != prep.placement.end()) {
                            ImGui::SameLine(0, ui::px(8));
                            ui::text_fit(it->second >= 0 ? "placement " + std::to_string(it->second) : std::string("left out"), ImGui::GetContentRegionAvail().x,
                                         ui::pal().dim);
                        }
                    } else {
                        const s3d::Prop* p = pl->prop(row.id);
                        ui::text_fit("Prop " + std::to_string(row.id), wl * 0.8f);
                        ImGui::SameLine(0, ui::px(8));
                        ui::FontScope fs(ui::Font::MonoCaption);
                        ui::text_fit(p != nullptr ? prop_text(*p) : std::string(), ImGui::GetContentRegionAvail().x, ui::pal().dim);
                    }
                    if (row.kind == R_PROP) {
                        ImGui::Unindent(ui::px(18));
                    }
                    ImGui::PopID();
                }
            }
        }
        ui::end_well();
    }
    ui::end_frame();
    outl_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}

/* The Inspector's Tool page: the tool and its options, the props' groups and brush, the map camera (3D) */
void StagesTab::page_tool(Context& ctx)
{
    const bool retail = ref_stage >= 0 && refst != nullptr;
    if (retail) {
        ui::status(ui::Status::Info, ("The game's stage " + std::to_string(ref_stage) + ": read only; props stay editable.").c_str());
    }
    frame_tool(ctx);
    if (props_mode()) {
        frame_props(ctx);
    }
    if (view_mode == 1) {
        frame_mapcam(ctx);
    }
}

/* The Inspector's Selected page */
void StagesTab::page_selected(Context& ctx)
{
    const bool retail = ref_stage >= 0 && refst != nullptr;
    if (retail && pick_kind != PICK_PROP && pick_kind != PICK_GROUP && pick_kind != PICK_NONE) {
        ui::status(ui::Status::Info, "The game's pieces, bases and terrain are locked; its props stay editable.");
        return;
    }
    switch (pick_kind) {
    case PICK_BASE:
        frame_base_sheet(ctx);
        break;
    case PICK_PIECE:
        frame_piece_sheet(ctx);
        break;
    case PICK_PROP:
        frame_selected_prop(ctx);
        break;
    case PICK_BRIDGE:
        frame_selected_bridge(ctx);
        break;
    case PICK_GROUP: {
        const s3d::PropsPlace* pl = props_refusal().empty() ? props_place(false) : nullptr;
        const s3d::PropGroup* g = pl != nullptr ? pl->group(pick_group) : nullptr;
        if (g == nullptr) {
            ui::empty_state("Nothing selected", "Click a group or a prop in the Scene list.");
            break;
        }
        std::string sub = s3d::PropsEdit::group_label(*g);
        if (begin_fold("Selected", &fold_selected, sub.c_str())) {
            int n = 0;
            for (const s3d::Prop& p : pl->props) {
                n += p.group == g->id ? 1 : 0;
            }
            auto it = prep.placement.find(g->id);
            if (ui::begin_props("##selgrp", 80)) {
                ui::prop("Props", "%d", n);
                ui::prop("Placement", "%s", it == prep.placement.end() ? "-" : it->second >= 0 ? std::to_string(it->second).c_str() : "left out");
                ui::end_props();
            }
            ui::rich("~~Its name, placement, times of day, fog and shadow are under **Tool**, Props.~~");
        }
        end_fold();
        break;
    }
    case PICK_MARKER:
        ui::rich("~~The map camera's point: drag it in the view, or set it under **Tool**, Map camera.~~");
        break;
    case PICK_CURVE:
        frame_curve_sheet(ctx);
        break;
    default:
        ui::empty_state("Nothing selected", "Click a base or a placement in the **Scene** list or a base on the map; in 3D, click a model (the Bases, "
                                            "Scenery and Props tools make theirs pickable).");
        break;
    }
}

/* The Inspector's Stage page: the stage's own settings and its bases */
void StagesTab::page_stage(Context& ctx)
{
    if (ref_stage >= 0 && refst != nullptr) {
        ui::status(ui::Status::Info, ("The game's stage " + std::to_string(ref_stage) + " is shown read only (Reference: none returns to your stage).").c_str());
        return;
    }
    if (ref_stage >= 0) {
        ui::status(ui::Status::Info, "A retail stage is shown on the map for reference; Reference: none returns to your stage.");
    }
    frame_stage(ctx);
    frame_coast(ctx);
    frame_base_list(ctx);
}

void StagesTab::draw_panel(Context& ctx)
{
    ctx_ = &ctx;
    if (!docks_loaded) {
        static const char* const pages[] = { "Tool", "Selected", "Stage" };
        docks.page_labels = pages;
        docks.page_count = 3;
        docks.load(ctx.setting("stages_docks"));
        docks.on_goto = [this](int n) { go_to(n); };
        docks_loaded = true;
    }
    const bool retail = ref_stage >= 0 && refst != nullptr;
    /* the 3D view's selection is what the Selected page shows (a pick there, a placed or scattered prop, a test hook's selection) */
    if (view_mode == 1 && (ed.picks != ed_picks_seen || !ed.sel.empty() || ed.marker_sel >= 0)) {
        ed_picks_seen = ed.picks;
        if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
            const s3d::Marker& m = ed.markers[(size_t)ed.marker_sel];
            if (m.kind == st3d::MK_BASE) {
                pick_kind = PICK_BASE, sel_base = m.id;
            } else {
                pick_kind = PICK_MARKER;
            }
        } else if (!ed.sel.empty() && ed.sel[0] >= 0 && ed.sel[0] < (int)ed.objs.size()) {
            int i = ed.sel[0];
            if (s3d::PropsEdit::is_prop(ed.objs[(size_t)i])) {
                pick_kind = PICK_PROP, pick_prop = ed.objs[(size_t)i].tag - s3d::kPropTag;
            } else if (i >= 10 && i <= 17) {
                pick_kind = PICK_BASE, sel_base = i - 10;
            } else if (i < FKST_PIECES) {
                pick_kind = PICK_PIECE, sel_piece = i;
            }
        }
    }
    /* the Checks list: the stage's checks and the props' */
    sync_checks();
    std::vector<ui::Problem> pr;
    go_list.clear();
    if (!retail && ref_stage < 0) {
        for (int i = 0; i < chk.n; i++) {
            const FkstIssue& is = chk.v[i];
            ui::Problem q;
            q.level = is.level == FKST_ISSUE_ERROR ? ui::Status::Error : is.level == FKST_ISSUE_WARN ? ui::Status::Warn : ui::Status::Info;
            q.text = is.text;
            q.can_go = is.base >= 0 || is.cx >= 0;
            GoTo g;
            g.issue = i, g.base = is.base, g.cx = is.cx, g.cz = is.cz;
            pr.push_back(q);
            go_list.push_back(g);
        }
    }
    if (props_refusal().empty() && props_place(false) != nullptr) {
        for (const auto& l : prep.lines) {
            ui::Problem q;
            q.level = l.level >= 2 ? ui::Status::Error : ui::Status::Warn;
            q.text = l.text;
            q.can_go = l.prop >= 0 || l.group >= 0;
            GoTo g;
            g.prop = l.prop, g.group = l.group;
            pr.push_back(q);
            go_list.push_back(g);
        }
    }
    docks.follow_picks(ed.picks + picks);
    docks.begin(pr);
    if (docks.left_begin()) {
        draw_scene(ctx);
    }
    docks.left_end();
    docks.bar(
        [&](float) {
            if (view_mode == 1) {
                ed.view_bar(ctx);
            } else {
                ImGui::AlignTextToFramePadding();
                ui::text_dim("%s", retail ? "The game's stage on the map, read only" : "The map: paint, drag bases, check the walk");
            }
        },
        retail ? "No problems with the props." : "The game can play this stage.", view_mode == 1 ? ed.view_bar_width(false) : 0.0f);
    /* the view: the map or the 3D view */
    ImGui::SetCursorScreenPos(docks.view_pos());
    ImVec2 vs = docks.view_size();
    ImGui::BeginChild("##stageview", vs, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!ref_msg.empty()) {
        ui::banner(ui::Status::Warn, "No reference", ref_msg);
    }
    ImVec2 a = ImGui::GetContentRegionAvail();
    if (view_mode == 0) {
        float foot = ImGui::GetTextLineHeightWithSpacing() * 1.2f;
        draw_map(ctx, ImVec2(a.x, a.y - foot));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ui::px(2));
        if (!last_hover.empty()) {
            ui::text_dim("%s", last_hover.c_str());
        } else {
            mapview::legend(ref_stage >= 0 && ref != nullptr ? ref.get() : view.get());
        }
    } else {
        draw_view3d(ctx, a);
    }
    ImGui::EndChild();
    /* Assets: the browser (3D) and the meters */
    std::vector<ui::Meter> ms;
    ed.budget_meter_item(ms);
    if (props_mode()) {
        s3d::PropsEdit::meter_items(prep, ms);
    }
    if (docks.tray_begin(ms)) {
        if (view_mode == 1) {
            ed.browser(ctx, ImVec2(0, 0));
        } else {
            ui::empty_state("Assets go into the 3D view", "Switch the toolbar's **View** to **3D** to put the disc's pieces into placements 1 to 8 "
                                                          "or to place props.");
        }
    }
    docks.tray_end();
    if (docks.right_begin()) {
        if (docks.page == ui::Docks::PageTool) {
            page_tool(ctx);
        } else if (docks.page == ui::Docks::PageSelected) {
            page_selected(ctx);
        } else {
            page_stage(ctx);
        }
    }
    docks.right_end();
    docks.end();
    if (docks.take_dirty()) {
        ctx.set_setting("stages_docks", docks.save());
    }
}

} // namespace

TK_REGISTER_TAB(StagesTab, 47);

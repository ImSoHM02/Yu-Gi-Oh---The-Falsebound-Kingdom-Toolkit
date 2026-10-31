/*
 * The Falsebound Kingdom Toolkit: the Scene tab. Monsters (and any other model of the catalogue) placed together, posed joint by joint on
 * top of any animation frame, in front of a colour, a gradient, an image or one of the game's own battle arenas and map stages with
 * their lights and fog; captures at the view's size or up to 8K, opaque or with a transparent background; scene files and pose presets.
 * README.md "Scene tab".
 *
 * Drawing goes through mv_stage.h (the game's HSD library, as the Model Viewer). Captures are drawn tile by tile into the corner of the
 * framebuffer and read back from the GPU (sc_readback.h); a transparent capture draws every tile twice, on black and on white, and
 * takes the alpha from the difference (exact for everything the game blends over the background).
 */
#include "tk_tab.h"
#include "tk_modelpane.h"
#include "tk_options.h"
#include "tk_ui.h"
#include "tk_viewer.h"

#include <imgui.h>

#include <aurora/aurora.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "sc_animenc.h"
#include "sc_doc.h"
#include "sc_ik.h"
#include "sc_image.h"
#include "sc_readback.h"

namespace tk {
namespace {

constexpr float kPi = 3.14159265358979f;

/* The view's overlay (joint dots, bones, rotation rings, IK handles) is part of the picture, not of the panels: fixed colours that read on
 * any background the scene has (a dark arena, a white backdrop), the same in both themes. X, Y and Z are red, green and blue as in every
 * 3D tool. */
namespace overlay {
const ImU32 bone = IM_COL32(255, 255, 255, 70);
const ImU32 joint = IM_COL32(120, 220, 255, 200);
const ImU32 joint_edited = IM_COL32(255, 120, 200, 230);
const ImU32 joint_selected = IM_COL32(255, 220, 60, 255);
const ImU32 joint_outline = IM_COL32(0, 0, 0, 160);
const ImU32 ik_target = IM_COL32(60, 230, 120, 255);
const ImU32 ik_pinned = IM_COL32(255, 90, 60, 255);
const ImU32 ik_line = IM_COL32(255, 255, 255, 120);
const ImU32 ik_pole = IM_COL32(200, 160, 255, 220);
const ImU32 axis[3] = { IM_COL32(240, 70, 70, 255), IM_COL32(70, 220, 90, 255), IM_COL32(80, 130, 255, 255) };
const ImU32 label = IM_COL32(255, 255, 255, 255);
} // namespace overlay
const MvJointEdit kIdentity{ { 0, 0, 0 }, { 1, 1, 1 } };
const char* const kTimeNames[3] = { "Day", "Evening", "Night" };

std::filesystem::path u8path(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string path_u8(const std::filesystem::path& p)
{
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

/* ---- the camera as the view sees it (for the overlay: joint dots, the rotation rings) ------------------------------------------ */

struct ViewProj {
    float eye[3]{}, V[12]{};   /* view matrix, row-major 3x4 (MTXLookAt) */
    float p00 = 1, p11 = 1;    /* perspective scale */
    float vx = 0, vy = 0, vw = 1, vh = 1;
    bool ok = false;

    bool project(const float p[3], float& sx, float& sy) const
    {
        float x = V[0] * p[0] + V[1] * p[1] + V[2] * p[2] + V[3];
        float y = V[4] * p[0] + V[5] * p[1] + V[6] * p[2] + V[7];
        float z = V[8] * p[0] + V[9] * p[1] + V[10] * p[2] + V[11];

        if (!ok || z > -1e-4f) {
            return false;
        }
        float nx = p00 * x / -z, ny = p11 * y / -z;
        sx = vx + (nx + 1.0f) * 0.5f * vw;
        sy = vy + (1.0f - ny) * 0.5f * vh;
        return true;
    }
};

void orbit_eye(const SceneSettings& s, float eye[3])
{
    float cp = std::cos(s.pitch), sp = std::sin(s.pitch);

    eye[0] = s.target[0] + s.dist * cp * std::sin(s.yaw);
    eye[1] = s.target[1] + s.dist * sp;
    eye[2] = s.target[2] + s.dist * cp * std::cos(s.yaw);
}

void normalize(float v[3])
{
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

    if (l > 1e-12f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
}

ViewProj make_viewproj(const SceneSettings& s, float vx, float vy, float vw, float vh)
{
    ViewProj v;
    float z[3], x[3], y[3];
    const float up[3] = { 0, 1, 0 };

    orbit_eye(s, v.eye);
    for (int i = 0; i < 3; i++) {
        z[i] = v.eye[i] - s.target[i];
    }
    normalize(z);
    x[0] = up[1] * z[2] - up[2] * z[1];
    x[1] = up[2] * z[0] - up[0] * z[2];
    x[2] = up[0] * z[1] - up[1] * z[0];
    normalize(x);
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    const float* rows[3] = { x, y, z };
    for (int r = 0; r < 3; r++) {
        v.V[r * 4 + 0] = rows[r][0];
        v.V[r * 4 + 1] = rows[r][1];
        v.V[r * 4 + 2] = rows[r][2];
        v.V[r * 4 + 3] = -(rows[r][0] * v.eye[0] + rows[r][1] * v.eye[1] + rows[r][2] * v.eye[2]);
    }
    v.p11 = 1.0f / std::tan(s.fov * 0.5f * kPi / 180.0f);
    v.p00 = v.p11 / (vw / std::max(1.0f, vh));
    v.vx = vx;
    v.vy = vy;
    v.vw = vw;
    v.vh = vh;
    v.ok = vw > 0 && vh > 0;
    return v;
}

/* ---- captures ---------------------------------------------------------------------------------------------------------------- */

struct Capture {
    bool running = false;
    int W = 0, H = 0;
    bool transparent = false;
    std::string path;
    int T = 0, nx = 0, ny = 0;
    int tile = 0, phase = 0;     /* phase 0: black (or the background), 1: white */
    bool requested = false;
    int req_w = 0, req_h = 0;
    std::vector<uint8_t> a, b;   /* W * H * 3: the background (or black) pass, the white pass */
    int frames = 0;
    int waited = 0;              /* steps the read in flight has taken (the time-out is per read, not per capture) */
    int warmup = 0;
    bool cli = false;            /* --scene-capture: exit when done */
    std::string last_msg;
    int done_count = 0;
    bool last_ok = false;
    /* animated captures: every frame is drawn tile by tile like a still, then handed to the writer */
    bool anim = false;
    int nframes = 0, frame = 0;
    int cancel_at = -1;          /* test hook: cancel when this frame is reached */
    bool cancel = false;
    std::shared_ptr<AnimWriter> writer;
    std::vector<uint8_t> rgba;
    double t0 = 0;
};

/* What an animated capture changes and puts back afterwards. */
struct AnimSaved {
    std::vector<float> frames;
    std::vector<bool> playing;
    float yaw = 0, scenery_time = 0;
};

/* The RGBA picture of a capture: opaque, or for a transparent capture from its pass on black (a) and on white (b): over black the
 * colour is premultiplied P, over white P + T, T being what lets the background through. */
void assemble_rgba(const Capture& c, uint8_t* rgba)
{
    for (size_t i = 0; i < (size_t)c.W * c.H; i++) {
        const uint8_t* a = &c.a[i * 3];
        uint8_t* o = &rgba[i * 4];

        if (!c.transparent) {
            o[0] = a[0];
            o[1] = a[1];
            o[2] = a[2];
            o[3] = 255;
            continue;
        }
        const uint8_t* b = &c.b[i * 3];
        int t = 0;
        for (int k = 0; k < 3; k++) {
            t += std::max(0, (int)b[k] - (int)a[k]);
        }
        int alpha = 255 - (t + 1) / 3;
        o[3] = (uint8_t)std::max(0, std::min(255, alpha));
        for (int k = 0; k < 3; k++) {
            o[k] = alpha <= 0 ? 0 : (uint8_t)std::min(255, (a[k] * 255 + alpha / 2) / alpha);
        }
    }
}

void ctrace(const char* fmt, ...)
{
    static const bool on = std::getenv("SCENE_TRACE") != nullptr;
    va_list ap;

    if (!on) {
        return;
    }
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::fflush(stdout);
}

std::string fmt_size(int w, int h)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%dx%d", w, h);
    return b;
}

class SceneTab : public Tab {
public:
    const char* id() const override { return "scene"; }
    const char* title() const override { return "Scene"; }
    bool wants_viewport() const override { return true; }
    bool full_body() const override { return true; }
    bool idle() const override { return !cap.running && !write_running && mouse_q.empty() && !mouse.busy(); }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void view_menu(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    void draw_viewport_ui(Context& ctx) override;
    void render(Context& ctx, int x, int y, int w, int h) override;
    void frame(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    bool navigate(Context& ctx, const std::string& target) override;

private:
    SceneSettings S;
    std::vector<SceneObject> objs;
    int sel = -1;
    int sel_joint = -1;
    bool show_joints = true;
    bool show_rings = true;
    bool scroll_joint = false;           /* the joint list scrolls to a joint picked in the view */
    std::string scene_path;
    bool dirty = false;
    double last_time = 0;
    bool posed_this_frame = false;

    /* environment (arena / stage) */
    MvEnvDef envdef{};
    int env_kind = -1, env_index = -1;   /* what `scenery` holds */
    std::vector<MvModel*> scenery;       /* 20, NULL where unused */
    float scenery_time = 0;
    std::string env_msg;

    /* background image */
    MvBackdrop* backdrop = nullptr;
    std::string backdrop_path;
    std::string bg_msg;

    /* adding */
    bool add_open = false;
    int add_group = 0;
    char add_filter[64] = "";

    /* presets */
    char preset_name[64] = "";
    std::vector<std::string> presets;
    int presets_for = -1;                /* the object index the list was made for */
    std::string preset_key;

    /* overlay */
    ViewProj vp;
    std::vector<float> worlds;           /* joint worlds of the selected object (16 per joint) */
    int drag_axis = -1;
    float drag_a0 = 0, drag_cx = 0, drag_cy = 0, drag_sign = 1;
    MvJointEdit drag_e0{};
    float last_deg = 0;
    bool cam_drag = false;

    /* capture */
    Capture cap;
    bool write_running = false;
    char cap_path[512] = "";
    int force_tile = 0;                  /* test hook scene.tilesize */

    /* --scene / --scene-capture / --scene-anim */
    bool cli_loaded = false, cli_started = false;

    /* animated captures */
    AnimSaved anim_saved;
    int anim_cancel_at = -1;             /* test hook scene.cancelat */
    std::string anim_msg;

    /* IK */
    bool ik_drag = false;
    float ik_drag_depth = 0;
    IkResult ik_last;
    bool show_move = false;              /* the joint list's Move field */

    Context* ctx_ = nullptr;
    std::deque<std::function<void()>> mouse_q; /* test hook scene.ringdrag */
    /* the view's mouse: ImGui's, or a test's stand-in (scene.ringdrag, scene.ikdrag) */
    bool tm_on = false, tm_down = false, tm_prev = false, tm_clicked = false;
    ImVec2 tm_pos;
    ImVec2 mpos() const { return tm_on ? tm_pos : ImGui::GetIO().MousePos; }
    bool mdown() const { return tm_on ? tm_down : ImGui::IsMouseDown(ImGuiMouseButton_Left); }
    bool mclicked() const { return tm_on ? tm_clicked : ImGui::IsMouseClicked(ImGuiMouseButton_Left); }
    bool mcaptured() const { return tm_on ? false : !hole.mouse(); }

    /* layout: the left column (a splitter; setting scene_list_w), the view's hole, the folds of the right column */
    ViewHole hole;
    float list_w = 0;
    bool fold_obj = true, fold_joint = true, fold_ik = true, fold_presets = false, fold_bg = true, fold_lights = false, fold_cam = false,
         fold_cap = true, fold_anim = true, fold_expr = false;
    MouseScript mouse;                   /* test hooks viewdrag / viewwheel / viewclickjoint: real mouse events */
    float cam_mark[6] = {};

    /* objects */
    int find_entry_index(Context& ctx, int group, int id) const;
    void load_object(Context& ctx, SceneObject& o);
    void free_models();
    void add_object(Context& ctx, int group, int id, int set, float frame);
    void duplicate_selected();
    void delete_selected();
    void select(int i);
    float object_radius(const SceneObject& o) const;
    void object_center(const SceneObject& o, float c[3]) const;

    /* environment */
    void ensure_env(Context& ctx);
    void free_scenery();
    bool any_fog_placement() const;

    /* posing */
    void update_poses(float dt);
    void update_worlds();
    void reset_joint(int j);
    void reset_all_joints();
    void rotate_joint_about(int axis, float deg, const MvJointEdit& from);
    /* IK */
    IkPoseFn pose_fn(SceneObject& o);
    IkResult solve_chain(SceneObject& o, IkChain& c);
    bool add_chain(SceneObject& o, int end);
    void ik_ui(SceneObject& o);
    bool ik_input();
    bool pin_solves(SceneObject& o);

    /* camera */
    void frame_all();
    bool frame_fit(float aspect);
    bool pending_frame_fit = false;      /* the scene asks to be framed (frame_all_on_open) once its models are loaded */
    void frame_env();
    void camera_input(float x, float y, float w, float h);
    bool overlay_input();
    int pick_joint(float mx, float my, float radius) const;
    int pick_ring(float mx, float my, float& angle) const;
    void ring_points(int axis, std::vector<ImVec2>& pts, bool& front) const;
    bool joint_frame(int j, float pos[3], float axes[3][3]) const;

    /* drawing */
    void draw_scene(int vp_x, int vp_y, int full_w, int full_h, int tile_x, int tile_y, int tile_w, int tile_h, bool native, int bg_mode);

    /* files */
    void new_scene();
    bool open_scene(Context& ctx, const std::string& path);
    bool save_scene(Context& ctx, const std::string& path);
    void save_as(Context& ctx);
    void set_bg_image(Context& ctx, const std::string& path);
    std::string preset_dir(Context& ctx, const SceneObject& o) const;
    void refresh_presets(Context& ctx);
    bool save_preset(Context& ctx, const std::string& name);
    bool apply_preset(Context& ctx, const std::string& name);

    /* capture */
    bool start_capture(Context& ctx, const std::string& path, int w, int h, bool transparent, bool cli);
    void capture_step(Context& ctx);
    void capture_failed(Context& ctx, const std::string& why);
    void finish_capture(Context& ctx);
    void capture_dialog(Context& ctx);
    int anim_plan(std::string& why) const;
    bool start_anim(Context& ctx, const std::string& path, int w, int h, bool transparent, bool cli);
    void anim_apply_frame(int k);
    void anim_restore();
    void anim_dialog(Context& ctx);
    void anim_ui(Context& ctx);

    /* panel */
    void objects_ui(Context& ctx);
    void joints_ui(Context& ctx);
    void object_ui(Context& ctx);
    void joint_ui(Context& ctx);
    void presets_ui(Context& ctx);
    void draw_side(Context& ctx);
    void background_ui(Context& ctx);
    void lights_ui();
    void camera_ui();
    void capture_ui(Context& ctx);
    void add_popup(Context& ctx);

    SceneObject* cur() { return sel >= 0 && sel < (int)objs.size() ? &objs[(size_t)sel] : nullptr; }
    const SceneObject* cur() const { return sel >= 0 && sel < (int)objs.size() ? &objs[(size_t)sel] : nullptr; }
};

/* ---- objects ----------------------------------------------------------------------------------------------------------------- */

int SceneTab::find_entry_index(Context& ctx, int group, int id) const
{
    const MvCatalog* c = ctx.has_disc() ? ctx.disc().cat : nullptr;

    for (int i = 0; c != nullptr && i < c->n; i++) {
        if (c->e[i].kind == MV_KIND_MODEL && c->e[i].group == group && c->e[i].id == id) {
            return i;
        }
    }
    return -1;
}

void SceneTab::load_object(Context& ctx, SceneObject& o)
{
    if (o.model != nullptr || !ctx.has_disc() || ctx.engine_busy()) {
        return;
    }
    int e = find_entry_index(ctx, o.group, o.id);
    char err[200] = "";

    o.load_failed = true;
    if (e < 0) {
        o.label = "(group " + std::to_string(o.group) + " id " + std::to_string(o.id) + ": not on this disc)";
        return;
    }
    const MvEntry& en = ctx.disc().cat->e[e];
    MvModel* m = mv_model_load(ctx.disc().mv, &en, err, sizeof(err));

    o.label = en.label;
    if (m == nullptr) {
        ctx.log(Level::Error, "[scene] cannot load %s: %s", en.label, err);
        return;
    }
    if (!mv_model_build(m)) {
        ctx.log(Level::Warn, "[scene] %s has no joint tree to draw", en.label);
    }
    o.model = m;
    o.load_failed = false;
    o.edits.resize((size_t)mv_model_joint_count(m), kIdentity);
    int lens[MV_MAX_SETS];
    mv_model_anim_lengths(m, lens);
    if (o.set >= MV_MAX_SETS || (o.set >= 0 && lens[o.set] <= 0)) {
        o.set = -1;
    }
}

void SceneTab::free_models()
{
    for (SceneObject& o : objs) {
        if (o.model != nullptr) {
            mv_model_free(o.model);
            o.model = nullptr;
        }
    }
    free_scenery();
}

float SceneTab::object_radius(const SceneObject& o) const
{
    if (o.model == nullptr) {
        return 50.0f;
    }
    const MvModelInfo* in = mv_model_info(o.model);
    float dx = in->bmax[0] - in->bmin[0], dy = in->bmax[1] - in->bmin[1], dz = in->bmax[2] - in->bmin[2];
    float r = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) * o.scale;

    return r < 1.0f ? 50.0f : r;
}

void SceneTab::add_object(Context& ctx, int group, int id, int set, float frame)
{
    SceneObject o;

    o.group = group;
    o.id = id;
    o.set = set;
    o.frame = frame;
    load_object(ctx, o);
    if (o.model == nullptr) {
        ctx.log(Level::Error, "[scene] nothing to add: %s", o.label.c_str());
        return;
    }
    if (set == -2) { /* the first animation set, as the Model Viewer picks it */
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(o.model, lens);
        o.set = -1;
        for (int i = 0; i < MV_MAX_SETS; i++) {
            if (lens[i] > 0) {
                o.set = i;
                break;
            }
        }
        o.frame = 0;
    }
    /* beside the others, in a row along x */
    if (!objs.empty()) {
        float maxx = -1e30f, r = object_radius(o);
        for (const SceneObject& b : objs) {
            maxx = std::max(maxx, b.pos[0] + object_radius(b));
        }
        o.pos[0] = maxx + r;
    }
    objs.push_back(std::move(o));
    select((int)objs.size() - 1);
    dirty = true;
    ctx.log(Level::Info, "[scene] added %s", objs.back().label.c_str());
    if (objs.size() == 1) {
        update_poses(0);
        frame_all();
    }
}

void SceneTab::duplicate_selected()
{
    SceneObject* o = cur();

    if (o == nullptr || ctx_ == nullptr) {
        return;
    }
    SceneObject c = *o;
    c.model = nullptr;
    c.pos[0] += object_radius(*o) * 1.5f;
    load_object(*ctx_, c);
    objs.push_back(std::move(c));
    select((int)objs.size() - 1);
    dirty = true;
}

void SceneTab::delete_selected()
{
    if (cur() == nullptr) {
        return;
    }
    if (objs[(size_t)sel].model != nullptr) {
        mv_model_free(objs[(size_t)sel].model);
    }
    objs.erase(objs.begin() + sel);
    select(std::min(sel, (int)objs.size() - 1));
    dirty = true;
}

void SceneTab::select(int i)
{
    if (i != sel) {
        sel_joint = -1;
        drag_axis = -1;
    }
    sel = i;
    presets_for = -2;
}

/* ---- environment ------------------------------------------------------------------------------------------------------------- */

void SceneTab::free_scenery()
{
    for (MvModel*& m : scenery) {
        if (m != nullptr) {
            mv_model_free(m);
            m = nullptr;
        }
    }
    scenery.clear();
    env_kind = env_index = -1;
}

void SceneTab::ensure_env(Context& ctx)
{
    int kind = S.bg == BG_ARENA ? 0 : S.bg == BG_STAGE ? 1 : -1;
    int index = kind == 0 ? S.arena : S.stage;

    if (kind < 0 || !ctx.has_disc() || ctx.engine_busy()) {
        return;
    }
    if (kind == env_kind && index == env_index) {
        return;
    }
    free_scenery();
    env_kind = kind;
    env_index = index;
    scenery.assign(20, nullptr);
    if (!mv_env_read(ctx.disc().mv, kind, index, &envdef)) {
        env_msg = "the table could not be read from main.dol";
        return;
    }
    int loaded = 0;
    for (int k = 0; k < 20; k++) {
        if (envdef.place[k].model_id >= 0x270F) {
            continue;
        }
        int e = find_entry_index(ctx, kind == 0 ? 2 : 3, index * 100 + k);
        char err[200] = "";

        if (e < 0) {
            continue;
        }
        MvModel* m = mv_model_load(ctx.disc().mv, &ctx.disc().cat->e[e], err, sizeof(err));
        if (m == nullptr) {
            ctx.log(Level::Warn, "[scene] scenery piece %d: %s", k, err);
            continue;
        }
        mv_model_build(m);
        float s1[3] = { 1, 1, 1 };
        mv_model_set_transform(m, envdef.place[k].pos, envdef.place[k].rot_deg, s1);
        scenery[(size_t)k] = m;
        loaded++;
    }
    char b[200];
    int placed = 0, lights = 0;
    for (int k = 0; k < 20; k++) {
        placed += envdef.place[k].model_id < 0x270F;
    }
    for (int t = 0; t < 3; t++) {
        for (const MvEnvLight& l : envdef.env[t].light) {
            lights += l.type != 0;
        }
    }
    if (placed == 0 && lights == 0) {
        /* arena 19: its table entry places nothing and has no lights or fog, and its model file (Model/BATTLE19.MRG) is empty */
        std::snprintf(b, sizeof(b), "Nothing to show: this %s places no scenery and has no lights or fog in the game's data.", kind == 0 ? "arena" : "stage");
    } else {
        std::snprintf(b, sizeof(b), "%d scenery pieces", loaded);
    }
    env_msg = b;
}

bool SceneTab::any_fog_placement() const
{
    for (size_t k = 0; k < scenery.size(); k++) {
        const MvPlacement& p = envdef.place[k];
        int sh = p.shown[S.time];

        if (scenery[k] != nullptr && (sh == 1 || (sh == 2 && S.rare)) && p.fog[S.time]) {
            return true;
        }
    }
    return false;
}

/* ---- posing ------------------------------------------------------------------------------------------------------------------ */

void SceneTab::update_poses(float dt)
{
    for (SceneObject& o : objs) {
        if (o.model == nullptr) {
            continue;
        }
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(o.model, lens);
        if (o.set >= 0 && o.set < MV_MAX_SETS && lens[o.set] > 0) {
            if (o.playing) {
                o.frame += dt * 30.0f * o.speed;
                if (o.frame > (float)lens[o.set]) {
                    o.frame = std::fmod(o.frame, (float)lens[o.set]);
                }
            }
            o.frame = std::max(0.0f, std::min(o.frame, (float)lens[o.set]));
        }
        float rot[3] = { o.rot[0], o.rot[1], o.rot[2] }, sc[3] = { o.scale, o.scale, o.scale };
        mv_model_set_transform(o.model, o.pos, rot, sc);
        mv_model_set_keep_held(o.model, o.keep_held ? 1 : 0);
        if (o.edits.size() < (size_t)mv_model_joint_count(o.model)) {
            o.edits.resize((size_t)mv_model_joint_count(o.model), kIdentity);
        }
        mv_model_apply_pose(o.model, o.set, o.frame, o.edits.empty() ? nullptr : o.edits.data());
        if (!o.ik.empty()) {
            pin_solves(o);
        }
    }
    if (S.animate_scenery) {
        scenery_time += dt * 30.0f;
    }
    for (MvModel* m : scenery) {
        if (m == nullptr) {
            continue;
        }
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(m, lens);
        mv_model_apply_pose(m, lens[0] > 0 ? 0 : -1, lens[0] > 0 ? std::fmod(scenery_time, (float)lens[0]) : 0.0f, nullptr);
    }
    update_worlds();
}

void SceneTab::update_worlds()
{
    const SceneObject* o = cur();

    worlds.clear();
    if (o == nullptr || o->model == nullptr) {
        return;
    }
    worlds.resize((size_t)mv_model_joint_count(o->model) * 16);
    if (worlds.empty() || !mv_model_joint_worlds(o->model, worlds.data())) {
        worlds.clear();
    }
}

void SceneTab::reset_joint(int j)
{
    SceneObject* o = cur();

    if (o != nullptr && j >= 0 && j < (int)o->edits.size()) {
        o->edits[(size_t)j] = kIdentity;
        dirty = true;
    }
}

void SceneTab::reset_all_joints()
{
    SceneObject* o = cur();

    if (o != nullptr) {
        std::fill(o->edits.begin(), o->edits.end(), kIdentity);
        dirty = true;
    }
}

/* The edit after turning the joint by `deg` about its own axis `axis` (0 x, 1 y, 2 z) from the edit `from`: local = pose * E, so a turn
 * about the joint's current axis is E * R(axis). */
void SceneTab::rotate_joint_about(int axis, float deg, const MvJointEdit& from)
{
    SceneObject* o = cur();

    if (o == nullptr || sel_joint < 0 || sel_joint >= (int)o->edits.size()) {
        return;
    }
    float e[9], r[9], out[9], ax[3] = { 0, 0, 0 };

    ax[axis] = 1.0f;
    mv_euler_to_mtx(from.rot, e);
    mv_axis_angle_mtx(ax, deg, r);
    mv_mtx3_mul(e, r, out);
    MvJointEdit n = from;
    mv_mtx_to_euler(out, n.rot);
    for (float& v : n.rot) {
        if (std::fabs(v) < 1e-4f) {
            v = 0.0f;
        }
    }
    o->edits[(size_t)sel_joint] = n;
    dirty = true;
}

/* ---- camera ------------------------------------------------------------------------------------------------------------------ */

void SceneTab::frame_all()
{
    float bmin[3] = { 1e30f, 1e30f, 1e30f }, bmax[3] = { -1e30f, -1e30f, -1e30f };
    bool any = false;

    for (SceneObject& o : objs) {
        if (o.model == nullptr || !o.visible) {
            continue;
        }
        /* the geometry's box (of the file's pose) around the object's place; the joints of a pose are a poor box (a model's root joint
         * often sits on the ground far from the body) */
        const MvModelInfo* in = mv_model_info(o.model);
        float r = object_radius(o) * 0.5f;
        for (int k = 0; k < 3; k++) {
            float c = o.pos[k] + (in->bmin[k] + in->bmax[k]) * 0.5f * o.scale;
            bmin[k] = std::min(bmin[k], c - r);
            bmax[k] = std::max(bmax[k], c + r);
        }
        any = true;
    }
    if (!any) {
        S.target[0] = S.target[1] = S.target[2] = 0;
        S.dist = 300.0f;
        return;
    }
    float dx = bmax[0] - bmin[0], dy = bmax[1] - bmin[1], dz = bmax[2] - bmin[2];
    float r = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
    for (int k = 0; k < 3; k++) {
        S.target[k] = (bmin[k] + bmax[k]) * 0.5f;
    }
    S.dist = std::max(1.0f, r * 2.4f);
}

/* Frames every visible model for a picture of the given aspect (width / height): the camera keeps its direction and field of view
 * and moves so that a sphere around the models (their geometry's box in the file's pose, turned, scaled and placed like the object,
 * and the joints of the current pose) fits the picture. Returns false when no model is visible. */
bool SceneTab::frame_fit(float aspect)
{
    std::vector<std::array<float, 3>> pts;

    for (SceneObject& o : objs) {
        if (o.model == nullptr || !o.visible) {
            continue;
        }
        const MvModelInfo* in = mv_model_info(o.model);
        float r[9];
        mv_euler_to_mtx(o.rot, r);
        for (int c = 0; c < 8; c++) {
            float l[3] = { (c & 1 ? in->bmax[0] : in->bmin[0]) * o.scale, (c & 2 ? in->bmax[1] : in->bmin[1]) * o.scale,
                           (c & 4 ? in->bmax[2] : in->bmin[2]) * o.scale };
            std::array<float, 3> p;
            for (int k = 0; k < 3; k++) {
                p[(size_t)k] = o.pos[k] + r[k * 3 + 0] * l[0] + r[k * 3 + 1] * l[1] + r[k * 3 + 2] * l[2];
            }
            pts.push_back(p);
        }
        int n = mv_model_joint_count(o.model);
        if (n > 0) {
            std::vector<float> w((size_t)n * 16);
            if (mv_model_joint_worlds(o.model, w.data())) {
                for (int j = 0; j < n; j++) {
                    const float* t = &w[(size_t)j * 16 + 12];
                    if (std::isfinite(t[0]) && std::isfinite(t[1]) && std::isfinite(t[2])) {
                        pts.push_back({ t[0], t[1], t[2] });
                    }
                }
            }
        }
    }
    if (pts.empty()) {
        return false;
    }
    float bmin[3] = { 1e30f, 1e30f, 1e30f }, bmax[3] = { -1e30f, -1e30f, -1e30f };
    for (auto& p : pts) {
        for (int k = 0; k < 3; k++) {
            bmin[k] = std::min(bmin[k], p[(size_t)k]);
            bmax[k] = std::max(bmax[k], p[(size_t)k]);
        }
    }
    float c[3];
    for (int k = 0; k < 3; k++) {
        c[k] = (bmin[k] + bmax[k]) * 0.5f;
    }
    /* the camera looks at the middle from its own direction; the distance is the smallest that keeps every point inside the frustum
     * (a point at offset q from the middle needs |q.right| <= depth * tan(half width) and |q.up| <= depth * tan(half height), with
     * depth = distance + q.forward), with a small margin */
    float tv = std::tan(S.fov * 0.5f * kPi / 180.0f), th = tv * std::max(0.05f, aspect);
    float eye_dir[3] = { std::cos(S.pitch) * std::sin(S.yaw), std::sin(S.pitch), std::cos(S.pitch) * std::cos(S.yaw) }; /* target -> eye */
    float fwd[3] = { -eye_dir[0], -eye_dir[1], -eye_dir[2] };
    float right[3] = { fwd[2], 0.0f, -fwd[0] }; /* fwd x up(0,1,0) */
    normalize(right);
    float up[3] = { right[1] * fwd[2] - right[2] * fwd[1], right[2] * fwd[0] - right[0] * fwd[2], right[0] * fwd[1] - right[1] * fwd[0] };
    float d = 1.0f;
    for (auto& p : pts) {
        float q[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] };
        float x = q[0] * right[0] + q[1] * right[1] + q[2] * right[2];
        float y = q[0] * up[0] + q[1] * up[1] + q[2] * up[2];
        float z = q[0] * fwd[0] + q[1] * fwd[1] + q[2] * fwd[2];
        d = std::max(d, std::max(std::fabs(x) / th, std::fabs(y) / tv) - z);
    }
    std::memcpy(S.target, c, sizeof(c));
    S.dist = d * 1.06f;
    return true;
}

/* The middle of an arena (where the battle's camera looks: 0, 15, 0) or the pieces of a stage that are not its sky. */
void SceneTab::frame_env()
{
    if (env_kind == 0) {
        S.target[0] = 0;
        S.target[1] = 30;
        S.target[2] = 0;
        S.dist = 380;
        S.pitch = 0.2f;
        return;
    }
    float bmin[3] = { 1e30f, 1e30f, 1e30f }, bmax[3] = { -1e30f, -1e30f, -1e30f };
    bool any = false;
    for (size_t k = 0; k < scenery.size(); k++) {
        if (scenery[k] == nullptr || envdef.place[k].shown[S.time] == 0) {
            continue;
        }
        const MvModelInfo* in = mv_model_info(scenery[k]);
        if (in->bmax[0] - in->bmin[0] > 3000.0f) {
            continue; /* a sky or a far backdrop */
        }
        for (int i = 0; i < 3; i++) {
            bmin[i] = std::min(bmin[i], in->bmin[i] + envdef.place[k].pos[i]);
            bmax[i] = std::max(bmax[i], in->bmax[i] + envdef.place[k].pos[i]);
        }
        any = true;
    }
    if (!any) {
        return;
    }
    float dx = bmax[0] - bmin[0], dy = bmax[1] - bmin[1], dz = bmax[2] - bmin[2];
    for (int i = 0; i < 3; i++) {
        S.target[i] = (bmin[i] + bmax[i]) * 0.5f;
    }
    S.dist = std::max(50.0f, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) * 2.0f);
    S.pitch = 0.6f;
}

void SceneTab::camera_input(float x, float y, float w, float h)
{
    ImGuiIO& io = ImGui::GetIO();
    bool inside = io.MousePos.x >= x && io.MousePos.y >= y && io.MousePos.x < x + w && io.MousePos.y < y + h;

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        cam_drag = false;
    }
    if (!hole.mouse() && !cam_drag) {
        return;
    }
    if (!inside && !cam_drag) {
        return;
    }
    if ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) && inside) {
        cam_drag = true;
    }
    if (!cam_drag && io.MouseWheel == 0.0f) {
        return;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        S.yaw -= io.MouseDelta.x * 0.01f;
        S.pitch = std::max(-1.5f, std::min(1.5f, S.pitch + io.MouseDelta.y * 0.01f));
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        float k = S.dist * 0.0015f;
        float right[3] = { std::cos(S.yaw), 0.0f, -std::sin(S.yaw) };

        S.target[0] -= right[0] * io.MouseDelta.x * k;
        S.target[2] -= right[2] * io.MouseDelta.x * k;
        S.target[1] += io.MouseDelta.y * k;
    }
    if (inside && io.MouseWheel != 0.0f) {
        S.dist = std::max(1.0f, S.dist * std::pow(0.9f, io.MouseWheel));
    }
}

bool SceneTab::joint_frame(int j, float pos[3], float axes[3][3]) const
{
    if (j < 0 || (size_t)(j + 1) * 16 > worlds.size()) {
        return false;
    }
    const float* m = &worlds[(size_t)j * 16];
    for (int k = 0; k < 3; k++) {
        pos[k] = m[12 + k];
        for (int c = 0; c < 3; c++) {
            axes[k][c] = m[k * 4 + c];
        }
        normalize(axes[k]);
    }
    return std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]);
}

/* The ring of `axis` around the selected joint: points on screen; `front` = the axis points towards the camera. */
void SceneTab::ring_points(int axis, std::vector<ImVec2>& pts, bool& front) const
{
    float p[3], ax[3][3];

    pts.clear();
    front = true;
    if (!joint_frame(sel_joint, p, ax)) {
        return;
    }
    float to_eye[3] = { vp.eye[0] - p[0], vp.eye[1] - p[1], vp.eye[2] - p[2] };
    float d = std::sqrt(to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] + to_eye[2] * to_eye[2]);
    float r = d * 0.12f;
    const float* u = ax[(axis + 1) % 3];
    const float* v = ax[(axis + 2) % 3];

    front = ax[axis][0] * to_eye[0] + ax[axis][1] * to_eye[1] + ax[axis][2] * to_eye[2] >= 0.0f;
    for (int i = 0; i <= 48; i++) {
        float t = (float)i / 48.0f * 2.0f * kPi, q[3], sx, sy;

        for (int k = 0; k < 3; k++) {
            q[k] = p[k] + r * (std::cos(t) * u[k] + std::sin(t) * v[k]);
        }
        if (vp.project(q, sx, sy)) {
            pts.push_back(ImVec2(sx, sy));
        }
    }
}

int SceneTab::pick_ring(float mx, float my, float& angle) const
{
    int best = -1;
    float bd = 7.0f;

    for (int a = 0; a < 3; a++) {
        std::vector<ImVec2> pts;
        bool front;

        ring_points(a, pts, front);
        for (size_t i = 0; i + 1 < pts.size(); i++) {
            ImVec2 p0 = pts[i], p1 = pts[i + 1];
            float ex = p1.x - p0.x, ey = p1.y - p0.y, l2 = ex * ex + ey * ey;
            float t = l2 > 0 ? std::max(0.0f, std::min(1.0f, ((mx - p0.x) * ex + (my - p0.y) * ey) / l2)) : 0.0f;
            float dx = p0.x + t * ex - mx, dy = p0.y + t * ey - my, d = std::sqrt(dx * dx + dy * dy);

            if (d < bd) {
                bd = d;
                best = a;
            }
        }
    }
    float p[3], ax[3][3], cx, cy;
    if (best >= 0 && joint_frame(sel_joint, p, ax) && vp.project(p, cx, cy)) {
        angle = std::atan2(my - cy, mx - cx);
    }
    return best;
}

int SceneTab::pick_joint(float mx, float my, float radius) const
{
    const SceneObject* o = cur();
    int best = -1;
    float bd = radius;

    if (o == nullptr || o->model == nullptr) {
        return -1;
    }
    for (int j = 0; (size_t)(j + 1) * 16 <= worlds.size(); j++) {
        float sx, sy;

        if (!mv_model_joint_editable(o->model, j) || !vp.project(&worlds[(size_t)j * 16 + 12], sx, sy)) {
            continue;
        }
        float d = std::sqrt((sx - mx) * (sx - mx) + (sy - my) * (sy - my));
        if (d < bd) {
            bd = d;
            best = j;
        }
    }
    return best;
}

/* Mouse on the view for the rings and the joint dots. True when it took the mouse (the camera leaves it alone). */
bool SceneTab::overlay_input()
{
    ImGuiIO& io = ImGui::GetIO();
    bool inside = mpos().x >= vp.vx && mpos().y >= vp.vy && mpos().x < vp.vx + vp.vw && mpos().y < vp.vy + vp.vh;
    SceneObject* o = cur();

    if (drag_axis >= 0) {
        if (!mdown() || o == nullptr) {
            drag_axis = -1;
            return true;
        }
        float a = std::atan2(mpos().y - drag_cy, mpos().x - drag_cx);
        float d = a - drag_a0;

        while (d > kPi) {
            d -= 2 * kPi;
        }
        while (d < -kPi) {
            d += 2 * kPi;
        }
        /* screen angles grow clockwise (y down); a turn about an axis that points at the viewer shows counter-clockwise */
        last_deg = drag_sign * d * 180.0f / kPi;
        rotate_joint_about(drag_axis, last_deg, drag_e0);
        return true;
    }
    if (o == nullptr || o->model == nullptr || mcaptured() || !inside || !show_joints || cam_drag) {
        return false;
    }
    if (!mclicked()) {
        return false;
    }
    float ang;
    int ring = (show_rings && sel_joint >= 0) ? pick_ring(mpos().x, mpos().y, ang) : -1;

    if (ring >= 0) {
        float p[3], ax[3][3];

        joint_frame(sel_joint, p, ax);
        vp.project(p, drag_cx, drag_cy);
        float to_eye[3] = { vp.eye[0] - p[0], vp.eye[1] - p[1], vp.eye[2] - p[2] };
        drag_sign = (ax[ring][0] * to_eye[0] + ax[ring][1] * to_eye[1] + ax[ring][2] * to_eye[2]) >= 0.0f ? -1.0f : 1.0f;
        drag_axis = ring;
        drag_a0 = ang;
        drag_e0 = o->edits[(size_t)sel_joint];
        return true;
    }
    int j = pick_joint(mpos().x, mpos().y, 7.0f);
    if (j >= 0) {
        sel_joint = j;
        scroll_joint = true;
        return true;
    }
    return false;
}

/* ---- drawing ----------------------------------------------------------------------------------------------------------------- */

/* bg_mode: 0 the scene's background, 1 black, 2 white (the two passes of a transparent capture) */
void SceneTab::draw_scene(int vp_x, int vp_y, int full_w, int full_h, int tile_x, int tile_y, int tile_w, int tile_h, bool native, int bg_mode)
{
    MvStageCam c{};
    bool env = (S.bg == BG_ARENA || S.bg == BG_STAGE) && env_kind >= 0;

    orbit_eye(S, c.eye);
    std::memcpy(c.target, S.target, sizeof(c.target));
    c.fov_deg = S.fov;
    c.near_z = S.dist > 20.0f ? S.dist * 0.01f : 0.2f;
    c.far_z = S.dist * 200.0f + 1000.0f;
    if (env) {
        c.far_z = std::max(c.far_z, 40000.0f);
    }
    c.full_w = full_w;
    c.full_h = full_h;
    c.tile_x = tile_x;
    c.tile_y = tile_y;
    c.tile_w = tile_w;
    c.tile_h = tile_h;
    c.vp_x = vp_x;
    c.vp_y = vp_y;
    c.native = native ? 1 : 0;
    if (!mv_stage_begin(&c)) {
        return;
    }
    static const float black[3] = { 0, 0, 0 }, white[3] = { 1, 1, 1 };
    if (bg_mode == 1) {
        mv_stage_bg_gradient(black, black);
    } else if (bg_mode == 2) {
        mv_stage_bg_gradient(white, white);
    } else {
        switch (S.bg) {
        case BG_SOLID:
        case BG_ARENA:
        case BG_STAGE:
            mv_stage_bg_gradient(S.bg_top, S.bg_top);
            break;
        case BG_GRADIENT:
            mv_stage_bg_gradient(S.bg_top, S.bg_bottom);
            break;
        case BG_IMAGE:
            mv_stage_bg_image(backdrop, S.bg_fit, S.bg_bottom);
            break;
        }
    }
    const MvEnv* e = env ? &envdef.env[S.time] : nullptr;
    bool e_lit = false;
    for (int l = 0; e != nullptr && l < 8; l++) {
        e_lit = e_lit || e->light[l].type != 0;
    }
    if (e != nullptr && S.env_lights && e_lit) { /* a place without any light (arena 19) leaves the viewer's lights on */
        mv_stage_lights_env(e);
    } else {
        mv_stage_lights_viewer(S.lit ? 1 : 0, S.ambient, S.diffuse, S.light_yaw + (S.light_follows ? S.yaw : 0.0f), S.light_pitch);
    }
    bool fog_on = e != nullptr && S.env_fog && e->fog_type > 0;
    bool obj_fog = fog_on && any_fog_placement();
    /* The game's order (the battle's ordering table): the scenery pieces first, each drawn whole (opaque, then translucent parts),
     * the last placement first and the first one last (they go into one bucket, which is drawn in the reverse order they were put
     * in), then the models from the farthest to the nearest (sorted by the depth of their middle). Pieces such as the torch glows
     * and window glows of arena 6 write depth where they are clear, so the walls must be drawn before them. */
    if (env && !S.hide_place) {
        for (size_t n = scenery.size(); n-- > 0;) {
            const MvPlacement& p = envdef.place[n];
            int sh = p.shown[S.time];

            if (scenery[n] == nullptr || !(sh == 1 || (sh == 2 && S.rare))) {
                continue;
            }
            mv_stage_fog(fog_on && p.fog[S.time] ? e : nullptr);
            mv_stage_draw_masked(scenery[n], 0, p.pobj_mask[S.time]);
            mv_stage_draw_masked(scenery[n], 1, p.pobj_mask[S.time]);
        }
    }
    if (S.fill_on) {
        mv_stage_light_fill(S.fill_color, S.fill_strength, S.fill_yaw + (S.fill_follows ? S.yaw : 0.0f), S.fill_pitch);
    }
    mv_stage_fog(obj_fog ? e : nullptr);
    std::vector<std::pair<float, SceneObject*>> order;
    float eye[3];
    orbit_eye(S, eye);
    float fwd[3] = { S.target[0] - eye[0], S.target[1] - eye[1], S.target[2] - eye[2] };
    normalize(fwd);
    for (SceneObject& o : objs) {
        if (o.model != nullptr && o.visible) {
            float c[3];
            object_center(o, c);
            order.push_back({ (c[0] - eye[0]) * fwd[0] + (c[1] - eye[1]) * fwd[1] + (c[2] - eye[2]) * fwd[2], &o });
        }
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& d : order) {
        mv_stage_draw(d.second->model, 0);
        mv_stage_draw(d.second->model, 1);
    }
    mv_stage_end();
}

/* The middle of an object's geometry (the file's pose) in the scene: its box centre moved by the object's rotation, scale and place. */
void SceneTab::object_center(const SceneObject& o, float c[3]) const
{
    const MvModelInfo* in = mv_model_info(o.model);
    float m[3], r[9];

    for (int k = 0; k < 3; k++) {
        m[k] = (in->bmin[k] + in->bmax[k]) * 0.5f * o.scale;
    }
    mv_euler_to_mtx(o.rot, r);
    for (int k = 0; k < 3; k++) {
        c[k] = o.pos[k] + r[k * 3 + 0] * m[0] + r[k * 3 + 1] * m[1] + r[k * 3 + 2] * m[2];
    }
}

void SceneTab::render(Context& ctx, int x, int y, int w, int h)
{
    if (ctx.engine_busy()) {
        return;
    }
    if (!posed_this_frame) { /* the panel is drawn before this; without it (hidden UI) pose here */
        update_poses(0);
    }
    posed_this_frame = false;
    if (cap.running) {
        capture_step(ctx);
        return;
    }
    cap.req_w = w; /* the view's size, for "the view's size" captures */
    cap.req_h = h;
    draw_scene(x, y, w, h, 0, 0, w, h, false, 0);
}

/* ---- captures ---------------------------------------------------------------------------------------------------------------- */

bool SceneTab::start_capture(Context& ctx, const std::string& path, int w, int h, bool transparent, bool cli)
{
    AuroraWindowSize ws = aurora_get_window_size();
    int fb = (int)std::min(ws.fb_width, ws.fb_height);

    if (cap.running || write_running) {
        ctx.log(Level::Warn, "[scene] a capture is already running");
        return false;
    }
    if (w < 16 || h < 16 || w > 7680 || h > 7680 || (long long)w * h > 7680LL * 4320LL) {
        ctx.log(Level::Error, "[scene] capture size %dx%d refused: 16 to 7680 pixels a side, at most 7680x4320 in all", w, h);
        return false;
    }
    if (fb < 64) {
        ctx.log(Level::Error, "[scene] the window is too small to draw a capture in");
        return false;
    }
    cap = Capture{};
    cap.running = true;
    cap.W = w;
    cap.H = h;
    cap.transparent = transparent;
    cap.path = path;
    cap.cli = cli;
    cap.warmup = 3;
    cap.T = std::min(force_tile > 0 ? force_tile : 1024, fb) & ~7;
    cap.nx = (w + cap.T - 1) / cap.T;
    cap.ny = (h + cap.T - 1) / cap.T;
    cap.a.assign((size_t)w * h * 3, 0);
    if (transparent) {
        cap.b.assign((size_t)w * h * 3, 0);
    }
    ctx.log(Level::Info, "[scene] capturing %dx%d%s in %d tile(s) of %d pixels", w, h, transparent ? " with a transparent background" : "", cap.nx * cap.ny, cap.T);
    return true;
}

/* A capture that cannot go on: an animation's partial file is deleted and the poses go back, like a cancel. */
void SceneTab::capture_failed(Context& ctx, const std::string& why)
{
    ctx.log(Level::Error, "[scene] capture failed: %s", why.c_str());
    if (cap.writer) {
        cap.writer->abort();
        cap.writer.reset();
    }
    if (cap.anim) {
        anim_restore();
    }
    cap.running = false;
    cap.last_ok = false;
    cap.last_msg = "Capture failed: " + why;
    if (cap.cli) {
        ctx.request_exit(1);
    }
}

void SceneTab::capture_step(Context& ctx)
{
    std::string why;

    cap.frames++;
    if (cap.anim && (cap.cancel || (cap.cancel_at >= 0 && cap.frame >= cap.cancel_at))) {
        if (cap.requested) { /* let the read in flight finish first: the next capture needs the read-back free */
            std::vector<uint8_t> px;
            if (readback_poll(px, why) == 0 && ++cap.waited < 2000) {
                return;
            }
            cap.requested = false;
        }
        if (cap.writer) {
            cap.writer->abort();
        }
        anim_restore();
        cap.running = false;
        cap.last_ok = false;
        cap.last_msg = "Cancelled after " + std::to_string(cap.frame) + " of " + std::to_string(cap.nframes) + " frames; nothing was kept.";
        ctx.log(Level::Warn, "[scene] animated capture cancelled at frame %d of %d: the partial output was deleted", cap.frame, cap.nframes);
        if (cap.cli) {
            ctx.request_exit(1);
        }
        return;
    }
    if (cap.requested) {
        std::vector<uint8_t> px;
        int r = readback_poll(px, why);

        if (r == 0) {
            if (++cap.waited > 2000) {
                why = "the read-back did not finish";
            } else {
                /* keep the tile on screen while the read is in flight */
                int tx = (cap.tile % cap.nx) * cap.T, ty = (cap.tile / cap.nx) * cap.T;
                draw_scene(0, 0, cap.W, cap.H, tx, ty, std::min(cap.T, cap.W - tx), std::min(cap.T, cap.H - ty), true, cap.transparent ? 1 + cap.phase : 0);
                return;
            }
        }
        if (r < 0 || (r == 0 && !why.empty())) {
            capture_failed(ctx, why);
            return;
        }
        int tx = (cap.tile % cap.nx) * cap.T, ty = (cap.tile / cap.nx) * cap.T;
        int tw = std::min(cap.T, cap.W - tx), th = std::min(cap.T, cap.H - ty);
        std::vector<uint8_t>& dst = (cap.transparent && cap.phase == 1) ? cap.b : cap.a;

        for (int yy = 0; yy < th; yy++) {
            for (int xx = 0; xx < tw; xx++) {
                const uint8_t* s = &px[((size_t)yy * tw + xx) * 4];
                uint8_t* d = &dst[((size_t)(ty + yy) * cap.W + tx + xx) * 3];
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
            }
        }
        cap.requested = false;
        ctrace("[cap] stored tile %d phase %d", cap.tile, cap.phase);
        if (cap.transparent && cap.phase == 0) {
            cap.phase = 1;
        } else {
            cap.phase = 0;
            cap.tile++;
        }
        if (cap.tile >= cap.nx * cap.ny) {
            if (!cap.anim) {
                finish_capture(ctx);
                return;
            }
            /* a whole frame: to the writer, then the next frame's state */
            cap.rgba.resize((size_t)cap.W * cap.H * 4);
            assemble_rgba(cap, cap.rgba.data());
            bool ok = cap.writer->add(cap.rgba.data());
            cap.frame++;
            if (!ok || cap.frame >= cap.nframes) {
                if (ok) {
                    ok = cap.writer->finish();
                }
                std::string err = cap.writer->error();
                uint64_t bytes = cap.writer->bytes();
                if (!ok) {
                    cap.writer->abort();
                }
                cap.writer.reset();
                anim_restore();
                cap.running = false;
                cap.last_ok = ok;
                cap.last_msg = ok ? "Saved " + cap.path + " (" + std::to_string(cap.nframes) + " frames, " + std::to_string((bytes + 1023) / 1024) + " KB)"
                                  : "Could not write " + cap.path + ": " + err;
                ctx.log(ok ? Level::Info : Level::Error, "[scene] animated capture %s: %s, %d frames, %llu bytes", ok ? "saved" : "FAILED", cap.path.c_str(),
                        cap.nframes, (unsigned long long)bytes);
                if (cap.cli) {
                    ctx.request_exit(ok ? 0 : 1);
                }
                return;
            }
            cap.tile = 0;
            cap.phase = 0;
            anim_apply_frame(cap.frame);
        }
    }
    int tx = (cap.tile % cap.nx) * cap.T, ty = (cap.tile / cap.nx) * cap.T;
    int tw = std::min(cap.T, cap.W - tx), th = std::min(cap.T, cap.H - ty);

    ctrace("[cap] draw tile %d phase %d", cap.tile, cap.phase);
    draw_scene(0, 0, cap.W, cap.H, tx, ty, tw, th, true, cap.transparent ? 1 + cap.phase : 0);
    ctrace("[cap] drawn");
    if (cap.warmup > 0) { /* the first frames of a capture only draw: a big window switches GX to pixel coordinates, which takes a frame to apply */
        cap.warmup--;
        return;
    }
    if (!readback_request(0, 0, tw, th, why)) {
        capture_failed(ctx, why);
        return;
    }
    cap.requested = true;
    cap.waited = 0;
    ctrace("[cap] requested tile %d phase %d (%dx%d)", cap.tile, cap.phase, tw, th);
}

void SceneTab::finish_capture(Context& ctx)
{
    int sw = 0, sh = 0;

    readback_source_size(sw, sh);
    cap.running = false;
    write_running = true;
    auto shared = std::make_shared<Capture>(std::move(cap));
    cap = Capture{};
    cap.W = shared->W;
    cap.H = shared->H;
    cap.done_count = shared->done_count + 1;
    ctx.log(Level::Info, "[scene] %d tiles read (picture %dx%d), writing %s", shared->nx * shared->ny, sw, sh, shared->path.c_str());
    JobSpec spec;
    spec.title = "Writing the capture";
    spec.engine = false;
    spec.work = [shared](Job& job) {
        const Capture& c = *shared;
        std::vector<uint8_t> rgba((size_t)c.W * c.H * 4);

        job.progress(0.1);
        assemble_rgba(c, rgba.data());
        if (!mv_png_write(c.path.c_str(), rgba.data(), c.W, c.H)) {
            job.log(Level::Error, "cannot write " + c.path);
            return false;
        }
        job.log(Level::Info, "wrote " + c.path + " (" + fmt_size(c.W, c.H) + (c.transparent ? ", transparent background)" : ")"));
        return true;
    };
    bool cli = shared->cli;
    std::string path = shared->path;
    spec.done = [this, cli, path](Context& c, bool ok, bool, const std::vector<std::pair<Level, std::string>>&) {
        write_running = false;
        cap.last_ok = ok;
        cap.last_msg = ok ? "Saved " + path : "Could not write " + path;
        c.log(ok ? Level::Info : Level::Error, "[scene] capture %s: %s", ok ? "saved" : "FAILED", path.c_str());
        if (cli) {
            c.request_exit(ok ? 0 : 1);
        }
    };
    if (!ctx.start_job(std::move(spec))) {
        write_running = false;
        ctx.log(Level::Error, "[scene] the capture could not be written");
    }
}

void SceneTab::capture_dialog(Context& ctx)
{
    std::string start = ctx.setting("scene_capture_dir");
    int w = S.cap_window ? cap.req_w : S.cap_w, h = S.cap_window ? cap.req_h : S.cap_h;
    bool t = S.cap_transparent;

    ctx.save_file_dialog("scene_capture", "Save the capture as", { { "PNG image", "png" } }, start, [this, w, h, t](Context& c, const std::string& p) {
        std::string path = p;
        if (u8path(path).extension().empty()) {
            path += ".png";
        }
        c.set_setting("scene_capture_dir", path_u8(u8path(path).parent_path()));
        start_capture(c, path, w, h, t, false);
    });
}

/* ---- files ------------------------------------------------------------------------------------------------------------------- */

void SceneTab::new_scene()
{
    free_models();
    objs.clear();
    S = SceneSettings{};
    sel = -1;
    sel_joint = -1;
    scene_path.clear();
    dirty = false;
    if (backdrop != nullptr) {
        mv_backdrop_free(backdrop);
        backdrop = nullptr;
    }
    backdrop_path.clear();
}

bool SceneTab::open_scene(Context& ctx, const std::string& path)
{
    SceneSettings s;
    std::vector<SceneObject> o;
    std::string err;

    if (!scene_load(path, s, o, err)) {
        ctx.log(Level::Error, "[scene] %s", err.c_str());
        return false;
    }
    new_scene();
    S = s;
    objs = std::move(o);
    for (SceneObject& b : objs) {
        load_object(ctx, b);
    }
    scene_path = path;
    sel = objs.empty() ? -1 : 0;
    if (S.bg == BG_IMAGE && !S.bg_image.empty()) {
        set_bg_image(ctx, S.bg_image);
    }
    dirty = false;
    pending_frame_fit = S.frame_all_on_open;
    ctx.log(Level::Info, "[scene] opened %s (%zu objects)", path.c_str(), objs.size());
    return true;
}

bool SceneTab::save_scene(Context& ctx, const std::string& path)
{
    std::string err;

    if (!scene_save(path, S, objs, err)) {
        ctx.log(Level::Error, "[scene] %s", err.c_str());
        return false;
    }
    scene_path = path;
    dirty = false;
    ctx.set_setting("scene_dir", path_u8(u8path(path).parent_path()));
    ctx.log(Level::Info, "[scene] saved %s", path.c_str());
    return true;
}

void SceneTab::save_as(Context& ctx)
{
    ctx.save_file_dialog("scene_save", "Save the scene as", { { "Scene", "fkscene" } }, ctx.setting("scene_dir"), [this](Context& c, const std::string& p) {
        std::string path = p;
        if (u8path(path).extension().empty()) {
            path += ".fkscene";
        }
        save_scene(c, path);
    });
}

void SceneTab::set_bg_image(Context& ctx, const std::string& path)
{
    int w = 0, h = 0;
    char err[200] = "";
    uint8_t* px = sc_image_read(path.c_str(), &w, &h, err, sizeof(err));

    if (px == nullptr) {
        bg_msg = std::string("Cannot read the image: ") + err;
        ctx.log(Level::Error, "[scene] %s: %s", path.c_str(), err);
        return;
    }
    if (backdrop != nullptr) {
        mv_backdrop_free(backdrop);
    }
    backdrop = mv_backdrop_create(px, w, h);
    sc_image_free(px);
    backdrop_path = path;
    S.bg_image = path;
    S.bg = BG_IMAGE;
    bg_msg = fmt_size(w, h);
    ctx.set_setting("scene_image_dir", path_u8(u8path(path).parent_path()));
    ctx.log(Level::Info, "[scene] background image %s (%dx%d)", path.c_str(), w, h);
}

std::string SceneTab::preset_dir(Context& ctx, const SceneObject& o) const
{
    char b[64];
    std::snprintf(b, sizeof(b), "g%d_%03d", o.group, o.id);
    return path_u8(u8path(ctx.user_dir()) / "scene_poses" / b);
}

void SceneTab::refresh_presets(Context& ctx)
{
    const SceneObject* o = cur();

    presets.clear();
    presets_for = sel;
    if (o == nullptr) {
        return;
    }
    std::error_code ec;
    for (const auto& de : std::filesystem::directory_iterator(u8path(preset_dir(ctx, *o)), ec)) {
        if (de.path().extension() == ".fkpose") {
            presets.push_back(path_u8(de.path().stem()));
        }
    }
    std::sort(presets.begin(), presets.end());
}

bool SceneTab::save_preset(Context& ctx, const std::string& name_in)
{
    SceneObject* o = cur();
    std::string name;

    for (char c : name_in) {
        name += (std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == ' ' || (unsigned char)c >= 0x80) ? c : '_';
    }
    if (o == nullptr || name.empty()) {
        return false;
    }
    ScenePose p;
    p.set = o->set;
    p.frame = o->frame;
    for (size_t i = 0; i < o->edits.size(); i++) {
        if (!mv_edit_is_identity(&o->edits[i])) {
            p.joints.push_back({ (int)i, o->edits[i] });
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(u8path(preset_dir(ctx, *o)), ec);
    std::string err, path = path_u8(u8path(preset_dir(ctx, *o)) / u8path(name + ".fkpose"));
    if (!pose_save(path, o->group, o->id, p, err)) {
        ctx.log(Level::Error, "[scene] %s", err.c_str());
        return false;
    }
    ctx.log(Level::Info, "[scene] pose preset \"%s\" saved (%zu edited joints)", name.c_str(), p.joints.size());
    refresh_presets(ctx);
    return true;
}

bool SceneTab::apply_preset(Context& ctx, const std::string& name)
{
    SceneObject* o = cur();

    if (o == nullptr) {
        return false;
    }
    std::string err, path = path_u8(u8path(preset_dir(ctx, *o)) / u8path(name + ".fkpose"));
    int g = 0, id = 0;
    ScenePose p;
    if (!pose_load(path, g, id, p, err)) {
        ctx.log(Level::Error, "[scene] %s", err.c_str());
        return false;
    }
    o->set = p.set;
    o->frame = p.frame;
    o->playing = false;
    std::fill(o->edits.begin(), o->edits.end(), kIdentity);
    for (auto& j : p.joints) {
        if (j.first >= 0 && j.first < (int)o->edits.size()) {
            o->edits[(size_t)j.first] = j.second;
        }
    }
    dirty = true;
    ctx.log(Level::Info, "[scene] pose preset \"%s\" applied", name.c_str());
    return true;
}

/* ---- tab events -------------------------------------------------------------------------------------------------------------- */

void SceneTab::on_disc_opened(Context& ctx)
{
    ctx_ = &ctx;
    for (SceneObject& o : objs) {
        o.load_failed = false;
        load_object(ctx, o);
    }
}

void SceneTab::on_disc_closing(Context&)
{
    cap = Capture{};
    free_models();
}

void SceneTab::frame(Context& ctx)
{
    ctx_ = &ctx;
    mouse.step();
    if (!mouse_q.empty()) { /* test hook: mouse events as the user makes them, one step per frame */
        mouse_q.front()();
        mouse_q.pop_front();
    }
    const Options& o = options();

    if (!ctx.has_disc() || ctx.engine_busy()) {
        return;
    }
    const std::string& file = !o.scene_anim.empty() ? o.scene_anim : o.scene_file;
    if (!cli_loaded && !file.empty()) {
        cli_loaded = true;
        ctx.select_tab("scene");
        if (!open_scene(ctx, file) && (!o.scene_capture.empty() || !o.scene_anim.empty())) {
            ctx.request_exit(1);
            return;
        }
        if (o.scene_frame_all) {
            pending_frame_fit = true; /* --scene-frame-all: framed in draw_panel once the models are loaded, before the capture starts */
        }
        /* --scene-anim options override the file's animation settings */
        if (!o.anim_format.empty()) {
            S.anim_format = o.anim_format == "gif" ? ANIM_GIF : o.anim_format == "png" ? ANIM_PNGSEQ : ANIM_APNG;
        }
        if (o.anim_fps > 0) {
            S.anim_fps = o.anim_fps == 60 ? 60 : 30;
        }
        if (o.anim_set >= 0 && cur() != nullptr) {
            cur()->set = o.anim_set;
            S.anim_play = true;
        }
        if (!o.anim_frames.empty()) {
            size_t d = o.anim_frames.find('-');
            S.anim_play = true;
            S.anim_start = (float)std::atof(o.anim_frames.substr(0, d).c_str());
            S.anim_end = d == std::string::npos || d + 1 >= o.anim_frames.size() ? -1.0f : (float)std::atof(o.anim_frames.substr(d + 1).c_str());
            S.anim_loop = false;
        }
        if (o.turntable_set) {
            S.turn_deg = o.turntable_deg;
            if (o.anim_frames.empty() && o.anim_set < 0) {
                S.anim_play = false;
            }
        }
        if (o.turntable_frames > 0) {
            S.turn_frames = o.turntable_frames;
        }
    }
    if (cli_loaded && !cli_started && !o.scene_anim.empty() && cap.req_w > 0 && !pending_frame_fit) {
        cli_started = true;
        int w = o.capture_w > 0 ? o.capture_w : (S.cap_window ? cap.req_w : S.cap_w);
        int h = o.capture_h > 0 ? o.capture_h : (S.cap_window ? cap.req_h : S.cap_h);
        bool t = o.capture_transparent >= 0 ? o.capture_transparent != 0 : S.cap_transparent;
        if (o.anim_out.empty() || !start_anim(ctx, o.anim_out, w, h, t, true)) {
            std::fprintf(stderr, "fk_toolkit: the animated capture did not start (--anim-out <path> needed)\n");
            ctx.request_exit(1);
        }
    }
    if (cli_loaded && !cli_started && !o.scene_capture.empty() && cap.req_w > 0 && !pending_frame_fit) {
        cli_started = true;
        int w = o.capture_w > 0 ? o.capture_w : (S.cap_window ? cap.req_w : S.cap_w);
        int h = o.capture_h > 0 ? o.capture_h : (S.cap_window ? cap.req_h : S.cap_h);
        bool t = o.capture_transparent >= 0 ? o.capture_transparent != 0 : S.cap_transparent;
        if (!start_capture(ctx, o.scene_capture, w, h, t, true)) {
            ctx.request_exit(1);
        }
    }
}

bool SceneTab::navigate(Context& ctx, const std::string& target)
{
    /* "add:<group>:<id>:<set>:<frame>" from the Model Viewer's "Open in Scene" */
    if (target.rfind("add:", 0) != 0) {
        return false;
    }
    int g = 0, id = 0, set = -2;
    float fr = 0;
    if (std::sscanf(target.c_str() + 4, "%d:%d:%d:%f", &g, &id, &set, &fr) < 2) {
        return false;
    }
    ctx_ = &ctx;
    add_object(ctx, g, id, set, fr);
    if (!objs.empty() && objs.back().group == g && objs.back().id == id) {
        objs.back().playing = false;
    }
    return true;
}

void SceneTab::toolbar(Context& ctx)
{
    bool dlg = ctx.dialog_open();

    ui::toolbar_cluster("Scene");
    if (ui::button("New scene", 0, nullptr, "An empty scene (the open one is closed without saving)")) {
        new_scene();
    }
    ImGui::SameLine();
    if (ui::button("Open scene" TK_ELLIPSIS, 0, nullptr, "Open a .fkscene file", !dlg)) {
        ctx.open_file_dialog("scene_open", "Open a scene", { { "Scene", "fkscene" } }, ctx.setting("scene_dir"),
                             [this](Context& c, const std::string& p) { open_scene(c, p); });
    }
    ImGui::SameLine();
    if (ui::button("Save scene", 0, nullptr, scene_path.empty() ? "Save the scene as a .fkscene file" : scene_path.c_str(), !dlg)) {
        if (scene_path.empty()) {
            save_as(ctx);
        } else {
            save_scene(ctx, scene_path);
        }
    }
    ImGui::SameLine();
    if (ui::button("Save as" TK_ELLIPSIS, 0, nullptr, "Save the scene under another name", !dlg)) {
        save_as(ctx);
    }
    ui::toolbar_cluster("View");
    if (ui::button("Frame all", 0, nullptr, "Bring every model into the view", !objs.empty())) {
        frame_all();
    }
    ui::toolbar_right();
    if (ui::button("Capture" TK_ELLIPSIS, ui::Button_Primary, nullptr,
                   objs.empty() ? "Add a model first" : "Save the scene as a PNG at the size set under Capture", !cap.running && !write_running && !objs.empty() && !dlg)) {
        capture_dialog(ctx);
    }
}

void SceneTab::view_menu(Context&)
{
    ImGui::MenuItem("Joints", nullptr, &show_joints);
    ImGui::MenuItem("Rotation rings", nullptr, &show_rings);
    if (ImGui::MenuItem("Frame all")) {
        frame_all();
    }
}

void SceneTab::status(Context& ctx, std::vector<std::string>& parts)
{
    (void)ctx;
    const SceneObject* o = cur();
    if (o != nullptr) {
        std::string s = "**" + std::to_string(sel + 1) + ". " + (o->label.empty() ? std::string("(not loaded)") : o->label) + "**";
        if (sel_joint >= 0) {
            s += ", joint " + std::to_string(sel_joint);
        }
        parts.push_back(s);
    }
    std::string where = scene_path.empty() ? std::string("Unsaved scene") : "`" + path_u8(u8path(scene_path).filename()) + "`";
    if (dirty && !scene_path.empty()) {
        where += ", changed since saved";
    }
    parts.push_back(where);
    parts.push_back(std::to_string(objs.size()) + (objs.size() == 1 ? " model" : " models"));
}

/* ---- panel ------------------------------------------------------------------------------------------------------------------- */

namespace {

bool prop_drag3(const char* label, const char* id, float* v, float speed, float lo, float hi, const char* fmt)
{
    ui::prop_label(label);
    return ui::drag_floatn(id, v, 3, speed, lo, hi, fmt);
}

bool prop_drag(const char* label, const char* id, float* v, float speed, float lo, float hi, const char* fmt)
{
    ui::prop_label(label);
    return ui::drag_float(id, v, speed, lo, hi, fmt);
}

bool prop_slider(const char* label, const char* id, float* v, float lo, float hi, const char* fmt)
{
    ui::prop_label(label);
    return ui::slider_float(id, v, lo, hi, fmt);
}

bool prop_choice(const char* label, const char* id, int* v, const char* const* names, int n)
{
    bool changed = false;
    ui::prop_label(label);
    if (ui::begin_combo(id, names[std::clamp(*v, 0, n - 1)], ImGui::GetContentRegionAvail().x)) {
        for (int i = 0; i < n; i++) {
            if (ImGui::Selectable(names[i], *v == i)) {
                *v = i;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void caption(const std::string& text)
{
    ui::rich(text, 0, ui::Font::Caption, ui::pal().dim);
}

} // namespace

void SceneTab::add_popup(Context& ctx)
{
    if (add_open) {
        ImGui::OpenPopup("Add a model");
        add_open = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(440), ui::px(480)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Add a model", nullptr)) {
        return;
    }
    const MvCatalog* c = ctx.disc().cat;
    static const char* const groups[4] = { "Monsters", "Event scene models", "Battle arena scenery", "Map stage scenery" };
    float w = ImGui::GetContentRegionAvail().x;

    if (ui::begin_combo("##g", groups[std::clamp(add_group, 0, 3)], w)) {
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(groups[i], add_group == i)) {
                add_group = i;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ui::input_filter("##f", "Filter: name or id", add_filter, sizeof(add_filter), w);
    std::string f = add_filter;
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    int hit = catalog_list("##addlist", c, add_group, f, -1, -1, ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - ui::px(4)),
                           true, MV_KIND_MODEL);
    if (hit >= 0) {
        add_object(ctx, c->e[hit].group, c->e[hit].id, -2, 0);
        ImGui::CloseCurrentPopup();
    }
    ImGui::AlignTextToFramePadding();
    ui::text_dim("Double-click to add.");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ui::button_width("Close"));
    if (ui::button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void SceneTab::objects_ui(Context& ctx)
{
    char sub[16];
    std::snprintf(sub, sizeof(sub), "%zu", objs.size());
    ui::FrameOpts fo;
    fo.sub = sub;

    if (ui::begin_frame("Models", fo)) {
        bool busy = ctx.engine_busy();
        if (ui::button("Add" TK_ELLIPSIS, 0, nullptr, "Pick a model of the disc to add", !busy)) {
            add_open = true;
        }
        ImGui::SameLine(0, ui::px(6));
        if (ui::button("Duplicate", 0, nullptr, "A copy of the selected model with its pose", !busy && cur() != nullptr)) {
            duplicate_selected();
        }
        ImGui::SameLine(0, ui::px(6));
        if (ui::button("Delete", 0, nullptr, "Take the selected model out of the scene", !busy && cur() != nullptr)) {
            delete_selected();
        }
        add_popup(ctx);
        float row_h = ImGui::GetFrameHeight();
        float h = std::round(std::min(ui::px(170), row_h * (float)std::max<size_t>(3, objs.size()) + ui::px(4)));
        if (ui::begin_well("##objs", ImVec2(0, h))) {
            if (objs.empty()) {
                ui::empty_state("No models yet", "**Add" TK_ELLIPSIS "** picks a monster, or open a scene.");
            }
            for (size_t i = 0; i < objs.size(); i++) {
                SceneObject& o = objs[i];
                ImGui::PushID((int)i);
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##row", (int)i == sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, row_h))) {
                    select((int)i);
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x + ui::px(6), p.y));
                ui::checkbox("##vis", &o.visible, "Shown in the view and in captures");
                ImGui::SameLine(0, ui::px(6));
                ImGui::AlignTextToFramePadding();
                std::string l = std::to_string(i + 1) + ". " + (o.label.empty() ? "(not loaded)" : o.label);
                ui::text_fit(l, 0, o.visible ? 0 : ui::pal().dim);
                ImGui::PopID();
            }
        }
        ui::end_well();
    }
    ui::end_frame();
}

void SceneTab::joints_ui(Context& ctx)
{
    (void)ctx;
    SceneObject* o = cur();
    const ui::Palette& p = ui::pal();
    char sub[48] = "";
    int n = 0, edited = 0;

    if (o != nullptr && o->model != nullptr) {
        n = mv_model_joint_count(o->model);
        for (const MvJointEdit& e : o->edits) {
            edited += !mv_edit_is_identity(&e);
        }
        std::snprintf(sub, sizeof(sub), "%d, %d edited", n, edited);
    }
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.height = -1.0f;
    if (ui::begin_frame("Joints", fo)) {
        if (o == nullptr || o->model == nullptr) {
            ui::empty_state("No model selected", "Select a model in the list above to pose its joints.");
        } else {
            ui::checkbox("Show joints", &show_joints, "The joint dots and bones in the view");
            ImGui::SameLine(0, ui::px(12));
            ui::checkbox("Rotation rings", &show_rings, "Three rings around the selected joint turn it when dragged");
            caption("Click a joint dot in the view; drag a ring to turn it.");
            if (ui::begin_well("##joints", ImVec2(0, ImGui::GetContentRegionAvail().y - ui::px(2)))) {
                std::vector<int> depth((size_t)n, 0);
                float row_h = ImGui::GetTextLineHeightWithSpacing();
                for (int j = 0; j < n; j++) {
                    int par = mv_model_joint_parent(o->model, j);
                    depth[(size_t)j] = par >= 0 && par < j ? depth[(size_t)par] + 1 : 0;
                }
                ImGuiListClipper clip;
                clip.Begin(n, row_h);
                if (scroll_joint && sel_joint >= 0 && sel_joint < n) {
                    clip.IncludeItemByIndex(sel_joint);
                }
                while (clip.Step()) {
                    for (int j = clip.DisplayStart; j < clip.DisplayEnd; j++) {
                        bool ed = mv_model_joint_editable(o->model, j) != 0;
                        bool changed = j < (int)o->edits.size() && !mv_edit_is_identity(&o->edits[(size_t)j]);
                        int gik = mv_model_joint_game_ik(o->model, j);
                        std::string tags;
                        if (mv_model_joint_has_mesh(o->model, j)) {
                            tags += "  mesh";
                        }
                        if (gik == 1) {
                            tags += "  game IK";
                        } else if (gik == 2) {
                            int goal = mv_model_joint_ik_goal(o->model, j);
                            tags += goal >= 0 ? "  game IK target: joint " + std::to_string(goal) : std::string("  game IK target");
                        }
                        if (!ed) {
                            tags += "  shared copy";
                        }
                        ImGui::PushID(j);
                        ImVec2 rp = ImGui::GetCursorScreenPos();
                        ImGui::BeginDisabled(!ed);
                        if (ImGui::Selectable("##j", j == sel_joint, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, row_h - ImGui::GetStyle().ItemSpacing.y))) {
                            sel_joint = j;
                        }
                        ImGui::EndDisabled();
                        if (changed) {
                            ui::edited_bar(ImGui::GetWindowDrawList(), rp.x + ui::px(2), rp.y, rp.y + row_h);
                        }
                        ImGui::SameLine(0, 0);
                        ImGui::SetCursorScreenPos(ImVec2(rp.x + ui::px(10) + (float)depth[(size_t)j] * ui::px(10), rp.y));
                        ImGui::TextColored(ui::v4(ed ? p.text : p.dim), "joint %d", j);
                        if (!tags.empty()) {
                            ImGui::SameLine(0, 0);
                            ImGui::PushFont(ui::font(ui::Font::Caption));
                            ui::text_fit(tags, 0, p.dim);
                            ImGui::PopFont();
                        }
                        if (j == sel_joint && scroll_joint) {
                            scroll_joint = false;
                            ImGui::SetScrollHereY();
                        }
                        ImGui::PopID();
                    }
                }
            }
            ui::end_well();
        }
    }
    ui::end_frame();
}

void SceneTab::object_ui(Context& ctx)
{
    (void)ctx;
    SceneObject* o = cur();

    if (o == nullptr || o->model == nullptr) {
        return;
    }
    ImGui::PushID("obj");
    ImGui::PushFont(ui::font(ui::Font::BodyBold));
    ImGui::TextWrapped("%s", o->label.c_str());
    ImGui::PopFont();
    if (ui::begin_props("##place", 72)) {
        dirty |= prop_drag3("Position", "##pos", o->pos, 1.0f, -100000.0f, 100000.0f, "%.1f");
        dirty |= prop_drag3("Rotation", "##rot", o->rot, 0.5f, -360.0f, 360.0f, "%.1f");
        dirty |= prop_drag("Scale", "##scale", &o->scale, 0.01f, 0.01f, 100.0f, "%.3f");
        ui::prop_label("");
        if (ui::button("Reset place", ui::Button_Small, nullptr, "Position 0, no rotation, scale 1")) {
            o->pos[0] = o->pos[1] = o->pos[2] = 0;
            o->rot[0] = o->rot[1] = o->rot[2] = 0;
            o->scale = 1;
            dirty = true;
        }
        int lens[MV_MAX_SETS];
        char preview[64];
        mv_model_anim_lengths(o->model, lens);
        if (o->set < 0) {
            std::snprintf(preview, sizeof(preview), "Rest pose of the file");
        } else {
            std::snprintf(preview, sizeof(preview), "Set %d, %d frames", o->set, lens[o->set]);
        }
        ui::prop_label("Start");
        if (ui::begin_combo("##start", preview, ImGui::GetContentRegionAvail().x)) {
            if (ImGui::Selectable("Rest pose of the file", o->set < 0)) {
                o->set = -1;
                dirty = true;
            }
            for (int i = 0; i < MV_MAX_SETS; i++) {
                if (lens[i] > 0) {
                    char l[64];
                    std::snprintf(l, sizeof(l), "Set %d, %d frames", i, lens[i]);
                    if (ImGui::Selectable(l, o->set == i)) {
                        o->set = i;
                        o->frame = 0;
                        dirty = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (o->set >= 0) {
            ui::prop_label("Frame");
            ui::checkbox("Play", &o->playing, "Play the set");
            ImGui::SameLine(0, ui::px(10));
            if (ui::slider_float("##frame", &o->frame, 0.0f, (float)lens[o->set], "%.1f")) {
                o->playing = false;
                dirty = true;
            }
        }
        if (mv_model_held_count(o->model) > 0) {
            ui::prop_label("");
            if (ui::checkbox("Keep held items in hand", &o->keep_held,
                             "Some animations let go of an item the model holds: Dark Magician's attack (set 1, frames 0 to 106)\n"
                             "throws his staff and catches it again. With this ticked the item stays where the hand puts it,\n"
                             "as in the model's other animations.")) {
                dirty = true;
            }
        }
        ui::end_props();
    }
    ImGui::PopID();
}

void SceneTab::joint_ui(Context& ctx)
{
    (void)ctx;
    SceneObject* o = cur();

    if (o == nullptr || o->model == nullptr || sel_joint < 0 || sel_joint >= (int)o->edits.size()) {
        if (o != nullptr && o->model != nullptr) {
            caption("Select a joint in the list or in the view to turn, scale or move it.");
        }
        if (o != nullptr && o->model != nullptr && ui::button("Reset all joints", 0, nullptr, "Every joint back to the animation's pose")) {
            reset_all_joints();
        }
        return;
    }
    MvJointEdit& e = o->edits[(size_t)sel_joint];
    if (ui::begin_props("##joint", 72)) {
        ui::prop("Parent", "%d", mv_model_joint_parent(o->model, sel_joint));
        dirty |= prop_drag3("Turn", "##turn", e.rot, 0.25f, -360.0f, 360.0f, "%.2f deg");
        dirty |= prop_drag3("Scale", "##jscale", e.scale, 0.005f, 0.0f, 20.0f, "%.3f");
        ui::prop_label("");
        ui::checkbox("Move", &show_move, "Moves the joint from its place in the pose (its parent's units). The game's IK targets move this way.");
        if (show_move) {
            dirty |= prop_drag3("Offset", "##move", e.trans, 0.05f, -10000.0f, 10000.0f, "%.2f");
        }
        ui::end_props();
    }
    if (mv_model_joint_game_ik(o->model, sel_joint) != 0) {
        int goal = mv_model_joint_game_ik(o->model, sel_joint) == 2 ? mv_model_joint_ik_goal(o->model, sel_joint) : -1;
        ui::banner(ui::Status::Info, "Game IK", std::string("This joint's turn comes from the game's own IK solve.") +
                                                    (goal >= 0 ? "" : " Turn the joints above it, or move the joint its chain aims at."));
        if (goal >= 0) {
            char b[64];
            std::snprintf(b, sizeof(b), "Select joint %d (the IK aims at it)", goal);
            if (ui::button(b)) {
                sel_joint = goal;
                scroll_joint = true;
                show_move = true;
            }
        }
    }
    if (ui::button("Reset joint", 0, nullptr, "This joint back to the animation's pose")) {
        reset_joint(sel_joint);
    }
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Reset all joints", 0, nullptr, "Every joint back to the animation's pose")) {
        reset_all_joints();
    }
    caption("Turns are in the joint's own frame, after the animation's.");
}

void SceneTab::presets_ui(Context& ctx)
{
    SceneObject* o = cur();

    if (o == nullptr || o->model == nullptr) {
        return;
    }
    if (presets_for != sel) {
        refresh_presets(ctx);
    }
    float bw = ui::button_width("Save");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - ui::px(6));
    ImGui::InputTextWithHint("##pn", "Preset name", preset_name, sizeof(preset_name));
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Save##preset", 0, nullptr, "Save this model's set, frame and joint edits under the name", preset_name[0] != '\0')) {
        save_preset(ctx, preset_name);
    }
    if (presets.empty()) {
        caption("None saved for this model yet.");
        return;
    }
    for (size_t i = 0; i < presets.size(); i++) {
        ImGui::PushID((int)i);
        if (ui::button("Apply", ui::Button_Small)) {
            apply_preset(ctx, presets[i]);
        }
        ImGui::SameLine(0, ui::px(4));
        if (ui::button("Delete", ui::Button_Small)) {
            std::error_code ec;
            std::filesystem::remove(u8path(preset_dir(ctx, *o)) / u8path(presets[i] + ".fkpose"), ec);
            presets_for = -2;
        }
        ImGui::SameLine(0, ui::px(8));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(presets[i].c_str());
        ImGui::PopID();
    }
}

void SceneTab::background_ui(Context& ctx)
{
    static const char* const kinds[5] = { "Solid colour", "Gradient", "Image", "Battle arena", "Map stage" };

    if (!ui::begin_props("##bgp", 72)) {
        return;
    }
    if (prop_choice("Kind", "##bgkind", &S.bg, kinds, 5)) {
        dirty = true;
    }
    switch (S.bg) {
    case BG_SOLID:
        ui::prop_label("Colour");
        ImGui::ColorEdit3("##solid", S.bg_top, ImGuiColorEditFlags_NoInputs);
        break;
    case BG_GRADIENT:
        ui::prop_label("Top");
        ImGui::ColorEdit3("##top", S.bg_top, ImGuiColorEditFlags_NoInputs);
        ui::prop_label("Bottom");
        ImGui::ColorEdit3("##bottom", S.bg_bottom, ImGuiColorEditFlags_NoInputs);
        break;
    case BG_IMAGE: {
        static const char* const fits[3] = { "Fill (crop)", "Fit (borders)", "Stretch" };
        ui::prop_label("Image");
        if (ui::button("Choose image" TK_ELLIPSIS, 0, nullptr, "PNG, JPG, BMP, TGA or GIF", !ctx.dialog_open())) {
            ctx.open_file_dialog("scene_bg_image", "Background image", { { "Images", "png;jpg;jpeg;bmp;tga;gif" } }, ctx.setting("scene_image_dir"),
                                 [this](Context& c, const std::string& p) { set_bg_image(c, p); });
        }
        ImGui::SameLine(0, ui::px(6));
        ImGui::AlignTextToFramePadding();
        ui::text_dim("%s", backdrop != nullptr ? bg_msg.c_str() : "none");
        if (!S.bg_image.empty()) {
            ui::prop_label("");
            ImGui::PushFont(ui::font(ui::Font::MonoCaption));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(S.bg_image.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        prop_choice("Fit", "##fit", &S.bg_fit, fits, 3);
        ui::prop_label("Borders");
        ImGui::ColorEdit3("##borders", S.bg_bottom, ImGuiColorEditFlags_NoInputs);
        break;
    }
    case BG_ARENA:
    case BG_STAGE: {
        bool arena = S.bg == BG_ARENA;
        int& idx = arena ? S.arena : S.stage;
        int maxi = arena ? MV_ARENAS - 1 : MV_STAGES - 1;
        ui::prop_label(arena ? "Arena" : "Stage");
        if (ui::slider_int("##place", &idx, 0, maxi)) {
            dirty = true;
        }
        prop_choice("Time", "##time", &S.time, kTimeNames, 3);
        ui::prop_label("");
        ui::checkbox("Its lights", &S.env_lights);
        ImGui::SameLine(0, ui::px(12));
        ui::checkbox("Its fog", &S.env_fog);
        if (arena) {
            ImGui::SameLine(0, ui::px(12));
            ui::checkbox("Rare objects", &S.rare, "The objects a battle shows one time in ten");
        }
        ui::prop_label("");
        ui::checkbox("Animate the scenery", &S.animate_scenery);
        ui::prop_label("");
        if (ui::checkbox("Only the models, in its light", &S.hide_place,
                         "The place is not drawn, but its lights and fog still light the models. With a transparent\n"
                         "capture this gives the models alone, lit as they are in the full picture.")) {
            dirty = true;
        }
        ui::prop_label("");
        if (ui::button("Camera to the middle", ui::Button_Small, nullptr, "Look at the arena's centre, or over the stage")) {
            frame_env();
        }
        ui::prop_label("Behind");
        ImGui::ColorEdit3("##behind", S.bg_top, ImGuiColorEditFlags_NoInputs);
        if (!env_msg.empty()) {
            ui::prop_label("");
            ui::rich(env_msg, 0, ui::Font::Caption, ui::pal().dim);
        }
        break;
    }
    }
    ui::end_props();
}

void SceneTab::lights_ui()
{
    bool env = (S.bg == BG_ARENA || S.bg == BG_STAGE) && S.env_lights;

    if (env) {
        const MvEnv& e = envdef.env[S.time];
        int n = 0;
        for (const MvEnvLight& l : e.light) {
            n += l.type != 0;
        }
        char b[160];
        std::snprintf(b, sizeof(b), "The %s's own lights (%s): %d light%s%s.", S.bg == BG_ARENA ? "arena" : "stage", kTimeNames[S.time], n, n == 1 ? "" : "s",
                      e.fog_type != 0 ? " and fog" : "");
        ui::rich(b);
    } else {
        ui::checkbox("Lit", &S.lit);
    }
    if (ui::begin_props("##lights", 72)) {
        if (!env && S.lit) {
            prop_slider("Ambient", "##amb", &S.ambient, 0.0f, 1.0f, "%.2f");
            prop_slider("Light", "##dif", &S.diffuse, 0.0f, 1.0f, "%.2f");
            ui::prop_label("");
            ui::checkbox("Light follows the camera", &S.light_follows);
            prop_slider("Light yaw", "##ly", &S.light_yaw, -3.14f, 3.14f, "%.2f");
            prop_slider("Light pitch", "##lp", &S.light_pitch, -1.5f, 1.5f, "%.2f");
        }
        ui::prop_heading("Fill or rim light");
        ui::prop_label("");
        if (ui::checkbox("On##fill", &S.fill_on,
                         "A second light on the models only (the place keeps its own lights), added to the lights above.\n"
                         "Turn it towards the camera's back (yaw near 180) for a rim light that outlines the models.")) {
            dirty = true;
        }
        if (S.fill_on) {
            ui::prop_label("Colour");
            ImGui::ColorEdit3("##fillc", S.fill_color, ImGuiColorEditFlags_NoInputs);
            prop_slider("Strength", "##fs", &S.fill_strength, 0.0f, 2.0f, "%.2f");
            ui::prop_label("");
            ui::checkbox("Follows the camera##fill", &S.fill_follows);
            float yd = S.fill_yaw * 180.0f / kPi, pd = S.fill_pitch * 180.0f / kPi;
            if (prop_slider(S.fill_follows ? "From" : "Yaw", "##fy", &yd, -180.0f, 180.0f, "%.0f deg")) {
                S.fill_yaw = yd * kPi / 180.0f;
            }
            if (S.fill_follows) {
                ui::tooltip("0 deg is the camera's side; near 180 deg the light comes from behind the models (a rim light)");
            }
            if (prop_slider("Height", "##fp", &pd, -89.0f, 89.0f, "%.0f deg")) {
                S.fill_pitch = pd * kPi / 180.0f;
            }
        }
        ui::end_props();
    }
}

void SceneTab::camera_ui()
{
    if (ui::begin_props("##cam", 72)) {
        prop_slider("Field of view", "##fov", &S.fov, 10.0f, 90.0f, "%.0f");
        float yp[2] = { S.yaw * 180.0f / kPi, S.pitch * 180.0f / kPi };
        ui::prop_label("Yaw, pitch");
        if (ui::drag_floatn("##yp", yp, 2, 0.5f, -360.0f, 360.0f, "%.1f")) {
            S.yaw = yp[0] * kPi / 180.0f;
            S.pitch = std::max(-1.5f, std::min(1.5f, yp[1] * kPi / 180.0f));
        }
        prop_drag("Distance", "##dist", &S.dist, 1.0f, 1.0f, 100000.0f, "%.1f");
        prop_drag3("Target", "##target", S.target, 1.0f, -100000.0f, 100000.0f, "%.1f");
        ui::prop_label("");
        if (ui::checkbox("Frame every model when the scene opens", &S.frame_all_on_open,
                         "Saved in the scene file: whoever opens it (or captures it from the command line) gets every\n"
                         "visible model in the picture, seen from this direction with this field of view.")) {
            dirty = true;
        }
        ui::end_props();
    }
    caption("Left drag: orbit. Right or middle drag: pan. Wheel: zoom.");
}

void SceneTab::capture_ui(Context& ctx)
{
    static const struct { const char* name; int w, h; } presets_[] = {
        { "1280x720 (HD)", 1280, 720 }, { "1920x1080 (Full HD)", 1920, 1080 }, { "2560x1440", 2560, 1440 }, { "3840x2160 (4K)", 3840, 2160 },
        { "7680x4320 (8K)", 7680, 4320 }, { "2048x2048", 2048, 2048 }, { "4096x4096", 4096, 4096 },
    };
    if (ui::begin_props("##cap", 72)) {
        ui::prop_label("Size");
        ui::checkbox("The view's size", &S.cap_window);
        if (S.cap_window) {
            ImGui::SameLine(0, ui::px(8));
            ImGui::AlignTextToFramePadding();
            ui::text_dim("%s", fmt_size(cap.req_w, cap.req_h).c_str());
        } else {
            ui::prop_label("Preset");
            if (ui::begin_combo("##preset", fmt_size(S.cap_w, S.cap_h).c_str(), ImGui::GetContentRegionAvail().x)) {
                for (const auto& p : presets_) {
                    if (ImGui::Selectable(p.name, S.cap_w == p.w && S.cap_h == p.h)) {
                        S.cap_w = p.w;
                        S.cap_h = p.h;
                    }
                }
                ImGui::EndCombo();
            }
            int wh[2] = { S.cap_w, S.cap_h };
            ui::prop_label("Pixels");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputInt2("##wh", wh)) {
                S.cap_w = std::max(16, std::min(7680, wh[0]));
                S.cap_h = std::max(16, std::min(7680, wh[1]));
            }
            if ((long long)S.cap_w * S.cap_h > 7680LL * 4320LL) {
                ui::prop_label("");
                ui::status(ui::Status::Warn, "Larger than 8K in all: refused");
            }
        }
        ui::prop_label("");
        ui::checkbox("Transparent background", &S.cap_transparent);
        ui::end_props();
    }
    if (!S.cap_window) {
        caption("The view shows the middle of a wider or taller picture as the view's shape allows.");
    }
    if (ui::button("Capture" TK_ELLIPSIS "##c", 0, nullptr, "Save the scene as a PNG", !cap.running && !write_running && !objs.empty() && !ctx.dialog_open())) {
        capture_dialog(ctx);
    }
    if (cap.running && !cap.anim) {
        ImGui::SameLine(0, ui::px(8));
        ImGui::AlignTextToFramePadding();
        ui::text_dim("tile %d of %d", cap.tile + 1, cap.nx * cap.ny);
    } else if (write_running) {
        ImGui::SameLine(0, ui::px(8));
        ImGui::AlignTextToFramePadding();
        ui::text_dim("writing" TK_ELLIPSIS);
    }
    if (!cap.last_msg.empty()) {
        ui::rich(cap.last_msg, 0, ui::Font::Caption, cap.last_ok ? ui::pal().dim : ui::pal().err);
    }
}

void SceneTab::draw_side(Context& ctx)
{
    float sp = ui::px(4);
    SceneObject* o = cur();
    bool have = o != nullptr && o->model != nullptr;

    if (have) {
        if (begin_fold("Selected model", &fold_obj)) {
            object_ui(ctx);
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
        char jt[32];
        if (sel_joint >= 0) {
            std::snprintf(jt, sizeof(jt), "Joint %d##jf", sel_joint);
        } else {
            std::snprintf(jt, sizeof(jt), "Joint##jf");
        }
        if (begin_fold(jt, &fold_joint)) {
            joint_ui(ctx);
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
        char ik_sub[24] = "";
        if (!o->ik.empty()) {
            std::snprintf(ik_sub, sizeof(ik_sub), "%zu %s", o->ik.size(), o->ik.size() == 1 ? "chain" : "chains");
        }
        if (begin_fold("IK", &fold_ik, ik_sub)) {
            ik_ui(*o);
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
        if (begin_fold("Pose presets", &fold_presets)) {
            presets_ui(ctx);
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
    }
    if (begin_fold("Background", &fold_bg)) {
        background_ui(ctx);
    }
    end_fold();
    ImGui::Dummy(ImVec2(1, sp));
    if (begin_fold("Lights", &fold_lights)) {
        lights_ui();
    }
    end_fold();
    ImGui::Dummy(ImVec2(1, sp));
    if (begin_fold("Camera", &fold_cam)) {
        camera_ui();
    }
    end_fold();
    ImGui::Dummy(ImVec2(1, sp));
    if (begin_fold("Capture", &fold_cap)) {
        capture_ui(ctx);
    }
    end_fold();
    ImGui::Dummy(ImVec2(1, sp));
    if (begin_fold("Animated capture", &fold_anim)) {
        anim_ui(ctx);
    }
    end_fold();
    if (have) {
        ImGui::Dummy(ImVec2(1, sp));
        if (begin_fold("Expressions", &fold_expr)) {
            caption("The game's monsters carry no facial animation (no eye or mouth texture swaps and no blend shapes), so there is nothing to "
                    "offer here: pose a jaw or head joint where the model has one.");
        }
        end_fold();
    }
}

void SceneTab::draw_panel(Context& ctx)
{
    ctx_ = &ctx;
    if (!ctx.engine_busy()) {
        for (SceneObject& o : objs) {
            if (o.model == nullptr && !o.load_failed) {
                load_object(ctx, o);
            }
        }
        ensure_env(ctx);
        double now = ImGui::GetTime();
        float dt = last_time > 0 ? (float)std::min(0.1, now - last_time) : 0.0f;
        last_time = now;
        update_poses(cap.running ? 0.0f : dt);
        posed_this_frame = true;
        if (pending_frame_fit && !cap.running) {
            bool loaded = true;
            for (const SceneObject& o : objs) {
                loaded = loaded && (o.model != nullptr || o.load_failed);
            }
            /* the picture the framing is for: a command-line capture's size, the scene's capture size, or the view */
            const Options& op = options();
            bool cli_cap = (!op.scene_capture.empty() || !op.scene_anim.empty()) && !cli_started;
            int w = cli_cap && op.capture_w > 0 ? op.capture_w : (S.cap_window || !cli_cap) ? cap.req_w : S.cap_w;
            int h = cli_cap && op.capture_h > 0 ? op.capture_h : (S.cap_window || !cli_cap) ? cap.req_h : S.cap_h;
            if (loaded && w > 0 && h > 0) {
                pending_frame_fit = false;
                if (frame_fit((float)w / (float)h)) {
                    ctx.log(Level::Info, "[scene] framed every model for %dx%d: target %.1f %.1f %.1f, distance %.1f", w, h, S.target[0], S.target[1],
                            S.target[2], S.dist);
                }
            }
        }
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float split_w = std::round(ui::px(8)), gap = ui::px(12);
    float right_w = std::round(std::min(ui::px(350), std::max(ui::px(280), avail.x * 0.25f)));

    if (list_w <= 0) {
        list_w = (float)std::atof(ctx.setting("scene_list_w", "0").c_str());
        if (list_w <= 0) {
            list_w = ui::px(300);
        }
    }
    float max_left = std::max(ui::px(220), avail.x - right_w - ui::px(280) - split_w - gap);
    list_w = std::round(std::clamp(list_w, ui::px(220), max_left));

    ImGui::BeginChild("##left", ImVec2(list_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    objects_ui(ctx);
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    joints_ui(ctx);
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = list_w;
    if (ui::splitter("##listsplit", &w, ui::px(220), max_left, avail.y)) {
        list_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("scene_list_w", std::to_string((int)list_w));
    }
    ImGui::SameLine(0, ui::px(2));
    float top = std::round(ui::font(ui::Font::FrameTitle)->FontSize * 0.5f);
    ImVec2 c = ImGui::GetCursorScreenPos();
    float vw = std::max(ui::px(80), avail.x - list_w - split_w - ui::px(4) - gap - right_w);
    ImGui::SetCursorScreenPos(ImVec2(c.x, c.y + top));
    view_hole(ctx, "##view", ImVec2(vw, avail.y - top), hole);
    ImGui::SetCursorScreenPos(ImVec2(c.x + vw + gap, c.y));
    ImGui::BeginChild("##right", ImVec2(right_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_None);
    draw_side(ctx);
    ImGui::EndChild();
}

void SceneTab::draw_viewport_ui(Context& ctx)
{
    float x, y, w, h;

    ctx.viewport_rect(x, y, w, h);
    vp = make_viewproj(S, x, y, w, h);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    if (cap.running) {
        char b[96];
        if (cap.anim) {
            std::snprintf(b, sizeof(b), "Capturing %s: frame %d of %d", fmt_size(cap.W, cap.H).c_str(), cap.frame + 1, cap.nframes);
        } else {
            std::snprintf(b, sizeof(b), "Capturing %s: tile %d of %d", fmt_size(cap.W, cap.H).c_str(), cap.tile + 1, cap.nx * cap.ny);
        }
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), ui::pal().well);
        ImVec2 ts = ImGui::CalcTextSize(b);
        dl->AddText(ImVec2(std::round(x + (w - ts.x) * 0.5f), std::round(y + h * 0.5f)), ui::pal().text, b);
        return;
    }
    if (ctx.engine_busy()) {
        return;
    }
    tm_clicked = tm_on && tm_down && !tm_prev;
    tm_prev = tm_down;
    if (!ik_input() && !overlay_input()) {
        camera_input(x, y, w, h);
    }
    if (objs.empty()) {
        const char* t = "Add a monster (Models, Add" TK_ELLIPSIS ") or open a scene.";
        ImVec2 ts = ImGui::CalcTextSize(t);
        ImVec2 at(std::round(x + (w - ts.x) * 0.5f), std::round(y + h * 0.5f));
        dl->AddText(ImVec2(at.x + 1, at.y + 1), overlay::joint_outline, t); /* on the picture: light text with a shadow, readable on any background */
        dl->AddText(at, overlay::label, t);
        return;
    }
    const SceneObject* o = cur();
    if (o == nullptr || o->model == nullptr || !show_joints) {
        return;
    }
    dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, y + h), true);
    for (int j = 0; (size_t)(j + 1) * 16 <= worlds.size(); j++) {
        float sx, sy, px, py;
        int p = mv_model_joint_parent(o->model, j);

        if (!vp.project(&worlds[(size_t)j * 16 + 12], sx, sy)) {
            continue;
        }
        if (p >= 0 && vp.project(&worlds[(size_t)p * 16 + 12], px, py)) {
            dl->AddLine(ImVec2(px, py), ImVec2(sx, sy), overlay::bone, 1.0f);
        }
    }
    for (int j = 0; (size_t)(j + 1) * 16 <= worlds.size(); j++) {
        float sx, sy;

        if (!mv_model_joint_editable(o->model, j) || !vp.project(&worlds[(size_t)j * 16 + 12], sx, sy)) {
            continue;
        }
        bool ed = j < (int)o->edits.size() && !mv_edit_is_identity(&o->edits[(size_t)j]);
        ImU32 c = j == sel_joint ? overlay::joint_selected : ed ? overlay::joint_edited : overlay::joint;
        dl->AddCircleFilled(ImVec2(sx, sy), j == sel_joint ? 5.0f : 3.5f, c);
        dl->AddCircle(ImVec2(sx, sy), j == sel_joint ? 5.0f : 3.5f, overlay::joint_outline);
    }
    if (o->ik_sel >= 0 && o->ik_sel < (int)o->ik.size()) {
        const IkChain& c = o->ik[(size_t)o->ik_sel];
        float tx, ty, px, py, ex, ey;
        if (vp.project(c.target, tx, ty)) {
            ImU32 col = c.pinned ? overlay::ik_pinned : overlay::ik_target;
            if ((size_t)(c.end + 1) * 16 <= worlds.size() && vp.project(&worlds[(size_t)c.end * 16 + 12], ex, ey)) {
                dl->AddLine(ImVec2(ex, ey), ImVec2(tx, ty), overlay::ik_line, 1.0f);
            }
            dl->AddRect(ImVec2(tx - 7, ty - 7), ImVec2(tx + 7, ty + 7), col, 0.0f, 0, ik_drag ? 3.0f : 2.0f);
            if (c.solver == IK_TWO_BONE && vp.project(c.pole, px, py)) {
                dl->AddCircle(ImVec2(px, py), 5.0f, overlay::ik_pole, 12, 1.5f);
            }
        }
    }
    if (show_rings && sel_joint >= 0) {
        const ImU32* cols = overlay::axis;
        for (int a = 0; a < 3; a++) {
            std::vector<ImVec2> pts;
            bool front;
            ring_points(a, pts, front);
            if (pts.size() > 1) {
                dl->AddPolyline(pts.data(), (int)pts.size(), cols[a], 0, drag_axis == a ? 3.5f : 2.0f);
            }
        }
        if (drag_axis >= 0) {
            char b[48];
            std::snprintf(b, sizeof(b), "%c %+.1f deg", "XYZ"[drag_axis], last_deg);
            dl->AddText(ImVec2(ImGui::GetIO().MousePos.x + 14, ImGui::GetIO().MousePos.y + 8), overlay::label, b);
        }
    }
    dl->PopClipRect();
}

#include "scene_ik_anim.inc" /* stage 2: IK and animated captures (methods of SceneTab) */

/* ---- test hooks -------------------------------------------------------------------------------------------------------------- */

bool parse3(const std::string& s, float v[3])
{
    return std::sscanf(s.c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) == 3;
}

bool near3(const float* a, const float* b, float tol)
{
    return std::fabs(a[0] - b[0]) <= tol && std::fabs(a[1] - b[1]) <= tol && std::fabs(a[2] - b[2]) <= tol;
}

bool SceneTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    ctx_ = &ctx;
    SceneObject* o = cur();
    auto need_obj = [&]() {
        if (o == nullptr || o->model == nullptr) {
            ctx.test_fail("scene." + verb + ": no model selected");
            return false;
        }
        return true;
    };
    auto joint_arg = [&](const std::string& a, std::string& rest) {
        size_t c = a.find(':');
        rest = c == std::string::npos ? std::string() : a.substr(c + 1);
        return std::atoi(a.substr(0, c).c_str());
    };

    if (verb == "add") { /* add:<group>:<id> or add:<monster id> */
        int g = 0, id = 0;
        if (std::sscanf(arg.c_str(), "%d:%d", &g, &id) != 2) {
            g = 0;
            id = (int)std::strtol(arg.c_str(), nullptr, 0);
        }
        size_t before = objs.size();
        add_object(ctx, g, id, -2, 0);
        if (objs.size() == before) {
            ctx.test_fail("scene.add: nothing added for " + arg);
        }
    } else if (verb == "select") {
        select(std::atoi(arg.c_str()));
    } else if (verb == "duplicate") {
        duplicate_selected();
    } else if (verb == "delete") {
        delete_selected();
    } else if (verb == "new") {
        new_scene();
    } else if (verb == "pos" || verb == "rot") {
        if (!need_obj()) {
            return true;
        }
        if (!parse3(arg, verb == "pos" ? o->pos : o->rot)) {
            return false;
        }
    } else if (verb == "scale") {
        if (need_obj()) {
            o->scale = (float)std::atof(arg.c_str());
        }
    } else if (verb == "visible") {
        if (need_obj()) {
            o->visible = std::atoi(arg.c_str()) != 0;
        }
    } else if (verb == "set") {
        if (need_obj()) {
            o->set = std::atoi(arg.c_str());
            o->frame = 0;
            o->playing = false;
        }
    } else if (verb == "frame") {
        if (need_obj()) {
            o->frame = (float)std::atof(arg.c_str());
            o->playing = false;
        }
    } else if (verb == "play") {
        if (need_obj()) {
            o->playing = std::atoi(arg.c_str()) != 0;
        }
    } else if (verb == "joint") {
        sel_joint = std::atoi(arg.c_str());
    } else if (verb == "jrot" || verb == "jscale") { /* jrot:<joint>:x,y,z */
        std::string rest;
        int j = joint_arg(arg, rest);
        if (!need_obj() || j < 0 || j >= (int)o->edits.size()) {
            ctx.test_fail("scene." + verb + ": bad joint " + arg);
            return true;
        }
        if (!parse3(rest, verb == "jrot" ? o->edits[(size_t)j].rot : o->edits[(size_t)j].scale)) {
            return false;
        }
        sel_joint = j;
        dirty = true;
    } else if (verb == "resetjoint") {
        reset_joint(arg.empty() ? sel_joint : std::atoi(arg.c_str()));
    } else if (verb == "resetall") {
        reset_all_joints();
    } else if (verb == "ring") { /* ring:<axis 0-2>:<degrees>: what a drag of the ring does */
        int a = 0;
        float d = 0;
        if (!need_obj() || std::sscanf(arg.c_str(), "%d:%f", &a, &d) != 2 || a < 0 || a > 2 || sel_joint < 0) {
            ctx.test_fail("scene.ring: needs a selected joint and <axis>:<degrees>");
            return true;
        }
        MvJointEdit from = o->edits[(size_t)sel_joint];
        rotate_joint_about(a, d, from);
    } else if (verb == "pickjoint") { /* a click on the joint's dot, through the same picking as the mouse */
        int j = std::atoi(arg.c_str());
        float sx, sy;
        update_poses(0);
        if (!need_obj() || (size_t)(j + 1) * 16 > worlds.size() || !vp.project(&worlds[(size_t)j * 16 + 12], sx, sy)) {
            ctx.test_fail("scene.pickjoint: joint " + arg + " is not on screen");
            return true;
        }
        int got = pick_joint(sx, sy, 7.0f);
        sel_joint = got;
        scroll_joint = true;
        ctx.log(Level::Info, "[scene] picked joint %d at %.0f,%.0f", got, sx, sy);
    } else if (verb == "pickring") { /* a click on the selected joint's ring <axis> (on its point at 45 degrees), then a drag by <deg> */
        int a = 0;
        float deg = 0;
        if (!need_obj() || std::sscanf(arg.c_str(), "%d:%f", &a, &deg) != 2 || sel_joint < 0) {
            ctx.test_fail("scene.pickring: needs a selected joint and <axis>:<degrees>");
            return true;
        }
        update_poses(0);
        std::vector<ImVec2> pts;
        bool front;
        ring_points(a, pts, front);
        if (pts.size() < 8) {
            ctx.test_fail("scene.pickring: the ring is not on screen");
            return true;
        }
        float ang = 0;
        ImVec2 p = pts[6];
        int got = pick_ring(p.x, p.y, ang);
        if (got != a) {
            ctx.test_fail("scene.pickring: the click found ring " + std::to_string(got));
            return true;
        }
        MvJointEdit from = o->edits[(size_t)sel_joint];
        rotate_joint_about(a, deg, from);
        ctx.log(Level::Info, "[scene] ring %d picked, turned by %.1f degrees", got, deg);
    } else if (verb == "ringdrag") { /* ringdrag:<axis>:<screen degrees>: a mouse drag along the selected joint's ring, through ImGui's input queue */
        int a = 0;
        float deg = 0;
        if (!need_obj() || std::sscanf(arg.c_str(), "%d:%f", &a, &deg) != 2 || sel_joint < 0) {
            ctx.test_fail("scene.ringdrag: needs a selected joint and <axis>:<degrees>");
            return true;
        }
        update_poses(0);
        std::vector<ImVec2> pts;
        bool front;
        float jp[3], ax[3][3], cx, cy;
        ring_points(a, pts, front);
        if (pts.size() < 8 || !joint_frame(sel_joint, jp, ax) || !vp.project(jp, cx, cy)) {
            ctx.test_fail("scene.ringdrag: the ring is not on screen");
            return true;
        }
        ImVec2 p = pts[6];
        float a0 = std::atan2(p.y - cy, p.x - cx), r = std::sqrt((p.x - cx) * (p.x - cx) + (p.y - cy) * (p.y - cy));
        auto at = [cx, cy, r](float ang) { return ImVec2(cx + r * std::cos(ang), cy + r * std::sin(ang)); };
        auto ev = [this](ImVec2 q, bool down) {
            return [this, q, down]() {
                tm_on = true;
                tm_pos = q;
                tm_down = down;
            };
        };
        mouse_q.push_back(ev(p, false));
        mouse_q.push_back(ev(p, true));
        for (int i = 1; i <= 10; i++) {
            mouse_q.push_back(ev(at(a0 + deg * kPi / 180.0f * (float)i / 10.0f), true));
        }
        mouse_q.push_back(ev(at(a0 + deg * kPi / 180.0f), false));
        mouse_q.push_back([]() {});
        mouse_q.push_back([this]() {
            tm_on = false;
            const SceneObject* s = cur();
            if (s != nullptr && sel_joint >= 0 && ctx_ != nullptr) {
                const float* r3 = s->edits[(size_t)sel_joint].rot;
                ctx_->log(Level::Info, "[scene] after the drag joint %d turn is %.2f %.2f %.2f", sel_joint, r3[0], r3[1], r3[2]);
            }
        });
        ctx.log(Level::Info, "[scene] dragging ring %d by %.1f degrees on screen (its axis points %s the camera)", a, deg, front ? "at" : "away from");
    } else if (verb == "presetsave") {
        if (!save_preset(ctx, arg)) {
            ctx.test_fail("scene.presetsave failed");
        }
    } else if (verb == "presetapply") {
        if (!apply_preset(ctx, arg)) {
            ctx.test_fail("scene.presetapply failed");
        }
    } else if (verb == "bg") {
        static const char* const k[5] = { "solid", "gradient", "image", "arena", "stage" };
        int i = 0;
        while (i < 5 && arg != k[i]) {
            i++;
        }
        if (i == 5) {
            return false;
        }
        S.bg = i;
    } else if (verb == "bgtop" || verb == "bgbottom") {
        if (!parse3(arg, verb == "bgtop" ? S.bg_top : S.bg_bottom)) {
            return false;
        }
    } else if (verb == "bgimage") {
        set_bg_image(ctx, arg);
        if (backdrop == nullptr) {
            ctx.test_fail("scene.bgimage: not loaded");
        }
    } else if (verb == "fit") {
        S.bg_fit = std::atoi(arg.c_str());
    } else if (verb == "arena" || verb == "stage") {
        S.bg = verb == "arena" ? BG_ARENA : BG_STAGE;
        (verb == "arena" ? S.arena : S.stage) = std::atoi(arg.c_str());
        ensure_env(ctx);
    } else if (verb == "time") {
        S.time = std::max(0, std::min(2, std::atoi(arg.c_str())));
    } else if (verb == "envlights") {
        S.env_lights = std::atoi(arg.c_str()) != 0;
    } else if (verb == "envfog") {
        S.env_fog = std::atoi(arg.c_str()) != 0;
    } else if (verb == "animscenery") {
        S.animate_scenery = std::atoi(arg.c_str()) != 0;
        scenery_time = 0;
    } else if (verb == "cam") { /* cam:<yaw deg>,<pitch deg>,<distance> */
        float v[3];
        if (!parse3(arg, v)) {
            return false;
        }
        S.yaw = v[0] * kPi / 180.0f;
        S.pitch = v[1] * kPi / 180.0f;
        S.dist = v[2];
    } else if (verb == "target") {
        if (!parse3(arg, S.target)) {
            return false;
        }
    } else if (verb == "fov") {
        S.fov = (float)std::atof(arg.c_str());
    } else if (verb == "frameenv") {
        frame_env();
    } else if (verb == "frameall") {
        update_poses(0);
        frame_all();
    } else if (verb == "lights") { /* lights:<lit 0|1>,<ambient>,<diffuse> */
        float v[3];
        if (!parse3(arg, v)) {
            return false;
        }
        S.lit = v[0] != 0;
        S.ambient = v[1];
        S.diffuse = v[2];
    } else if (verb == "capture") { /* capture:<png>[:<W>x<H>|:view][:t] */
        std::string path = arg, opt;
        size_t c = arg.find(':', 3); /* skip a drive letter */
        if (c != std::string::npos) {
            path = arg.substr(0, c);
            opt = arg.substr(c + 1);
        }
        int w = cap.req_w, h = cap.req_h;
        bool t = false;
        if (!opt.empty() && opt[0] != 'v' && opt[0] != 't') {
            std::sscanf(opt.c_str(), "%dx%d", &w, &h);
        }
        t = opt.find(":t") != std::string::npos || opt == "t";
        if (!start_capture(ctx, path, w, h, t, false)) {
            ctx.test_fail("scene.capture refused");
        }
    } else if (verb == "tilesize") {
        force_tile = std::atoi(arg.c_str());
    } else if (verb == "keepheld") {
        if (cur() != nullptr) {
            cur()->keep_held = std::atoi(arg.c_str()) != 0;
            update_poses(0);
        }
    } else if (verb == "expectkeepheld") {
        if (cur() == nullptr || cur()->keep_held != (std::atoi(arg.c_str()) != 0)) {
            ctx.test_fail("keep held items: " + std::string(cur() && cur()->keep_held ? "1" : "0") + ", expected " + arg);
        }
    } else if (verb == "expectheld") { /* expectheld:<n>: held items of the selected model */
        int n = cur() != nullptr && cur()->model != nullptr ? mv_model_held_count(cur()->model) : -1;
        if (n != std::atoi(arg.c_str())) {
            ctx.test_fail("held items " + std::to_string(n) + ", expected " + arg);
        }
    } else if (verb == "expectjointdist") { /* expectjointdist:<a>:<b>:<min>:<max>: world distance of two joints of the selected model */
        int a = -1, b = -1;
        float lo = 0, hi = 0;
        update_poses(0);
        SceneObject* o = cur();
        int n = o != nullptr && o->model != nullptr ? mv_model_joint_count(o->model) : 0;
        if (std::sscanf(arg.c_str(), "%d:%d:%f:%f", &a, &b, &lo, &hi) != 4 || a < 0 || b < 0 || a >= n || b >= n) {
            ctx.test_fail("scene.expectjointdist: bad argument " + arg);
        } else {
            std::vector<float> w((size_t)n * 16);
            mv_model_joint_worlds(o->model, w.data());
            float d = 0;
            for (int k = 0; k < 3; k++) {
                float t = w[(size_t)a * 16 + 12 + (size_t)k] - w[(size_t)b * 16 + 12 + (size_t)k];
                d += t * t;
            }
            d = std::sqrt(d);
            ctx.log(Level::Info, "[scene] joints %d and %d are %.3f apart", a, b, d);
            if (!(d >= lo && d <= hi)) {
                ctx.test_fail("joints " + std::to_string(a) + " and " + std::to_string(b) + " are " + std::to_string(d) + " apart, expected " +
                              std::to_string(lo) + " to " + std::to_string(hi));
            }
        }
    } else if (verb == "hideplace") {
        S.hide_place = std::atoi(arg.c_str()) != 0;
    } else if (verb == "expecthideplace") {
        if (S.hide_place != (std::atoi(arg.c_str()) != 0)) {
            ctx.test_fail("hide place " + std::string(S.hide_place ? "1" : "0") + ", expected " + arg);
        }
    } else if (verb == "fill") {
        S.fill_on = std::atoi(arg.c_str()) != 0;
    } else if (verb == "fillcolor") {
        parse3(arg, S.fill_color);
    } else if (verb == "fillstrength") {
        S.fill_strength = (float)std::atof(arg.c_str());
    } else if (verb == "filldir") { /* filldir:<yaw deg>,<pitch deg> */
        float y = 0, p = 0;
        if (std::sscanf(arg.c_str(), "%f,%f", &y, &p) == 2) {
            S.fill_yaw = y * kPi / 180.0f;
            S.fill_pitch = p * kPi / 180.0f;
        }
    } else if (verb == "fillfollows") {
        S.fill_follows = std::atoi(arg.c_str()) != 0;
    } else if (verb == "expectfill") { /* expectfill:<on>,<r>,<g>,<b>,<strength>,<yaw deg>,<pitch deg>,<follows> */
        float v[8] = { 0 };
        if (std::sscanf(arg.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) != 8) {
            ctx.test_fail("scene.expectfill: bad argument " + arg);
        } else {
            float h[8] = { S.fill_on ? 1.0f : 0.0f, S.fill_color[0], S.fill_color[1], S.fill_color[2], S.fill_strength, S.fill_yaw * 180.0f / kPi,
                           S.fill_pitch * 180.0f / kPi, S.fill_follows ? 1.0f : 0.0f };
            for (int k = 0; k < 8; k++) {
                if (std::fabs(h[k] - v[k]) > 0.01f) {
                    char b[300];
                    std::snprintf(b, sizeof(b), "fill light %g,%g,%g,%g,%g,%g,%g,%g, expected %s", h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], arg.c_str());
                    ctx.test_fail(b);
                    break;
                }
            }
        }
    } else if (verb == "frameopen") {
        S.frame_all_on_open = std::atoi(arg.c_str()) != 0;
    } else if (verb == "framefit") { /* framefit:<W>x<H> */
        int w = 0, h = 0;
        update_poses(0);
        if (std::sscanf(arg.c_str(), "%dx%d", &w, &h) != 2 || h <= 0 || !frame_fit((float)w / (float)h)) {
            ctx.test_fail("scene.framefit failed");
        }
    } else if (verb == "viewdrag" || verb == "viewwheel") { /* viewdrag:<dx>,<dy>[,<button>] from the view's middle; viewwheel:<n> (real mouse events) */
        float dx = 0, dy = 0;
        int b = 0;
        float c[6] = { S.yaw, S.pitch, S.dist, S.target[0], S.target[1], S.target[2] };
        std::memcpy(cam_mark, c, sizeof(c));
        ImVec2 mid(vp.vx + vp.vw * 0.5f, vp.vy + vp.vh * 0.5f);
        if (verb == "viewwheel") {
            mouse.wheel(mid, (float)std::atof(arg.c_str()));
        } else if (std::sscanf(arg.c_str(), "%f,%f,%d", &dx, &dy, &b) >= 2) {
            mouse.drag(mid, ImVec2(mid.x + dx, mid.y + dy), b);
        } else {
            return false;
        }
    } else if (verb == "expectview") { /* expectview:changed|same: the camera since the last viewdrag / viewwheel */
        float c[6] = { S.yaw, S.pitch, S.dist, S.target[0], S.target[1], S.target[2] };
        bool changed = std::memcmp(c, cam_mark, sizeof(c)) != 0;
        if (changed != (arg != "same")) {
            ctx.test_fail("scene.expectview:" + arg + " but the camera " + (changed ? "moved" : "did not move"));
        }
    } else if (verb == "viewclickjoint") { /* viewclickjoint:<joint>: a real mouse click on the joint's dot in the view */
        int j = std::atoi(arg.c_str());
        float sx, sy;
        update_poses(0);
        if (!need_obj() || (size_t)(j + 1) * 16 > worlds.size() || !vp.project(&worlds[(size_t)j * 16 + 12], sx, sy)) {
            ctx.test_fail("scene.viewclickjoint: joint " + arg + " is not on screen");
            return true;
        }
        float c[6] = { S.yaw, S.pitch, S.dist, S.target[0], S.target[1], S.target[2] };
        std::memcpy(cam_mark, c, sizeof(c));
        mouse.click(ImVec2(sx, sy));
    } else if (verb == "camlog") {
        ctx.log(Level::Info, "[scene] camera yaw %.2f pitch %.2f distance %.1f target %.1f %.1f %.1f fov %.0f", S.yaw * 180.0f / kPi, S.pitch * 180.0f / kPi,
                S.dist, S.target[0], S.target[1], S.target[2], S.fov);
    } else if (verb == "expectdist") { /* expectdist:<min>:<max> the camera's distance */
        float lo = 0, hi = 0;
        if (std::sscanf(arg.c_str(), "%f:%f", &lo, &hi) != 2 || !(S.dist >= lo && S.dist <= hi)) {
            ctx.test_fail("camera distance " + std::to_string(S.dist) + ", expected " + arg);
        }
    } else if (verb == "piecemask") { /* piecemask:<piece>:<hex mask> (test: hide parts of a scenery piece at every time of day) */
        unsigned k = 0, mask = 0;
        if (std::sscanf(arg.c_str(), "%u:%x", &k, &mask) == 2 && k < 20) {
            envdef.place[k].pobj_mask[0] = envdef.place[k].pobj_mask[1] = envdef.place[k].pobj_mask[2] = mask;
        }
    } else if (verb == "save") {
        if (!save_scene(ctx, arg)) {
            ctx.test_fail("scene.save failed");
        }
    } else if (verb == "open") {
        if (!open_scene(ctx, arg)) {
            ctx.test_fail("scene.open failed");
        }
    } else if (verb == "expectobjects") {
        if ((int)objs.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("scene has " + std::to_string(objs.size()) + " objects, expected " + arg);
        }
    } else if (verb == "expectlabel") {
        if (o == nullptr || o->label.find(arg) == std::string::npos) {
            ctx.test_fail("selected object is " + (o != nullptr ? o->label : std::string("nothing")) + ", expected " + arg);
        }
    } else if (verb == "expectjoint") {
        if (sel_joint != std::atoi(arg.c_str())) {
            ctx.test_fail("selected joint " + std::to_string(sel_joint) + ", expected " + arg);
        }
    } else if (verb == "expectjrot" || verb == "expectjscale") { /* expectjrot:<joint>:x,y,z (0.05 tolerance) */
        std::string rest;
        int j = joint_arg(arg, rest);
        float v[3];
        if (!need_obj() || j < 0 || j >= (int)o->edits.size() || !parse3(rest, v)) {
            ctx.test_fail("scene." + verb + ": bad argument " + arg);
            return true;
        }
        const float* got = verb == "expectjrot" ? o->edits[(size_t)j].rot : o->edits[(size_t)j].scale;
        if (!near3(got, v, 0.05f)) {
            char b[160];
            std::snprintf(b, sizeof(b), "joint %d %s is %.3f,%.3f,%.3f, expected %s", j, verb == "expectjrot" ? "turn" : "scale", got[0], got[1], got[2],
                          rest.c_str());
            ctx.test_fail(b);
        }
    } else if (verb == "expectedited") {
        int n = 0;
        if (o != nullptr) {
            for (const MvJointEdit& e : o->edits) {
                n += !mv_edit_is_identity(&e);
            }
        }
        if (n != std::atoi(arg.c_str())) {
            ctx.test_fail("edited joints " + std::to_string(n) + ", expected " + arg);
        }
    } else if (verb == "expectjointmoved") { /* expectjointmoved:<joint>:1|0 - its world position differs from the unedited pose */
        std::string rest;
        int j = joint_arg(arg, rest);
        if (!need_obj() || (size_t)(j + 1) * 16 > worlds.size()) {
            ctx.test_fail("scene.expectjointmoved: bad joint");
            return true;
        }
        update_poses(0);
        std::vector<float> edited_w = worlds;
        std::vector<MvJointEdit> keep = o->edits;
        std::fill(o->edits.begin(), o->edits.end(), kIdentity);
        update_poses(0);
        std::vector<float> plain_w = worlds;
        o->edits = keep;
        update_poses(0);
        float d = 0;
        for (int k = 0; k < 3; k++) {
            d = std::max(d, std::fabs(edited_w[(size_t)j * 16 + 12 + k] - plain_w[(size_t)j * 16 + 12 + k]));
        }
        bool moved = d > 0.01f;
        int chain = 0;
        for (int p = j; p >= 0; p = mv_model_joint_parent(o->model, p)) {
            chain++;
        }
        ctx.log(Level::Info, "[scene] joint %d moved by %.3f (at %.2f %.2f %.2f, %d joints up to the root, parent %d)", j, d, edited_w[(size_t)j * 16 + 12],
                edited_w[(size_t)j * 16 + 13], edited_w[(size_t)j * 16 + 14], chain, mv_model_joint_parent(o->model, j));
        if (moved != (std::atoi(rest.c_str()) != 0)) {
            ctx.test_fail("joint " + std::to_string(j) + (moved ? " moved" : " did not move"));
        }
    } else if (verb == "expectcapture") { /* expectcapture:ok|fail */
        if (cap.last_ok != (arg == "ok")) {
            ctx.test_fail("last capture: " + cap.last_msg);
        }
    } else if (verb == "expectpresets") {
        refresh_presets(ctx);
        if ((int)presets.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("presets " + std::to_string(presets.size()) + ", expected " + arg);
        }
    } else if (verb == "ikadd") { /* ikadd:<end joint> */
        if (!need_obj() || !add_chain(*o, std::atoi(arg.c_str()))) {
            ctx.test_fail("scene.ikadd: no chain for joint " + arg);
            return true;
        }
        ctx.log(Level::Info, "[scene] IK chain: joint %d from joint %d", o->ik.back().end, o->ik.back().root);
    } else if (verb == "ikselect") {
        if (need_obj()) {
            o->ik_sel = std::atoi(arg.c_str());
        }
    } else if (verb == "ikroot" || verb == "iksolver" || verb == "iktarget" || verb == "iktargetrel" || verb == "ikpole" || verb == "ikpin" ||
               verb == "iksolve" || verb == "ikpolenow") {
        if (!need_obj() || o->ik_sel < 0 || o->ik_sel >= (int)o->ik.size()) {
            ctx.test_fail("scene." + verb + ": no IK chain selected");
            return true;
        }
        IkChain& c = o->ik[(size_t)o->ik_sel];
        bool solve = true;
        if (verb == "ikroot") {
            c.root = std::atoi(arg.c_str());
        } else if (verb == "iksolver") {
            c.solver = arg == "ccd" ? IK_CCD : IK_TWO_BONE;
        } else if (verb == "iktarget") {
            if (!parse3(arg, c.target)) {
                return false;
            }
        } else if (verb == "iktargetrel") { /* relative to where the end joint is now */
            float d[3];
            std::vector<float> w;
            if (!parse3(arg, d) || !pose_fn(*o)(o->edits, w)) {
                return false;
            }
            for (int k = 0; k < 3; k++) {
                c.target[k] = w[(size_t)c.end * 16 + 12 + (size_t)k] + d[k];
            }
        } else if (verb == "ikpole") {
            if (!parse3(arg, c.pole)) {
                return false;
            }
        } else if (verb == "ikpolenow") {
            std::vector<float> w;
            pose_fn(*o)(o->edits, w);
            ik_default_pole(o->model, c, w, vp.eye, c.pole);
            solve = false;
        } else if (verb == "ikpin") {
            c.pinned = std::atoi(arg.c_str()) != 0;
            solve = false;
        }
        if (solve) {
            ik_last = solve_chain(*o, c);
            ctx.log(Level::Info, "[scene] IK solve: %.4f from the target, reach %.2f%s, %d steps%s%s", ik_last.error, ik_last.reach,
                    ik_last.out_of_reach ? ", out of reach" : "", ik_last.steps, ik_last.note.empty() ? "" : ", ", ik_last.note.c_str());
        }
        update_poses(0);
    } else if (verb == "expectikerror") { /* the end joint is within <arg> of the target (for a target in reach) */
        if (!need_obj() || o->ik_sel < 0) {
            return true;
        }
        if (!(ik_last.error <= (float)std::atof(arg.c_str())) || !ik_last.ok) {
            ctx.test_fail("IK error " + std::to_string(ik_last.error) + ", expected at most " + arg);
        }
    } else if (verb == "expectikreach") { /* expectikreach:1 = the target was in reach */
        if (ik_last.out_of_reach == (std::atoi(arg.c_str()) != 0)) {
            ctx.test_fail(std::string("IK target ") + (ik_last.out_of_reach ? "out of reach" : "in reach"));
        }
    } else if (verb == "expectikend") { /* the end joint's distance from the target after a fresh pose (pins included) is at most <arg> */
        if (!need_obj() || o->ik_sel < 0) {
            return true;
        }
        update_poses(0);
        const IkChain& c = o->ik[(size_t)o->ik_sel];
        std::vector<float> w((size_t)mv_model_joint_count(o->model) * 16);
        mv_model_joint_worlds(o->model, w.data());
        const float* e = &w[(size_t)c.end * 16 + 12];
        float d = std::sqrt((e[0] - c.target[0]) * (e[0] - c.target[0]) + (e[1] - c.target[1]) * (e[1] - c.target[1]) + (e[2] - c.target[2]) * (e[2] - c.target[2]));
        ctx.log(Level::Info, "[scene] joint %d is %.4f from its target", c.end, d);
        if (!(d <= (float)std::atof(arg.c_str()))) {
            ctx.test_fail("IK end " + std::to_string(d) + " from the target, expected at most " + arg);
        }
    } else if (verb == "expectpoleside") { /* the middle joint lies on the bend point's side of the root-target line */
        if (!need_obj() || o->ik_sel < 0) {
            return true;
        }
        const IkChain& c = o->ik[(size_t)o->ik_sel];
        std::vector<float> w;
        pose_fn(*o)(o->edits, w);
        int mid = ik_middle(o->model, c, w);
        if (mid < 0) {
            ctx.test_fail("no middle joint");
            return true;
        }
        const float* a = &w[(size_t)c.root * 16 + 12];
        const float* b = &w[(size_t)mid * 16 + 12];
        float dir[3], kb[3], kp[3], l = 0;
        for (int k = 0; k < 3; k++) {
            dir[k] = c.target[k] - a[k];
            l += dir[k] * dir[k];
        }
        l = std::sqrt(l);
        for (int k = 0; k < 3; k++) {
            dir[k] /= std::max(l, 1e-9f);
        }
        float db = 0, dp = 0;
        for (int k = 0; k < 3; k++) {
            db += (b[k] - a[k]) * dir[k];
            dp += (c.pole[k] - a[k]) * dir[k];
        }
        float side = 0;
        for (int k = 0; k < 3; k++) {
            kb[k] = b[k] - a[k] - dir[k] * db;
            kp[k] = c.pole[k] - a[k] - dir[k] * dp;
            side += kb[k] * kp[k];
        }
        ctx.log(Level::Info, "[scene] middle joint %d on the bend side: %s (%.3f)", mid, side > 0 ? "yes" : "no", side);
        if ((side > 0) != (std::atoi(arg.c_str()) != 0)) {
            ctx.test_fail("the middle joint is on the wrong side");
        }
    } else if (verb == "ikstress") { /* every joint as the end of a chain, a target 0.3 of the reach away: finite poses, close for reachable targets */
        if (!need_obj()) {
            return true;
        }
        std::vector<MvJointEdit> keep = o->edits;
        std::vector<IkChain> keep_ik = o->ik;
        int keep_sel = o->ik_sel;
        int n = mv_model_joint_count(o->model), chains = 0, bad = 0, far = 0, game_ik = 0;
        float worst = 0, maxerr = (float)std::atof(arg.c_str());
        for (int solver = 0; solver < 2; solver++) {
            for (int j = 0; j < n; j++) {
                o->edits = keep;
                std::vector<float> w;
                pose_fn(*o)(o->edits, w);
                IkChain c;
                c.end = j;
                c.solver = solver;
                c.root = ik_suggest_root(o->model, j, 2, w);
                if (c.root < 0 || !mv_model_joint_editable(o->model, j)) {
                    continue;
                }
                bool through_game_ik = false;
                for (int q : ik_chain(o->model, c.root, j)) {
                    through_game_ik = through_game_ik || mv_model_joint_game_ik(o->model, q) != 0;
                }
                if (through_game_ik) {
                    game_ik++;
                    continue;
                }
                ik_default_pole(o->model, c, w, vp.eye, c.pole);
                float reach = 0;
                std::vector<int> ch = ik_chain(o->model, c.root, j);
                for (size_t q = 1; q < ch.size(); q++) {
                    float d2 = 0;
                    for (int k = 0; k < 3; k++) {
                        float d = w[(size_t)ch[q] * 16 + 12 + (size_t)k] - w[(size_t)ch[q - 1] * 16 + 12 + (size_t)k];
                        d2 += d * d;
                    }
                    reach += std::sqrt(d2);
                }
                for (int k = 0; k < 3; k++) {
                    c.target[k] = w[(size_t)j * 16 + 12 + (size_t)k] + (k == 0 ? 0.3f : k == 1 ? 0.2f : -0.1f) * reach;
                }
                IkResult r = ik_solve(o->model, o->edits, c, pose_fn(*o));
                chains++;
                bool finite_pose = r.ok;
                for (const MvJointEdit& e : o->edits) {
                    finite_pose = finite_pose && std::isfinite(e.rot[0]) && std::isfinite(e.rot[1]) && std::isfinite(e.rot[2]);
                }
                if (!finite_pose) {
                    bad++;
                    ctx.log(Level::Error, "[scene] IK stress: joint %d (root %d, solver %d) gave no finite pose", j, c.root, solver);
                } else if (r.reach > 1e-3f && !r.out_of_reach) {
                    worst = std::max(worst, r.error / r.reach);
                    if (r.error / r.reach > maxerr) {
                        far++;
                        ctx.log(Level::Info, "[scene] IK stress: joint %d from %d (%s): %.3f of its reach %.2f from the target, %d steps", j, c.root, solver ? "joint by joint" : "two bones", r.error / r.reach, r.reach, r.steps);
                    }
                }
            }
        }
        std::string gj, ge;
        for (int j = 0; j < n; j++) {
            int g = mv_model_joint_game_ik(o->model, j);
            (g == 1 ? gj : g == 2 ? ge : gj) += g != 0 ? " " + std::to_string(j) : std::string();
        }
        if (!gj.empty() || !ge.empty()) {
            ctx.log(Level::Info, "[scene] the game's own IK: joints%s; targets%s", gj.c_str(), ge.c_str());
        }
        o->edits = keep;
        o->ik = keep_ik;
        o->ik_sel = keep_sel;
        update_poses(0);
        ctx.log(Level::Info, "[scene] IK stress: %d chains, %d without a finite pose, %d off by more than %.3f of their reach, worst %.4f; %d chains through the "
                "game's own IK joints left out", chains, bad, far, maxerr, worst, game_ik);
        if (bad != 0) {
            ctx.test_fail("IK stress: chains without a finite pose");
        }
    } else if (verb == "ikdrag") { /* ikdrag:<dx>,<dy>: a mouse drag of the target square by that many pixels, through ImGui's input queue */
        float dx = 0, dy = 0, tx, ty;
        if (!need_obj() || o->ik_sel < 0 || std::sscanf(arg.c_str(), "%f,%f", &dx, &dy) != 2 || !vp.project(o->ik[(size_t)o->ik_sel].target, tx, ty)) {
            ctx.test_fail("scene.ikdrag: no target on screen");
            return true;
        }
        auto ev = [this](ImVec2 q, bool down) {
            return [this, q, down]() {
                tm_on = true;
                tm_pos = q;
                tm_down = down;
            };
        };
        mouse_q.push_back(ev(ImVec2(tx, ty), false));
        mouse_q.push_back(ev(ImVec2(tx, ty), true));
        for (int i = 1; i <= 8; i++) {
            mouse_q.push_back(ev(ImVec2(tx + dx * (float)i / 8.0f, ty + dy * (float)i / 8.0f), true));
        }
        mouse_q.push_back(ev(ImVec2(tx + dx, ty + dy), false));
        mouse_q.push_back([]() {});
        mouse_q.push_back([this]() { tm_on = false; });
    } else if (verb == "expectikstable") { /* solving again changes no joint by more than <arg> degrees */
        if (!need_obj() || o->ik_sel < 0) {
            return true;
        }
        std::vector<MvJointEdit> before = o->edits;
        IkResult r = solve_chain(*o, o->ik[(size_t)o->ik_sel]);
        float d = 0;
        for (size_t i = 0; i < before.size() && i < o->edits.size(); i++) {
            for (int k = 0; k < 3; k++) {
                float x = std::fabs(before[i].rot[k] - o->edits[i].rot[k]);
                d = std::max(d, std::min(x, 360.0f - x));
            }
        }
        ctx.log(Level::Info, "[scene] IK solved again: joints moved by up to %.4f degrees, %.4f from the target", d, r.error);
        if (!(d <= (float)std::atof(arg.c_str()))) {
            ctx.test_fail("IK not stable: " + std::to_string(d) + " degrees");
        }
    } else if (verb == "ikpoleflip") { /* the bend point mirrored across the root-target line, then a solve */
        if (!need_obj() || o->ik_sel < 0) {
            return true;
        }
        IkChain& c = o->ik[(size_t)o->ik_sel];
        std::vector<float> w;
        pose_fn(*o)(o->edits, w);
        const float* a = &w[(size_t)c.root * 16 + 12];
        float dir[3], l = 0, dp = 0;
        for (int k = 0; k < 3; k++) {
            dir[k] = c.target[k] - a[k];
            l += dir[k] * dir[k];
        }
        l = std::sqrt(l);
        for (int k = 0; k < 3; k++) {
            dir[k] /= std::max(l, 1e-9f);
            dp += (c.pole[k] - a[k]) * dir[k];
        }
        for (int k = 0; k < 3; k++) {
            float on = a[k] + dir[k] * dp;
            c.pole[k] = 2.0f * on - c.pole[k];
        }
        ik_last = solve_chain(*o, c);
        update_poses(0);
    } else if (verb == "expectikchains") {
        if (o == nullptr || (int)o->ik.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("IK chains " + std::to_string(o != nullptr ? o->ik.size() : 0) + ", expected " + arg);
        }
    } else if (verb == "expectikgoal") { /* expectikgoal:<target joint>:<goal joint> */
        std::string rest;
        int j = joint_arg(arg, rest);
        int g = need_obj() ? mv_model_joint_ik_goal(o->model, j) : -2;
        ctx.log(Level::Info, "[scene] game IK target %d follows joint %d", j, g);
        if (g != std::atoi(rest.c_str())) {
            ctx.test_fail("game IK target " + std::to_string(j) + " follows joint " + std::to_string(g) + ", expected " + rest);
        }
    } else if (verb == "ikgoals") { /* logs every game IK target and the joint it follows */
        if (need_obj()) {
            std::string t;
            for (int j = 0; j < mv_model_joint_count(o->model); j++) {
                if (mv_model_joint_game_ik(o->model, j) == 2) {
                    t += " " + std::to_string(j) + "->" + std::to_string(mv_model_joint_ik_goal(o->model, j));
                }
            }
            ctx.log(Level::Info, "[scene] game IK targets:%s", t.c_str());
        }
    } else if (verb == "jmove") { /* jmove:<joint>:x,y,z */
        std::string rest;
        int j = joint_arg(arg, rest);
        if (!need_obj() || j < 0 || j >= (int)o->edits.size() || !parse3(rest, o->edits[(size_t)j].trans)) {
            ctx.test_fail("scene.jmove: bad argument " + arg);
        }
    } else if (verb == "animformat") {
        S.anim_format = arg == "gif" ? ANIM_GIF : arg == "png" ? ANIM_PNGSEQ : ANIM_APNG;
    } else if (verb == "animfps") {
        S.anim_fps = std::atoi(arg.c_str()) == 60 ? 60 : 30;
    } else if (verb == "animplay") {
        S.anim_play = std::atoi(arg.c_str()) != 0;
    } else if (verb == "animscene") {
        S.anim_scene = std::atoi(arg.c_str()) != 0;
    } else if (verb == "animloop") {
        S.anim_loop = std::atoi(arg.c_str()) != 0;
    } else if (verb == "animrange") { /* animrange:<a>-<b> (b empty = the set's end) */
        size_t d = arg.find('-');
        S.anim_start = (float)std::atof(arg.substr(0, d).c_str());
        S.anim_end = d == std::string::npos || d + 1 >= arg.size() ? -1.0f : (float)std::atof(arg.substr(d + 1).c_str());
    } else if (verb == "turntable") { /* turntable:<degrees>[:<frames>] */
        float deg = 0;
        int fr = S.turn_frames;
        std::sscanf(arg.c_str(), "%f:%d", &deg, &fr);
        S.turn_deg = deg;
        S.turn_frames = std::max(1, fr);
    } else if (verb == "gifbg") { /* gifbg:transparent | gifbg:r,g,b */
        if (arg == "transparent") {
            S.gif_transparent = true;
        } else if (parse3(arg, S.gif_bg)) {
            S.gif_transparent = false;
        } else {
            return false;
        }
    } else if (verb == "cancelat") {
        anim_cancel_at = std::atoi(arg.c_str());
    } else if (verb == "anim") { /* anim:<path>[:<W>x<H>|:view][:t] */
        std::string path = arg, opt;
        size_t c = arg.find(':', 3);
        if (c != std::string::npos) {
            path = arg.substr(0, c);
            opt = arg.substr(c + 1);
        }
        int w = cap.req_w, h = cap.req_h;
        if (!opt.empty() && opt[0] != 'v' && opt[0] != 't') {
            std::sscanf(opt.c_str(), "%dx%d", &w, &h);
        }
        bool t = opt.find(":t") != std::string::npos || opt == "t";
        if (!start_anim(ctx, path, w, h, t, false)) {
            ctx.test_fail("scene.anim refused");
        }
        anim_cancel_at = -1;
    } else if (verb == "expectanimframes") {
        std::string why;
        int n = anim_plan(why);
        if (n != std::atoi(arg.c_str())) {
            ctx.test_fail("the animation has " + std::to_string(n) + " frames, expected " + arg + (why.empty() ? "" : " (" + why + ")"));
        }
    } else if (verb == "expectfile" || verb == "expectnofile") {
        std::error_code ec;
        bool there = std::filesystem::exists(u8path(arg), ec);
        if (there != (verb == "expectfile")) {
            ctx.test_fail(arg + (there ? " exists" : " does not exist"));
        }
    } else if (verb == "envinfo") { /* logs the environment's placements, lights and fog */
        for (size_t k = 0; k < scenery.size(); k++) {
            const MvPlacement& p = envdef.place[k];
            const MvModelInfo* in = scenery[k] != nullptr ? mv_model_info(scenery[k]) : nullptr;
            ctx.log(Level::Info, "[scene] piece %zu: id %d %s at %.0f %.0f %.0f rot %.0f %.0f %.0f shown %d%d%d fog %d%d%d hidden parts %X %X %X bounds %.0f..%.0f %.0f..%.0f %.0f..%.0f", k,
                    p.model_id, scenery[k] != nullptr ? "loaded" : "-", p.pos[0], p.pos[1], p.pos[2], p.rot_deg[0], p.rot_deg[1], p.rot_deg[2], p.shown[0], p.shown[1],
                    p.shown[2], p.fog[0], p.fog[1], p.fog[2], (unsigned)p.pobj_mask[0], (unsigned)p.pobj_mask[1], (unsigned)p.pobj_mask[2],
                    in ? in->bmin[0] : 0, in ? in->bmax[0] : 0, in ? in->bmin[1] : 0, in ? in->bmax[1] : 0, in ? in->bmin[2] : 0, in ? in->bmax[2] : 0);
            if (arg == "materials" && scenery[k] != nullptr) {
                mv_model_dump_materials(scenery[k], [](void* u, const char* line) { static_cast<Context*>(u)->log(Level::Info, "[scene]     %s", line); }, &ctx);
            }
        }
        for (int t = 0; t < 3; t++) {
            const MvEnv& e = envdef.env[t];
            ctx.log(Level::Info, "[scene] time %d: fog type %d colour %02X%02X%02X%02X %.0f..%.0f", t, e.fog_type, e.fog_color[0], e.fog_color[1], e.fog_color[2],
                    e.fog_color[3], e.fog_start, e.fog_end);
            for (int l = 0; l < 8; l++) {
                const MvEnvLight& li = e.light[l];
                if (li.type != 0) {
                    ctx.log(Level::Info, "[scene]   light %d type %d flags %X colour %02X%02X%02X%02X pos %.0f %.0f %.0f", l, li.type, li.flags, li.color[0], li.color[1],
                            li.color[2], li.color[3], li.pos[0], li.pos[1], li.pos[2]);
                }
            }
        }
    } else if (verb == "expectenv") { /* expectenv:<pieces loaded> */
        int n = 0;
        for (MvModel* m : scenery) {
            n += m != nullptr;
        }
        if (n != std::atoi(arg.c_str())) {
            ctx.test_fail("scenery pieces " + std::to_string(n) + ", expected " + arg);
        }
    } else {
        return false;
    }
    return true;
}

} // namespace

TK_REGISTER_TAB(SceneTab, 15);

} // namespace tk

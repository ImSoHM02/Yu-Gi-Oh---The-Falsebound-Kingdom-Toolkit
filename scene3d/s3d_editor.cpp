/*
 * The 3D scene editor (s3d_editor.h): models, the picture, the view's input, the handles, the outliner, the fields, undo. The asset
 * browser and its thumbnails are in s3d_browser.cpp, the test hooks in s3d_test.cpp.
 */
#include "s3d_editor.h"

#include "sc_readback.h"
#include "tk_docks.h"
#include "tk_ui.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tk::s3d {

/* The view's overlay is part of the picture (DESIGN.md, the Viewport Exception): fixed colours readable over any place. */
namespace ov {
const ImU32 axis[3] = { IM_COL32(240, 70, 70, 255), IM_COL32(70, 220, 90, 255), IM_COL32(80, 130, 255, 255) };
const ImU32 axis_hot = IM_COL32(255, 230, 90, 255);
const ImU32 plane = IM_COL32(255, 230, 90, 90);
const ImU32 select = IM_COL32(255, 220, 60, 255);
const ImU32 select2 = IM_COL32(255, 220, 60, 140);
const ImU32 grid = IM_COL32(255, 255, 255, 38);
const ImU32 grid_axis = IM_COL32(255, 255, 255, 80);
const ImU32 outline = IM_COL32(0, 0, 0, 170);
const ImU32 label = IM_COL32(255, 255, 255, 255);
const ImU32 frame_dim = IM_COL32(0, 0, 0, 110);
const ImU32 frame_line = IM_COL32(255, 255, 255, 200);
} // namespace ov

/* ---- assets -------------------------------------------------------------------------------------------------------------------- */

std::string Asset::key() const
{
    char b[64];
    switch (kind) {
    case Battle:
        std::snprintf(b, sizeof b, "battle:%d:%d", a, p);
        return b;
    case Local:
        std::snprintf(b, sizeof b, "local:%d:%d", a, p);
        return b;
    case Scene:
        std::snprintf(b, sizeof b, "scene:%d", a);
        return b;
    case Monster:
        std::snprintf(b, sizeof b, "monster:%d", a);
        return b;
    case File:
        return file;
    default:
        return std::string();
    }
}

bool Asset::parse(const std::string& s, Asset& out)
{
    out = Asset();
    int x = 0, y = 0;
    char tail = 0;
    if (std::sscanf(s.c_str(), "battle:%d:%d%c", &x, &y, &tail) == 2 && x >= 0 && x < 50 && y >= 0 && y < 100) {
        out.kind = Battle, out.a = x, out.p = y;
        return true;
    }
    if (std::sscanf(s.c_str(), "local:%d:%d%c", &x, &y, &tail) == 2 && x >= 0 && x < 30 && y >= 0 && y < 100) {
        out.kind = Local, out.a = x, out.p = y;
        return true;
    }
    if (std::sscanf(s.c_str(), "scene:%d%c", &x, &tail) == 1 && x >= 0) {
        out.kind = Scene, out.a = x;
        return true;
    }
    if (std::sscanf(s.c_str(), "monster:%d%c", &x, &tail) == 1 && x >= 0) {
        out.kind = Monster, out.a = x;
        return true;
    }
    if (!s.empty() && s.find(':') == std::string::npos) {
        out.kind = File, out.file = s;
        return true;
    }
    return false;
}

/* ---- life ---------------------------------------------------------------------------------------------------------------------- */

Editor::Editor() = default;

Editor::~Editor()
{
    disc_closing();
}

void Editor::disc_opened(Context& ctx)
{
    disc_closing();
    ctx_ = &ctx;
    build_items(ctx);
    std::string g = ctx.setting(name + "_3d_grid", "10");
    grid = std::max(1.0f, (float)std::atof(g.c_str()));
    angle_step = std::max(1.0f, (float)std::atof(ctx.setting(name + "_3d_angle", "15").c_str()));
    cam_mode = ctx.setting(name + "_3d_cam", "0") == "1" ? 1 : 0;
}

void Editor::disc_closing()
{
    for (auto& it : models) {
        if (it.second.mesh != nullptr) {
            s3d_mesh_free(it.second.mesh);
        }
        if (it.second.m != nullptr) {
            mv_model_free(it.second.m);
        }
    }
    models.clear();
    infos.clear();
    for (int c = 0; c < CatCount; c++) {
        cats[c].clear();
    }
    thumb_queue.clear();
    thumb_busy.clear();
    for (auto& t : thumbs) {
        if (t.second.state == 1) {
            t.second.state = 0;
        }
    }
    undo_stack.clear();
    redo_stack.clear();
    sel.clear();
    marker_sel = -1;
    browse_sel = -1;
    browse_part = -1;
}

/* ---- models -------------------------------------------------------------------------------------------------------------------- */

const MvEntry* Editor::entry(Context& ctx, const Asset& a) const
{
    const MvCatalog* c = ctx.has_disc() ? ctx.disc().cat : nullptr;
    int group = -1, id = 0;
    switch (a.kind) {
    case Asset::Monster:
        group = 0, id = a.a;
        break;
    case Asset::Scene:
        group = 1, id = a.a;
        break;
    case Asset::Battle:
        group = 2, id = a.a * 100 + a.p;
        break;
    case Asset::Local:
        group = 3, id = a.a * 100 + a.p;
        break;
    default:
        return nullptr;
    }
    for (int i = 0; c != nullptr && i < c->n; i++) {
        if (c->e[i].kind == MV_KIND_MODEL && c->e[i].group == group && c->e[i].id == id) {
            return &c->e[i];
        }
    }
    return nullptr;
}

MvModel* Editor::model(Context& ctx, const Asset& a)
{
    if (a.kind == Asset::None || !ctx.has_disc()) {
        return nullptr;
    }
    std::string k = a.key();
    auto it = models.find(k);
    if (it != models.end()) {
        return it->second.m;
    }
    if (ctx.engine_busy()) {
        return nullptr;
    }
    ModelSlot& s = models[k];
    char err[200] = "";
    if (a.kind == Asset::File) {
        std::vector<uint8_t> b;
        if (host == nullptr || !host->asset_bytes(a, b) || b.empty()) {
            s.failed = true;
            s.err = "the file is not read";
            return nullptr;
        }
        MvEntry e{};
        e.kind = MV_KIND_MODEL;
        e.group = 2;
        std::snprintf(e.label, sizeof e.label, "%s", a.file.c_str());
        e.size = (uint32_t)b.size();
        s.m = mv_model_load_bytes(&e, b.data(), b.size(), err, sizeof err);
    } else {
        const MvEntry* e = entry(ctx, a);
        if (e == nullptr) {
            s.failed = true;
            s.err = "not on this disc";
            return nullptr;
        }
        s.m = mv_model_load(ctx.disc().mv, e, err, sizeof err);
    }
    if (s.m == nullptr) {
        s.failed = true;
        s.err = err;
        return nullptr;
    }
    mv_model_build(s.m);
    s.mesh = s3d_mesh_build(s.m);
    int lens[MV_MAX_SETS];
    mv_model_anim_lengths(s.m, lens);
    s.lens0 = lens[0];
    return s.m;
}

void Editor::forget_model(const Asset& a)
{
    infos.erase(a.key());
    auto it = models.find(a.key());
    if (it == models.end()) {
        return;
    }
    if (it->second.mesh != nullptr) {
        s3d_mesh_free(it->second.mesh);
    }
    if (it->second.m != nullptr) {
        mv_model_free(it->second.m);
    }
    models.erase(it);
}

const S3dMesh* Editor::mesh(Context& ctx, const Asset& a)
{
    if (model(ctx, a) == nullptr) {
        return nullptr;
    }
    return models[a.key()].mesh;
}

uint32_t Editor::asset_size(Context& ctx, const Asset& a)
{
    if (a.kind == Asset::File) {
        for (const AssetItem& it : mod_assets) {
            if (it.asset == a) {
                return it.size;
            }
        }
        std::vector<uint8_t> b;
        return host != nullptr && host->asset_bytes(a, b) ? (uint32_t)b.size() : 0;
    }
    const MvEntry* e = entry(ctx, a);
    if (e != nullptr && a.kind == Asset::Monster) {
        const ArcInfo* in = arc_info(ctx, a); /* a monster record is a 0x80000 slot; the archive's own size is its header's */
        return in != nullptr ? in->size : e->size;
    }
    return e != nullptr ? e->size : 0;
}

bool Editor::asset_raw(Context& ctx, const Asset& a, std::vector<uint8_t>& out)
{
    out.clear();
    if (a.kind == Asset::File) {
        return host != nullptr && host->asset_bytes(a, out) && !out.empty();
    }
    const MvEntry* e = entry(ctx, a);
    if (e == nullptr || ctx.engine_busy() || e->size == 0) {
        return false;
    }
    out.resize(e->size);
    int64_t got = mv_disc_read(ctx.disc().mv, e->path, e->offset, out.data(), out.size());
    if (got <= 0) {
        out.clear();
        return false;
    }
    out.resize((size_t)got);
    return true;
}

const ArcInfo* Editor::arc_info(Context& ctx, const Asset& a, std::string* why)
{
    if (a.kind == Asset::None || !ctx.has_disc()) {
        if (why != nullptr) {
            *why = "no asset";
        }
        return nullptr;
    }
    std::string k = a.key();
    auto it = infos.find(k);
    if (it == infos.end()) {
        if (ctx.engine_busy()) {
            if (why != nullptr) {
                *why = "busy";
            }
            return nullptr;
        }
        InfoSlot& s = infos[k];
        std::vector<uint8_t> b;
        if (!asset_raw(ctx, a, b)) {
            s.err = a.kind == Asset::File ? "the file is not read" : entry(ctx, a) == nullptr ? "not on this disc" : "cannot be read from the disc";
        } else {
            s.read = true;
            tk::s3d::arc_info(b.data(), b.size(), s.info);
        }
        it = infos.find(k);
    }
    if (!it->second.read) {
        if (why != nullptr) {
            *why = it->second.err;
        }
        return nullptr;
    }
    if (why != nullptr) {
        *why = it->second.info.why;
    }
    return &it->second.info;
}

V3 Editor::world_point(const Object& o, const float local[3])
{
    float r[9];
    mv_euler_to_mtx(o.rot, r);
    V3 p(local[0] * o.scale[0], local[1] * o.scale[1], local[2] * o.scale[2]);
    return mul3(r, p) + V3(o.pos);
}

bool Editor::ground_at_center(Context& ctx, V3& out)
{
    if (vp.vw <= 0 || vp.vh <= 0) {
        out = V3(cam.target.x, 0, cam.target.z);
        return false;
    }
    return ground_at(ctx, vp.vx + vp.vw * 0.5f, vp.vy + vp.vh * 0.5f, out);
}

void Editor::sync_models(Context& ctx)
{
    for (const Object& o : objs) {
        model(ctx, o.asset);
    }
    for (const Object& o : decor) {
        model(ctx, o.asset);
    }
}

bool Editor::object_box(Context& ctx, const Object& o, V3& lo, V3& hi)
{
    const S3dMesh* m = mesh(ctx, o.asset);
    if (m == nullptr) {
        MvModel* mm = model(ctx, o.asset);
        if (mm == nullptr) {
            return false;
        }
        const MvModelInfo* in = mv_model_info(mm);
        lo = V3(in->bmin), hi = V3(in->bmax);
        return true;
    }
    if (o.part >= 0 && o.part < m->n_parts && m->pbox[o.part * 6] <= m->pbox[o.part * 6 + 3]) {
        lo = V3(&m->pbox[o.part * 6]), hi = V3(&m->pbox[o.part * 6 + 3]);
        return true;
    }
    lo = V3(m->bmin), hi = V3(m->bmax);
    return m->n_tris > 0;
}

/* ---- the picture --------------------------------------------------------------------------------------------------------------- */

void Editor::current_camera(V3& eye, V3& at, float& fov) const
{
    if (look_through) {
        eye = V3(look_eye), at = V3(look_at), fov = look_fov;
        if (len(eye - at) < 1e-3f) {
            at = eye + V3(0, 0, -1);
        }
        return;
    }
    eye = cam.eye(), at = cam.target, fov = cam.fov;
}

void Editor::draw_objects(Context& ctx, const V3& eye, const V3& at, bool for_thumb)
{
    (void)for_thumb;
    const MvEnv* e = has_env ? &env : nullptr;
    bool lit_env = false;
    for (int l = 0; e != nullptr && l < 8; l++) {
        lit_env = lit_env || e->light[l].type != 0;
    }
    V3 back = norm(eye - at);
    if (e != nullptr && env_lights && lit_env) {
        mv_stage_lights_env(e);
    } else {
        mv_stage_lights_viewer(1, 0.55f, 0.75f, std::atan2(back.x, back.z) - 0.6f, 0.7f);
    }
    bool fog_on = e != nullptr && env_fog && e->fog_type > 0;
    bool any_fog = false;
    int n = (int)objs.size();
    for (int k = 0; k < n; k++) {
        int i = rules.reverse_order ? n - 1 - k : k;
        const Object& o = objs[(size_t)i];
        auto it = models.find(o.asset.key());
        if (!o.shown || it == models.end() || it->second.m == nullptr) {
            continue;
        }
        MvModel* m = it->second.m;
        mv_model_set_transform(m, o.pos, o.rot, o.scale);
        int len0 = it->second.lens0;
        bool play = o.anim_set == 0 && len0 > 0;
        mv_model_apply_pose(m, play ? 0 : -1, play ? std::fmod(anim_time, (float)len0) : 0.0f, nullptr);
        any_fog = any_fog || (fog_on && o.fog);
        mv_stage_fog(fog_on && o.fog ? e : nullptr);
        s3d_draw(m, 0, o.part, o.pobj_mask);
        s3d_draw(m, 1, o.part, o.pobj_mask);
    }
    /* decor: far to near (the battle draws its monsters so), with the fog when any scenery takes it */
    std::vector<std::pair<float, const Object*>> order;
    V3 fwd = norm(at - eye);
    for (const Object& o : decor) {
        auto it = models.find(o.asset.key());
        if (o.shown && it != models.end() && it->second.m != nullptr) {
            order.push_back({ dot(V3(o.pos) - eye, fwd), &o });
        }
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    mv_stage_fog(any_fog ? e : nullptr);
    for (auto& d : order) {
        const Object& o = *d.second;
        auto& s = models[o.asset.key()];
        mv_model_set_transform(s.m, o.pos, o.rot, o.scale);
        bool play = o.anim_set >= 0 && s.lens0 > 0;
        mv_model_apply_pose(s.m, play ? 0 : -1, 0.0f, nullptr);
        mv_stage_draw(s.m, 0);
        mv_stage_draw(s.m, 1);
    }
}

void Editor::render(Context& ctx, int x, int y, int w, int h)
{
    ctx_ = &ctx;
    if (ctx.engine_busy() || w <= 0 || h <= 0) {
        return;
    }
    sync_models(ctx);
    vp_fb[0] = x, vp_fb[1] = y, vp_fb[2] = w, vp_fb[3] = h;
    V3 eye, at;
    float fov;
    current_camera(eye, at, fov);
    float d = len(eye - at);
    MvStageCam c{};
    eye.to(c.eye);
    at.to(c.target);
    c.fov_deg = fov;
    c.near_z = std::max(0.5f, std::min(10.0f, d * 0.01f));
    c.far_z = 60000.0f;
    c.full_w = c.tile_w = w;
    c.full_h = c.tile_h = h;
    c.vp_x = x;
    c.vp_y = y;
    if (mv_stage_begin(&c)) {
        /* the empty view's ground: a fixed dark gradient (a picture, not the interface) */
        static const float top[3] = { 0.20f, 0.22f, 0.26f }, bottom[3] = { 0.08f, 0.08f, 0.09f };
        mv_stage_bg_gradient(top, bottom);
        draw_objects(ctx, eye, at, false);
        mv_stage_end();
    }
    if (cap_state == 1 && thumb_busy.empty()) {
        /* a picture of the view (with the battle camera: its 4:3 picture) */
        int cx = x, cy = y, cw = w, ch = h;
        if (look_through) {
            if ((float)w / (float)h > look_aspect) {
                cw = (int)std::lround(h * look_aspect);
                cx = x + (w - cw) / 2;
            } else {
                ch = (int)std::lround(w / look_aspect);
                cy = y + (h - ch) / 2;
            }
        }
        std::string why;
        if (readback_request(cx, cy, cw, ch, why)) {
            cap_state = 2;
            cap_w = cw, cap_h = ch;
        }
        return;
    }
    thumb_render(ctx); /* last: a thumbnail drawn under the panels and read back (s3d_browser.cpp) */
}

void Editor::frame(Context& ctx)
{
    ctx_ = &ctx;
    double now = ImGui::GetTime();
    float dt = last_time > 0 ? (float)std::min(0.1, now - last_time) : 0.0f;
    last_time = now;
    if (animate) {
        anim_time += dt * 30.0f;
    }
    mouse.step();
    if (!sel.empty() && sel[0] >= 0 && sel[0] < (int)objs.size() && objs[(size_t)sel[0]].group >= 0) {
        active_group = objs[(size_t)sel[0]].group;
    }
    if (!tq.empty()) {
        tq.front()();
        tq.pop_front();
    }
    thumb_poll(ctx);
    if (cap_state == 2) {
        std::vector<uint8_t> rgba;
        std::string why;
        int r = readback_poll(rgba, why);
        if (r != 0) {
            cap_ok = r == 1 && rgba.size() >= (size_t)cap_w * cap_h * 4;
            if (cap_ok) {
                for (size_t i = 0; i < (size_t)cap_w * cap_h; i++) {
                    rgba[i * 4 + 3] = 255;
                }
                cap_ok = mv_png_write(cap_path.c_str(), rgba.data(), cap_w, cap_h) != 0;
            }
            ctx.log(cap_ok ? Level::Info : Level::Error, "%s: view picture %s (%dx%d)%s.", place_label.c_str(), cap_path.c_str(), cap_w, cap_h,
                    cap_ok ? "" : " not written");
            cap_state = 0;
            cap_done++;
        }
    }
}

/* ---- undo ---------------------------------------------------------------------------------------------------------------------- */

void Editor::push_undo()
{
    if (rules.host_undo) {
        if (host != nullptr) {
            host->snapshot();
        }
        return;
    }
    Snap s;
    s.objs = objs;
    s.host = host != nullptr ? host->snapshot() : std::string();
    undo_stack.push_back(std::move(s));
    if (undo_stack.size() > 200) {
        undo_stack.erase(undo_stack.begin());
    }
    redo_stack.clear();
}

void Editor::cancel_undo()
{
    if (rules.host_undo) {
        if (host != nullptr) {
            host->drop_snapshot();
        }
    } else if (!undo_stack.empty()) {
        undo_stack.pop_back();
    }
}

bool Editor::undo()
{
    if (undo_stack.empty() || rules.read_only || rules.host_undo) {
        return false;
    }
    Snap cur;
    cur.objs = objs;
    cur.host = host != nullptr ? host->snapshot() : std::string();
    redo_stack.push_back(std::move(cur));
    Snap s = std::move(undo_stack.back());
    undo_stack.pop_back();
    objs = s.objs;
    if (host != nullptr) {
        host->restore(*this, s.host);
    }
    sel.erase(std::remove_if(sel.begin(), sel.end(), [&](int i) { return i < 0 || i >= (int)objs.size(); }), sel.end());
    return true;
}

bool Editor::redo()
{
    if (redo_stack.empty() || rules.read_only || rules.host_undo) {
        return false;
    }
    Snap cur;
    cur.objs = objs;
    cur.host = host != nullptr ? host->snapshot() : std::string();
    undo_stack.push_back(std::move(cur));
    Snap s = std::move(redo_stack.back());
    redo_stack.pop_back();
    objs = s.objs;
    if (host != nullptr) {
        host->restore(*this, s.host);
    }
    sel.erase(std::remove_if(sel.begin(), sel.end(), [&](int i) { return i < 0 || i >= (int)objs.size(); }), sel.end());
    return true;
}

/* ---- selection and framing ----------------------------------------------------------------------------------------------------- */

void Editor::select_only(int i)
{
    sel.clear();
    marker_sel = -1;
    if (i >= 0 && i < (int)objs.size()) {
        sel.push_back(i);
    }
}

void Editor::frame_box(const V3& lo, const V3& hi)
{
    look_through = false;
    V3 c = (lo + hi) * 0.5f;
    float r = std::max(20.0f, len(hi - lo) * 0.5f);
    cam.target = c;
    cam.dist = std::min(30000.0f, r / std::sin(cam.fov * 0.5f * kDeg) * 1.05f);
}

static void grow(V3& lo, V3& hi, const V3& p)
{
    for (int k = 0; k < 3; k++) {
        lo[k] = std::min(lo[k], p[k]);
        hi[k] = std::max(hi[k], p[k]);
    }
}

/* the world-space corners of an object's box */
static void box_corners(const Object& o, const V3& lo, const V3& hi, V3 out[8])
{
    float r[9];
    mv_euler_to_mtx(o.rot, r);
    for (int i = 0; i < 8; i++) {
        V3 p((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
        p = V3(p.x * o.scale[0], p.y * o.scale[1], p.z * o.scale[2]);
        out[i] = mul3(r, p) + V3(o.pos);
    }
}

void Editor::frame_all()
{
    if (ctx_ == nullptr) {
        return;
    }
    V3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    bool any = false;
    for (const Object& o : objs) {
        V3 a, b, cs[8];
        if (!o.shown || !object_box(*ctx_, o, a, b) || len(b - a) > 6000.0f) {
            continue; /* a sky or a far backdrop */
        }
        box_corners(o, a, b, cs);
        for (const V3& p : cs) {
            grow(lo, hi, p);
        }
        any = true;
    }
    for (const Marker& m : markers) {
        if (m.shape != Marker::Sun) {
            grow(lo, hi, V3(m.pos));
            any = true;
        }
    }
    if (any) {
        frame_box(lo, hi);
    } else {
        cam.target = V3(0, 30, 0);
        cam.dist = 600;
    }
}

void Editor::frame_selection()
{
    if (ctx_ == nullptr) {
        return;
    }
    V3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    bool any = false;
    for (int i : sel) {
        V3 a, b, cs[8];
        if (i < 0 || i >= (int)objs.size() || !object_box(*ctx_, objs[(size_t)i], a, b)) {
            continue;
        }
        box_corners(objs[(size_t)i], a, b, cs);
        for (const V3& p : cs) {
            grow(lo, hi, p);
        }
        any = true;
    }
    if (marker_sel >= 0 && marker_sel < (int)markers.size()) {
        V3 p(markers[(size_t)marker_sel].pos);
        grow(lo, hi, p - V3(60, 60, 60));
        grow(lo, hi, p + V3(60, 60, 60));
        any = true;
    }
    if (any) {
        frame_box(lo, hi);
    } else {
        frame_all();
    }
}

bool Editor::duplicate_selected(Context& ctx)
{
    std::string why;
    if (rules.read_only || sel.empty() || host == nullptr) {
        return false;
    }
    push_undo();
    if (!host->duplicate(*this, sel, why)) {
        cancel_undo();
        set_status(why.empty() ? "Cannot duplicate here." : why);
        ctx.log(Level::Warn, "%s: %s", place_label.empty() ? "3D view" : place_label.c_str(), why.empty() ? "cannot duplicate here" : why.c_str());
        return false;
    }
    return true;
}

bool Editor::add_many(Context& ctx, const std::vector<Object>& v)
{
    if (host == nullptr || rules.read_only || v.empty()) {
        return false;
    }
    std::string why;
    push_undo();
    if (!host->add_objects(*this, v, why)) {
        cancel_undo();
        set_status(why);
        ctx.log(Level::Warn, "%s: %s", place_label.c_str(), why.c_str());
        return false;
    }
    return true;
}

std::vector<Object> Editor::scatter(Context& ctx, const Asset& a, int part, const V3& centre, float radius, int count, uint32_t seed, float scale_min,
                                    float scale_max)
{
    std::vector<Object> out;
    uint32_t r = seed * 2654435761u + 0x9E3779B9u;
    auto rnd = [&r]() { /* xorshift32, 0..1 */
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return (float)(r & 0xFFFFFF) / (float)0x1000000;
    };
    for (int i = 0; i < count; i++) {
        float ang = rnd() * 2.0f * kPi, d = radius * std::sqrt(rnd()); /* uniform over the disc */
        Object o;
        o.asset = a;
        o.part = part;
        o.pos[0] = centre.x + std::cos(ang) * d;
        o.pos[1] = centre.y;
        o.pos[2] = centre.z + std::sin(ang) * d;
        o.rot[1] = rnd() * 360.0f - 180.0f;
        float s = scale_min + (scale_max - scale_min) * rnd();
        o.scale[0] = o.scale[1] = o.scale[2] = s;
        drop_to_ground(ctx, o);
        out.push_back(o);
    }
    return out;
}

bool Editor::delete_selected(Context& ctx)
{
    std::string why;
    if (rules.read_only || sel.empty() || host == nullptr) {
        return false;
    }
    push_undo();
    if (!host->remove(*this, sel, why)) {
        cancel_undo();
        set_status(why);
        return false;
    }
    sel.clear();
    (void)ctx;
    return true;
}

/* ---- snapping and rules -------------------------------------------------------------------------------------------------------- */

void Editor::apply_rules(Object& o) const
{
    for (int k = 0; k < 3; k++) {
        if (rules.whole_units && o.whole) {
            o.pos[k] = std::round(o.pos[k]);
            o.pos[k] = std::clamp(o.pos[k], -32768.0f, 32767.0f);
        } else if (!o.whole) {
            o.pos[k] = std::clamp(o.pos[k], -100000.0f, 100000.0f);
        }
        if (rules.whole_degrees && o.whole) {
            o.rot[k] = std::round(o.rot[k]);
        }
        /* turns kept in -180..180 (an s16 holds any of them) */
        while (o.rot[k] > 180.0f) {
            o.rot[k] -= 360.0f;
        }
        while (o.rot[k] < -180.0f) {
            o.rot[k] += 360.0f;
        }
        if (o.rot[k] == 0.0f) {
            o.rot[k] = 0.0f; /* no "-0" */
        }
        if (!rules.scale || !o.scalable) {
            if (!rules.keep_scale) {
                o.scale[k] = 1.0f;
            }
        } else {
            /* a minus sign mirrors; the size stays within what the game takes (0.001 to 1000) */
            float m = std::clamp(std::fabs(o.scale[k]), 0.001f, 1000.0f);
            o.scale[k] = o.scale[k] < 0 ? -m : m;
        }
    }
}

void Editor::apply_snap_pos(Object& o) const
{
    if (!snap_grid || grid <= 0) {
        return;
    }
    for (int k = 0; k < 3; k++) {
        o.pos[k] = std::round(o.pos[k] / grid) * grid;
    }
}

bool Editor::ground_at(Context& ctx, float sx, float sy, V3& out)
{
    V3 o, d;
    vp.ray(sx, sy, o, d);
    float t = 0;
    int skip = -1;
    (void)skip;
    float best = FLT_MAX;
    for (const Object& ob : objs) {
        const S3dMesh* m = ob.shown ? mesh(ctx, ob.asset) : nullptr;
        if (m == nullptr) {
            continue;
        }
        float r[9];
        mv_euler_to_mtx(ob.rot, r);
        V3 lo = mul3t(r, o - V3(ob.pos)), ld = mul3t(r, d);
        for (int k = 0; k < 3; k++) {
            lo[k] /= ob.scale[k];
            ld[k] /= ob.scale[k];
        }
        if (s3d_mesh_ray(m, &lo.x, &ld.x, ob.part, &t, nullptr) && t < best) {
            best = t;
        }
    }
    if (best < FLT_MAX) {
        out = o + d * best;
        return true;
    }
    return ray_plane(o, d, V3(0, 0, 0), V3(0, 1, 0), out);
}

void Editor::drop_to_ground(Context& ctx, Object& o)
{
    /* the highest surface under the object's place, its own model left out: first below a point a little above it (a room's floor,
     * not its roof), and only when nothing is there, below a point high up */
    const V3 dn(0, -1, 0);
    V3 foot = world_point(o, o.foot); /* the point that stands on the ground (a placement: its origin) */
    float below = foot.y - o.pos[1];
    for (float lift : { 60.0f, 2000.0f }) {
        float best = -FLT_MAX;
        V3 oo(foot.x, foot.y + lift, foot.z);
        for (const Object& ob : objs) {
            if (&ob == &o || !ob.shown) {
                continue;
            }
            const S3dMesh* m = mesh(ctx, ob.asset);
            if (m == nullptr) {
                continue;
            }
            float r[9], t = 0;
            mv_euler_to_mtx(ob.rot, r);
            V3 lo = mul3t(r, oo - V3(ob.pos)), ld = mul3t(r, dn);
            for (int k = 0; k < 3; k++) {
                lo[k] /= ob.scale[k];
                ld[k] /= ob.scale[k];
            }
            if (s3d_mesh_ray(m, &lo.x, &ld.x, ob.part, &t, nullptr)) {
                best = std::max(best, oo.y - t);
            }
        }
        if (best > -FLT_MAX) {
            o.pos[1] = best - below;
            return;
        }
    }
}

/* ---- picking ------------------------------------------------------------------------------------------------------------------- */

int Editor::pick(Context& ctx, float sx, float sy, float* dist_out)
{
    V3 o, d;
    vp.ray(sx, sy, o, d);
    int best_i = -1;
    float best = FLT_MAX;
    for (int i = 0; i < (int)objs.size(); i++) {
        const Object& ob = objs[(size_t)i];
        if (!ob.shown || !ob.selectable) {
            continue;
        }
        V3 lo, hi;
        if (!object_box(ctx, ob, lo, hi)) {
            continue;
        }
        float r[9];
        mv_euler_to_mtx(ob.rot, r);
        V3 ro = mul3t(r, o - V3(ob.pos)), rd = mul3t(r, d);
        for (int k = 0; k < 3; k++) {
            ro[k] /= ob.scale[k];
            rd[k] /= ob.scale[k];
        }
        float t = 0;
        float bl[3] = { lo.x, lo.y, lo.z }, bh[3] = { hi.x, hi.y, hi.z };
        if (!ray_box(ro, rd, bl, bh, t)) {
            continue;
        }
        const S3dMesh* m = mesh(ctx, ob.asset);
        if (m != nullptr && m->n_tris > 0) {
            /* triangles where the model has them */
            if (!s3d_mesh_ray(m, &ro.x, &rd.x, ob.part, &t, nullptr)) {
                continue;
            }
        }
        if (t < best) {
            best = t;
            best_i = i;
        }
    }
    if (dist_out != nullptr) {
        *dist_out = best;
    }
    return best_i;
}

int Editor::pick_marker(float sx, float sy) const
{
    int best = -1;
    float bd = 9.0f;
    for (int i = 0; i < (int)markers.size(); i++) {
        float x, y;
        if (!vp.project(V3(markers[(size_t)i].pos), x, y)) {
            continue;
        }
        float dd = std::hypot(x - sx, y - sy);
        if (dd < bd) {
            bd = dd;
            best = i;
        }
    }
    return best;
}

V3 Editor::pivot() const
{
    if (marker_sel >= 0 && marker_sel < (int)markers.size()) {
        return V3(markers[(size_t)marker_sel].pos);
    }
    if (!sel.empty() && sel[0] >= 0 && sel[0] < (int)objs.size()) {
        return world_pivot(objs[(size_t)sel[0]]);
    }
    return V3();
}

float Editor::handle_len() const
{
    return 90.0f * vp.units_per_px(pivot());
}

static float seg_dist(ImVec2 p, ImVec2 a, ImVec2 b)
{
    float ex = b.x - a.x, ey = b.y - a.y, l2 = ex * ex + ey * ey;
    float t = l2 > 0 ? std::clamp(((p.x - a.x) * ex + (p.y - a.y) * ey) / l2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(a.x + t * ex - p.x, a.y + t * ey - p.y);
}

/* the axes the handles of tool t offer: the main object's own (a marker: all three) */
uint8_t Editor::handle_axes(int t) const
{
    if (marker_sel >= 0 || sel.empty() || sel[0] < 0 || sel[0] >= (int)objs.size()) {
        return 7;
    }
    const Object& o = objs[(size_t)sel[0]];
    return t == ToolTurn ? o.turn_axes : t == ToolMove ? o.move_axes : 7;
}

/* the handles as screen geometry; returns the handle under (sx, sy): 0-2 axis, 3 plane / uniform, -1 none */
int Editor::pick_handle(float sx, float sy, float& param) const
{
    bool have = marker_sel >= 0 ? markers[(size_t)marker_sel].movable && !rules.read_only
                                : !sel.empty() && !rules.read_only && editable(sel[0]) && (tool != ToolScale || (rules.scale && objs[(size_t)sel[0]].scalable));
    int t = marker_sel >= 0 ? ToolMove : tool;
    if (!have || t == ToolSelect) {
        return -1;
    }
    V3 P = pivot();
    float L = handle_len(), cx, cy;
    if (!vp.project(P, cx, cy)) {
        return -1;
    }
    ImVec2 m(sx, sy), c(cx, cy);
    float axes[3][9];
    float r[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (t == ToolScale && !sel.empty()) {
        mv_euler_to_mtx(objs[(size_t)sel[0]].rot, r);
    }
    (void)axes;
    param = 0;
    uint8_t am = handle_axes(t);
    if (t == ToolTurn) {
        int best = -1;
        float bd = 7.0f;
        for (int a = 0; a < 3; a++) {
            if (!(am & (1 << a))) {
                continue;
            }
            V3 u(a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f);
            V3 v(a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f);
            ImVec2 prev;
            bool have_prev = false;
            for (int i = 0; i <= 48; i++) {
                float ang = (float)i / 48.0f * 2.0f * kPi, x, y;
                if (!vp.project(P + (u * std::cos(ang) + v * std::sin(ang)) * L, x, y)) {
                    have_prev = false;
                    continue;
                }
                ImVec2 q(x, y);
                if (have_prev) {
                    float dd = seg_dist(m, prev, q);
                    if (dd < bd) {
                        bd = dd;
                        best = a;
                    }
                }
                prev = q;
                have_prev = true;
            }
        }
        return best;
    }
    if (t == ToolScale && std::fabs(sx - cx) < 7 && std::fabs(sy - cy) < 7) {
        return 3; /* the middle box (every axis starts there, so it is tested first) */
    }
    int best = -1;
    float bd = 7.0f;
    for (int a = 0; a < 3; a++) {
        V3 ax(r[a], r[3 + a], r[6 + a]);
        float x, y;
        if (!(am & (1 << a)) || !vp.project(P + ax * L, x, y)) {
            continue;
        }
        float dd = seg_dist(m, c, ImVec2(x, y));
        if (dd < bd) {
            bd = dd;
            best = a;
        }
    }
    if (best >= 0) {
        return best;
    }
    if (t == ToolScale) {
        return std::fabs(sx - cx) < 7 && std::fabs(sy - cy) < 7 ? 3 : -1;
    }
    /* the ground-plane square of the move tool */
    if ((am & 5) != 5) {
        return -1;
    }
    V3 q[4] = { P + V3(0.2f * L, 0, 0.2f * L), P + V3(0.45f * L, 0, 0.2f * L), P + V3(0.45f * L, 0, 0.45f * L), P + V3(0.2f * L, 0, 0.45f * L) };
    ImVec2 s[4];
    for (int i = 0; i < 4; i++) {
        if (!vp.project(q[i], s[i].x, s[i].y)) {
            return -1;
        }
    }
    bool in = false;
    for (int i = 0, j = 3; i < 4; j = i++) {
        if (((s[i].y > sy) != (s[j].y > sy)) && (sx < (s[j].x - s[i].x) * (sy - s[i].y) / (s[j].y - s[i].y) + s[i].x)) {
            in = !in;
        }
    }
    return in ? 3 : -1;
}

/* ---- input --------------------------------------------------------------------------------------------------------------------- */

void Editor::view(Context& ctx, const char* id, ImVec2 size)
{
    ctx_ = &ctx;
    view_hole(ctx, id, size, hole);
    if (!rules.read_only && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("S3D_ASSET")) {
            int idx = *(const int*)p->Data;
            const std::vector<AssetItem>& list = items(browse_cat);
            if (idx >= 0 && idx < (int)list.size() && host != nullptr) {
                V3 at;
                vp = ViewProj::make(look_through ? V3(look_eye) : cam.eye(), look_through ? V3(look_at) : cam.target, look_through ? look_fov : cam.fov,
                                    hole.x, hole.y, hole.w, hole.h);
                bool g = ground_at(ctx, ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y, at);
                std::string why = host->refuse_asset(list[(size_t)idx].asset, browse_part);
                float atv[3];
                at.to(atv);
                push_undo();
                if (!why.empty() || !host->place_asset(*this, list[(size_t)idx].asset, browse_part, g ? atv : nullptr, why)) {
                    cancel_undo();
                    set_status(why);
                    ctx.log(Level::Warn, "%s: %s", place_label.c_str(), why.c_str());
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
}

void Editor::camera_input(Context& ctx, bool inside)
{
    (void)ctx;
    ImGuiIO& io = ImGui::GetIO();
    bool r = ImGui::IsMouseDown(ImGuiMouseButton_Right), mid = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    bool alt_l = io.KeyAlt && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!r && !mid && !alt_l) {
        cam_drag = false;
        cam_button = -1;
    }
    if (!cam_drag && inside && hole.mouse()) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            cam_drag = true, cam_button = 1;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            cam_drag = true, cam_button = 2;
        } else if (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            cam_drag = true, cam_button = 0;
        }
    }
    float dt = std::min(0.1f, io.DeltaTime);
    if (cam_drag && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        look_through = false;
        float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
        if (cam_button == 1 && cam_mode == 1) { /* fly: turn round the eye */
            V3 e = cam.eye();
            cam.yaw -= dx * 0.005f;
            cam.pitch = std::clamp(cam.pitch + dy * 0.005f, -1.55f, 1.55f);
            cam.target = e - cam.back() * cam.dist;
        } else if (cam_button == 1 || cam_button == 0) { /* orbit round the target */
            cam.yaw -= dx * 0.008f;
            cam.pitch = std::clamp(cam.pitch + dy * 0.008f, -1.55f, 1.55f);
        } else if (cam_button == 2) { /* pan */
            float k = vp.units_per_px(cam.target);
            V3 up = cross(cam.right(), cam.fwd());
            cam.target = cam.target - cam.right() * (dx * k) + up * (dy * k);
        }
    }
    /* W A S D, Q E while the right button is held (and the test's stand-in keys) */
    bool held = (cam_drag && cam_button == 1) || fly_keys[0] || fly_keys[1] || fly_keys[2] || fly_keys[3] || fly_keys[4] || fly_keys[5];
    if (held) {
        bool k[6] = { ImGui::IsKeyDown(ImGuiKey_W) || fly_keys[0], ImGui::IsKeyDown(ImGuiKey_A) || fly_keys[1], ImGui::IsKeyDown(ImGuiKey_S) || fly_keys[2],
                      ImGui::IsKeyDown(ImGuiKey_D) || fly_keys[3], ImGui::IsKeyDown(ImGuiKey_Q) || fly_keys[4], ImGui::IsKeyDown(ImGuiKey_E) || fly_keys[5] };
        float speed = std::max(150.0f, cam.dist * 0.8f) * (io.KeyShift ? 4.0f : 1.0f);
        V3 mv = cam.fwd() * (float)(k[0] - k[2]) + cam.right() * (float)(k[3] - k[1]) + V3(0, 1, 0) * (float)(k[5] - k[4]);
        if (len(mv) > 0) {
            look_through = false;
            cam.target = cam.target + norm(mv) * (speed * (dt > 0 ? dt : 1.0f / 60.0f));
        }
    }
    if (inside && hole.mouse() && io.MouseWheel != 0.0f && io.KeyCtrl && host != nullptr && !rules.read_only && host->tool_active(*this) &&
        host->tool_wheel(*this, io.MouseWheel)) {
        /* the host's tool took Ctrl + the wheel (a brush's size) */
    } else if (inside && hole.mouse() && io.MouseWheel != 0.0f) {
        look_through = false;
        cam.dist = std::clamp(cam.dist * std::pow(0.88f, io.MouseWheel), 2.0f, 40000.0f);
    }
}

bool Editor::handle_input(Context& ctx, bool inside)
{
    ImVec2 m = mpos();
    bool host_tool = host != nullptr && drag == 0 && !rules.read_only && host->tool_active(*this);
    if (host_tool_down && (!host_tool || !mdown())) {
        host_tool_down = false;
        if (host != nullptr) {
            host->tool_input(*this, 2, m.x, m.y);
        }
        return true;
    }
    if (host_tool) {
        if (host_tool_down) {
            host->tool_input(*this, 1, m.x, m.y);
            return true;
        }
        if (!inside || cam_drag || (!tm_on && !hole.mouse()) || ImGui::GetIO().KeyAlt) {
            return false;
        }
        if (mclicked()) {
            host_tool_down = true;
            host->tool_input(*this, 0, m.x, m.y);
            return true;
        }
        host->tool_input(*this, 3, m.x, m.y);
        return false;
    }
    if (drag != 0) {
        if (!mdown()) {
            int was = drag;
            drag = 0;
            if (was == 6) {
                if (host != nullptr && marker_sel >= 0 && marker_sel < (int)markers.size()) {
                    host->marker_moved(*this, marker_sel, markers[(size_t)marker_sel].pos, true);
                }
            } else if (host != nullptr) {
                host->edited(*this, true);
            }
            return true;
        }
        V3 o, d;
        vp.ray(m.x, m.y, o, d);
        if (drag == 6) { /* a marker: along an axis or on its ground plane */
            Marker& mk = markers[(size_t)marker_sel];
            V3 delta;
            if (drag_axis >= 0 && drag_axis < 3) {
                V3 ax(drag_axis == 0 ? 1.0f : 0.0f, drag_axis == 1 ? 1.0f : 0.0f, drag_axis == 2 ? 1.0f : 0.0f);
                delta = ax * (line_closest(drag_origin, ax, o, d) - drag_t0);
            } else {
                V3 hit;
                if (ray_plane(o, d, drag_origin, V3(0, 1, 0), hit)) {
                    delta = hit - drag_hit0;
                    delta.y = 0;
                }
            }
            V3 np = V3(drag_marker0) + delta;
            if (snap_grid && grid > 0) {
                for (int k = 0; k < 3; k++) {
                    if (delta[k] != 0) {
                        np[k] = std::round(np[k] / grid) * grid;
                    }
                }
            }
            np.to(mk.pos);
            last_value = drag_axis >= 0 && drag_axis < 3 ? np[drag_axis] : 0;
            if (host != nullptr) {
                host->marker_moved(*this, marker_sel, mk.pos, false);
            }
            return true;
        }
        if (drag_start.size() != objs.size()) {
            drag = 0;
            return true;
        }
        const Object& m0 = drag_start[(size_t)sel[0]];
        if (drag == 1 || drag == 2) {
            V3 delta;
            if (drag == 1) {
                V3 ax(drag_axis == 0 ? 1.0f : 0.0f, drag_axis == 1 ? 1.0f : 0.0f, drag_axis == 2 ? 1.0f : 0.0f);
                delta = ax * (line_closest(drag_origin, ax, o, d) - drag_t0);
            } else {
                V3 hit;
                if (ray_plane(o, d, drag_origin, V3(0, 1, 0), hit)) {
                    delta = hit - drag_hit0;
                    delta.y = 0;
                }
            }
            /* the main object's pivot snaps; the others keep their offsets */
            V3 p0 = world_pivot(m0), p1 = p0 + delta;
            if (snap_grid && grid > 0) {
                for (int k = 0; k < 3; k++) {
                    if (delta[k] != 0) {
                        p1[k] = std::round(p1[k] / grid) * grid;
                    }
                }
            }
            for (int k = 0; k < 3; k++) {
                delta[k] = p1[k] - p0[k];
            }
            for (int i : sel) {
                if (!editable(i)) {
                    continue;
                }
                Object& ob = objs[(size_t)i];
                for (int k = 0; k < 3; k++) {
                    ob.pos[k] = drag_start[(size_t)i].pos[k] + delta[k];
                }
                if (snap_ground) {
                    drop_to_ground(ctx, ob);
                }
                apply_rules(ob);
            }
            last_value = drag == 1 ? world_pivot(objs[(size_t)sel[0]])[drag_axis] : 0;
        } else if (drag == 3) {
            float a = std::atan2(m.y - drag_cy, m.x - drag_cx);
            float dd = a - drag_a0;
            while (dd > kPi) {
                dd -= 2 * kPi;
            }
            while (dd < -kPi) {
                dd += 2 * kPi;
            }
            float deg = drag_sign * dd / kDeg;
            if (snap_angle && angle_step > 0) {
                deg = std::round(deg / angle_step) * angle_step;
            }
            last_value = deg;
            V3 ax(drag_axis == 0 ? 1.0f : 0.0f, drag_axis == 1 ? 1.0f : 0.0f, drag_axis == 2 ? 1.0f : 0.0f);
            float rr[9], ax3[3] = { ax.x, ax.y, ax.z };
            mv_axis_angle_mtx(ax3, deg, rr);
            V3 P = world_pivot(m0); /* everything turns round the main object's pivot */
            for (int i : sel) {
                if (!editable(i)) {
                    continue;
                }
                Object& ob = objs[(size_t)i];
                const Object& st = drag_start[(size_t)i];
                float r0[9], r1[9];
                mv_euler_to_mtx(st.rot, r0);
                mv_mtx3_mul(rr, r0, r1);
                mv_mtx_to_euler(r1, ob.rot);
                V3 off = mul3(rr, V3(st.pos) - P);
                (P + off).to(ob.pos);
                apply_rules(ob);
            }
        } else if (drag == 4 || drag == 5) {
            float f;
            if (drag == 5) {
                f = 1.0f + ((m.x - drag_cx) - (m.y - drag_cy)) / 150.0f;
            } else {
                float r0[9];
                mv_euler_to_mtx(m0.rot, r0);
                V3 ax(r0[drag_axis], r0[3 + drag_axis], r0[6 + drag_axis]);
                float x1, y1, x0, y0;
                f = 1;
                if (vp.project(world_pivot(m0), x0, y0) && vp.project(world_pivot(m0) + ax * handle_len(), x1, y1)) {
                    float lx = x1 - x0, ly = y1 - y0, l = std::max(4.0f, std::hypot(lx, ly));
                    f = 1.0f + ((m.x - drag_cx) * lx + (m.y - drag_cy) * ly) / (l * l);
                }
            }
            f = std::max(0.02f, f);
            if (snap_grid) {
                f = std::round(f * 20.0f) / 20.0f;
            }
            last_value = f;
            for (int i : sel) {
                if (!editable(i) || !objs[(size_t)i].scalable) {
                    continue;
                }
                Object& ob = objs[(size_t)i];
                const Object& st = drag_start[(size_t)i];
                for (int k = 0; k < 3; k++) {
                    if (drag == 5 || k == drag_axis) {
                        ob.scale[k] = st.scale[k] * f;
                    }
                }
                apply_rules(ob);
                /* each object grows round its own pivot */
                V3 piv = world_pivot(st), now = world_pivot(ob);
                for (int k = 0; k < 3; k++) {
                    ob.pos[k] += piv[k] - now[k];
                }
            }
        }
        if (host != nullptr) {
            host->edited(*this, false);
        }
        return true;
    }
    if (!inside || cam_drag || (!tm_on && !hole.mouse()) || ImGui::GetIO().KeyAlt) {
        return false;
    }
    if (!mclicked()) {
        return false;
    }
    /* a handle first */
    float param = 0;
    int h = pick_handle(m.x, m.y, param);
    if (h >= 0) {
        V3 o, d;
        vp.ray(m.x, m.y, o, d);
        drag_origin = pivot();
        drag_axis = h < 3 ? h : -1;
        if (marker_sel >= 0) {
            drag = 6;
            std::memcpy(drag_marker0, markers[(size_t)marker_sel].pos, sizeof drag_marker0);
            if (drag_axis >= 0) {
                V3 ax(drag_axis == 0 ? 1.0f : 0.0f, drag_axis == 1 ? 1.0f : 0.0f, drag_axis == 2 ? 1.0f : 0.0f);
                drag_t0 = line_closest(drag_origin, ax, o, d);
            } else if (!ray_plane(o, d, drag_origin, V3(0, 1, 0), drag_hit0)) {
                drag = 0;
                return true;
            }
            push_undo();
            return true;
        }
        push_undo();
        drag_start = objs;
        if (tool == ToolMove) {
            drag = h < 3 ? 1 : 2;
            if (drag == 1) {
                V3 ax(h == 0 ? 1.0f : 0.0f, h == 1 ? 1.0f : 0.0f, h == 2 ? 1.0f : 0.0f);
                drag_t0 = line_closest(drag_origin, ax, o, d);
            } else if (!ray_plane(o, d, drag_origin, V3(0, 1, 0), drag_hit0)) {
                drag = 0;
            }
        } else if (tool == ToolTurn) {
            drag = 3;
            float cx, cy;
            vp.project(drag_origin, cx, cy);
            drag_cx = cx, drag_cy = cy;
            drag_a0 = std::atan2(m.y - cy, m.x - cx);
            V3 ax(h == 0 ? 1.0f : 0.0f, h == 1 ? 1.0f : 0.0f, h == 2 ? 1.0f : 0.0f);
            /* screen angles grow clockwise (y down); a turn about an axis that points at the viewer shows counter-clockwise */
            drag_sign = dot(ax, vp.eye - drag_origin) >= 0 ? -1.0f : 1.0f;
        } else if (tool == ToolScale) {
            drag = h < 3 ? 4 : 5;
            drag_cx = m.x, drag_cy = m.y;
        }
        return true;
    }
    /* markers, then objects */
    int mk = pick_marker(m.x, m.y);
    if (mk >= 0) {
        marker_sel = mk;
        sel.clear();
        picks++;
        return true;
    }
    int i = pick(ctx, m.x, m.y);
    bool add = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
    marker_sel = -1;
    if (i < 0) {
        if (!add) {
            sel.clear();
        }
        return true;
    }
    auto it = std::find(sel.begin(), sel.end(), i);
    if (add) {
        if (it != sel.end()) {
            sel.erase(it);
        } else {
            sel.insert(sel.begin(), i);
        }
    } else {
        sel.assign(1, i);
    }
    picks++;
    return true;
}

void Editor::input(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 m = mpos();
    bool inside = m.x >= vp.vx && m.y >= vp.vy && m.x < vp.vx + vp.vw && m.y < vp.vy + vp.vh;
    tm_clicked = tm_on && tm_down && !tm_prev;
    tm_prev = tm_down;
    if (!handle_input(ctx, inside)) {
        camera_input(ctx, inside);
    }
    /* keys while the pointer is over the view */
    if (hole.mouse() && !io.WantTextInput && !(cam_drag && cam_button == 1)) {
        if (!io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
                tool = ToolSelect;
            } else if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
                tool = ToolMove;
            } else if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
                tool = ToolTurn;
            } else if (ImGui::IsKeyPressed(ImGuiKey_R, false) && rules.scale) {
                tool = ToolScale;
            } else if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
                frame_selection();
            } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                delete_selected(ctx);
            }
        } else if (!rules.host_undo) { /* with host_undo the host's own shortcut undoes */
            if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
                io.KeyShift ? redo() : undo();
            } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
                redo();
            } else if (ImGui::IsKeyPressed(ImGuiKey_D, false)) {
                duplicate_selected(ctx);
            }
        }
    }
}

/* ---- overlay ------------------------------------------------------------------------------------------------------------------- */

/* a world-space line, cut at the near plane */
static void line3d(ImDrawList* dl, const ViewProj& vp, V3 a, V3 b, ImU32 col, float th)
{
    V3 ca = vp.to_view(a), cb = vp.to_view(b);
    const float zn = -1.0f;
    if (ca.z > zn && cb.z > zn) {
        return;
    }
    if (ca.z > zn || cb.z > zn) {
        float t = (zn - ca.z) / (cb.z - ca.z);
        V3 p = a + (b - a) * t;
        if (ca.z > zn) {
            a = p;
        } else {
            b = p;
        }
    }
    float x0, y0, x1, y1;
    if (vp.project(a, x0, y0) && vp.project(b, x1, y1)) {
        dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), col, th);
    }
}

void draw_line3d(ImDrawList* dl, const ViewProj& vp, V3 a, V3 b, ImU32 col, float thickness)
{
    line3d(dl, vp, a, b, col, thickness);
}

void Editor::draw_selection(Context& ctx, ImDrawList* dl)
{
    static const int edges[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
    for (size_t n = 0; n < sel.size(); n++) {
        int i = sel[n];
        V3 lo, hi, cs[8];
        if (i < 0 || i >= (int)objs.size() || !object_box(ctx, objs[(size_t)i], lo, hi)) {
            continue;
        }
        box_corners(objs[(size_t)i], lo, hi, cs);
        for (auto& e : edges) {
            line3d(dl, vp, cs[e[0]], cs[e[1]], n == 0 ? ov::select : ov::select2, n == 0 ? 1.5f : 1.0f);
        }
    }
}

void Editor::draw_markers(ImDrawList* dl) const
{
    for (int i = 0; i < (int)markers.size(); i++) {
        const Marker& mk = markers[(size_t)i];
        float x, y;
        bool on = i == marker_sel;
        if (mk.shape == Marker::Disc && mk.radius > 0) {
            V3 c(mk.pos);
            for (int s = 0; s < 32; s++) {
                float a0 = s / 32.0f * 2 * kPi, a1 = (s + 1) / 32.0f * 2 * kPi;
                line3d(dl, vp, c + V3(std::cos(a0), 0, std::sin(a0)) * mk.radius, c + V3(std::cos(a1), 0, std::sin(a1)) * mk.radius, mk.color, on ? 2.5f : 1.5f);
            }
        }
        if (mk.has_to) {
            line3d(dl, vp, V3(mk.pos), V3(mk.to), ui::with_alpha(mk.color, 0.55f), 1.0f);
        }
        if (!vp.project(V3(mk.pos), x, y)) {
            continue;
        }
        float r = on ? 7.0f : 5.0f;
        ImVec2 c(x, y);
        switch (mk.shape) {
        case Marker::Diamond:
            dl->AddQuadFilled(ImVec2(x, y - r), ImVec2(x + r, y), ImVec2(x, y + r), ImVec2(x - r, y), mk.color);
            dl->AddQuad(ImVec2(x, y - r), ImVec2(x + r, y), ImVec2(x, y + r), ImVec2(x - r, y), ov::outline, 1.0f);
            break;
        case Marker::Camera:
            dl->AddRectFilled(ImVec2(x - r, y - r * 0.7f), ImVec2(x + r, y + r * 0.7f), mk.color, 1.0f);
            dl->AddRect(ImVec2(x - r, y - r * 0.7f), ImVec2(x + r, y + r * 0.7f), ov::outline, 1.0f);
            break;
        case Marker::Sun:
            for (int s = 0; s < 8; s++) {
                float a = s / 8.0f * 2 * kPi;
                dl->AddLine(ImVec2(x + std::cos(a) * r * 1.3f, y + std::sin(a) * r * 1.3f), ImVec2(x + std::cos(a) * r * 2.0f, y + std::sin(a) * r * 2.0f), mk.color, 1.5f);
            }
            dl->AddCircleFilled(c, r, mk.color);
            dl->AddCircle(c, r, ov::outline);
            break;
        default:
            dl->AddCircleFilled(c, r, mk.color);
            dl->AddCircle(c, r, ov::outline);
            break;
        }
        if (on) {
            dl->AddCircle(c, r + 4.0f, ov::select, 0, 1.5f);
        }
        if (!mk.label.empty() && (on || markers.size() < 40)) {
            ImVec2 tp(x + r + 4, y - 7);
            dl->AddText(ImVec2(tp.x + 1, tp.y + 1), ov::outline, mk.label.c_str());
            dl->AddText(tp, ov::label, mk.label.c_str());
        }
    }
}

void Editor::draw_handles(ImDrawList* dl) const
{
    bool have = marker_sel >= 0 ? markers[(size_t)marker_sel].movable && !rules.read_only
                                : !sel.empty() && !rules.read_only && editable(sel[0]) && (tool != ToolScale || (rules.scale && objs[(size_t)sel[0]].scalable));
    int t = marker_sel >= 0 ? ToolMove : tool;
    if (!have || t == ToolSelect) {
        return;
    }
    V3 P = pivot();
    float L = handle_len(), cx, cy;
    if (!vp.project(P, cx, cy)) {
        return;
    }
    int hot = drag != 0 ? drag_axis : hover_handle;
    uint8_t am = handle_axes(t);
    if (t == ToolTurn) {
        for (int a = 0; a < 3; a++) {
            if (!(am & (1 << a))) {
                continue;
            }
            V3 u(a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f);
            V3 v(a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f);
            for (int i = 0; i < 48; i++) {
                float a0 = i / 48.0f * 2 * kPi, a1 = (i + 1) / 48.0f * 2 * kPi;
                line3d(dl, vp, P + (u * std::cos(a0) + v * std::sin(a0)) * L, P + (u * std::cos(a1) + v * std::sin(a1)) * L, hot == a ? ov::axis_hot : ov::axis[a],
                       hot == a ? 3.0f : 2.0f);
            }
        }
    } else {
        float r[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        if (t == ToolScale && !sel.empty()) {
            mv_euler_to_mtx(objs[(size_t)sel[0]].rot, r);
        }
        for (int a = 0; a < 3; a++) {
            if (!(am & (1 << a))) {
                continue;
            }
            V3 ax(r[a], r[3 + a], r[6 + a]);
            float x, y;
            ImU32 col = hot == a ? ov::axis_hot : ov::axis[a];
            line3d(dl, vp, P, P + ax * L, col, hot == a ? 3.0f : 2.0f);
            if (vp.project(P + ax * L, x, y)) {
                if (t == ToolScale) {
                    dl->AddRectFilled(ImVec2(x - 4, y - 4), ImVec2(x + 4, y + 4), col);
                } else {
                    dl->AddCircleFilled(ImVec2(x, y), 4.5f, col);
                }
            }
        }
        if (t == ToolScale) {
            dl->AddRectFilled(ImVec2(cx - 5, cy - 5), ImVec2(cx + 5, cy + 5), hot == -1 && drag == 5 ? ov::axis_hot : IM_COL32(230, 230, 230, 255));
        } else if ((am & 5) == 5) {
            V3 q[4] = { P + V3(0.2f * L, 0, 0.2f * L), P + V3(0.45f * L, 0, 0.2f * L), P + V3(0.45f * L, 0, 0.45f * L), P + V3(0.2f * L, 0, 0.45f * L) };
            ImVec2 s[4];
            bool ok = true;
            for (int i = 0; i < 4; i++) {
                ok = ok && vp.project(q[i], s[i].x, s[i].y);
            }
            if (ok) {
                dl->AddQuadFilled(s[0], s[1], s[2], s[3], (drag == 2 || (drag == 6 && drag_axis < 0) || hover_handle == 3) ? ov::axis_hot : ov::plane);
            }
        }
    }
    if (drag != 0) {
        char b[48];
        if (drag == 3) {
            std::snprintf(b, sizeof b, "%c %+.0f deg", "XYZ"[std::clamp(drag_axis, 0, 2)], last_value);
        } else if (drag == 4 || drag == 5) {
            std::snprintf(b, sizeof b, "x%.2f", last_value);
        } else if (drag_axis >= 0) {
            std::snprintf(b, sizeof b, "%c %.0f", "XYZ"[drag_axis], last_value);
        } else {
            V3 p = pivot();
            std::snprintf(b, sizeof b, "%.0f, %.0f", p.x, p.z);
        }
        ImVec2 mp = mpos();
        dl->AddText(ImVec2(mp.x + 15, mp.y + 9), ov::outline, b);
        dl->AddText(ImVec2(mp.x + 14, mp.y + 8), ov::label, b);
    }
}

void Editor::viewport_ui(Context& ctx)
{
    ctx_ = &ctx;
    float x = hole.x, y = hole.y, w = hole.w, h = hole.h;
    V3 eye, at;
    float fov;
    current_camera(eye, at, fov);
    vp = ViewProj::make(eye, at, fov, x, y, w, h);
    if (ctx.engine_busy()) {
        return;
    }
    input(ctx);
    current_camera(eye, at, fov);
    vp = ViewProj::make(eye, at, fov, x, y, w, h);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, y + h), true);
    if (show_grid && !look_through) {
        float step = std::max(10.0f, grid * 10.0f);
        int n = 20;
        V3 c(std::round(cam.target.x / step) * step, 0, std::round(cam.target.z / step) * step);
        for (int i = -n; i <= n; i++) {
            float o = i * step;
            bool ax_x = std::fabs(c.z + o) < 0.5f, ax_z = std::fabs(c.x + o) < 0.5f;
            line3d(dl, vp, V3(c.x - n * step, 0, c.z + o), V3(c.x + n * step, 0, c.z + o), ax_x ? ov::grid_axis : ov::grid, 1.0f);
            line3d(dl, vp, V3(c.x + o, 0, c.z - n * step), V3(c.x + o, 0, c.z + n * step), ax_z ? ov::grid_axis : ov::grid, 1.0f);
        }
    }
    draw_markers(dl);
    if (host != nullptr) {
        host->overlay(*this, dl);
    }
    bool host_tool = host != nullptr && !rules.read_only && host->tool_active(*this);
    float param;
    ImVec2 m = mpos();
    hover_handle = drag == 0 && hole.mouse() && !host_tool ? pick_handle(m.x, m.y, param) : -1;
    if (!host_tool) { /* the host's tool has the left button: no selection boxes or handles to grab */
        draw_selection(ctx, dl);
        draw_handles(dl);
    }
    if (look_through) {
        /* the game's 4:3 picture inside the view; outside it dimmed */
        float fw = w, fh = h;
        if (w / h > look_aspect) {
            fw = h * look_aspect;
        } else {
            fh = w / look_aspect;
        }
        float fx = x + (w - fw) * 0.5f, fy = y + (h - fh) * 0.5f;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(fx, y + h), ov::frame_dim);
        dl->AddRectFilled(ImVec2(fx + fw, y), ImVec2(x + w, y + h), ov::frame_dim);
        dl->AddRectFilled(ImVec2(fx, y), ImVec2(fx + fw, fy), ov::frame_dim);
        dl->AddRectFilled(ImVec2(fx, fy + fh), ImVec2(fx + fw, y + h), ov::frame_dim);
        dl->AddRect(ImVec2(fx, fy), ImVec2(fx + fw, fy + fh), ov::frame_line, 0, 0, 1.0f);
    }
    if (!thumb_queue.empty() || !thumb_busy.empty()) {
        char b[64];
        std::snprintf(b, sizeof b, "Thumbnails: %d to go", (int)thumb_queue.size() + (thumb_busy.empty() ? 0 : 1));
        dl->AddText(ImVec2(x + 9, y + h - 21), ov::outline, b);
        dl->AddText(ImVec2(x + 8, y + h - 22), ov::label, b);
    }
    dl->PopClipRect();
}

/* ---- panels -------------------------------------------------------------------------------------------------------------------- */

void Editor::toolbar(Context& ctx)
{
    (void)ctx;
    ui::toolbar_cluster("Edit");
    if (ui::icon_button("##s3dundo", ui::Icon::Undo, "Undo (Ctrl+Z)", can_undo() && !rules.read_only)) {
        undo();
    }
    ImGui::SameLine();
    if (ui::icon_button("##s3dredo", ui::Icon::Redo, "Redo (Ctrl+Y)", can_redo() && !rules.read_only)) {
        redo();
    }
}

/* the view's own row of controls, above it: clusters with a dim caption and a 1 px divider between them, as in the toolbar row */
namespace {
const char* const k_vb_tools[] = { "Select", "Move", "Turn", "Scale" };
const char* const k_vb_times[] = { "Day", "Evening", "Night" }; /* the game's three environments */
const char* const k_vb_cams[] = { "Orbit", "Fly" };
} // namespace

float Editor::view_bar_width(bool captions) const
{
    const char* const* times = time_labels != nullptr ? time_labels : k_vb_times;
    float sp = ImGui::GetStyle().ItemSpacing.x;
    float w = ui::segmented_width(k_vb_tools, rules.scale ? 4 : 3) + ui::checkbox_width("Grid") + ui::checkbox_width("Ground") +
              ui::checkbox_width("Angle") + sp * 2 + ui::segmented_width(times, 3) + ui::segmented_width(k_vb_cams, 2) + sp +
              ui::checkbox_width("Grid lines") + 3 * (ui::px(9) * 2 + 1);
    if (captions) {
        ui::FontScope fs(ui::Font::Caption);
        for (const char* c : { "Tool", "Snap", "Time", "Camera" }) {
            w += ImGui::CalcTextSize(c).x + ui::px(6);
        }
    }
    return std::ceil(w);
}

/* The view's own row. Three levels by the width it has: the clusters with their captions; without the captions (they stay in the
 * tooltips); then each cluster as a drop-down (Tool, Snap with the grid lines, Time, Camera), so every control stays reachable. */
void Editor::view_bar(Context& ctx)
{
    const char* const* times = time_labels != nullptr ? time_labels : k_vb_times;
    bool first = true;
    float avail = ImGui::GetContentRegionAvail().x;
    bool caps = avail >= view_bar_width(true);
    bool compact = !caps && avail < view_bar_width(false);
    float gapx = compact ? ui::px(5) : ui::px(9);
    auto cluster = [&](const char* cap) {
        if (!first) {
            ImGui::SameLine(0, gapx);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float h = ImGui::GetFrameHeight();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(std::round(p.x) + 0.5f, p.y + ui::px(5)), ImVec2(std::round(p.x) + 0.5f, p.y + h - ui::px(5)),
                                                ui::pal().line2);
            ImGui::Dummy(ImVec2(1, h));
            ImGui::SameLine(0, gapx);
        }
        first = false;
        if (!caps) {
            return;
        }
        ImGui::AlignTextToFramePadding();
        {
            ui::FontScope fs(ui::Font::Caption);
            ImGui::TextColored(ui::v4(ui::pal().dim), "%s", cap);
        }
        ImGui::SameLine(0, ui::px(6));
    };
    /* a drop-down of one cluster (the compact level) */
    auto pick_combo = [&](const char* id, int* v, const char* const* labels, int n) {
        float w = 0;
        for (int i = 0; i < n; i++) {
            w = std::max(w, ImGui::CalcTextSize(labels[i]).x);
        }
        bool changed = false;
        if (ui::begin_combo(id, labels[std::clamp(*v, 0, n - 1)], std::round(w + ui::px(54)))) {
            for (int i = 0; i < n; i++) {
                if (ImGui::Selectable(labels[i], *v == i) && *v != i) {
                    *v = i;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    };
    cluster("Tool");
    int t = tool;
    if (compact ? pick_combo("##s3dtoolc", &t, k_vb_tools, rules.scale ? 4 : 3) : ui::segmented("##s3dtool", &t, k_vb_tools, rules.scale ? 4 : 3)) {
        tool = t;
    }
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Tool: Q select, W move, E turn, R scale (over the view)");
    }
    cluster("Snap");
    if (compact) {
        std::string pv = "Snap";
        if (ui::begin_combo("##s3dsnapc", pv.c_str(), std::round(ImGui::CalcTextSize("Snap").x + ui::px(54)))) {
            ui::checkbox("Grid##s3dsg", &snap_grid, "Moves snap to the grid (and scales to steps of 0.05)");
            ui::checkbox("Ground##s3dsgr", &snap_ground, "Moved objects stand on the surface under them");
            ui::checkbox("Angle##s3dsa", &snap_angle, "Turns snap to the angle step");
            ui::checkbox("Grid lines##s3dgl", &show_grid, "Draw the ground grid (y = 0) over the view");
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Snap: the grid, the ground and the angle step; and the ground grid's lines");
        }
    } else {
        ui::checkbox("Grid##s3dsg", &snap_grid, "Moves snap to the grid (and scales to steps of 0.05)");
        ImGui::SameLine();
        ui::checkbox("Ground##s3dsgr", &snap_ground, "Moved objects stand on the surface under them");
        ImGui::SameLine();
        ui::checkbox("Angle##s3dsa", &snap_angle, "Turns snap to the angle step");
    }
    cluster("Time");
    int tm = time;
    if (compact ? pick_combo("##s3dtimec", &tm, times, 3) : ui::segmented("##s3dtime", &tm, times, 3)) {
        time = tm;
    }
    if (time_tip != nullptr && ImGui::IsItemHovered()) {
        ui::tooltip(time_tip);
    }
    cluster("Camera");
    int cm = cam_mode;
    if (compact ? pick_combo("##s3dcamc", &cm, k_vb_cams, 2) : ui::segmented("##s3dcam", &cm, k_vb_cams, 2)) {
        cam_mode = cm;
        ctx.set_setting(name + "_3d_cam", cm == 1 ? "1" : "0");
    }
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Camera: right drag orbits round the target (Orbit) or looks around (Fly); W A S D, Q and E move while the right button is "
                    "held; middle drag pans; the wheel moves in and out; F frames the selection");
    }
    if (!compact) {
        ImGui::SameLine();
        ui::checkbox("Grid lines##s3dgl", &show_grid, "Draw the ground grid (y = 0) over the view");
    }
}

bool Editor::transform_fields(Context& ctx)
{
    if (sel.empty() || sel[0] < 0 || sel[0] >= (int)objs.size()) {
        return false;
    }
    Object& o = objs[(size_t)sel[0]];
    bool changed = false, done = false;
    float pos[3], rot[3], sc[3];
    std::memcpy(pos, o.pos, sizeof pos);
    std::memcpy(rot, o.rot, sizeof rot);
    float unit = o.scale_unit != 0.0f ? o.scale_unit : 1.0f;
    for (int k = 0; k < 3; k++) {
        sc[k] = o.scale[k] / unit; /* the field shows the object's own scale (a map stage's prop: the map's 2 left out) */
    }
    ImGui::BeginDisabled(rules.read_only || o.locked);
    bool whole = o.whole;
    float lim = whole && rules.whole_units ? 32767.0f : 100000.0f;
    auto field = [&](const char* label, const char* id, float* v, float speed, const char* fmt, bool enabled) {
        ui::prop_label(label);
        ImGui::BeginDisabled(!enabled);
        if (ui::drag_floatn(id, v, 3, speed, -lim, lim, fmt, ImGui::GetContentRegionAvail().x)) {
            changed = true;
        }
        if (ImGui::IsItemActivated()) {
            push_undo();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            done = true;
        }
        ImGui::EndDisabled();
    };
    field("Position", "##s3dpos", pos, 1.0f, whole && rules.whole_units ? "%.0f" : "%.1f", true);
    field("Turn", "##s3drot", rot, 1.0f, whole && rules.whole_degrees ? "%.0f" : "%.1f", true);
    if (rules.scale && o.scalable) {
        field("Scale", "##s3dscale", sc, 0.01f, "%.3f", true);
    } else {
        ui::prop_label("Scale");
        ui::text_dim("1 (the game draws this at its own size)");
    }
    ImGui::EndDisabled();
    if (changed && !o.locked) {
        float d[3];
        for (int k = 0; k < 3; k++) {
            d[k] = pos[k] - o.pos[k];
        }
        for (int i : sel) { /* the position moves every selected object by the same amount */
            if (!editable(i)) {
                continue;
            }
            Object& ob = objs[(size_t)i];
            for (int k = 0; k < 3; k++) {
                ob.pos[k] += d[k];
            }
            apply_rules(ob);
        }
        /* a typed turn or scale keeps the pivot where it stands (a placement's pivot is its origin) */
        V3 piv = world_pivot(o);
        std::memcpy(o.rot, rot, sizeof rot);
        for (int k = 0; k < 3; k++) {
            o.scale[k] = sc[k] * unit;
        }
        apply_rules(o);
        V3 now = world_pivot(o);
        for (int k = 0; k < 3; k++) {
            o.pos[k] += piv[k] - now[k];
        }
        apply_rules(o);
        if (host != nullptr) {
            host->edited(*this, false);
        }
    }
    if (done && host != nullptr) {
        host->edited(*this, true);
    }
    (void)ctx;
    return changed;
}

namespace {
bool holds_ci(const std::string& hay, const char* needle)
{
    if (needle == nullptr || needle[0] == '\0') {
        return true;
    }
    auto it = std::search(hay.begin(), hay.end(), needle, needle + std::strlen(needle),
                          [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
    return it != hay.end();
}
} // namespace

void Editor::outliner(Context& ctx, ImVec2 size, const char* filter)
{
    if (ui::begin_well("##s3doutl", size)) {
        if (objs.empty() && groups.empty()) {
            ui::text_dim("Nothing placed.");
        }
        auto key_of = [&](const Object& o) {
            std::string k = o.asset.key();
            if (o.part >= 0) {
                k += " mesh " + std::to_string(o.part);
            }
            return k;
        };
        auto shows = [&](const Object& o) { return holds_ci(o.name, filter) || holds_ci(key_of(o), filter); };
        /* the ungrouped objects first, then each heading with its objects (indented); a heading stays when its label or one of its
         * objects holds the filter */
        std::vector<std::pair<int, int>> rows; /* (object, -1) or (-1 - heading, 0) */
        rows.reserve(objs.size() + groups.size());
        for (int i = 0; i < (int)objs.size(); i++) {
            if (objs[(size_t)i].group < 0 && shows(objs[(size_t)i])) {
                rows.push_back({ i, -1 });
            }
        }
        for (int g = 0; g < (int)groups.size(); g++) {
            size_t at = rows.size();
            bool head = holds_ci(groups[(size_t)g].label, filter);
            rows.push_back({ -1 - g, 0 });
            for (int i = 0; i < (int)objs.size(); i++) {
                if (objs[(size_t)i].group == groups[(size_t)g].id && (head || shows(objs[(size_t)i]))) {
                    rows.push_back({ i, groups[(size_t)g].id });
                }
            }
            if (!head && rows.size() == at + 1) {
                rows.pop_back();
            }
        }
        if (rows.empty() && !(objs.empty() && groups.empty())) {
            ui::text_dim("Nothing holds \"%s\".", filter != nullptr ? filter : "");
        }
        ImGuiListClipper clip;
        clip.Begin((int)rows.size());
        while (clip.Step()) {
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                const auto& row = rows[(size_t)r];
                if (row.first < 0) {
                    const OutlinerGroup& g = groups[(size_t)(-1 - row.first)];
                    ImGui::PushID(100000 + g.id);
                    bool on = active_group == g.id;
                    if (ui::selectable_row("##g", on && sel.empty())) {
                        select_group(g.id, ImGui::GetIO().KeyCtrl);
                        picks++;
                    }
                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        select_group(g.id);
                        frame_selection();
                    }
                    ImGui::SameLine();
                    ui::draw_icon(ImGui::GetWindowDrawList(), ui::Icon::ChevronDown, ImGui::GetCursorScreenPos(), ImGui::GetTextLineHeight(), ui::pal().dim);
                    ImGui::Dummy(ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
                    ImGui::SameLine(0, ui::px(4));
                    {
                        ui::FontScope fs(ui::Font::BodyBold);
                        ui::text_fit(g.label, ImGui::GetContentRegionAvail().x * 0.55f, g.dim ? ui::pal().dim : 0);
                    }
                    if (!g.note.empty()) {
                        ImGui::SameLine(0, ui::px(8));
                        ui::text_fit(g.note, ImGui::GetContentRegionAvail().x, ui::pal().dim);
                    }
                    ImGui::PopID();
                    continue;
                }
                int i = row.first;
                const Object& o = objs[(size_t)i];
                bool is_sel = std::find(sel.begin(), sel.end(), i) != sel.end();
                ImGui::PushID(i);
                if (row.second >= 0) {
                    ImGui::Indent(ui::px(18));
                }
                if (ui::selectable_row("##o", is_sel)) {
                    ImGuiIO& io = ImGui::GetIO();
                    marker_sel = -1;
                    if (io.KeyCtrl) {
                        auto it = std::find(sel.begin(), sel.end(), i);
                        if (it != sel.end()) {
                            sel.erase(it);
                        } else {
                            sel.insert(sel.begin(), i);
                        }
                    } else if (io.KeyShift && !sel.empty()) {
                        int a = std::min(sel[0], i), b = std::max(sel[0], i);
                        int main = sel[0];
                        sel.assign(1, main);
                        for (int k = a; k <= b; k++) {
                            if (k != main) {
                                sel.push_back(k);
                            }
                        }
                    } else {
                        sel.assign(1, i);
                    }
                    picks++;
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    sel.assign(1, i);
                    frame_selection();
                }
                ImGui::SameLine();
                std::string k = key_of(o);
                ImU32 col = o.shown && o.asset.kind != Asset::None ? 0 : ui::pal().dim;
                float wname = ImGui::GetContentRegionAvail().x * 0.45f;
                ui::text_fit(o.name, wname, col);
                ImGui::SameLine(0, ui::px(8));
                {
                    ui::FontScope fs(ui::Font::MonoCaption);
                    ui::text_fit(k.empty() ? std::string("(empty)") : k, ImGui::GetContentRegionAvail().x, ui::pal().dim);
                }
                if (row.second >= 0) {
                    ImGui::Unindent(ui::px(18));
                }
                ImGui::PopID();
            }
        }
    }
    ui::end_well();
    (void)ctx;
}

void Editor::select_group(int group, bool add)
{
    if (!add) {
        sel.clear();
    }
    marker_sel = -1;
    active_group = group;
    for (int i = 0; i < (int)objs.size(); i++) {
        if (objs[(size_t)i].group == group && std::find(sel.begin(), sel.end(), i) == sel.end()) {
            sel.push_back(i);
        }
    }
}

void Editor::budget_meter(float width)
{
    if (budget_limit == 0) {
        return;
    }
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    bool over = budget_used > budget_limit;
    char b[96];
    std::snprintf(b, sizeof b, "Scenery 0x%llX of 0x%llX bytes (%d%%)", (unsigned long long)budget_used, (unsigned long long)budget_limit,
                  budget_limit > 0 ? (int)(budget_used * 100 / budget_limit) : 0);
    if (over) {
        ui::status(ui::Status::Error, b);
    } else {
        ui::text_dim("%s", b);
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = std::round(ui::px(4));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ui::pal().well, 2.0f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), ui::pal().line, 2.0f);
    float f = budget_limit > 0 ? std::min(1.0f, (float)budget_used / (float)budget_limit) : 0;
    dl->AddRectFilled(p, ImVec2(p.x + w * f, p.y + h), over ? ui::pal().err : ui::pal().dim, 2.0f);
    ImGui::Dummy(ImVec2(w, h));
}

void Editor::budget_meter_item(std::vector<ui::Meter>& out) const
{
    if (budget_limit == 0) {
        return;
    }
    ui::Meter m;
    char b[96];
    auto mb = [](uint64_t v) { /* binary units, as the docs give the buffers (32 MB = 0x2000000 bytes) */
        char t[32];
        if (v >= (1ull << 20)) {
            std::snprintf(t, sizeof t, "%.1f MB", (double)v / (double)(1ull << 20));
        } else {
            std::snprintf(t, sizeof t, "%llu KB", (unsigned long long)((v + 1023) >> 10));
        }
        std::string r = t;
        if (r.size() > 5 && r.compare(r.size() - 5, 5, ".0 MB") == 0) {
            r = r.substr(0, r.size() - 5) + " MB";
        }
        return r;
    };
    std::snprintf(b, sizeof b, "Scenery %s of %s", mb(budget_used).c_str(), mb(budget_limit).c_str());
    m.text = b;
    m.frac = (float)((double)budget_used / (double)budget_limit);
    m.limit = budget_used >= budget_limit;
    std::snprintf(b, sizeof b, "0x%llX of 0x%llX bytes (%d%%)", (unsigned long long)budget_used, (unsigned long long)budget_limit,
                  (int)(budget_used * 100 / budget_limit));
    m.tip = std::string(b) + ": the pieces' bytes (each rounded up to 32, prop groups included) against the place's scenery buffer; "
                             "the game leaves the pieces past it out";
    out.push_back(m);
}

void Editor::status(std::vector<std::string>& parts) const
{
    if (marker_sel >= 0 && marker_sel < (int)markers.size()) {
        parts.push_back("**" + markers[(size_t)marker_sel].label + "**");
    } else if (!sel.empty() && sel[0] < (int)objs.size()) {
        parts.push_back("**" + objs[(size_t)sel[0]].name + "**" + (sel.size() > 1 ? " and " + std::to_string(sel.size() - 1) + " more" : ""));
    }
    if (look_through) {
        parts.push_back("through the battle camera");
    }
}

bool Editor::idle() const
{
    return !mouse.busy() && tq.empty() && drag == 0 && cap_state == 0 && (!wait_thumbs || (thumb_queue.empty() && thumb_busy.empty()));
}

} // namespace tk::s3d

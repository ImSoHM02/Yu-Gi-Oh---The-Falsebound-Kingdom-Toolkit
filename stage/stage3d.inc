/*
 * The Stages tab's 3D view (included by stage_tab.cpp inside its namespace: methods of StagesTab). The tab is the host of the shared
 * editor (scene3d/s3d_editor.h); the view and the map edit the same stage, and every edit goes into the stage itself (one undo list:
 * the tab's, Rules::host_undo).
 *
 * What the view shows, the way the map draws it:
 *   - the twenty placements as objects 0-19 (object i is placement i): the ground (generated from the terrain, a file of your own or a
 *     piece of the disc), scenery 1-8, the sky (placement 9), the base models (10-17) at their bases; every piece at scale 2, the sky at
 *     2, 3, 2 (map.c: model_set_scale on slots 0x14-0x26, then 0x1D); placement 18 is never drawn, 19 (the pointer) is left out;
 *   - a base model where map_spawn_units puts it: at the base (x, the terrain's height, z), turned by the base's heading about the
 *     vertical; placements 1-8 where the stage places them (their own place, or the donor's), 0 and 9 at the donor's;
 *   - the donor's lights and fog of the time of day as the map makes them: lights 0, 1 and 2 only, as ambient, infinite and point
 *     (map_lights_init), the fog of that clock key; the fog on a piece as the placement's day bit says (the map reads only those);
 *   - the terrain edited on the surface under the pointer (the brush tools of the map), a ring for the brush and for every base radius,
 *     drawn on the ground; the bases dragged and turned with the editor's handles (on the ground, about the vertical);
 *   - the game's map camera (map.c map_enter and map_cam_update): it looks at a point on the ground from `distance` units away, turned
 *     by yaw about the vertical and pitch down; the eye stays inside +-1440 and 1 unit above the ground under it; the field of view is
 *     the 3D camera's (41.5 degrees vertically, 4:3).
 */

namespace st3d {

enum { MK_BASE = 1, MK_FOCUS, MK_MAPCAM };
enum { kBridgeTag = 0x80000 }; /* Object::tag of an automatic bridge (stage_coast.inc): kBridgeTag + its number, below the props' kPropTag */

/* map.c map_enter: the camera every map starts with; map_cam_cycle: the C stick's and the triggers' limits */
const float k_cam_pitch = -1.05f, k_cam_yaw = 3.1415927f, k_cam_dist = 500.0f;
const float k_pitch_min = -1.4f, k_pitch_max = -0.1f, k_dist_min = 100.0f, k_dist_max = 700.0f;
/* camera.c: the 3D camera's frustum, top 0.037914693 at near 0.1, a 4:3 picture */
const float k_map_fov = 2.0f * std::atan(0.37914693f) * 180.0f / 3.14159265f;
const char* const k_times[3] = { "Day", "Evening", "Night" };
const char* const k_times_tip = "The donor's three clock keys: day from 07:00, evening at 17:00, night from 19:00 (the map blends between them)";

/* overlay colours on the picture (fixed: the viewport exception) */
const ImU32 k_ring = IM_COL32(255, 255, 255, 230);
const ImU32 k_ring_sel = IM_COL32(255, 220, 60, 255);
const ImU32 k_shadow = IM_COL32(0, 0, 0, 150);
const ImU32 k_too_near = IM_COL32(255, 110, 40, 110);
const ImU32 k_cam = IM_COL32(110, 210, 255, 255);
const ImU32 k_foot = IM_COL32(235, 70, 200, 70);       /* cells a prop's footprint makes walls */
const ImU32 k_foot_line = IM_COL32(235, 70, 200, 170);

const char* gen_file(int g)
{
    static const char* const f[FKST_GEN_COUNT] = { "generated/ground.dat",  "generated/sky.dat",    "generated/fort_small.dat", "generated/fort_large.dat",
                                                   "generated/fort_small.dat", "generated/vground.dat", "generated/vforest.dat",  "generated/vriver.dat",
                                                   "generated/vriver2.dat", "generated/vsea.dat",   "generated/vsea2.dat",      "generated/vsurf.dat",
                                                   "generated/building.dat" };
    return g >= 0 && g < FKST_GEN_COUNT ? f[g] : f[2];
}

uint64_t fnv(const void* p, size_t n, uint64_t k = 1469598103934665603ull)
{
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) {
        k = (k ^ b[i]) * 1099511628211ull;
    }
    return k;
}

} // namespace st3d

/* ---- the map camera ---------------------------------------------------------------------------------------------------------- */

/* map_cam_update: dir (0, distance, 0) turned by math_mtx_euler(pitch, yaw, 0) (Rz Ry Rx), added to the point on the ground */
void StagesTab::map_cam_eye(float eye[3], float at[3], int* pushed) const
{
    at[0] = mc_focus[0];
    at[2] = mc_focus[1];
    at[1] = fkst_height_at(shown(), at[0], at[2]);
    float sp = std::sin(mc_pitch), cp = std::cos(mc_pitch), sy = std::sin(mc_yaw), cy = std::cos(mc_yaw);
    eye[0] = at[0] + mc_dist * sp * sy;
    eye[1] = at[1] + mc_dist * cp;
    eye[2] = at[2] + mc_dist * sp * cy;
    eye[0] = std::clamp(eye[0], -1440.0f, 1440.0f);
    eye[2] = std::clamp(eye[2], -1440.0f, 1440.0f);
    float g = fkst_height_at(shown(), eye[0], eye[2]);
    if (pushed != nullptr) {
        *pushed = eye[1] < 1.0f + g;
    }
    if (eye[1] < 1.0f + g) {
        eye[1] = 1.0f + g;
    }
}

/* What the camera at the chosen point runs into: the eye pushed up by the ground under it (the game lifts it to 1 unit above, inside
 * the hill), or a rise between the eye and the point that hides the point. */
std::string StagesTab::map_cam_note() const
{
    float eye[3], at[3];
    int pushed = 0;
    map_cam_eye(eye, at, &pushed);
    if (pushed) {
        char b[200];
        std::snprintf(b, sizeof b, "The ground under the camera (%.0f) is above the eye: the game lifts the eye to 1 unit over it, inside the hill.",
                      fkst_height_at(shown(), eye[0], eye[2]));
        return b;
    }
    for (int k = 1; k < 64; k++) {
        float t = (float)k / 64.0f;
        float x = eye[0] + (at[0] - eye[0]) * t, y = eye[1] + (at[1] - eye[1]) * t, z = eye[2] + (at[2] - eye[2]) * t;
        if (fkst_height_at(shown(), x, z) > y + 2.0f) {
            char b[200];
            std::snprintf(b, sizeof b, "A rise at %.0f, %.0f (height %.0f) stands between the camera and the point.", x, z, fkst_height_at(shown(), x, z));
            return b;
        }
    }
    return std::string();
}

/* Cells where the camera, looking at the cell's middle with the chosen turn, pitch and distance, ends up pushed into the ground. */
int StagesTab::map_cam_scan(std::vector<uint8_t>* flags) const
{
    int n = 0;
    if (flags != nullptr) {
        flags->assign(FKST_CELLS * FKST_CELLS, 0);
    }
    float sp = std::sin(mc_pitch), cp = std::cos(mc_pitch), sy = std::sin(mc_yaw), cy = std::cos(mc_yaw);
    for (int cz = 1; cz < FKST_CELLS - 1; cz++) {
        for (int cx = 1; cx < FKST_CELLS - 1; cx++) {
            float x = fkst_world(cx) + 16.0f, z = fkst_world(cz) + 16.0f, y = fkst_height_at(shown(), x, z);
            float ex = std::clamp(x + mc_dist * sp * sy, -1440.0f, 1440.0f), ez = std::clamp(z + mc_dist * sp * cy, -1440.0f, 1440.0f);
            if (y + mc_dist * cp < 1.0f + fkst_height_at(shown(), ex, ez)) {
                n++;
                if (flags != nullptr) {
                    (*flags)[(size_t)(cz * FKST_CELLS + cx)] = 1;
                }
            }
        }
    }
    return n;
}

/* ---- the ground under the pointer -------------------------------------------------------------------------------------------- */

/* The terrain's own surface (the heights units walk on) under a window pixel: marched along the picture's ray, then refined. */
bool StagesTab::terrain_hit(float sx, float sy, float out[3]) const
{
    s3d::V3 o, d;
    ed.viewproj().ray(sx, sy, o, d);
    d = s3d::norm(d);
    auto above = [&](float t) {
        s3d::V3 p = o + d * t;
        return p.y > fkst_height_at(shown(), p.x, p.z);
    };
    auto inside = [&](float t) {
        s3d::V3 p = o + d * t;
        return std::fabs(p.x) <= 1440.0f && std::fabs(p.z) <= 1440.0f;
    };
    float step = 6.0f, prev = 0.0f;
    bool was_above = above(0.0f);
    for (float t = step; t < 24000.0f; t += step) {
        s3d::V3 p = o + d * t;
        if ((p.y < FKST_HEIGHT_MIN - 50.0f && d.y < 0) || (p.y > FKST_HEIGHT_MAX + 50.0f && d.y > 0 && t > 4000.0f)) {
            break;
        }
        bool a = above(t);
        if (was_above && !a && inside(t)) {
            float lo = prev, hi = t;
            for (int k = 0; k < 16; k++) {
                float m = (lo + hi) * 0.5f;
                (above(m) ? lo : hi) = m;
            }
            s3d::V3 hit = o + d * hi;
            hit.y = fkst_height_at(shown(), hit.x, hit.z);
            hit.to(out);
            return true;
        }
        was_above = a;
        prev = t;
        step = std::min(24.0f, 6.0f + t * 0.004f);
    }
    return false;
}

/* ---- the editor's scene from the stage --------------------------------------------------------------------------------------- */

s3d::Asset StagesTab::piece_asset(int i) const
{
    s3d::Asset a;
    FkstPiece p = st->piece[i];
    char vref[32] = "";
    if (vg_ != nullptr && (p.kind == FKST_PIECE_VANILLA || (p.kind == FKST_PIECE_GEN && p.gen == FKST_GEN_BUILDING))) {
        fkst_vg_piece(vg_, derived_c(), i, &p, vref); /* the stage's own piece, made again where changed; the game's building of the base's type */
        if (p.kind == FKST_PIECE_NONE && vref[0]) {
            s3d::Asset::parse(vref, a);
            return a;
        }
    }
    if (p.kind == FKST_PIECE_GEN && FKST_GEN_IS_VANILLA(p.gen)) {
        if (fkst_piece_empty_gen(st.get(), i)) {
            return a; /* nothing to cover */
        }
        a.kind = s3d::Asset::File;
        a.file = st3d::gen_file(p.gen);
        return a;
    }
    if (p.kind == FKST_PIECE_GEN) {
        int g = p.gen == FKST_GEN_FORT_AUTO ? (i >= 10 && i <= 17 ? fkst_fort_for(st.get(), i - 10) : FKST_GEN_FORT_SMALL) : p.gen;
        a.kind = s3d::Asset::File;
        a.file = st3d::gen_file(g);
    } else if (p.kind == FKST_PIECE_FILE && p.path[0]) {
        a.kind = s3d::Asset::File;
        a.file = p.path;
    } else if (p.kind == FKST_PIECE_REF) {
        s3d::Asset::parse(p.ref, a);
    }
    return a;
}

/* The pieces made from the tiles follow the terrain: the ground is made again when the heights, the ids, the tiles, the looks, the
 * hand-picked tiles or the bases change, while a stroke paints at most at the game's 30 frames a second (the last one when it ends); the
 * forest, river and sea when the stroke ends. Each is made when the view next asks for it. */
void StagesTab::refresh_ground(bool force)
{
    uint64_t k = st3d::fnv(st->h, sizeof st->h);
    k = st3d::fnv(derived()->ids, sizeof st->ids, k); /* with the automatic beach and the crossings */
    k = st3d::fnv(&st->tiles, sizeof st->tiles, k);
    k = st3d::fnv(&st->overview_mode, sizeof st->overview_mode, k);
    k = st3d::fnv(st->look, sizeof st->look, k);
    k = st3d::fnv(st->tile_ov, sizeof st->tile_ov, k);
    k = st3d::fnv(st->base, sizeof st->base, k); /* the overview's spots under the bases */
    k = st3d::fnv(&st->n_curves, sizeof st->n_curves, k); /* the rivers' lines and the shorelines drawn as curves */
    k = st3d::fnv(st->curve, sizeof(FkstCurve) * (size_t)std::max(0, std::min(st->n_curves, FKST_CURVES)), k);
    auto drop = [this](int g) {
        gen_bytes.erase(st3d::gen_file(g));
        s3d::Asset a;
        a.kind = s3d::Asset::File;
        a.file = st3d::gen_file(g);
        ed.forget_model(a);
    };
    if (k != rest_hash && !stroke && cdrag < 0 && !cfree) { /* a stroke or a curve point being dragged: when it ends */
        rest_hash = k;
        for (int g = FKST_GEN_VFOREST; g <= FKST_GEN_VSURF; g++) {
            drop(g);
        }
    }
    if (k == ground_hash) {
        return;
    }
    double now = ImGui::GetTime();
    if (!force && (stroke || cdrag >= 0) && now - ground_time < 1.0 / 30.0) {
        return;
    }
    ground_hash = k;
    ground_time = now;
    drop(FKST_GEN_VGROUND);
    ground_builds++;
}

void StagesTab::sync_editor(Context& ctx)
{
    ed.rules.whole_units = true;    /* the placements' s16 values (props are free: Object::whole false) */
    ed.rules.whole_degrees = true;
    ed.rules.scale = true;          /* props scale; a placement never does (Object::scalable false) */
    ed.rules.keep_scale = true;     /* the map draws every piece at 2 */
    ed.rules.reverse_order = true;  /* the last placement first, as the scenery slots are drawn */
    ed.rules.host_undo = true;
    ed.rules.read_only = false;
    ed.time_labels = st3d::k_times;
    ed.time_tip = st3d::k_times_tip;
    if (env_donor != st->donor && ctx.has_disc()) {
        env_donor = st->donor;
        env_ok = st->donor >= 0 && mv_env_read(ctx.disc().mv, 1, st->donor, &envdef) != 0;
    }
    refresh_ground(false);
    uint64_t k = st3d::fnv(&version, sizeof version);
    int keys[] = { ed.time, mode, sel_base, mc_on, mc_show, env_ok, ground_builds, (int)std::lround(mc_focus[0]), (int)std::lround(mc_focus[1]),
                   (int)std::lround(mc_yaw * 1000), (int)std::lround(mc_pitch * 1000), (int)std::lround(mc_dist), mc_ptr_set,
                   (int)std::lround(mc_ptr[0]), (int)std::lround(mc_ptr[1]), ref_stage, refst != nullptr, ref_env_ok, props_tool, feet_cells,
                   (int)der_stamp, bmodel_state };
    k = st3d::fnv(keys, sizeof keys, k);
    k = st3d::fnv(&props_fp, sizeof props_fp, k);
    if (k == synced) {
        return;
    }
    synced = k;
    const bool retail = ref_stage >= 0 && refst != nullptr;
    const MvEnvDef& E = retail ? ref_env : envdef;
    const bool E_ok = retail ? ref_env_ok : env_ok;
    ed.place_label = retail ? "Stage " + std::to_string(ref_stage) + " (the game's)" : "Stage " + std::to_string(st->id);
    pe.blocks_ui = retail ? 2 : 1;
    pe.blocks_note = "The game's stages keep the disc's terrain: a mod folder cannot change their wall cells yet, so props here stop no unit "
                     "(the game would need to take wall cells for a retail stage's terrain at load).";
    int msel_kind = -1, msel_id = -1;
    if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
        msel_kind = ed.markers[(size_t)ed.marker_sel].kind;
        msel_id = ed.markers[(size_t)ed.marker_sel].id;
    }
    /* the placements */
    std::vector<s3d::Object> objs(FKST_PIECES);
    uint64_t used = 0;
    for (int i = 0; retail && i < FKST_PIECES; i++) {
        /* the game's stage: its own pieces where its table puts them (10-17 at the bases), locked */
        s3d::Object& o = objs[(size_t)i];
        o.tag = i;
        o.asset.kind = s3d::Asset::Local, o.asset.a = ref_stage, o.asset.p = i;
        bool have = ed.entry(ctx, o.asset) != nullptr;
        if (!have) {
            o.asset = s3d::Asset();
        }
        o.name = std::string(k_job[i]) + (have ? ": " + o.asset.key() : std::string());
        bool base_model = i >= 10 && i <= 17;
        const FkstBase& b = refst->base[base_model ? i - 10 : 0];
        if (base_model) {
            o.pos[0] = b.x, o.pos[1] = fkst_height_at(shown(), b.x, b.z), o.pos[2] = b.z;
            o.rot[1] = (float)b.heading;
        } else if (E_ok) {
            std::memcpy(o.pos, E.place[i].pos, sizeof o.pos);
            std::memcpy(o.rot, E.place[i].rot_deg, sizeof o.rot);
        }
        o.scale[0] = o.scale[1] = o.scale[2] = 2.0f;
        if (i == 9) {
            o.scale[1] = 3.0f;
        }
        int t = std::clamp(ed.time, 0, 2);
        o.fog = E_ok ? E.place[i].fog[0] != 0 : true;
        o.pobj_mask = E_ok ? E.place[i].pobj_mask[t] : 0;
        /* the map draws a placement whose time-0 "shown" bit is set (stage 3's wall, placement 7, has it clear and is never drawn) */
        o.shown = have && i != 18 && i != 19 && (!base_model || b.used) && (base_model || !E_ok || E.place[i].shown[0] != 0);
        o.locked = true;
        o.scalable = false;
        o.selectable = false;
        if (have) {
            used += (ed.asset_size(ctx, o.asset) + 31u) & ~31u;
        }
    }
    for (int i = 0; !retail && i < FKST_PIECES; i++) {
        s3d::Object& o = objs[(size_t)i];
        const FkstPiece& p = st->piece[i];
        o.tag = i;
        o.asset = piece_asset(i);
        o.name = std::string(k_job[i]) + (o.asset.kind != s3d::Asset::None ? ": " + o.asset.key() : std::string());
        bool base_model = i >= 10 && i <= 17;
        if (base_model) {
            const FkstBase& b = st->base[i - 10];
            o.pos[0] = b.x;
            o.pos[1] = fkst_height_at(shown(), b.x, b.z);
            o.pos[2] = b.z;
            o.rot[1] = (float)b.heading;
            o.move_axes = 5; /* on the ground: its height is the terrain's */
            o.turn_axes = 2; /* the heading */
        } else if (st->place_set[i]) {
            for (int c = 0; c < 3; c++) {
                o.pos[c] = (float)st->place_pos[i][c];
                o.rot[c] = (float)st->place_rot[i][c];
            }
        } else if (env_ok && i < 10) {
            std::memcpy(o.pos, envdef.place[i].pos, sizeof o.pos);
            std::memcpy(o.rot, envdef.place[i].rot_deg, sizeof o.rot);
        }
        o.scale[0] = o.scale[1] = o.scale[2] = 2.0f;
        if (i == 9) {
            o.scale[1] = 3.0f;
        }
        bool donor_used = env_ok && envdef.place[i].model_id != 0x270F;
        bool vstyle = p.kind == FKST_PIECE_GEN && FKST_GEN_IS_VANILLA(p.gen) && p.gen != FKST_GEN_BUILDING;
        if (vstyle && !st->place_set[i] && st->vanilla < 0) {
            o.pos[0] = o.pos[1] = o.pos[2] = 0; /* written at the middle, unturned */
            o.rot[0] = o.rot[1] = o.rot[2] = 0;
        }
        o.fog = i == 9 && p.kind == FKST_PIECE_GEN ? false : donor_used && !vstyle ? envdef.place[i].fog[0] != 0 : true; /* the map reads the day bit */
        o.shown = o.asset.kind != s3d::Asset::None && i != 18 && i != 19 && (!base_model || st->base[i - 10].used);
        if (st->vanilla >= 0 && p.kind == FKST_PIECE_VANILLA && !base_model && env_ok && envdef.place[i].shown[0] == 0) {
            o.shown = false; /* the game stage's placement that the map never draws (stage 3's wall) */
        }
        if (st->vanilla >= 0 && env_ok && !st->place_set[i] && !base_model && i < 10) {
            o.pobj_mask = envdef.place[i].pobj_mask[std::clamp(ed.time, 0, 2)];
        }
        o.selectable = o.shown && ((mode == MODE_SCENERY && i >= FKST_PLACE_FIRST && i <= FKST_PLACE_LAST && !vstyle) || (mode == MODE_BASES && base_model));
        o.scalable = false;
        if (o.asset.kind != s3d::Asset::None && !(base_model && !st->base[i - 10].used)) {
            used += (ed.asset_size(ctx, o.asset) + 31u) & ~31u;
        }
    }
    ed.objs = objs;
    /* the props of the place after the placements (objects 20 on), checked as the game checks them */
    ed.mod_assets.clear();
    pe.mod_assets(ed.mod_assets);
    props_base(ctx, pbase);
    s3d::PropsPlace* ppl = props_place(false);
    pe.check(ed, ctx, ppl, pbase, prep);
    pe.fill(ed, ctx, ppl, &prep);
    for (size_t i = FKST_PIECES; i < ed.objs.size(); i++) {
        ed.objs[i].selectable = props_mode() && ed.objs[i].shown;
    }
    coast_objects(ctx); /* the automatic bridges after the props */
    ed.budget_used = ppl != nullptr && !ppl->props.empty() ? prep.scene : used;
    ed.budget_limit = FKST_SCENE_MAX;
    /* the lights and fog of the clock key, as the map makes them */
    std::memset(&ed.env, 0, sizeof ed.env);
    ed.has_env = E_ok;
    if (E_ok) {
        ed.env = E.env[std::clamp(ed.time, 0, 2)];
        static const int types[3] = { 1, 2, 3 }; /* light_set_ambient, light_set_infinite, light_set_point */
        for (int l = 0; l < 8; l++) {
            ed.env.light[l].type = l < 3 ? types[l] : 0;
        }
        if (mc_show) {
            /* light 3: the pointer's own light (map_pointer_init, map_pointer_update): white, 40 units above the pointer, distance
             * attenuation k2 = 0.0002; the pointer stands at the camera's point when a map starts */
            MvEnvLight& pl = ed.env.light[3];
            std::memset(&pl, 0, sizeof pl);
            pl.type = 4;
            pl.flags = 4; /* LOBJ_DIFFUSE */
            pl.color[0] = pl.color[1] = pl.color[2] = pl.color[3] = 255;
            const float* pp = mc_ptr_set ? mc_ptr : mc_focus;
            pl.pos[0] = pp[0];
            pl.pos[1] = fkst_height_at(shown(), pp[0], pp[1]) + 40.0f;
            pl.pos[2] = pp[1];
            float k2 = 0.0002f;
            std::memcpy(&pl.desc[5], &k2, 4);
        }
    }
    /* markers: a base without a model, the map camera */
    std::vector<s3d::Marker> mk;
    for (int b = 0; !retail && b < FKST_BASES; b++) {
        if (!st->base[b].used || st->piece[10 + b].kind != FKST_PIECE_NONE) {
            continue;
        }
        s3d::Marker m;
        m.kind = st3d::MK_BASE, m.id = b;
        m.pos[0] = st->base[b].x, m.pos[1] = fkst_height_at(shown(), st->base[b].x, st->base[b].z), m.pos[2] = st->base[b].z;
        m.color = mapview::side_color(3);
        m.label = st->base[b].name[0] ? std::string(st->base[b].name) : "Base " + std::to_string(b);
        m.movable = mode == MODE_BASES;
        mk.push_back(m);
    }
    if (mc_show) {
        float eye[3], at[3];
        map_cam_eye(eye, at, nullptr);
        s3d::Marker f;
        f.kind = st3d::MK_FOCUS, f.shape = s3d::Marker::Diamond, f.color = st3d::k_cam, f.label = "Map camera point";
        std::memcpy(f.pos, at, sizeof at);
        mk.push_back(f);
        if (!mc_on) {
            s3d::Marker c;
            c.kind = st3d::MK_MAPCAM, c.shape = s3d::Marker::Camera, c.color = st3d::k_cam, c.movable = false, c.label = "Map camera";
            std::memcpy(c.pos, eye, sizeof eye);
            std::memcpy(c.to, at, sizeof at);
            c.has_to = true;
            mk.push_back(c);
        }
    }
    ed.markers = mk;
    ed.marker_sel = -1;
    for (int i = 0; i < (int)mk.size(); i++) {
        if (mk[(size_t)i].kind == msel_kind && mk[(size_t)i].id == msel_id) {
            ed.marker_sel = i;
        }
    }
    /* the selection follows the mode: a base model in Bases, placements 1-8 in Scenery */
    ed.sel.erase(std::remove_if(ed.sel.begin(), ed.sel.end(), [&](int i) { return i < 0 || i >= (int)ed.objs.size() || !ed.objs[(size_t)i].selectable; }),
                 ed.sel.end());
    ed.look_through = mc_on;
    if (mc_on) {
        map_cam_eye(ed.look_eye, ed.look_at, nullptr);
        ed.look_fov = st3d::k_map_fov;
        ed.look_aspect = 4.0f / 3.0f;
    }
    if (frame_after_sync) {
        frame_after_sync = false;
        ed.cam.target = s3d::V3(0, 0, 0);
        ed.cam.yaw = 0.7f;
        ed.cam.pitch = 0.62f;
        ed.cam.dist = 3000.0f;
    }
}

/* ---- s3d::Host --------------------------------------------------------------------------------------------------------------- */

bool StagesTab::asset_bytes(const s3d::Asset& a, std::vector<uint8_t>& out)
{
    if (pe.asset_bytes(a, out)) {
        return true;
    }
    if (a.kind != s3d::Asset::File) {
        return false;
    }
    if (a.file.rfind("generated/", 0) == 0) {
        auto it = gen_bytes.find(a.file);
        if (it == gen_bytes.end()) {
            int g = -1;
            for (int k = 0; k < FKST_GEN_COUNT; k++) {
                if (a.file == st3d::gen_file(k)) {
                    g = k;
                }
            }
            if (g < 0) {
                return false;
            }
            FkstBuf b{};
            char why[300] = "";
            if (FKST_GEN_IS_VANILLA(g)) {
                /* the vanilla-style piece with its texture references filled from your disc (in memory: the preview as the game shows it) */
                FkstVg* v = ctx_ != nullptr ? vgx(*ctx_) : nullptr;
                if (v == nullptr || !fkst_vg_archive(v, derived(), g, &b, why, sizeof why) || b.n == 0) {
                    fkst_buf_free(&b);
                    return false;
                }
                fkst_vg_fill(v, b.p, b.n);
            } else if (!fkst_gen_archive(st.get(), g, &b)) {
                return false;
            }
            it = gen_bytes.emplace(a.file, std::vector<uint8_t>(b.p, b.p + b.n)).first;
            fkst_buf_free(&b);
        }
        out = it->second;
        return true;
    }
    size_t n = 0;
    uint8_t* d = fk_read_local(a.file.c_str(), &n);
    if (d == nullptr) {
        return false;
    }
    out.assign(d, d + n);
    if (ctx_ != nullptr && vgx(*ctx_) != nullptr) {
        fkst_vg_fill(vg_, out.data(), out.size()); /* a model file of your own with texture references: shown with the disc's images */
    }
    std::free(d);
    return true;
}

void StagesTab::edited(s3d::Editor& e, bool)
{
    bool changed = false;
    if (s3d::PropsPlace* pl = props_place(false)) {
        changed = pe.take_edits(e, *pl);
    }
    if (ref_stage >= 0 && refst != nullptr) {
        if (changed) {
            bump();
        }
        return; /* the game's stage: only its props move */
    }
    for (const s3d::Object& o : e.objs) {
        int i = o.tag;
        if (i >= st3d::kBridgeTag && i < s3d::kPropTag) {
            changed = coast_edited(o) || changed; /* a bridge nudged or turned */
            continue;
        }
        if (i >= FKST_PLACE_FIRST && i <= FKST_PLACE_LAST && st->piece[i].kind != FKST_PIECE_NONE) {
            int p[3], r[3];
            for (int c = 0; c < 3; c++) {
                p[c] = (int)std::lround(o.pos[c]);
                r[c] = (int)std::lround(o.rot[c]);
            }
            int cur_p[3], cur_r[3];
            for (int c = 0; c < 3; c++) {
                cur_p[c] = st->place_set[i] ? st->place_pos[i][c] : env_ok ? (int)std::lround(envdef.place[i].pos[c]) : 0;
                cur_r[c] = st->place_set[i] ? st->place_rot[i][c] : env_ok ? (int)std::lround(envdef.place[i].rot_deg[c]) : 0;
            }
            if (std::memcmp(p, cur_p, sizeof p) != 0 || std::memcmp(r, cur_r, sizeof r) != 0) {
                st->place_set[i] = 1;
                std::memcpy(st->place_pos[i], p, sizeof p);
                std::memcpy(st->place_rot[i], r, sizeof r);
                changed = true;
            }
        } else if (i >= 10 && i <= 17 && st->base[i - 10].used) {
            FkstBase& b = st->base[i - 10];
            float x = std::clamp(std::round(o.pos[0]), -1376.0f, 1376.0f), z = std::clamp(std::round(o.pos[2]), -1376.0f, 1376.0f);
            /* the heading from the turn as a matrix (a turn past 90 degrees comes back from the Euler angles as (180, 180 - h, 180)) */
            float m[9];
            mv_euler_to_mtx(o.rot, m);
            int h = (int)std::lround(std::atan2(m[2], m[8]) * 180.0f / 3.14159265f);
            if (h <= -180) {
                h += 360;
            }
            if (x != b.x || z != b.z || h != b.heading) {
                b.x = x, b.z = z, b.heading = h;
                sel_base = i - 10;
                changed = true;
            }
        }
    }
    if (changed) {
        bump();
    }
}

std::string StagesTab::snapshot()
{
    snap_pushed = false;
    if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size() && ed.markers[(size_t)ed.marker_sel].kind == st3d::MK_FOCUS) {
        return std::string(); /* the camera's point is a view setting, not an edit */
    }
    push_undo();
    snap_pushed = true;
    return std::string();
}

void StagesTab::drop_snapshot()
{
    if (snap_pushed && !undo_.empty()) {
        undo_.pop_back();
    }
    snap_pushed = false;
}

void StagesTab::marker_moved(s3d::Editor& e, int index, const float pos[3], bool)
{
    if (index < 0 || index >= (int)e.markers.size()) {
        return;
    }
    const s3d::Marker& m = e.markers[(size_t)index];
    if (m.kind == st3d::MK_FOCUS) {
        mc_focus[0] = std::clamp(std::round(pos[0]), -1440.0f, 1440.0f);
        mc_focus[1] = std::clamp(std::round(pos[2]), -1440.0f, 1440.0f);
    } else if (m.kind == st3d::MK_BASE && m.id >= 0 && m.id < FKST_BASES) {
        FkstBase& b = st->base[m.id];
        b.x = std::clamp(std::round(pos[0]), -1376.0f, 1376.0f);
        b.z = std::clamp(std::round(pos[2]), -1376.0f, 1376.0f);
        sel_base = m.id;
        bump();
    }
}

std::string StagesTab::refuse_asset(const s3d::Asset& a, int part)
{
    if (props_mode()) {
        std::string r = props_refusal();
        if (!r.empty()) {
            return r;
        }
        return ctx_ != nullptr ? pe.refuse(ed, *ctx_, a, part) : std::string("not ready");
    }
    if (ref_stage >= 0) {
        return "A retail stage is shown for reference; choose Reference: none first.";
    }
    if (part >= 0) {
        return "A placement takes a whole piece; single meshes are props (the Props tool).";
    }
    if (a.kind != s3d::Asset::Battle && a.kind != s3d::Asset::Local) {
        return a.kind == s3d::Asset::File ? "A file of your own goes in through Scenery: Your file (or as a prop: the Props tool)."
                                          : "A placement takes a scenery piece (an arena or stage piece); other models are props (the Props tool).";
    }
    return std::string();
}

int StagesTab::free_placement() const
{
    for (int p = FKST_PLACE_FIRST; p <= FKST_PLACE_LAST; p++) {
        if (piece_asset(p).kind == s3d::Asset::None) {
            return p;
        }
    }
    return -1;
}

bool StagesTab::place_asset(s3d::Editor& e, const s3d::Asset& as, int part, const float* at, std::string& why)
{
    why = refuse_asset(as, part);
    if (!why.empty()) {
        return false;
    }
    if (props_mode()) {
        s3d::PropsPlace* pl = props_place(true);
        if (pl == nullptr || ctx_ == nullptr) {
            why = props_refusal().empty() ? "not ready" : props_refusal();
            return false;
        }
        return pe.place(e, *ctx_, *pl, as, part, at, why);
    }
    int k = -1;
    if (at == nullptr && e.sel.size() == 1 && e.sel[0] >= FKST_PLACE_FIRST && e.sel[0] <= FKST_PLACE_LAST) {
        k = e.sel[0]; /* the selected placement takes the piece */
    }
    if (k < 0) {
        k = free_placement();
    }
    if (k < 0) {
        why = "Placements 1 to 8 all hold a piece: select one to give it this piece (or place it as a prop: the Props tool).";
        return false;
    }
    FkstPiece& p = st->piece[k];
    p = FkstPiece{};
    p.kind = FKST_PIECE_REF;
    std::snprintf(p.ref, sizeof p.ref, "%s", as.key().c_str());
    if (at != nullptr) {
        st->place_set[k] = 1;
        for (int c = 0; c < 3; c++) {
            st->place_pos[k][c] = (int)std::lround(at[c]);
            st->place_rot[k][c] = 0;
        }
    }
    sel_piece = k;
    mode = MODE_SCENERY;
    bump();
    synced = 0;
    sync_editor(*ctx_);
    e.select_only(k);
    ctx_->log(Level::Info, "Stages: placement %d shows %s.", k, as.key().c_str());
    return true;
}

bool StagesTab::add_objects(s3d::Editor& e, const std::vector<s3d::Object>& v, std::string& why)
{
    /* many objects at once (a paste, Editor::scatter) become props of the place, in the active group: all of them or none (the place's
     * limits as the game counts them) */
    why = props_refusal();
    s3d::PropsPlace* pl0 = why.empty() ? props_place(true) : nullptr;
    if (pl0 == nullptr || ctx_ == nullptr) {
        if (why.empty()) {
            why = "not ready";
        }
        return false;
    }
    for (const s3d::Object& o : v) {
        why = pe.refuse(e, *ctx_, o.asset, o.part);
        if (!why.empty()) {
            return false;
        }
    }
    int group = pe.group_for_new(e, *pl0);
    s3d::PropsPlace trial = *pl0;
    std::vector<int> ids;
    int next = trial.new_prop_id();
    for (const s3d::Object& o : v) {
        if (next < 0 || next > FK_PROPS_INDEX_MAX) {
            why = "Every prop number (0 to 4095) is taken on this place.";
            return false;
        }
        s3d::Prop p;
        p.id = next++;
        p.asset = o.asset.key();
        p.part = o.part;
        p.group = group;
        for (int c = 0; c < 3; c++) {
            p.pos[c] = o.pos[c];
            p.rot[c] = o.rot[c];
            p.scale[c] = o.scale[c] / pe.world_scale;
        }
        trial.props.push_back(p);
        ids.push_back(p.id);
    }
    trial.need_group(group);
    trial.tidy();
    s3d::PropsReport rep;
    pe.check(e, *ctx_, &trial, pbase, rep);
    for (int id : rep.left_out) {
        if (std::find(ids.begin(), ids.end(), id) != ids.end()) {
            for (const auto& l : rep.lines) {
                if (l.prop == id) {
                    why = l.text;
                    break;
                }
            }
            if (why.empty()) {
                why = "the place's limits would leave props out";
            }
            return false;
        }
    }
    *pl0 = trial;
    mode = MODE_PROPS;
    bump();
    synced = 0;
    sync_editor(*ctx_);
    e.sel.clear();
    e.marker_sel = -1;
    for (int i = 0; i < (int)e.objs.size(); i++) {
        if (s3d::PropsEdit::is_prop(e.objs[(size_t)i]) && std::find(ids.begin(), ids.end(), e.objs[(size_t)i].tag - s3d::kPropTag) != ids.end()) {
            e.sel.push_back(i);
        }
    }
    ctx_->log(Level::Info, "Stages: %d props added to %s.", (int)ids.size(), trial.key().c_str());
    return true;
}

bool StagesTab::duplicate(s3d::Editor& e, const std::vector<int>& selv, std::string& why)
{
    for (int i : selv) {
        if (i >= 0 && i < (int)e.objs.size() && s3d::PropsEdit::is_prop(e.objs[(size_t)i])) {
            s3d::PropsPlace* pl = props_place(true);
            return pl != nullptr && pe.duplicate(e, *pl, selv, why); /* props selected: the props are copied */
        }
    }
    std::vector<int> made;
    for (int k : selv) {
        if (k < FKST_PLACE_FIRST || k > FKST_PLACE_LAST || st->piece[k].kind == FKST_PIECE_NONE) {
            continue;
        }
        int d = free_placement();
        if (d < 0) {
            why = "No free placement left (1 to 8).";
            break;
        }
        const s3d::Object& o = e.objs[(size_t)k];
        st->piece[d] = st->piece[k];
        st->place_set[d] = 1;
        for (int c = 0; c < 3; c++) {
            st->place_pos[d][c] = (int)std::lround(o.pos[c]) + (c == 0 ? 40 : 0); /* beside the original */
            st->place_rot[d][c] = (int)std::lround(o.rot[c]);
        }
        made.push_back(d);
    }
    if (made.empty()) {
        if (why.empty()) {
            why = "Select placements 1 to 8 that hold a piece (the Scenery tool).";
        }
        return false;
    }
    bump();
    synced = 0;
    sync_editor(*ctx_);
    e.sel = made;
    return true;
}

bool StagesTab::remove(s3d::Editor& e, const std::vector<int>& selv, std::string& why)
{
    for (int i : selv) {
        if (i >= 0 && i < (int)e.objs.size() && s3d::PropsEdit::is_prop(e.objs[(size_t)i])) {
            s3d::PropsPlace* pl = props_place(true);
            if (pl != nullptr && pe.remove(e, *pl, selv)) {
                return true;
            }
            why = "The selected props cannot be removed.";
            return false;
        }
    }
    if (ref_stage >= 0 && refst != nullptr) {
        why = "The game's own pieces stay; only props can be removed.";
        return false;
    }
    bool any = false;
    for (int k : selv) {
        int tag = k >= 0 && k < (int)e.objs.size() ? e.objs[(size_t)k].tag : -1;
        if (tag >= st3d::kBridgeTag && tag < s3d::kPropTag && tag - st3d::kBridgeTag < coast_->nb) {
            /* a bridge: removed at its crossing (the river still runs on) */
            int slot = fkst_coast_edit_slot(st.get(), &coast_->b[tag - st3d::kBridgeTag]);
            if (slot >= 0) {
                st->coast.edit[slot].off = 1;
                any = true;
            }
            continue;
        }
        if (k >= FKST_PLACE_FIRST && k <= FKST_PLACE_LAST) {
            st->piece[k] = FkstPiece{};
            st->place_set[k] = 0;
            any = true;
        }
    }
    if (!any) {
        why = "Only placements 1 to 8 and bridges can be removed here; a base goes with In the stage under Bases.";
        return false;
    }
    bump();
    return true;
}

bool StagesTab::tool_active(s3d::Editor&)
{
    if (view_mode != 1 || mc_on) {
        return false;
    }
    if (props_mode() && props_tool == 1) {
        return props_refusal().empty(); /* the scatter brush */
    }
    return ref_stage < 0 && (mode == MODE_PAINT || mode == MODE_HEIGHT || mode == MODE_CURVES);
}

bool StagesTab::tool_wheel(s3d::Editor&, float w)
{
    return ref_stage < 0 && brush_wheel(w);
}

void StagesTab::tool_input(s3d::Editor& e, int phase, float sx, float sy)
{
    float p[3];
    bool hit = terrain_hit(sx, sy, p);
    hover_frame = hit ? ImGui::GetFrameCount() : -1;
    if (props_mode() && props_tool == 1) {
        /* the scatter brush: one undo step per stroke (dropped when the stroke changed nothing) */
        if (hit) {
            std::memcpy(hover_pt, p, sizeof hover_pt);
        }
        s3d::PropsPlace* pl = props_place(true);
        if (pl == nullptr || ctx_ == nullptr) {
            return;
        }
        if (phase == 0 && hit) {
            push_undo();
            scatter_stroke = true;
            pe.stroke_begin(stroke_seed++);
            pe.stroke_dab(e, *ctx_, *props_place(true), pbase, p[0], p[2]);
            strokes3d++;
        } else if (phase == 1 && scatter_stroke && pe.stroking() && hit) {
            pe.stroke_dab(e, *ctx_, *props_place(true), pbase, p[0], p[2]);
        } else if (phase == 2 && scatter_stroke) {
            scatter_stroke = false;
            int n = pe.stroke_end();
            if (n == 0 && !undo_.empty()) {
                undo_.pop_back(); /* the stroke changed nothing */
            }
            ctx_->log(pe.stopped.empty() ? Level::Info : Level::Warn, "Stages: the stroke %s %d prop%s%s%s.", pe.brush.mode == 1 ? "erased" : "scattered", n,
                      n == 1 ? "" : "s", pe.stopped.empty() ? "" : "; it stopped: ", pe.stopped.c_str());
        }
        return;
    }
    if (mode == MODE_CURVES) {
        /* the curves on the ground: the view's scale there (pixels a cell) sets how near a click must be */
        if (!hit) {
            if (phase == 2) {
                curve_input(2, stroke_pt[0], stroke_pt[1], sx, sy, 1.0f, false);
            }
            chover_on = false;
            return;
        }
        float ax, ay, bx, by, pxc = 8.0f;
        if (e.viewproj().project(s3d::V3(p[0], p[1], p[2]), ax, ay) && e.viewproj().project(s3d::V3(p[0] + 32.0f, p[1], p[2]), bx, by)) {
            pxc = std::max(1.0f, std::hypot(bx - ax, by - ay));
        }
        stroke_pt[0] = p[0], stroke_pt[1] = p[2];
        curve_input(phase, p[0], p[2], sx, sy, pxc, phase == 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
        return;
    }
    if (hit) {
        std::memcpy(hover_pt, p, sizeof hover_pt);
        char b[96];
        int cx, cz;
        fkst_cell_of(p[0], p[2], &cx, &cz);
        std::snprintf(b, sizeof b, "%.0f, %.0f: height %.1f, cell %d, %d (%s)", p[0], p[2], p[1], cx, cz, fkst_kind(st->ids[cz][cx])->name);
        last_hover = b;
    }
    float dt = std::min(0.1f, ImGui::GetIO().DeltaTime);
    if (phase == 0 && hit) {
        begin_stroke(p[0], p[2]);
        apply_at(p[0], p[2], dt);
        stroke_pt[0] = p[0], stroke_pt[1] = p[2];
        strokes3d++;
    } else if (phase == 1 && stroke && hit) {
        apply_at(p[0], p[2], dt);
        stroke_pt[0] = p[0], stroke_pt[1] = p[2];
    } else if (phase == 2 && stroke) {
        end_stroke(hit ? p[0] : stroke_pt[0], hit ? p[2] : stroke_pt[1]);
        refresh_ground(true);
    }
}

/* a ring on the ground: its points at the terrain's height (and a dark line under it so it reads on any ground) */
void StagesTab::ground_ring(ImDrawList* dl, float x, float z, float r, ImU32 col, float th) const
{
    const s3d::ViewProj vp = ed.viewproj();
    int n = std::clamp((int)(r / 6.0f), 24, 96);
    s3d::V3 prev;
    for (int s = 0; s <= n; s++) {
        float a = (float)s / (float)n * 6.2831853f;
        float px = x + std::cos(a) * r, pz = z + std::sin(a) * r;
        s3d::V3 q(px, fkst_height_at(shown(), px, pz) + 1.0f, pz);
        if (s > 0) {
            s3d::draw_line3d(dl, vp, prev, q, st3d::k_shadow, th + 1.5f);
            s3d::draw_line3d(dl, vp, prev, q, col, th);
        }
        prev = q;
    }
}

void StagesTab::overlay(s3d::Editor& e, ImDrawList* dl)
{
    const s3d::ViewProj vp = e.viewproj();
    /* every base: its radius on the ground and its heading (the direction its model faces) */
    for (int b = 0; b < FKST_BASES; b++) {
        const FkstBase& bs = shown()->base[b];
        if (!bs.used) {
            continue;
        }
        bool on = b == sel_base && mode == MODE_BASES;
        float r = 10.0f * (float)bs.radius;
        ground_ring(dl, bs.x, bs.z, r, on ? st3d::k_ring_sel : st3d::k_ring, on ? 2.0f : 1.2f);
        float h = (float)bs.heading * 3.14159265f / 180.0f, y = fkst_height_at(shown(), bs.x, bs.z) + 1.0f;
        s3d::V3 c(bs.x, y, bs.z), tip(bs.x + std::sin(h) * r, fkst_height_at(shown(), bs.x + std::sin(h) * r, bs.z + std::cos(h) * r) + 1.0f, bs.z + std::cos(h) * r);
        s3d::draw_line3d(dl, vp, c, tip, on ? st3d::k_ring_sel : st3d::k_ring, on ? 2.0f : 1.2f);
        float sx, sy;
        if (vp.project(s3d::V3(bs.x, y + 40.0f, bs.z), sx, sy)) {
            std::string l = std::to_string(b) + (bs.name[0] ? std::string(" ") + bs.name : std::string());
            dl->AddText(ImVec2(sx + 1, sy + 1), st3d::k_shadow, l.c_str());
            dl->AddText(ImVec2(sx, sy), on ? st3d::k_ring_sel : st3d::k_ring, l.c_str());
        }
    }
    /* where the map camera would sit inside the ground */
    if (mc_show && mc_scan) {
        std::vector<uint8_t> f;
        map_cam_scan(&f);
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (!f[(size_t)(cz * FKST_CELLS + cx)]) {
                    continue;
                }
                float x0 = fkst_world(cx), z0 = fkst_world(cz), x1 = x0 + 32.0f, z1 = z0 + 32.0f;
                s3d::V3 q[4] = { { x0, shown()->h[cz][cx] + 1.0f, z0 }, { x1, shown()->h[cz][cx + 1] + 1.0f, z0 }, { x1, shown()->h[cz + 1][cx + 1] + 1.0f, z1 },
                                 { x0, shown()->h[cz + 1][cx] + 1.0f, z1 } };
                ImVec2 s[4];
                bool ok = true;
                for (int i = 0; i < 4 && ok; i++) {
                    ok = vp.to_view(q[i]).z < -1.0f && vp.project(q[i], s[i].x, s[i].y);
                }
                if (ok) {
                    dl->AddQuadFilled(s[0], s[1], s[2], s[3], st3d::k_too_near);
                }
            }
        }
    }
    /* the brush on the ground under the pointer, and a line while the Line tool draws */
    /* the cells the props' footprints make walls (a new stage; "blocks units") */
    if (ref_stage < 0 && feet_cells > 0) {
        /* one plain quad per cell (4 vertices: every cell of the map stays inside one draw list's 16-bit indices), and a line along the
         * footprints' outer edges */
        ImDrawListFlags fl = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        auto wall = [&](int x, int z) { return x >= 0 && z >= 0 && x < FKST_CELLS && z < FKST_CELLS && feet[(size_t)(z * FKST_CELLS + x)] != 0; };
        auto pt = [&](int vx, int vz, ImVec2& s) {
            s3d::V3 q(fkst_world(vx), st->h[vz][vx] + 1.5f, fkst_world(vz));
            return vp.to_view(q).z < -1.0f && vp.project(q, s.x, s.y);
        };
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (!wall(cx, cz)) {
                    continue;
                }
                ImVec2 s[4];
                if (pt(cx, cz, s[0]) && pt(cx + 1, cz, s[1]) && pt(cx + 1, cz + 1, s[2]) && pt(cx, cz + 1, s[3])) {
                    dl->AddQuadFilled(s[0], s[1], s[2], s[3], st3d::k_foot);
                    if (!wall(cx, cz - 1)) {
                        dl->AddLine(s[0], s[1], st3d::k_foot_line, 1.0f);
                    }
                    if (!wall(cx + 1, cz)) {
                        dl->AddLine(s[1], s[2], st3d::k_foot_line, 1.0f);
                    }
                    if (!wall(cx, cz + 1)) {
                        dl->AddLine(s[2], s[3], st3d::k_foot_line, 1.0f);
                    }
                    if (!wall(cx - 1, cz)) {
                        dl->AddLine(s[3], s[0], st3d::k_foot_line, 1.0f);
                    }
                }
            }
        }
        dl->Flags = fl;
    }
    if (ref_stage < 0) {
        draw_curves_3d(dl);
    }
    if (tool_active(e) && mode != MODE_CURVES && (hover_frame >= ImGui::GetFrameCount() - 1 || stroke || scatter_stroke)) {
        float r = props_mode() && props_tool == 1 ? pe.brush.radius : (mode == MODE_PAINT && shape == SHAPE_FILL ? 0.5f : brush) * FKST_CELL;
        ground_ring(dl, hover_pt[0], hover_pt[2], r, st3d::k_ring, 1.5f);
    }
    if (stroke && mode == MODE_PAINT && shape == SHAPE_LINE && line_x >= 0) {
        float ax = fkst_world(line_x) + 16.0f, az = fkst_world(line_z) + 16.0f, bx = fkst_world(line_x1) + 16.0f, bz = fkst_world(line_z1) + 16.0f;
        s3d::V3 prev;
        for (int k = 0; k <= 32; k++) {
            float t = (float)k / 32.0f, x = ax + (bx - ax) * t, z = az + (bz - az) * t;
            s3d::V3 q(x, fkst_height_at(shown(), x, z) + 1.0f, z);
            if (k > 0) {
                s3d::draw_line3d(dl, vp, prev, q, st3d::k_shadow, std::max(2.0f, brush * 2.0f) + 1.5f);
                s3d::draw_line3d(dl, vp, prev, q, st3d::k_ring, std::max(2.0f, brush * 2.0f));
            }
            prev = q;
        }
    }
}

/* The footprint of an object of the view as wall cells (the "blocks units" of a prop, for the props lane): the box of its model (or
 * single mesh) at its place, size and turn about the vertical. Returns the cells changed (one undo step). */
int StagesTab::footprint_walls(Context& ctx, const s3d::Object& o, int id)
{
    s3d::V3 lo, hi;
    if (!ed.object_box(ctx, o, lo, hi)) {
        return 0;
    }
    float m[9];
    mv_euler_to_mtx(o.rot, m);
    float yaw = std::atan2(m[2], m[8]) * 180.0f / 3.14159265f;
    s3d::V3 mid((lo.x + hi.x) * 0.5f * o.scale[0], 0, (lo.z + hi.z) * 0.5f * o.scale[2]);
    float cx = o.pos[0] + m[0] * mid.x + m[2] * mid.z, cz = o.pos[2] + m[6] * mid.x + m[8] * mid.z;
    float hx = (hi.x - lo.x) * 0.5f * o.scale[0], hz = (hi.z - lo.z) * 0.5f * o.scale[2];
    push_undo();
    int n = fkst_footprint(st.get(), cx, cz, hx, hz, yaw, id);
    if (n > 0) {
        bump();
    } else {
        undo_.pop_back();
    }
    return n;
}

/* ---- props ------------------------------------------------------------------------------------------------------------------- */

/* Which placements of the shown stage hold a piece (a group fills a free one: 0-8 and 18 on a map). */
void StagesTab::props_base(Context& ctx, s3d::PropsBase& b)
{
    b = s3d::PropsBase();
    b.battle = false;
    b.id = props_id();
    for (int i = 0; i < FKST_PIECES; i++) {
        s3d::Asset a;
        if (ref_stage >= 0 && refst != nullptr) {
            a.kind = s3d::Asset::Local, a.a = ref_stage, a.p = i;
            if (ed.entry(ctx, a) == nullptr) {
                continue;
            }
        } else {
            a = piece_asset(i);
            if (a.kind == s3d::Asset::None) {
                continue; /* empty, or a vanilla-style piece with nothing to cover */
            }
        }
        b.piece[i] = true;
        b.piece_size[i] = a.kind != s3d::Asset::None ? ed.asset_size(ctx, a) : 0;
    }
    if (!(ref_stage >= 0 && refst != nullptr) && st->vanilla < 0 && !b.piece[8] && st->coast.bridges && bridges_standing() > 0 && bmodel_.ok) {
        /* the automatic bridges' group asks for placement 8 (the game's bridges'): taken, with their model once */
        s3d::Asset a;
        s3d::Asset::parse(bmodel_.ref, a);
        b.piece[8] = true;
        b.piece_size[8] = ed.asset_size(ctx, a);
    }
}

/* The wall cells of the new stage's props that block units: rebuilt when a prop moves, turns, scales, changes its setting, comes or
 * goes (undo restores the props, so it restores the cells). */
void StagesTab::sync_feet(Context& ctx)
{
    const s3d::PropsPlace* pl = pe.doc.find(false, st->id);
    uint64_t k = st3d::fnv(&st->id, sizeof st->id);
    if (pl != nullptr) {
        for (const s3d::Prop& p : pl->props) {
            k = st3d::fnv(&p.id, sizeof p.id, k);
            k = st3d::fnv(p.asset.data(), p.asset.size(), k);
            k = st3d::fnv(&p.part, sizeof p.part, k);
            k = st3d::fnv(p.pos, sizeof p.pos, k);
            k = st3d::fnv(p.rot, sizeof p.rot, k);
            k = st3d::fnv(p.scale, sizeof p.scale, k);
            k = st3d::fnv(&p.blocks, sizeof p.blocks, k);
        }
    }
    if (k == feet_key || ctx.engine_busy() || !ctx.has_disc()) {
        return;
    }
    std::unique_ptr<FkstStage> tmp(new FkstStage());
    std::memset(tmp->ids, 0, sizeof tmp->ids);
    bool complete = true;
    int n_props = 0;
    for (size_t i = 0; pl != nullptr && i < pl->props.size(); i++) {
        const s3d::Prop& p = pl->props[i];
        float x, z, hx, hz, deg;
        if (!pe.blocks(ed, ctx, p)) {
            continue;
        }
        if (!pe.footprint(ed, ctx, p, x, z, hx, hz, deg)) {
            complete = complete && !ctx.engine_busy();
            continue;
        }
        fkst_footprint(tmp.get(), x, z, hx, hz, deg, FKST_WALL);
        n_props++;
    }
    if (!complete) {
        return; /* a model not loaded yet: again next frame */
    }
    feet_key = k;
    feet_cells = 0;
    for (int cz = 0; cz < FKST_CELLS; cz++) {
        for (int cx = 0; cx < FKST_CELLS; cx++) {
            uint8_t w = tmp->ids[cz][cx] == FKST_WALL ? 1 : 0;
            feet[(size_t)(cz * FKST_CELLS + cx)] = w;
            feet_cells += w;
        }
    }
    feet_props = n_props;
    check_version = 0;
    view_version = 0;
    eff_feet = ~0ull;
}

const FkstStage* StagesTab::effective()
{
    sync_coast();
    if (eff_ver != version || eff_feet != feet_key || eff_der != der_stamp) {
        eff_ver = version;
        eff_feet = feet_key;
        eff_der = der_stamp;
        *eff = *derived(); /* the automatic beach and crossings, then the footprints' walls */
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (feet[(size_t)(cz * FKST_CELLS + cx)]) {
                    eff->ids[cz][cx] = FKST_WALL;
                }
            }
        }
    }
    return eff.get();
}

void StagesTab::frame_props(Context& ctx)
{
    std::string why = props_refusal();
    s3d::PropsPlace* pl = why.empty() ? props_place(true) : nullptr;
    if (pl == nullptr) {
        if (ui::begin_frame("Props")) {
            ui::banner(ui::Status::Info, "No props here", why.empty() ? std::string("Open a disc first.") : why);
        }
        ui::end_frame();
        return;
    }
    /* "blocks units": what the footprints do on this stage, at the end of the Props frame */
    pe.frame_extra = [this]() {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
        if (ref_stage >= 0 && refst != nullptr) {
            ui::status(ui::Status::Info, pe.blocks_note.c_str());
        } else if (!pe.doc.find(false, st->id) || pe.doc.find(false, st->id)->props.empty()) {
            ui::text_dim("%s", "Props that block units (buildings, by default) turn their footprint into wall cells.");
        } else {
            std::string t = feet_props == 0 ? std::string("No prop blocks units: units walk through them all.")
                                            : std::to_string(feet_props) + " prop" + (feet_props == 1 ? "" : "s") + " block" + (feet_props == 1 ? "s" : "") +
                                                  " units: " + std::to_string(feet_cells) + " wall cell" + (feet_cells == 1 ? "" : "s") +
                                                  " in the terrain (tinted in the view; the walk check under Checks sees them).";
            ui::text_dim("%s", t.c_str());
        }
        ImGui::PopTextWrapPos();
    };
    pe.frame(ctx, ed, *pl, pbase, prep, &fold_props, true);
}

/* The selected prop (the Inspector's Selected page): its settings in 3D; on the map where it stands. */
void StagesTab::frame_selected_prop(Context& ctx)
{
    std::string why = props_refusal();
    s3d::PropsPlace* pl = why.empty() ? props_place(true) : nullptr;
    if (pl == nullptr) {
        ui::empty_state("No props here", why.empty() ? std::string("Open a disc first.") : why);
        return;
    }
    const s3d::Prop* sp = nullptr;
    if (view_mode == 1 && !ed.sel.empty() && ed.sel[0] >= 0 && ed.sel[0] < (int)ed.objs.size() && s3d::PropsEdit::is_prop(ed.objs[(size_t)ed.sel[0]])) {
        sp = pl->prop(ed.objs[(size_t)ed.sel[0]].tag - s3d::kPropTag);
    }
    if (sp != nullptr) {
        std::string sub = "prop " + std::to_string(sp->id) + (ed.sel.size() > 1 ? " and " + std::to_string(ed.sel.size() - 1) + " more" : std::string());
        if (begin_fold("Selected", &fold_selected, sub.c_str())) {
            s3d::Prop copy = *sp;
            pe.selected(ctx, ed, *pl, copy, prep);
        }
        end_fold();
        return;
    }
    const s3d::Prop* mp = pl->prop(pick_prop);
    if (mp == nullptr) {
        ui::empty_state("Nothing selected", "Click a prop in the Scene list, or in the 3D view with the Props tool.");
        return;
    }
    std::string sub = "prop " + std::to_string(mp->id);
    if (begin_fold("Selected", &fold_selected, sub.c_str())) {
        if (ui::begin_props("##mprop", 80)) {
            ui::prop_label("Asset");
            {
                ui::FontScope fs(ui::Font::Mono);
                ui::text_fit(mp->asset + (mp->part >= 0 ? " mesh " + std::to_string(mp->part) : std::string()));
            }
            ui::prop("Position", "%.0f, %.0f, %.0f", mp->pos[0], mp->pos[1], mp->pos[2]);
            ui::end_props();
        }
        ui::rich("~~Props are moved, turned and scaled in the 3D view (the toolbar's View: 3D).~~");
    }
    end_fold();
}

/* ---- the panels -------------------------------------------------------------------------------------------------------------- */

void StagesTab::frame_mapcam(Context& ctx)
{
    std::string note = map_cam_note();
    if (!begin_fold("Map camera", &fold_mapcam, mc_on ? "looking through it" : nullptr)) {
        end_fold();
        return;
    }
    ui::checkbox("Look through it", &mc_on, "The view becomes the game's map camera: its eye, its field of view (41.5 degrees vertically) and its 4:3 picture");
    ImGui::SameLine();
    ui::checkbox("Show", &mc_show, "The camera and the point it looks at in the view (drag the point)");
    ImGui::SameLine();
    ui::checkbox("Too near the ground", &mc_scan, "Tint the places where this camera, looking there, would end up inside the ground");
    if (ui::begin_props("##mcprops", 80)) {
        ui::prop_label("Point");
        float f[2] = { mc_focus[0], mc_focus[1] };
        if (ui::drag_floatn("##mcpt", f, 2, 4.0f, -1440.0f, 1440.0f, "%.0f", ImGui::GetContentRegionAvail().x)) {
            mc_focus[0] = std::round(f[0]), mc_focus[1] = std::round(f[1]);
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The point on the ground the camera looks at (world x, z); its height is the terrain's");
        }
        ui::prop_label("Base");
        char cur[32] = "Pick a base";
        if (ui::begin_combo("##mcbase", cur, ImGui::GetContentRegionAvail().x)) {
            for (int b = 0; b < FKST_BASES; b++) {
                if (!shown()->base[b].used) {
                    continue;
                }
                std::string l = "Base " + std::to_string(b) + (shown()->base[b].name[0] ? std::string(": ") + shown()->base[b].name : std::string());
                if (ImGui::Selectable(l.c_str())) {
                    mc_focus[0] = shown()->base[b].x, mc_focus[1] = shown()->base[b].z;
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Look at a base (a mission's map opens with the camera on one of them)");
        }
        ui::prop_label("Turn");
        float yd = mc_yaw * 180.0f / 3.14159265f;
        if (ui::slider_float("##mcyaw", &yd, -180.0f, 180.0f, "%.0f deg", ImGui::GetContentRegionAvail().x)) {
            mc_yaw = yd * 3.14159265f / 180.0f;
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("180: the game's start (the camera south of the point, looking north); the C stick turns it");
        }
        ui::prop_label("Pitch");
        float pd = mc_pitch * 180.0f / 3.14159265f;
        if (ui::slider_float("##mcpitch", &pd, st3d::k_pitch_min * 180.0f / 3.14159265f, st3d::k_pitch_max * 180.0f / 3.14159265f, "%.1f deg",
                             ImGui::GetContentRegionAvail().x)) {
            mc_pitch = pd * 3.14159265f / 180.0f;
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("-60.2: the game's start; the C stick tilts it between -80.2 and -5.7");
        }
        ui::prop_label("Distance");
        ui::slider_float("##mcdist", &mc_dist, st3d::k_dist_min, st3d::k_dist_max, "%.0f", ImGui::GetContentRegionAvail().x);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("500: the game's start; the triggers zoom between 100 and 700");
        }
        ui::end_props();
    }
    if (ui::button("The game's start", ui::Button_Small, nullptr, "Turn 180, pitch -60.2, distance 500: the camera every map starts with")) {
        mc_yaw = st3d::k_cam_yaw, mc_pitch = st3d::k_cam_pitch, mc_dist = st3d::k_cam_dist;
    }
    if (!note.empty()) {
        ui::banner(ui::Status::Warn, "Camera in the ground", note);
    }
    if (mc_scan) {
        int n = map_cam_scan(nullptr);
        ui::status(n > 0 ? ui::Status::Warn : ui::Status::Ok,
                   n > 0 ? (std::to_string(n) + " cells where this camera ends up inside the ground (tinted in the view)").c_str()
                         : "This camera stays above the ground everywhere");
    }
    (void)ctx;
    end_fold();
}

void StagesTab::draw_view3d(Context& ctx, ImVec2 a)
{
    if (!ctx.engine_busy()) {
        sync_editor(ctx);
    }
    ImVec2 c = ImGui::GetCursorScreenPos();
    float foot = ImGui::GetTextLineHeightWithSpacing() + ui::px(4);
    float vh = std::max(ui::px(120), a.y - foot);
    ed.view(ctx, "##stage3d", ImVec2(a.x, vh));
    ImGui::SetCursorScreenPos(ImVec2(c.x, c.y + vh + ui::px(4)));
    bool pm = props_mode();
    const char* hint = pm && props_tool == 1 ? "Left drag scatters the brush's assets on the ground (Erase takes them out); right drag orbits."
                     : pm                    ? "Drop an asset from Assets on the ground, then move, turn and scale it with the handles. Right drag orbits."
                     : mode == MODE_PAINT || mode == MODE_HEIGHT ? "Left drag paints on the ground; right drag orbits, middle drag pans, the wheel zooms."
                     : mode == MODE_BASES ? "Click a base's model, then drag its handles: on the ground, and its heading (Turn). Right drag orbits."
                     : mode == MODE_CURVES ? (cdraw ? "Click the next point; Enter or a double click finishes, Esc cancels. Right drag orbits."
                                                    : "Click points on the ground or drag freehand; click a curve to edit its points. Right drag orbits.")
                                          : "Click scenery 1-8, then move and turn it with the handles (whole units and degrees). Right drag orbits.";
    std::string line = !last_hover.empty() && (mode == MODE_PAINT || mode == MODE_HEIGHT) && !pm ? last_hover : std::string(hint);
    ui::text_fit(line, a.x, ui::pal().dim);
}

/* the "3d." test verbs are the editor's; these are the tab's own for the view */
bool StagesTab::test_3d(Context& ctx, const std::string& verb, const std::string& arg)
{
    float v[8];
    auto fail = [&](const std::string& why) {
        ctx.test_fail("stages." + verb + ": " + why);
        return true;
    };
    if (verb == "paint3d") { /* x0,z0[,x1,z1]: a stroke of the current tool on the surface, world units, through the view's input */
        int n = cell_arg(arg, v, 4) ? 4 : cell_arg(arg, v, 2) ? 2 : 0;
        if (n == 0 || view_mode != 1) {
            return fail(view_mode != 1 ? "the 3D view is not shown" : "x0,z0[,x1,z1]");
        }
        sync_editor(ctx);
        char b[200];
        float y0 = fkst_height_at(shown(), v[0], v[1]);
        if (n == 2) {
            std::snprintf(b, sizeof b, "%f,%f,%f", v[0], y0, v[1]);
            return ed.test_action(ctx, "clickworld", b);
        }
        std::snprintf(b, sizeof b, "%f,%f,%f,%f,%f,%f,24", v[0], y0, v[1], v[2], fkst_height_at(shown(), v[2], v[3]), v[3]);
        return ed.test_action(ctx, "dragworld", b);
    }
    if (verb == "mapcam") { /* x,z[,yaw deg,pitch deg,distance] */
        int n = cell_arg(arg, v, 5) ? 5 : cell_arg(arg, v, 2) ? 2 : 0;
        if (n == 0) {
            return fail("x,z[,yaw,pitch,distance]");
        }
        mc_focus[0] = v[0], mc_focus[1] = v[1];
        if (n == 5) {
            mc_yaw = v[2] * 3.14159265f / 180.0f;
            mc_pitch = std::clamp(v[3] * 3.14159265f / 180.0f, st3d::k_pitch_min, st3d::k_pitch_max);
            mc_dist = std::clamp(v[4], st3d::k_dist_min, st3d::k_dist_max);
        }
        return true;
    }
    if (verb == "mappointer") { /* x,z | off: where the map's pointer stands (its light goes with it; off: at the camera's point) */
        if (arg == "off") {
            mc_ptr_set = false;
            return true;
        }
        if (!cell_arg(arg, v, 2)) {
            return fail("x,z|off");
        }
        mc_ptr_set = true;
        mc_ptr[0] = v[0], mc_ptr[1] = v[1];
        return true;
    }
    if (verb == "mapcambase") { /* n: the point at base n, the game's start angles, the unit list's distance unchanged */
        int b = std::atoi(arg.c_str());
        if (b < 0 || b >= FKST_BASES || !shown()->base[b].used) {
            return fail("no base " + arg);
        }
        mc_focus[0] = shown()->base[b].x, mc_focus[1] = shown()->base[b].z;
        return true;
    }
    if (verb == "mapcamstart") {
        mc_yaw = st3d::k_cam_yaw, mc_pitch = st3d::k_cam_pitch, mc_dist = st3d::k_cam_dist;
        return true;
    }
    if (verb == "look") {
        mc_on = arg == "1";
        return true;
    }
    if (verb == "mapcamshow" || verb == "mapcamscan") {
        (verb == "mapcamshow" ? mc_show : mc_scan) = arg == "1";
        return true;
    }
    if (verb == "assets") { /* the Assets tray (as its fold button) */
        docks.set_open(ui::Docks::Tray, arg == "1");
        return true;
    }
    if (verb == "expectmapcam") { /* x,y,z: the eye (1 unit) */
        if (!cell_arg(arg, v, 3)) {
            return fail("x,y,z");
        }
        float eye[3], at[3];
        map_cam_eye(eye, at, nullptr);
        if (std::fabs(eye[0] - v[0]) > 1.0f || std::fabs(eye[1] - v[1]) > 1.0f || std::fabs(eye[2] - v[2]) > 1.0f) {
            char b[120];
            std::snprintf(b, sizeof b, "the eye is at %.2f, %.2f, %.2f", eye[0], eye[1], eye[2]);
            return fail(b);
        }
        return true;
    }
    if (verb == "expectcamnote") { /* 1: a warning, 0: none */
        bool has = !map_cam_note().empty();
        return has == (arg == "1") || fail(has ? map_cam_note() : "no warning");
    }
    if (verb == "expectcamscan") { /* <min>[,<max>] cells */
        int lo = 0, hi = 1 << 30;
        if (std::sscanf(arg.c_str(), "%d,%d", &lo, &hi) < 1) {
            return fail("<min>[,<max>]");
        }
        int n = map_cam_scan(nullptr);
        return (n >= lo && n <= hi) || fail(std::to_string(n) + " cells");
    }
    if (verb == "expectplace") { /* n:x,y,z,rx,ry,rz | n:unset */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_PIECES || c == std::string::npos) {
            return fail("n:x,y,z,rx,ry,rz");
        }
        if (arg.substr(c + 1) == "unset") {
            return !st->place_set[n] || fail("placement " + std::to_string(n) + " is set");
        }
        if (!cell_arg(arg.substr(c + 1), v, 6)) {
            return fail("n:x,y,z,rx,ry,rz");
        }
        for (int k = 0; k < 3; k++) {
            if (!st->place_set[n] || st->place_pos[n][k] != (int)v[k] || st->place_rot[n][k] != (int)v[3 + k]) {
                char b[160];
                std::snprintf(b, sizeof b, "placement %d is %s%d,%d,%d,%d,%d,%d", n, st->place_set[n] ? "" : "not set: ", st->place_pos[n][0], st->place_pos[n][1],
                              st->place_pos[n][2], st->place_rot[n][0], st->place_rot[n][1], st->place_rot[n][2]);
                return fail(b);
            }
        }
        return true;
    }
    if (verb == "expectheading") { /* n:deg */
        int n = std::atoi(arg.c_str());
        size_t c = arg.find(':');
        if (n < 0 || n >= FKST_BASES || c == std::string::npos) {
            return fail("n:deg");
        }
        return st->base[n].heading == std::atoi(arg.c_str() + c + 1) || fail("the heading is " + std::to_string(st->base[n].heading));
    }
    if (verb == "expectgroundbuilds") { /* <min>[,<max>]: how often the generated ground was rebuilt */
        int lo = 0, hi = 1 << 30;
        std::sscanf(arg.c_str(), "%d,%d", &lo, &hi);
        return (ground_builds >= lo && ground_builds <= hi) || fail(std::to_string(ground_builds));
    }
    if (verb == "benchground") { /* <n>: the generated ground rebuilt and loaded n times; logs the time of each part */
        int n = std::max(1, std::atoi(arg.c_str()));
        double t_gen = 0, t_load = 0;
        s3d::Asset a;
        a.kind = s3d::Asset::File;
        a.file = st3d::gen_file(FKST_GEN_VGROUND);
        size_t bytes = 0;
        for (int i = 0; i < n; i++) {
            double t0 = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            st->h[45][45] += 0.001f; /* a change, so the ground is really rebuilt */
            ground_time = 0;
            refresh_ground(true);
            double t1 = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            ed.mesh(ctx, a);
            double t2 = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            t_gen += t1 - t0, t_load += t2 - t1;
            bytes = gen_bytes[a.file].size();
        }
        bump();
        ctx.log(Level::Info, "[test-ui] ground: %zu bytes; generated in %.1f ms, loaded with its triangles in %.1f ms (mean of %d)", bytes, t_gen * 1000.0 / n,
                t_load * 1000.0 / n, n);
        return true;
    }
    if (verb == "logenv") { /* the lights and fog the view uses at its time of day */
        sync_editor(ctx);
        const MvEnv& e = ed.env;
        ctx.log(Level::Info, "[test-ui] env time %d: fog type %d #%02X%02X%02X%02X %.1f..%.1f", ed.time, e.fog_type, e.fog_color[0], e.fog_color[1], e.fog_color[2],
                e.fog_color[3], e.fog_start, e.fog_end);
        for (int l = 0; l < 8; l++) {
            const MvEnvLight& li = e.light[l];
            float d[6];
            std::memcpy(d, li.desc, sizeof d);
            ctx.log(Level::Info, "[test-ui]   light %d: type %d flags %x #%02X%02X%02X%02X pos %.1f %.1f %.1f desc %g %g %g %g %g %g", l, li.type, li.flags, li.color[0],
                    li.color[1], li.color[2], li.color[3], li.pos[0], li.pos[1], li.pos[2], d[0], d[1], d[2], d[3], d[4], d[5]);
        }
        return true;
    }
    if (verb == "logbases") { /* one line per used base of the stage shown (a retail one too): position, heading */
        for (int b = 0; b < FKST_BASES; b++) {
            if (shown()->base[b].used) {
                ctx.log(Level::Info, "[test-ui] base %d: %.0f %.0f heading %d", b, shown()->base[b].x, shown()->base[b].z, shown()->base[b].heading);
            }
        }
        for (int i = 0; i < FKST_PIECES; i++) {
            if (st->place_set[i]) {
                ctx.log(Level::Info, "[test-ui] placement %d: %d %d %d turn %d %d %d", i, st->place_pos[i][0], st->place_pos[i][1], st->place_pos[i][2],
                        st->place_rot[i][0], st->place_rot[i][1], st->place_rot[i][2]);
            }
        }
        return true;
    }
    if (verb == "expectstrokes3d") {
        return strokes3d == std::atoi(arg.c_str()) || fail(std::to_string(strokes3d));
    }
    if (verb.rfind("props.", 0) == 0) { /* props.<verb>: the props of the shown stage (s3d_props.h PropsEdit::test_action) */
        std::string r = props_refusal();
        if (!r.empty()) {
            return fail(r);
        }
        sync_editor(ctx);
        bool ok = pe.test_action(ctx, ed, *props_place(true), pbase, verb.substr(6), arg);
        synced = 0;
        sync_feet(ctx);
        return ok || fail("unknown props verb");
    }
    if (verb == "ptool") { /* place | scatter: the Props tool's own tool */
        props_tool = arg == "scatter" ? 1 : 0;
        return true;
    }
    if (verb == "scatter3d") { /* x0,z0[,x1,z1]: a stroke of the scatter brush on the surface, world units, through the view's input */
        int n = cell_arg(arg, v, 4) ? 4 : cell_arg(arg, v, 2) ? 2 : 0;
        if (n == 0 || view_mode != 1 || !props_mode() || props_tool != 1) {
            return fail(view_mode != 1 ? "the 3D view is not shown" : !props_mode() || props_tool != 1 ? "the scatter brush is not the tool" : "x0,z0[,x1,z1]");
        }
        sync_editor(ctx);
        char b[200];
        float y0 = fkst_height_at(shown(), v[0], v[1]);
        if (n == 2) {
            std::snprintf(b, sizeof b, "%f,%f,%f", v[0], y0, v[1]);
            return ed.test_action(ctx, "clickworld", b);
        }
        std::snprintf(b, sizeof b, "%f,%f,%f,%f,%f,%f,24", v[0], y0, v[1], v[2], fkst_height_at(shown(), v[2], v[3]), v[3]);
        return ed.test_action(ctx, "dragworld", b);
    }
    if (verb == "expectfeet") { /* <min>[,<max>]: wall cells the props' footprints make */
        sync_feet(ctx);
        int lo = 0, hi = 1 << 30;
        if (std::sscanf(arg.c_str(), "%d,%d", &lo, &hi) == 1) {
            hi = lo;
        }
        return (feet_cells >= lo && feet_cells <= hi) || fail(std::to_string(feet_cells) + " cells");
    }
    if (verb == "expectwall") { /* cx,cz,0|1: whether the cell is a wall in the terrain the game gets (painted or a prop's footprint) */
        sync_feet(ctx);
        if (!cell_arg(arg, v, 3)) {
            return fail("cx,cz,0|1");
        }
        int cx = std::clamp((int)v[0], 0, FKST_CELLS - 1), cz = std::clamp((int)v[1], 0, FKST_CELLS - 1);
        bool w = effective()->ids[cz][cx] == FKST_WALL;
        return (int)w == (int)v[2] || fail(w ? "a wall" : "open (id " + std::to_string(effective()->ids[cz][cx]) + ")");
    }
    if (verb == "logfeet") { /* the footprint cells, one line per row that has any */
        sync_feet(ctx);
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            std::string row;
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (feet[(size_t)(cz * FKST_CELLS + cx)]) {
                    row += " " + std::to_string(cx);
                }
            }
            if (!row.empty()) {
                ctx.log(Level::Info, "[test-ui] footprint row %d:%s", cz, row.c_str());
            }
        }
        ctx.log(Level::Info, "[test-ui] footprints: %d props, %d cells", feet_props, feet_cells);
        return true;
    }
    if (verb == "footprint") { /* x,z,hx,hz,deg[,id]: wall cells (or the id) under a box on the ground */
        int n = cell_arg(arg, v, 6) ? 6 : cell_arg(arg, v, 5) ? 5 : 0;
        if (n == 0) {
            return fail("x,z,hx,hz,deg[,id]");
        }
        push_undo();
        int got = fkst_footprint(st.get(), v[0], v[1], v[2], v[3], v[4], n == 6 ? (int)v[5] : FKST_WALL);
        bump();
        ctx.log(Level::Info, "[test-ui] footprint: %d cells", got);
        return true;
    }
    if (verb == "footprintsel") { /* [id]: the selected object's box as wall cells */
        if (ed.sel.empty()) {
            return fail("nothing selected");
        }
        int got = footprint_walls(ctx, ed.objs[(size_t)ed.sel[0]], arg.empty() ? FKST_WALL : std::atoi(arg.c_str()));
        ctx.log(Level::Info, "[test-ui] footprint of object %d: %d cells", ed.sel[0], got);
        return true;
    }
    return false;
}

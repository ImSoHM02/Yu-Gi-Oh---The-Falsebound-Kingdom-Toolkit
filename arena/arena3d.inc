/*
 * The New arenas tab's 3D view (included by arenas_tab.cpp inside its namespace: methods of ArenasTab). The tab is the host of the shared
 * editor (scene3d/s3d_editor.h): the twenty placements are its objects (moved and turned in whole units and degrees, never scaled: the
 * battle sets no scale), the lights, the battle camera's positions and where the monsters stand are markers, and every edit is written
 * into the arena's members (place.<n>.pos, rot_deg, env.<t>.light.<l>, cam_pos_*), as the Members table writes them.
 *
 * What the overlays show, from the game's battle code:
 *   - the monsters: side 0 at +z, side 1 at -z (mirrored), monster 0 in the middle 40 units out plus its depth / 20, monsters 1 and 2 to
 *     the sides by the widths / 20 (MonsterDef size_x and size_z, tenths of a unit; 10 for an empty slot); side 0 turned 180 degrees;
 *   - the battle camera: cursor 0 steps through a grid of 10 x 3 positions (cam_pos_a, allowed where the row's cursor mask has the
 *     column's bit), positions B and C (cam_pos_b, cam_pos_c, masks B and C) are used while a target is chosen; the camera looks at the
 *     centre (0, 15, 0), or for an arena like 14 (0, 60, -60), like 17 (0, 60, 60), like 18 (0, 95, 0). The game starts a battle at a
 *     random allowed grid position and may push the eye out along its line until every monster is in the picture; B and C turn towards
 *     the targets. Looking through a position shows it as stored, towards the centre, with the game's field of view (41.5 degrees
 *     vertically, a 4:3 picture);
 *   - the lights by their type (an infinite light as a sun in the direction it shines from), the fog of the time of day.
 */

namespace a3d {

enum { MK_LIGHT = 1, MK_CAM_A, MK_CAM_B, MK_CAM_C, MK_MON, MK_CENTER };

const char* const k_light_types[7] = { "None", "Ambient", "Infinite", "Point", "Point, attenuated", "Spot", "Spot, attenuated" };
const char* const k_fog_types[6] = { "None", "Linear", "Exponential", "Exponential squared", "Reverse exponential", "Reverse exp. squared" };
const char* const k_times[3] = { "Day", "Evening", "Night" };
/* the 3D camera's frustum (camera.c): top 0.037914693 at near 0.1, 4:3 */
const float k_battle_fov = 2.0f * std::atan(0.37914693f) * 180.0f / 3.14159265f;

/* marker colours on the picture (fixed, as the map's side colours) */
const ImU32 k_cam_on = IM_COL32(110, 210, 255, 255);
const ImU32 k_cam_off = IM_COL32(150, 150, 150, 120);
const ImU32 k_cam_b = IM_COL32(255, 170, 60, 255);
const ImU32 k_cam_c = IM_COL32(220, 130, 255, 255);
const ImU32 k_side[2] = { IM_COL32(80, 150, 255, 255), IM_COL32(255, 90, 90, 255) };

int32_t bits(float f)
{
    int32_t v;
    std::memcpy(&v, &f, 4);
    return v;
}

ImU32 rgba_col(uint32_t v, bool opaque)
{
    return IM_COL32((v >> 24) & 255, (v >> 16) & 255, (v >> 8) & 255, opaque ? 255 : v & 255);
}

std::string key_l(int t, int l, const char* f)
{
    return "env." + std::to_string(t) + ".light." + std::to_string(l) + "." + f;
}

} // namespace a3d

const FkaArena* ArenasTab::view_arena()
{
    if (ref_arena >= 0 && ref_arena <= FKA_DONOR_LAST) {
        if (ref_tmp.donor != ref_arena || ref_tmp.id != ref_arena) {
            free(ref_tmp.edit);
            ref_tmp = FkaArena{};
            ref_tmp.id = ref_arena;
            ref_tmp.like = -1;
            fka_set_donor(db, &ref_tmp, ref_arena);
        }
        return &ref_tmp;
    }
    return cur();
}

float ArenasTab::mgetf(const FkaArena* a, const std::string& key)
{
    int32_t v = mget(a, key);
    float f;
    std::memcpy(&f, &v, 4);
    return std::isfinite(f) ? f : 0.0f;
}

std::string ArenasTab::mtext(const FkaArena* a, const std::string& key)
{
    const FkdTable* t;
    const FkdField* f;
    int row;
    char b[96] = "";
    if (fka_member_find(key.c_str(), &t, &row, &f)) {
        fkd_format(db, t, row, f, mget(a, key), b, sizeof b);
    }
    return b;
}

bool ArenasTab::mset_raw(const std::string& key, int32_t raw)
{
    FkaArena* a = cur();
    char why[200] = "";
    if (a == nullptr || ref_arena >= 0) {
        return false;
    }
    if (fka_get(db, a, key.c_str()) == raw) {
        return true;
    }
    if (!fka_set(db, a, key.c_str(), raw, why, sizeof why)) {
        return false;
    }
    bump();
    return true;
}

/* Where the battle puts the eye for the chosen camera position. A grid position (cam_pos_a) gives only the direction from the centre:
 * once the fight starts, battle_cam_fit_positions sets every grid cell's distance with battle_cam_push_out, which comes to the minimum
 * distance plus 20 (140 + 20 = 160; 220 + 20 for an arena like 14 or 17, 500 + 20 like 18), at most cam_max, and farther only when a
 * monster's bounding sphere reaches a plane 20 units behind the stored position. B and C are shown where they are stored. */
void ArenasTab::battle_eye(const FkaArena* a, float eye[3])
{
    std::string pk = cam_kind == 0 ? "cam_pos_a." + std::to_string(cam_col) + "." + std::to_string(cam_row) + "."
                                   : std::string(cam_kind == 1 ? "cam_pos_b." : "cam_pos_c.") + std::to_string(cam_bc) + ".";
    for (int i = 0; i < 3; i++) {
        eye[i] = mgetf(a, pk + std::to_string(i));
    }
    if (cam_kind != 0) {
        return;
    }
    int like = ref_arena >= 0 ? ref_arena : fka_like(a);
    float cc[3];
    cam_center(like, cc);
    float cam_min = like == 14 || like == 17 ? 220.0f : like == 18 ? 500.0f : 140.0f;
    float cam_max = mgetf(a, "cam_max");
    float d = std::min(std::max(cam_min + 20.0f, cam_min), cam_max); /* EFFECT_MIN(EFFECT_MAX(x, cam_min), cam_max): cam_max wins */
    s3d::V3 v = s3d::V3(eye) - s3d::V3(cc);
    if (s3d::len(v) < 1e-3f) {
        v = s3d::V3(0, 0, 1);
    }
    (s3d::V3(cc) + s3d::norm(v) * d).to(eye);
}

void ArenasTab::cam_center(int like, float out[3]) const
{
    out[0] = 0, out[1] = 15, out[2] = 0;
    if (like == 14) {
        out[1] = 60, out[2] = -60;
    } else if (like == 17) {
        out[1] = 60, out[2] = 60;
    } else if (like == 18) {
        out[1] = 95;
    }
}

/* battle.c battle_mon_place */
void ArenasTab::mon_place(int side, int slot, float out[3]) const
{
    const FkdTable* t = fkd_table_find("monster");
    int fx = t != nullptr ? fkd_field_find(t, "size_x") : -1, fz = t != nullptr ? fkd_field_find(t, "size_z") : -1;
    auto size = [&](int s, int axis) -> float {
        int id = mon_ids[side][s];
        if (id < 0 || t == nullptr || fx < 0 || fz < 0 || !fkd_row_exists(t, id)) {
            return 10.0f; /* an empty slot */
        }
        return (float)fkd_get(db, t, id, &t->f[axis == 0 ? fx : fz], 0) / 20.0f;
    };
    out[0] = 0, out[1] = 0, out[2] = 40;
    if (slot == 0) {
        out[2] += size(0, 1);
    } else if (slot == 1) {
        out[0] += size(0, 0) + size(1, 0);
        out[2] += size(1, 1);
    } else {
        out[0] -= size(0, 0) + size(2, 0);
        out[2] += size(2, 1);
    }
    if (side == 1) {
        out[0] = -out[0];
        out[2] = -out[2];
    }
}

void ArenasTab::sync_editor(Context& ctx)
{
    const FkaArena* a = view_arena();
    ed.rules.whole_units = true;   /* the placements' s16 values (props are free: Object::whole false) */
    ed.rules.whole_degrees = true;
    ed.rules.scale = true;         /* props scale; a placement is never scaled (Object::scalable false) */
    ed.rules.reverse_order = true; /* the battle draws the last placement first */
    ed.rules.read_only = false;    /* the game's arenas: their own pieces are locked, props can be placed */
    /* what the view is built from */
    uint64_t k = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { k = (k ^ v) * 1099511628211ull; };
    mix(version), mix((uint64_t)ed.time), mix((uint64_t)(ref_arena + 1)), mix((uint64_t)(sel + 1)), mix(show_monsters), mix(show_camera), mix(show_lights);
    mix((uint64_t)cam_kind), mix((uint64_t)cam_col), mix((uint64_t)cam_row), mix((uint64_t)cam_bc), mix(look);
    for (auto& s : mon_ids) {
        for (int id : s) {
            mix((uint64_t)(id + 1));
        }
    }
    /* a camera marker picked in the view becomes the battle camera's chosen position */
    if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
        const s3d::Marker& m = ed.markers[(size_t)ed.marker_sel];
        if (m.kind == a3d::MK_CAM_A && (cam_kind != 0 || cam_col != m.id / 3 || cam_row != m.id % 3)) {
            cam_kind = 0, cam_col = m.id / 3, cam_row = m.id % 3;
            mix(99);
        } else if ((m.kind == a3d::MK_CAM_B || m.kind == a3d::MK_CAM_C) && (cam_kind != m.kind - a3d::MK_CAM_A || cam_bc != m.id)) {
            cam_kind = m.kind - a3d::MK_CAM_A, cam_bc = m.id;
            mix(98);
        }
    }
    if (k == synced) {
        return;
    }
    synced = k;
    /* the mod's own files, for the browser */
    ed.mod_assets.clear();
    for (const auto& f : files) {
        const FkaArena* fa = fka_find_c(&set, f.first.first);
        if (fa == nullptr || fa->piece[f.first.second].kind != FKA_PIECE_FILE) {
            continue;
        }
        s3d::AssetItem it;
        it.asset.kind = s3d::Asset::File;
        it.asset.file = fa->piece[f.first.second].path;
        auto fr = file_from.find(f.first);
        it.label = fr != file_from.end() ? fr->second : it.asset.file;
        it.size = (uint32_t)f.second.size();
        ed.mod_assets.push_back(it);
    }
    pe.mod_assets(ed.mod_assets);
    if (a == nullptr) {
        ed.objs.clear();
        ed.groups.clear();
        ed.markers.clear();
        ed.decor.clear();
        ed.has_env = false;
        ed.budget_used = 0;
        ed.place_label = "New arenas";
        prep = s3d::PropsReport();
        return;
    }
    ed.place_label = ref_arena >= 0 ? "Arena " + std::to_string(ref_arena) + " (the game's)" : "Arena " + std::to_string(a->id);
    int t = ed.time;
    int msel_kind = -1, msel_id = -1;
    if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
        msel_kind = ed.markers[(size_t)ed.marker_sel].kind;
        msel_id = ed.markers[(size_t)ed.marker_sel].id;
    }
    /* the placements */
    std::vector<s3d::Object> objs(FKA_PLACES);
    uint64_t used = 0;
    for (int p = 0; p < FKA_PLACES; p++) {
        s3d::Object& o = objs[(size_t)p];
        const FkaPiece& pc = a->piece[p];
        std::string pre = "place." + std::to_string(p) + ".";
        o.tag = p;
        o.name = "Placement " + std::to_string(p) + (p == 19 ? " (not drawn in battles)" : "");
        if (pc.kind == FKA_PIECE_BATTLE) {
            o.asset.kind = s3d::Asset::Battle, o.asset.a = pc.a, o.asset.p = pc.p;
        } else if (pc.kind == FKA_PIECE_LOCAL) {
            o.asset.kind = s3d::Asset::Local, o.asset.a = pc.a, o.asset.p = pc.p;
        } else if (pc.kind == FKA_PIECE_FILE) {
            o.asset.kind = s3d::Asset::File, o.asset.file = pc.path;
        }
        for (int i = 0; i < 3; i++) {
            o.pos[i] = (float)mget(a, pre + "pos." + std::to_string(i));
            o.rot[i] = (float)mget(a, pre + "rot_deg." + std::to_string(i));
        }
        int fe = mget(a, pre + "flags_e") & 0xFF, ff = mget(a, pre + "flags_f") & 0xFF;
        if (ref_arena < 0 && pc.kind != FKA_PIECE_NONE && fka_base(db, a, (pre + "model_id").c_str()) == 0x270F) {
            /* a placement the donor did not use: the game shows it at every time of day, with fog, unless the flags are edited */
            fe = fka_edited(a, (pre + "flags_e").c_str()) ? fe : 0x2B;
            ff = fka_edited(a, (pre + "flags_f").c_str()) ? ff : 0xC0;
        }
        int v = (fe >> 1) & 0x7F;
        o.shown = p != 19 && ((v & (1 << (t * 2))) || (v & (2 << (t * 2))));
        o.fog = ((((fe << 8) | ff) >> 6) & 7 & (1 << t)) != 0;
        o.pobj_mask = (uint32_t)mget(a, pre + "joint_mask." + std::to_string(t));
        o.scalable = false;
        o.locked = ref_arena >= 0; /* the game's own pieces: looked at, never edited */
        o.selectable = o.asset.kind != s3d::Asset::None && ref_arena < 0;
        if (o.asset.kind != s3d::Asset::None) {
            used += (ed.asset_size(ctx, o.asset) + 31u) & ~31u;
        }
    }
    ed.objs = objs;
    /* the props of the place, checked as the game checks them, after the placements */
    props_base(ctx, a, pbase);
    s3d::PropsPlace* ppl = props_place(false);
    pe.check(ed, ctx, ppl, pbase, prep);
    pe.fill(ed, ctx, ppl, &prep);
    ed.budget_used = ppl != nullptr ? prep.scene : used;
    ed.budget_limit = FKA_SCENE_MAX;
    /* the lights and fog of the time of day */
    MvEnv& e = ed.env;
    std::memset(&e, 0, sizeof e);
    std::string ep = "env." + std::to_string(t) + ".";
    e.fog_type = mget(a, ep + "fog_type") & 0xFF;
    uint32_t fc = (uint32_t)mget(a, ep + "fog_color");
    e.fog_color[0] = (uint8_t)(fc >> 24), e.fog_color[1] = (uint8_t)(fc >> 16), e.fog_color[2] = (uint8_t)(fc >> 8), e.fog_color[3] = (uint8_t)fc;
    e.fog_start = mgetf(a, ep + "fog_start");
    e.fog_end = mgetf(a, ep + "fog_end");
    for (int l = 0; l < 8; l++) {
        MvEnvLight& li = e.light[l];
        int fl = mget(a, a3d::key_l(t, l, "flags")) & 0xFF, low = fl & 0xF;
        li.type = fl >> 4;
        li.flags = (low & 1 ? 4 : 0) | (low & 2 ? 8 : 0) | (low & 4 ? 0x10 : 0);
        uint32_t c = (uint32_t)mget(a, a3d::key_l(t, l, "color"));
        li.color[0] = (uint8_t)(c >> 24), li.color[1] = (uint8_t)(c >> 16), li.color[2] = (uint8_t)(c >> 8), li.color[3] = (uint8_t)c;
        for (int i = 0; i < 3; i++) {
            li.pos[i] = mgetf(a, a3d::key_l(t, l, ("pos." + std::to_string(i)).c_str()));
            li.interest[i] = mgetf(a, a3d::key_l(t, l, ("interest." + std::to_string(i)).c_str()));
        }
        for (int w = 0; w < 6; w++) {
            li.desc[w] = (uint32_t)mget(a, a3d::key_l(t, l, ("desc." + std::to_string(w)).c_str()));
        }
    }
    ed.has_env = true;
    /* markers */
    std::vector<s3d::Marker> mk;
    if (show_lights) {
        for (int l = 0; l < 8; l++) {
            const MvEnvLight& li = e.light[l];
            if (li.type < 2 || li.type > 6) {
                continue;
            }
            s3d::Marker m;
            m.kind = a3d::MK_LIGHT, m.id = l;
            uint32_t c = (uint32_t)mget(a, a3d::key_l(t, l, "color"));
            m.color = a3d::rgba_col(c, true);
            m.label = "Light " + std::to_string(l) + ", " + a3d::k_light_types[li.type];
            if (li.type == 2) {
                s3d::V3 d = s3d::norm(s3d::V3(li.pos));
                if (s3d::len(d) < 0.5f) {
                    d = s3d::V3(0, 1, 0);
                }
                (d * 400.0f).to(m.pos);
                m.shape = s3d::Marker::Sun;
                m.has_to = true;
            } else {
                std::memcpy(m.pos, li.pos, sizeof m.pos);
                if (li.type >= 5) {
                    std::memcpy(m.to, li.interest, sizeof m.to);
                    m.has_to = true;
                }
            }
            mk.push_back(m);
        }
    }
    float cc[3];
    cam_center(ref_arena >= 0 ? ref_arena : fka_like(a), cc);
    if (show_camera) {
        uint16_t masks[5];
        fka_masks(db, a, masks);
        s3d::Marker c;
        c.kind = a3d::MK_CENTER, c.shape = s3d::Marker::Diamond, c.movable = false, c.label = "Camera centre";
        std::memcpy(c.pos, cc, sizeof cc);
        mk.push_back(c);
        for (int col = 0; col < 10; col++) {
            for (int row = 0; row < 3; row++) {
                s3d::Marker m;
                m.kind = a3d::MK_CAM_A, m.id = col * 3 + row, m.shape = s3d::Marker::Camera;
                std::string pk = "cam_pos_a." + std::to_string(col) + "." + std::to_string(row) + ".";
                for (int i = 0; i < 3; i++) {
                    m.pos[i] = mgetf(a, pk + std::to_string(i));
                }
                bool on = (masks[row] >> col) & 1;
                bool chosen = cam_kind == 0 && col == cam_col && row == cam_row;
                m.color = on ? a3d::k_cam_on : a3d::k_cam_off;
                if (chosen) {
                    m.label = "Camera " + std::to_string(col) + ", " + std::to_string(row);
                    std::memcpy(m.to, cc, sizeof cc);
                    m.has_to = true;
                }
                mk.push_back(m);
            }
        }
        for (int bc = 0; bc < 2; bc++) {
            for (int i = 0; i < 5; i++) {
                s3d::Marker m;
                m.kind = bc == 0 ? a3d::MK_CAM_B : a3d::MK_CAM_C, m.id = i, m.shape = s3d::Marker::Camera;
                std::string pk = std::string(bc == 0 ? "cam_pos_b." : "cam_pos_c.") + std::to_string(i) + ".";
                for (int k3 = 0; k3 < 3; k3++) {
                    m.pos[k3] = mgetf(a, pk + std::to_string(k3));
                }
                bool on = (masks[3 + bc] >> i) & 1;
                m.color = on ? (bc == 0 ? a3d::k_cam_b : a3d::k_cam_c) : a3d::k_cam_off;
                if (cam_kind == 1 + bc && cam_bc == i) {
                    m.label = std::string("Camera ") + (bc == 0 ? "B" : "C") + std::to_string(i);
                    std::memcpy(m.to, cc, sizeof cc);
                    m.has_to = true;
                }
                mk.push_back(m);
            }
        }
    }
    ed.decor.clear();
    if (show_monsters) {
        for (int side = 0; side < 2; side++) {
            for (int s = 0; s < 3; s++) {
                s3d::Marker m;
                m.kind = a3d::MK_MON, m.id = side * 3 + s, m.shape = s3d::Marker::Disc, m.movable = false;
                mon_place(side, s, m.pos);
                int id = mon_ids[side][s];
                const FkdTable* mt = fkd_table_find("monster");
                float r = 10.0f;
                if (id >= 0 && mt != nullptr && fkd_row_exists(mt, id)) {
                    int fx = fkd_field_find(mt, "size_x"), fz = fkd_field_find(mt, "size_z");
                    r = std::max(fkd_get(db, mt, id, &mt->f[fx], 0), fkd_get(db, mt, id, &mt->f[fz], 0)) / 20.0f;
                }
                m.radius = std::max(5.0f, r);
                m.color = a3d::k_side[side];
                m.label = "Side " + std::to_string(side) + ", monster " + std::to_string(s);
                mk.push_back(m);
                if (id >= 0) {
                    s3d::Object o;
                    o.asset.kind = s3d::Asset::Monster, o.asset.a = id;
                    std::memcpy(o.pos, m.pos, sizeof o.pos);
                    o.rot[1] = side == 0 ? 180.0f : 0.0f;
                    o.name = m.label;
                    ed.decor.push_back(o);
                }
            }
        }
    }
    if (ref_arena >= 0) {
        for (s3d::Marker& m : mk) {
            m.movable = false; /* the game's lights and camera stay as they are */
        }
    }
    ed.markers = mk;
    ed.marker_sel = -1;
    for (int i = 0; i < (int)mk.size(); i++) {
        if (mk[(size_t)i].kind == msel_kind && mk[(size_t)i].id == msel_id) {
            ed.marker_sel = i;
        }
    }
    /* looking through the battle camera */
    ed.look_through = look;
    if (look) {
        battle_eye(a, ed.look_eye);
        std::memcpy(ed.look_at, cc, sizeof cc);
        ed.look_fov = a3d::k_battle_fov;
        ed.look_aspect = 4.0f / 3.0f;
    }
    if (frame_after_sync) {
        frame_after_sync = false;
        /* the battle's area: where the monsters stand, seen as the battle camera sees it */
        ed.cam.target = s3d::V3(0, 30, 0);
        ed.cam.yaw = 0.6f;
        ed.cam.pitch = 0.35f;
        ed.cam.dist = 700.0f;
    }
}

/* ---- s3d::Host --------------------------------------------------------------------------------------------------------------- */

/* What the shown place has for props: its pieces per placement (and their bytes) and the arena it behaves like. */
void ArenasTab::props_base(Context& ctx, const FkaArena* a, s3d::PropsBase& b)
{
    b = s3d::PropsBase();
    b.battle = true;
    if (a == nullptr) {
        return;
    }
    b.id = a->id;
    b.like = a->id <= FKA_DONOR_LAST ? a->id : fka_like(a); /* the game's arenas are themselves */
    for (int k = 0; k < FKA_PLACES; k++) {
        const FkaPiece& p = a->piece[k];
        s3d::Asset as;
        if (p.kind == FKA_PIECE_BATTLE) {
            as.kind = s3d::Asset::Battle, as.a = p.a, as.p = p.p;
        } else if (p.kind == FKA_PIECE_LOCAL) {
            as.kind = s3d::Asset::Local, as.a = p.a, as.p = p.p;
        } else if (p.kind == FKA_PIECE_FILE) {
            as.kind = s3d::Asset::File, as.file = p.path;
        } else {
            continue;
        }
        b.piece[k] = true;
        b.piece_size[k] = ed.asset_size(ctx, as);
    }
}

/* Every place's props checked (the shown one and the others), for Checks; rebuilt when the tab's data changes. */
const std::vector<ArenasTab::Issue>& ArenasTab::props_issues()
{
    if (pissues_version == version || ctx_ == nullptr || ctx_->engine_busy()) {
        return pissues;
    }
    pissues_version = version;
    pissues.clear();
    sync_view();
    for (const s3d::PropsPlace& pl : pe.doc.places) {
        if (!pl.battle || pl.props.empty()) {
            continue;
        }
        FkaArena tmp{};
        const FkaArena* a = fka_find_c(&set, pl.id);
        if (a == nullptr && pl.id <= FKA_DONOR_LAST) {
            tmp.id = pl.id;
            tmp.like = -1;
            fka_set_donor(db, &tmp, pl.id);
            a = &tmp;
        }
        if (a == nullptr) {
            /* a new arena this mod does not define: another mod's (it must be required), else the game leaves the props out */
            bool usable = pl.id < 256 && view->usable[pl.id];
            pissues.emplace_back(usable ? 1 : 2, pl.key() + ": arena " + std::to_string(pl.id) +
                                                     (usable ? " is another mod's; its pieces are not known here, so the placements are not checked"
                                                             : " is not defined by this mod or a mod it requires; the game leaves these props out"));
            continue;
        }
        s3d::PropsBase b;
        props_base(*ctx_, a, b);
        s3d::PropsReport r;
        pe.check(ed, *ctx_, &pl, b, r);
        for (const auto& l : r.lines) {
            pissues.emplace_back(l.level, l.text, pl.id, -1, l.prop, l.group);
        }
        /* another mod folder (beside it, or required) whose group fills the same placement of this place: the game gives it to the mod
         * earlier in the load order and the other group takes the next free placement, with a conflict line in the Mods tab */
        static s3d::ArcInfo k_file_info; /* their own files are not read: counted as one mesh each */
        if (!k_file_info.ok) {
            k_file_info.ok = true, k_file_info.joints = 1, k_file_info.dobjs = 1, k_file_info.model_sets = 1;
        }
        for (const OtherProps& o : other_props) {
            const s3d::PropsPlace* op = o.doc.find(true, pl.id);
            if (op == nullptr || op->props.empty()) {
                continue;
            }
            s3d::PropsReport orep;
            s3d::props_check(op, b,
                             [&](const std::string& asset, std::string& why) -> const s3d::ArcInfo* {
                                 s3d::Asset as;
                                 if (!s3d::Asset::parse(asset, as)) {
                                     return nullptr;
                                 }
                                 return as.kind == s3d::Asset::File ? &k_file_info : ed.arc_info(*ctx_, as, &why);
                             },
                             orep);
            bool required = false;
            for (int q = 0; q < set.nreq; q++) {
                required = required || o.mod == set.needs[q];
            }
            for (const auto& mine : r.placement) {
                for (const auto& theirs : orep.placement) {
                    if (mine.second >= 0 && mine.second == theirs.second) {
                        pissues.emplace_back(1, pl.key() + ": group " + std::to_string(mine.first) + " and group " + std::to_string(theirs.first) +
                                                    " of \"" + o.mod + "\"" + (required ? " (required)" : "") + " both fill placement " +
                                                    std::to_string(mine.second) + "; with both installed the group of the mod later in the load "
                                                    "order takes the next free placement, with a conflict line in the Mods tab",
                                         pl.id, -1, -1, mine.first);
                    }
                }
            }
        }
        free(tmp.edit);
    }
    return pissues;
}

bool ArenasTab::asset_bytes(const s3d::Asset& a, std::vector<uint8_t>& out)
{
    if (pe.asset_bytes(a, out)) {
        return true;
    }
    for (int i = 0; i < set.n; i++) {
        for (int k = 0; k < FKA_PLACES; k++) {
            if (set.v[i].piece[k].kind == FKA_PIECE_FILE && a.file == set.v[i].piece[k].path) {
                auto it = files.find({ set.v[i].id, k });
                if (it != files.end()) {
                    out = it->second;
                    return true;
                }
            }
        }
    }
    return false;
}

void ArenasTab::edited(s3d::Editor& e, bool)
{
    if (s3d::PropsPlace* pl = props_place(false)) {
        if (pe.take_edits(e, *pl)) {
            bump();
        }
    }
    FkaArena* a = cur();
    if (a == nullptr || ref_arena >= 0) {
        return;
    }
    for (const s3d::Object& o : e.objs) {
        if (o.tag < 0 || o.tag >= FKA_PLACES) {
            continue;
        }
        std::string pre = "place." + std::to_string(o.tag) + ".";
        for (int i = 0; i < 3; i++) {
            std::string why;
            int p = (int)std::lround(o.pos[i]), r = (int)std::lround(o.rot[i]);
            if (p != mget(a, pre + "pos." + std::to_string(i))) {
                set_entry(pre + "pos." + std::to_string(i), std::to_string(p), why);
            }
            if (r != mget(a, pre + "rot_deg." + std::to_string(i))) {
                set_entry(pre + "rot_deg." + std::to_string(i), std::to_string(r), why);
            }
        }
    }
}

/* undo text: the selected arena (when one is edited), then every place's props after a "@props" line */
std::string ArenasTab::snapshot()
{
    FkaArena* a = cur();
    std::string props = "@props\n" + pe.doc.snapshot(1); /* the arenas' props: the Stages tab keeps the stages' in its own undo list */
    if (a == nullptr || ref_arena >= 0) {
        return props;
    }
    std::string s = "arena=" + std::to_string(a->id) + "\ndonor=" + std::to_string(a->donor) + "\nlike=" + std::to_string(a->like) + "\n";
    for (int k = 0; k < FKA_PLACES; k++) {
        char t[220] = "";
        fka_piece_text(&a->piece[k], t, sizeof t);
        s += "piece=" + std::to_string(a->piece[k].kind) + "," + std::to_string(a->piece[k].a) + "," + std::to_string(a->piece[k].p) + "," +
             std::string(a->piece[k].path) + "\n";
    }
    for (int i = 0; i < a->nedit; i++) {
        s += std::string("edit=") + a->edit[i].key + "=" + std::to_string(a->edit[i].v) + "\n";
    }
    return s + props;
}

void ArenasTab::restore(s3d::Editor&, const std::string& s0)
{
    size_t at = s0.rfind("@props\n");
    if (at != std::string::npos) {
        pe.doc.restore(s0.substr(at + 7), 1);
        bump();
    }
    std::string s = at == std::string::npos ? s0 : s0.substr(0, at);
    FkaArena* a = cur();
    if (a == nullptr || ref_arena >= 0 || s.empty() || s.rfind("arena=" + std::to_string(a->id) + "\n", 0) != 0) {
        return;
    }
    int k = 0;
    a->nedit = 0;
    size_t p = 0;
    while (p < s.size()) {
        size_t nl = s.find('\n', p);
        std::string line = s.substr(p, nl - p);
        p = nl == std::string::npos ? s.size() : nl + 1;
        if (line.rfind("donor=", 0) == 0) {
            a->donor = std::atoi(line.c_str() + 6);
        } else if (line.rfind("like=", 0) == 0) {
            a->like = std::atoi(line.c_str() + 5);
        } else if (line.rfind("piece=", 0) == 0 && k < FKA_PLACES) {
            FkaPiece pc{};
            char path[200] = "";
            std::sscanf(line.c_str() + 6, "%d,%d,%d,%199[^\n]", &pc.kind, &pc.a, &pc.p, path);
            std::snprintf(pc.path, sizeof pc.path, "%s", path);
            a->piece[k++] = pc;
        } else if (line.rfind("edit=", 0) == 0) {
            size_t eq = line.rfind('=');
            std::string key = line.substr(5, eq - 5);
            char why[120];
            fka_set(db, a, key.c_str(), std::atoll(line.c_str() + eq + 1), why, sizeof why);
        }
    }
    bump();
}

void ArenasTab::marker_moved(s3d::Editor& e, int index, const float pos[3], bool)
{
    if (index < 0 || index >= (int)e.markers.size() || cur() == nullptr || ref_arena >= 0) {
        return;
    }
    const s3d::Marker& m = e.markers[(size_t)index];
    std::string pk;
    if (m.kind == a3d::MK_LIGHT) {
        pk = "env." + std::to_string(e.time) + ".light." + std::to_string(m.id) + ".pos.";
    } else if (m.kind == a3d::MK_CAM_A) {
        pk = "cam_pos_a." + std::to_string(m.id / 3) + "." + std::to_string(m.id % 3) + ".";
    } else if (m.kind == a3d::MK_CAM_B) {
        pk = "cam_pos_b." + std::to_string(m.id) + ".";
    } else if (m.kind == a3d::MK_CAM_C) {
        pk = "cam_pos_c." + std::to_string(m.id) + ".";
    } else {
        return;
    }
    for (int i = 0; i < 3; i++) {
        mset_raw(pk + std::to_string(i), a3d::bits(pos[i]));
    }
}

std::string ArenasTab::refuse_asset(const s3d::Asset& a, int part)
{
    if (view_id() < 0) {
        return "Make or select a new arena first (or show one of the game's).";
    }
    if (props_mode()) {
        return ctx_ != nullptr ? pe.refuse(ed, *ctx_, a, part) : std::string("not ready");
    }
    if (part >= 0) {
        return "A placement takes a whole piece; switch Assets to Props to place a single mesh.";
    }
    if (!a.scenery()) {
        return "A placement takes a scenery piece (an arena or stage piece, or a file of the mod); switch Assets to Props to place other models.";
    }
    return std::string();
}

bool ArenasTab::place_asset(s3d::Editor& e, const s3d::Asset& as, int part, const float* at, std::string& why)
{
    if (props_mode()) {
        s3d::PropsPlace* pl = props_place(true);
        if (pl == nullptr || ctx_ == nullptr) {
            why = "Make or select a new arena first (or show one of the game's).";
            return false;
        }
        return pe.place(e, *ctx_, *pl, as, part, at, why);
    }
    FkaArena* a = cur();
    why = refuse_asset(as, part);
    if (!why.empty() || a == nullptr) {
        return false;
    }
    int k = -1;
    if (at == nullptr && e.sel.size() == 1 && e.sel[0] >= 0 && e.sel[0] < FKA_PLACES) {
        k = e.sel[0]; /* the selected placement takes the piece */
    }
    for (int p = 0; k < 0 && p < FKA_PLACES - 1; p++) {
        if (a->piece[p].kind == FKA_PIECE_NONE) {
            k = p;
        }
    }
    if (k < 0) {
        why = "Placements 0 to 18 all hold a piece (placement 19 is not drawn in battles): select one to replace its piece.";
        return false;
    }
    if (as.kind == s3d::Asset::File) {
        std::vector<uint8_t> b;
        if (!asset_bytes(as, b)) {
            why = "the file is not read";
            return false;
        }
        a->piece[k] = FkaPiece{};
        a->piece[k].kind = FKA_PIECE_FILE;
        std::snprintf(a->piece[k].path, sizeof a->piece[k].path, "arena/%d/piece%d.dat", a->id, k);
        std::string from;
        for (const auto& f : file_from) {
            const FkaArena* fa = fka_find_c(&set, f.first.first);
            if (fa != nullptr && as.file == fa->piece[f.first.second].path) {
                from = f.second;
            }
        }
        files[{ a->id, k }] = b;
        file_from[{ a->id, k }] = from.empty() ? as.file : from;
        e.forget_model(as);
        s3d::Asset mine;
        mine.kind = s3d::Asset::File;
        mine.file = a->piece[k].path;
        e.forget_model(mine);
        bump();
    } else if (!set_entry("scenery." + std::to_string(k), as.key(), why)) {
        return false;
    }
    if (at != nullptr) {
        for (int i = 0; i < 3; i++) {
            std::string w;
            set_entry("place." + std::to_string(k) + ".pos." + std::to_string(i), std::to_string((int)std::lround(at[i])), w);
        }
    }
    e.select_only(k);
    if (ctx_ != nullptr) {
        ctx_->log(Level::Info, "New arenas: arena %d placement %d shows %s.", a->id, k, as.key().c_str());
    }
    return true;
}

bool ArenasTab::duplicate(s3d::Editor& e, const std::vector<int>& selv, std::string& why)
{
    for (int i : selv) {
        if (i >= 0 && i < (int)e.objs.size() && s3d::PropsEdit::is_prop(e.objs[(size_t)i])) {
            s3d::PropsPlace* pl = props_place(true);
            return pl != nullptr && pe.duplicate(e, *pl, selv, why); /* props selected: the props are copied */
        }
    }
    FkaArena* a = cur();
    if (a == nullptr || ref_arena >= 0) {
        why = "Nothing to duplicate here.";
        return false;
    }
    std::vector<int> made;
    for (int k : selv) {
        if (k < 0 || k >= FKA_PLACES || a->piece[k].kind == FKA_PIECE_NONE) {
            continue;
        }
        int d = -1;
        for (int p = 0; d < 0 && p < FKA_PLACES - 1; p++) {
            if (a->piece[p].kind == FKA_PIECE_NONE) {
                d = p;
            }
        }
        if (d < 0) {
            why = "No free placement left (0 to 18; placement 19 is not drawn in battles).";
            break;
        }
        std::string src = "place." + std::to_string(k) + ".", dst = "place." + std::to_string(d) + ".";
        /* the copy keeps its flags (written out: a placement the donor did not use would otherwise get the default flags) */
        a->piece[d] = a->piece[k];
        if (a->piece[k].kind == FKA_PIECE_FILE) {
            files[{ a->id, d }] = files[{ a->id, k }];
            file_from[{ a->id, d }] = file_from[{ a->id, k }];
            std::snprintf(a->piece[d].path, sizeof a->piece[d].path, "arena/%d/piece%d.dat", a->id, d);
        }
        static const char* const keys[] = { "pos.0", "pos.1", "pos.2", "rot_deg.0", "rot_deg.1", "rot_deg.2", "joint_mask.0", "joint_mask.1", "joint_mask.2" };
        for (const char* kk : keys) {
            int32_t v = mget(a, src + kk);
            if (std::strcmp(kk, "pos.0") == 0) {
                v += 40; /* beside the original */
            }
            char w[120];
            fka_set(db, a, (dst + kk).c_str(), v, w, sizeof w);
        }
        int sfe = mget(a, src + "flags_e") & 0xFF, sff = mget(a, src + "flags_f") & 0xFF;
        if (fka_base(db, a, (src + "model_id").c_str()) == 0x270F) {
            sfe = fka_edited(a, (src + "flags_e").c_str()) ? sfe : 0x2B;
            sff = fka_edited(a, (src + "flags_f").c_str()) ? sff : 0xC0;
        }
        char w[120];
        fka_set(db, a, (dst + "flags_e").c_str(), sfe, w, sizeof w);
        fka_set(db, a, (dst + "flags_f").c_str(), sff, w, sizeof w);
        made.push_back(d);
    }
    if (made.empty()) {
        if (why.empty()) {
            why = "Select placements that hold a piece.";
        }
        return false;
    }
    bump();
    e.sel = made;
    e.marker_sel = -1;
    return true;
}

bool ArenasTab::remove(s3d::Editor& e, const std::vector<int>& selv, std::string& why)
{
    bool props = false;
    for (int i : selv) {
        props = props || (i >= 0 && i < (int)e.objs.size() && s3d::PropsEdit::is_prop(e.objs[(size_t)i]));
    }
    if (props) {
        s3d::PropsPlace* pl = props_place(true);
        return pl != nullptr && pe.remove(e, *pl, selv);
    }
    FkaArena* a = cur();
    if (a == nullptr || ref_arena >= 0) {
        why = ref_arena >= 0 ? "The game's own pieces stay; only props can be removed here." : "Nothing to remove here.";
        return false;
    }
    for (int k : selv) {
        if (k >= 0 && k < FKA_PLACES) {
            a->piece[k] = FkaPiece{}; /* the file's bytes stay for an undo; the mod folder writes only the pieces in use */
        }
    }
    bump();
    return true;
}

/* ---- the panels -------------------------------------------------------------------------------------------------------------- */

void ArenasTab::frame_selected(Context& ctx)
{
    const FkaArena* a = view_arena();
    bool ro = ref_arena >= 0;
    std::string sub;
    const s3d::Object* so = !ed.sel.empty() && ed.sel[0] >= 0 && ed.sel[0] < (int)ed.objs.size() ? &ed.objs[(size_t)ed.sel[0]] : nullptr;
    bool is_prop = so != nullptr && s3d::PropsEdit::is_prop(*so);
    if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
        sub = ed.markers[(size_t)ed.marker_sel].label;
    } else if (!ed.sel.empty()) {
        sub = (is_prop ? so->name : "placement " + std::to_string(ed.sel[0])) + (ed.sel.size() > 1 ? " and " + std::to_string(ed.sel.size() - 1) + " more" : "");
    }
    if (begin_fold("Selected", &fold_sel, sub.empty() ? nullptr : sub.c_str())) {
        s3d::PropsPlace* ppl = is_prop ? props_place(false) : nullptr;
        const s3d::Prop* sp = ppl != nullptr ? ppl->prop(so->tag - s3d::kPropTag) : nullptr;
        if (sp != nullptr && ed.marker_sel < 0) {
            pe.selected(ctx, ed, *ppl, *sp, prep);
        } else if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size()) {
            const s3d::Marker& m = ed.markers[(size_t)ed.marker_sel];
            if (m.kind == a3d::MK_LIGHT) {
                ui::text_dim("Light %d of the %s. Drag it in the view, or set it under Lights.", m.id, a3d::k_times[ed.time]);
            } else if (m.kind == a3d::MK_CAM_A || m.kind == a3d::MK_CAM_B || m.kind == a3d::MK_CAM_C) {
                ui::text_dim("A battle camera position; drag it in the view. Battle camera has its masks and the view through it.");
                if (ui::begin_props("##selcam", 70)) {
                    ui::prop("Eye", "%.1f, %.1f, %.1f", m.pos[0], m.pos[1], m.pos[2]);
                    ui::end_props();
                }
            } else if (m.kind == a3d::MK_MON) {
                ui::text_dim("Where monster %d of side %d stands in a battle (the game places the monsters by their sizes; pick them under Monsters).",
                             m.id % 3, m.id / 3);
                if (ui::begin_props("##selmon", 70)) {
                    ui::prop("Position", "%.1f, %.1f, %.1f", m.pos[0], m.pos[1], m.pos[2]);
                    ui::end_props();
                }
            } else {
                ui::text_dim("The point the battle camera looks at (it follows the arena's like: 14, 17 and 18 have their own).");
            }
        } else if (!ed.sel.empty() && ed.sel[0] >= 0 && ed.sel[0] < FKA_PLACES && a != nullptr) {
            int k = ed.sel[0];
            char t[220] = "";
            fka_piece_text(&a->piece[k], t, sizeof t);
            if (ui::begin_props("##selpl", 70)) {
                ui::prop_label("Piece");
                ui::FontScope fs_(ui::Font::Mono);
                ui::text_fit(t[0] != '\0' ? std::string(t) : std::string("(none)"));
                ui::end_props();
            }
            if (ui::begin_props("##selxf", 70)) {
                ed.transform_fields(ctx);
                ui::end_props();
            }
            /* the flags per time of day */
            std::string pre = "place." + std::to_string(k) + ".";
            int fe = mget(a, pre + "flags_e") & 0xFF, ff = mget(a, pre + "flags_f") & 0xFF;
            if (!ro && a->piece[k].kind != FKA_PIECE_NONE && fka_base(db, a, (pre + "model_id").c_str()) == 0x270F) {
                fe = fka_edited(a, (pre + "flags_e").c_str()) ? fe : 0x2B;
                ff = fka_edited(a, (pre + "flags_f").c_str()) ? ff : 0xC0;
            }
            int nfe = fe, nff = ff;
            static const char* const shown_names[3] = { "Hidden", "Shown", "One battle in ten" };
            if (ui::begin_table("##selfl", 3, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, ui::px(70));
                ImGui::TableSetupColumn("Shown");
                ImGui::TableSetupColumn("Fog", ImGuiTableColumnFlags_WidthFixed, ui::px(44));
                static const char* const hd[] = { "Time", "Shown", "Fog" };
                ui::table_headers(hd, 3);
                for (int tt = 0; tt < 3; tt++) {
                    ImGui::PushID(tt);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(a3d::k_times[tt]);
                    ImGui::TableNextColumn();
                    int sh = (fe >> (2 * tt + 1)) & 1 ? 1 : (fe >> (2 * tt + 2)) & 1 ? 2 : 0;
                    ImGui::BeginDisabled(ro);
                    if (ui::begin_combo("##sh", shown_names[sh], ImGui::GetContentRegionAvail().x)) {
                        for (int c = 0; c < 3; c++) {
                            if (ImGui::Selectable(shown_names[c], c == sh)) {
                                nfe &= ~(3 << (2 * tt + 1));
                                nfe |= c == 1 ? 1 << (2 * tt + 1) : c == 2 ? 1 << (2 * tt + 2) : 0;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::TableNextColumn();
                    bool fog = tt == 2 ? (fe & 1) != 0 : ((ff >> (6 + tt)) & 1) != 0;
                    if (ui::checkbox("##fg", &fog, "The piece takes the arena's fog at this time of day")) {
                        if (tt == 2) {
                            nfe = (nfe & ~1) | (fog ? 1 : 0);
                        } else {
                            nff = (nff & ~(1 << (6 + tt))) | (fog ? 1 << (6 + tt) : 0);
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ui::end_table();
            }
            if ((nfe != fe || nff != ff) && !ro) {
                ed.push_undo();
                char b[16], w[160];
                std::snprintf(b, sizeof b, "0x%02X", nfe);
                std::string why;
                set_entry(pre + "flags_e", b, why);
                std::snprintf(b, sizeof b, "0x%02X", nff);
                set_entry(pre + "flags_f", b, why);
                (void)w;
            }
            if (k == 19) {
                ui::status(ui::Status::Info, "A battle never draws placement 19 (the map's pointer slot).");
            }
        } else {
            ui::empty_state("Nothing selected", "Click a piece in the view or a placement in the **Outliner**; a light or camera marker shows its "
                                                "settings here.");
        }
    }
    end_fold();
}

void ArenasTab::frame_camera(Context&)
{
    const FkaArena* a = view_arena();
    bool ro = ref_arena >= 0;
    char sub[48];
    if (cam_kind == 0) {
        std::snprintf(sub, sizeof sub, "position %d, %d", cam_col, cam_row);
    } else {
        std::snprintf(sub, sizeof sub, "position %c%d", cam_kind == 1 ? 'B' : 'C', cam_bc);
    }
    if (begin_fold("Battle camera", &fold_cam, sub)) {
        static const char* const kinds[] = { "Grid", "B", "C" };
        int ck = cam_kind;
        if (ui::segmented("##camk", &ck, kinds, 3)) {
            cam_kind = ck;
            ed.marker_sel = -1;
        }
        ImGui::SameLine();
        ui::checkbox("Overlay##camov", &show_camera, "Show the camera positions in the view");
        uint16_t masks[5];
        fka_masks(db, a, masks);
        /* the positions as a grid of cells: filled = allowed by the mask, outlined = chosen */
        float cs = std::round(ui::px(20)), gp = std::round(ui::px(3));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        int cols = cam_kind == 0 ? 10 : 5, rows = cam_kind == 0 ? 3 : 1;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                if (c > 0) {
                    ImGui::SameLine(0, gp);
                }
                ImGui::PushID(r * 16 + c);
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##cell", ImVec2(cs, cs))) {
                    if (cam_kind == 0) {
                        cam_col = c, cam_row = r;
                    } else {
                        cam_bc = c;
                    }
                    ed.marker_sel = -1;
                }
                bool on = cam_kind == 0 ? (masks[r] >> c) & 1 : (masks[2 + cam_kind] >> c) & 1;
                bool chosen = cam_kind == 0 ? (c == cam_col && r == cam_row) : c == cam_bc;
                dl->AddRectFilled(p, ImVec2(p.x + cs, p.y + cs), on ? ui::pal().sel : ui::pal().well, 3.0f);
                dl->AddRect(p, ImVec2(p.x + cs, p.y + cs), chosen ? ui::pal().accent : ui::pal().line, 3.0f, 0, chosen ? 2.0f : 1.0f);
                if (ImGui::IsItemHovered()) {
                    ui::tooltip(cam_kind == 0 ? ("Column " + std::to_string(c) + ", row " + std::to_string(r) + (on ? " (allowed)" : " (not allowed)")).c_str()
                                              : ("Position " + std::to_string(c) + (on ? " (allowed)" : " (not allowed)")).c_str());
                }
                ImGui::PopID();
            }
        }
        bool on = cam_kind == 0 ? (masks[cam_row] >> cam_col) & 1 : (masks[2 + cam_kind] >> cam_bc) & 1;
        bool on2 = on;
        ImGui::BeginDisabled(ro);
        if (ui::checkbox("Allowed##camal", &on2, "The cursor may stop at this position (the cursor mask's bit)") && !ro) {
            ed.push_undo();
            std::string key = cam_kind == 0 ? "cursor_mask." + std::to_string(cam_row) : cam_kind == 1 ? "cursor_mask_b" : "cursor_mask_c";
            int bit = cam_kind == 0 ? cam_col : cam_bc;
            int m = cam_kind == 0 ? masks[cam_row] : masks[2 + cam_kind];
            m = on2 ? m | (1 << bit) : m & ~(1 << bit);
            char b[16];
            std::snprintf(b, sizeof b, "0x%04X", m);
            std::string why;
            if (!set_entry(key, b, why)) {
                ed.undo();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ui::checkbox("Look through it##camlk", &look, "The view becomes this camera: its position, towards the camera centre, the game's field of "
                                                          "view and its 4:3 picture")) {
            synced = ~0ull;
        }
        char why[300];
        if (a != nullptr && ref_arena < 0) {
            if (fka_camera_ok(db, a, why, sizeof why)) {
                ui::status(ui::Status::Ok, "The masks let a battle start.");
            } else {
                ui::status(ui::Status::Error, why);
            }
        }
        float cc[3];
        cam_center(ref_arena >= 0 ? ref_arena : fka_like(a), cc);
        std::string pk = cam_kind == 0 ? "cam_pos_a." + std::to_string(cam_col) + "." + std::to_string(cam_row) + "."
                                       : std::string(cam_kind == 1 ? "cam_pos_b." : "cam_pos_c.") + std::to_string(cam_bc) + ".";
        if (ui::begin_props("##campr", 70)) {
            ui::prop_label("Eye");
            float ev[3];
            for (int i = 0; i < 3; i++) {
                ev[i] = mgetf(a, pk + std::to_string(i));
            }
            ImGui::BeginDisabled(ro);
            if (ui::drag_floatn("##cameye", ev, 3, 1.0f, -100000.0f, 100000.0f, "%.1f", ImGui::GetContentRegionAvail().x)) {
                for (int i = 0; i < 3; i++) {
                    mset_raw(pk + std::to_string(i), a3d::bits(ev[i]));
                }
            }
            if (ImGui::IsItemActivated()) {
                ed.push_undo();
            }
            ImGui::EndDisabled();
            ui::prop("Looks at", "%.0f, %.0f, %.0f", cc[0], cc[1], cc[2]);
            if (cam_kind == 0) {
                float be[3];
                battle_eye(a, be);
                ui::prop("In battle", "%.1f, %.1f, %.1f", be[0], be[1], be[2]);
                if (ImGui::IsItemHovered()) {
                    ui::tooltip("Where the battle puts the eye: the stored position gives the direction from the centre; the distance is the "
                                "minimum (140, or 220 like 14 and 17, 500 like 18) plus 20, at most Max offset (cam_max), farther only when a "
                                "monster would not fit");
                }
            }
            ui::end_props();
        }
        ui::rich(std::string("~~") + (cam_kind == 0 ? "The game starts a battle at a random allowed position and may move the eye out along its line so every monster fits."
                                                    : "B and C are used while a target is chosen; the game turns them towards the targets.") + "~~");
    }
    end_fold();
}

void ArenasTab::frame_lights(Context&)
{
    const FkaArena* a = view_arena();
    bool ro = ref_arena >= 0;
    int t = ed.time;
    if (begin_fold("Lights", &fold_lights, a3d::k_times[t])) {
        ui::checkbox("Overlay##ltov", &show_lights, "Show the lights in the view");
        ImGui::SameLine();
        ui::checkbox("Use them##ltuse", &ed.env_lights, "Light the view with the arena's lights (else a plain light)");
        if (ui::begin_table("##lights", 4, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Light", ImGuiTableColumnFlags_WidthFixed, ui::px(40));
            ImGui::TableSetupColumn("Type");
            ImGui::TableSetupColumn("Colour", ImGuiTableColumnFlags_WidthFixed, ui::px(52));
            ImGui::TableSetupColumn("##s", ImGuiTableColumnFlags_WidthFixed, ui::px(46));
            static const char* const hd[] = { "Light", "Type", "Colour", "" };
            ui::table_headers(hd, 4);
            for (int l = 0; l < 8; l++) {
                ImGui::PushID(l);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ui::text_mono("%d", l);
                ImGui::TableNextColumn();
                int fl = mget(a, a3d::key_l(t, l, "flags")) & 0xFF, type = std::min(6, fl >> 4);
                ImGui::BeginDisabled(ro);
                if (ui::begin_combo("##lt", a3d::k_light_types[type], ImGui::GetContentRegionAvail().x)) {
                    for (int c = 0; c < 7; c++) {
                        if (ImGui::Selectable(a3d::k_light_types[c], c == type) && c != type) {
                            ed.push_undo();
                            char b[16];
                            std::snprintf(b, sizeof b, "0x%02X", (c << 4) | (fl & 0xF));
                            std::string why;
                            set_entry(a3d::key_l(t, l, "flags"), b, why);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                uint32_t c = (uint32_t)mget(a, a3d::key_l(t, l, "color"));
                float col[4] = { ((c >> 24) & 255) / 255.0f, ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f };
                if (ImGui::ColorEdit4("##lc", col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar)) {
                    uint32_t v = (uint32_t)std::lround(col[0] * 255) << 24 | (uint32_t)std::lround(col[1] * 255) << 16 | (uint32_t)std::lround(col[2] * 255) << 8 |
                                 (uint32_t)std::lround(col[3] * 255);
                    mset_raw(a3d::key_l(t, l, "color"), (int32_t)v);
                }
                if (ImGui::IsItemActivated()) {
                    ed.push_undo();
                }
                ImGui::EndDisabled();
                ImGui::TableNextColumn();
                bool has_marker = type >= 2 && show_lights;
                if (ui::button("Select", ui::Button_Small, nullptr, "Select its marker in the view", has_marker)) {
                    for (int i = 0; i < (int)ed.markers.size(); i++) {
                        if (ed.markers[(size_t)i].kind == a3d::MK_LIGHT && ed.markers[(size_t)i].id == l) {
                            ed.marker_sel = i;
                            ed.sel.clear();
                        }
                    }
                }
                ImGui::PopID();
            }
            ui::end_table();
        }
        /* the selected light's place */
        if (ed.marker_sel >= 0 && ed.marker_sel < (int)ed.markers.size() && ed.markers[(size_t)ed.marker_sel].kind == a3d::MK_LIGHT) {
            int l = ed.markers[(size_t)ed.marker_sel].id;
            int type = (mget(a, a3d::key_l(t, l, "flags")) & 0xFF) >> 4;
            if (ui::begin_props("##ltpr", 70)) {
                for (int g = 0; g < (type >= 5 ? 2 : 1); g++) {
                    ui::prop_label(g == 0 ? (type == 2 ? "Direction" : "Position") : "Target");
                    float v[3];
                    const char* f = g == 0 ? "pos." : "interest.";
                    for (int i = 0; i < 3; i++) {
                        v[i] = mgetf(a, a3d::key_l(t, l, (f + std::to_string(i)).c_str()));
                    }
                    ImGui::PushID(g);
                    ImGui::BeginDisabled(ro);
                    if (ui::drag_floatn("##lp", v, 3, 1.0f, -100000.0f, 100000.0f, "%.1f", ImGui::GetContentRegionAvail().x)) {
                        for (int i = 0; i < 3; i++) {
                            mset_raw(a3d::key_l(t, l, (f + std::to_string(i)).c_str()), a3d::bits(v[i]));
                        }
                    }
                    if (ImGui::IsItemActivated()) {
                        ed.push_undo();
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ui::end_props();
            }
        }
    }
    end_fold();
}

void ArenasTab::frame_fog(Context&)
{
    const FkaArena* a = view_arena();
    bool ro = ref_arena >= 0;
    int t = ed.time;
    if (begin_fold("Fog", &fold_fog, a3d::k_times[t])) {
        std::string ep = "env." + std::to_string(t) + ".";
        ui::checkbox("Use it##fguse", &ed.env_fog, "Draw the view with the arena's fog");
        if (ui::begin_props("##fogpr", 70)) {
            ImGui::BeginDisabled(ro);
            ui::prop_label("Type");
            int ft = std::min(5, mget(a, ep + "fog_type") & 0xFF);
            if (ui::begin_combo("##ft", a3d::k_fog_types[ft], ImGui::GetContentRegionAvail().x)) {
                for (int c = 0; c < 6; c++) {
                    if (ImGui::Selectable(a3d::k_fog_types[c], c == ft) && c != ft) {
                        ed.push_undo();
                        std::string why;
                        set_entry(ep + "fog_type", std::to_string(c), why);
                    }
                }
                ImGui::EndCombo();
            }
            ui::prop_label("Colour");
            uint32_t c = (uint32_t)mget(a, ep + "fog_color");
            float col[3] = { ((c >> 24) & 255) / 255.0f, ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f };
            if (ImGui::ColorEdit3("##fc", col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                uint32_t v = (uint32_t)std::lround(col[0] * 255) << 24 | (uint32_t)std::lround(col[1] * 255) << 16 | (uint32_t)std::lround(col[2] * 255) << 8 | (c & 255);
                mset_raw(ep + "fog_color", (int32_t)v);
            }
            if (ImGui::IsItemActivated()) {
                ed.push_undo();
            }
            ui::prop_label("Start, end");
            float se[2] = { mgetf(a, ep + "fog_start"), mgetf(a, ep + "fog_end") };
            if (ui::drag_floatn("##fse", se, 2, 2.0f, -100000.0f, 100000.0f, "%.0f", ImGui::GetContentRegionAvail().x)) {
                mset_raw(ep + "fog_start", a3d::bits(se[0]));
                mset_raw(ep + "fog_end", a3d::bits(se[1]));
            }
            if (ImGui::IsItemActivated()) {
                ed.push_undo();
            }
            ImGui::EndDisabled();
            ui::end_props();
        }
        ui::text_dim("Distances from the camera. Only pieces whose flags take fog at this time of day get it (Selected).");
    }
    end_fold();
}

void ArenasTab::frame_monsters(Context& ctx)
{
    if (begin_fold("Monsters", &fold_mon, show_monsters ? "shown" : nullptr)) {
        ui::checkbox("Overlay##monov", &show_monsters, "Show where the monsters stand in a battle");
        ui::text_dim("Where the battle puts three monsters a side (from their sizes). Pick monsters to stand there.");
        const std::vector<s3d::AssetItem>& mons = ed.items(s3d::CatMonsters);
        if (ui::begin_props("##monpr", 70)) {
            for (int side = 0; side < 2; side++) {
                for (int s = 0; s < 3; s++) {
                    ImGui::PushID(side * 3 + s);
                    std::string lab = "Side " + std::to_string(side) + ", " + std::to_string(s);
                    ui::prop_label(lab.c_str());
                    int id = mon_ids[side][s];
                    std::string cur_l = "Empty (an average size)";
                    for (const auto& m : mons) {
                        if (id >= 0 && m.asset.a == id) {
                            cur_l = m.label;
                        }
                    }
                    if (ui::begin_combo("##m", cur_l.c_str(), ImGui::GetContentRegionAvail().x)) {
                        if (ImGui::Selectable("Empty (an average size)", id < 0)) {
                            mon_ids[side][s] = -1;
                        }
                        for (const auto& m : mons) {
                            if (ImGui::Selectable((m.label + "##" + std::to_string(m.asset.a)).c_str(), m.asset.a == id)) {
                                mon_ids[side][s] = m.asset.a;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                }
            }
            ui::end_props();
        }
    }
    end_fold();
    (void)ctx;
}

/* ---- test hooks -------------------------------------------------------------------------------------------------------------- */

bool ArenasTab::test_3d(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("arenas." + verb + ": " + why);
        return true;
    };
    if (verb == "ref") {
        ref_arena = arg == "none" ? -1 : std::clamp(std::atoi(arg.c_str()), 0, FKA_DONOR_LAST);
        ed.sel.clear();
        ed.marker_sel = -1;
        synced = ~0ull;
        frame_after_sync = true;
        sync_editor(ctx);
        return true;
    }
    if (verb == "overlay") { /* overlay:monsters|camera|lights=1|0 */
        size_t eq = arg.find('=');
        bool on = eq != std::string::npos && arg.substr(eq + 1) == "1";
        std::string k = arg.substr(0, eq);
        (k == "monsters" ? show_monsters : k == "camera" ? show_camera : show_lights) = on;
        synced = ~0ull;
        return k == "monsters" || k == "camera" || k == "lights" || fail("monsters|camera|lights=1|0");
    }
    if (verb == "camcell") { /* camcell:a,<col>,<row> | b,<i> | c,<i> */
        char kc = 0;
        int x = 0, y = 0;
        if (std::sscanf(arg.c_str(), "%c,%d,%d", &kc, &x, &y) < 2) {
            return fail("a,<col>,<row> or b,<i> or c,<i>");
        }
        cam_kind = kc == 'b' ? 1 : kc == 'c' ? 2 : 0;
        if (cam_kind == 0) {
            cam_col = std::clamp(x, 0, 9), cam_row = std::clamp(y, 0, 2);
        } else {
            cam_bc = std::clamp(x, 0, 4);
        }
        ed.marker_sel = -1;
        synced = ~0ull;
        sync_editor(ctx);
        return true;
    }
    if (verb == "look") {
        look = arg == "1";
        synced = ~0ull;
        sync_editor(ctx);
        return true;
    }
    if (verb == "monster") { /* monster:<side>,<slot>=<id|-1> */
        int side = 0, s = 0, id = -1;
        if (std::sscanf(arg.c_str(), "%d,%d=%d", &side, &s, &id) != 3 || side < 0 || side > 1 || s < 0 || s > 2) {
            return fail("<side>,<slot>=<id>");
        }
        mon_ids[side][s] = id;
        synced = ~0ull;
        sync_editor(ctx);
        return true;
    }
    if (verb == "expectmonsterpos") { /* <side>,<slot>=x,y,z */
        int side = 0, s = 0;
        float v[3];
        if (std::sscanf(arg.c_str(), "%d,%d=%f,%f,%f", &side, &s, &v[0], &v[1], &v[2]) != 5) {
            return fail("<side>,<slot>=x,y,z");
        }
        float p[3];
        mon_place(side, s, p);
        char b[64];
        std::snprintf(b, sizeof b, "%.2f,%.2f,%.2f", p[0], p[1], p[2]);
        return (std::fabs(p[0] - v[0]) < 0.01f && std::fabs(p[1] - v[1]) < 0.01f && std::fabs(p[2] - v[2]) < 0.01f) || fail(b);
    }
    if (verb == "expectmarker") { /* <kind>,<id>=x,y,z (1 light, 2 grid camera (id col*3+row), 3 B, 4 C, 5 monster, 6 centre) */
        int k = 0, id = 0;
        float v[3];
        if (std::sscanf(arg.c_str(), "%d,%d=%f,%f,%f", &k, &id, &v[0], &v[1], &v[2]) != 5) {
            return fail("<kind>,<id>=x,y,z");
        }
        sync_editor(ctx);
        for (const s3d::Marker& m : ed.markers) {
            if (m.kind == k && m.id == id) {
                char b[64];
                std::snprintf(b, sizeof b, "%.2f,%.2f,%.2f", m.pos[0], m.pos[1], m.pos[2]);
                return (std::fabs(m.pos[0] - v[0]) < 0.6f && std::fabs(m.pos[1] - v[1]) < 0.6f && std::fabs(m.pos[2] - v[2]) < 0.6f) || fail(b);
            }
        }
        return fail("no such marker");
    }
    if (verb == "logmember") { /* logs a member of the shown arena as the Members table shows it */
        const FkaArena* va = view_arena();
        if (va == nullptr) {
            return fail("no arena");
        }
        ctx.log(Level::Info, "New arenas: %s = %s.", arg.c_str(), mtext(va, arg).c_str());
        return true;
    }
    if (verb == "expectshown") { /* expectshown:<placement>=0|1 at the view's time of day */
        size_t eq = arg.find('=');
        int k = std::atoi(arg.c_str());
        sync_editor(ctx);
        if (k < 0 || k >= (int)ed.objs.size() || eq == std::string::npos) {
            return fail("<placement>=0|1");
        }
        return (int)ed.objs[(size_t)k].shown == std::atoi(arg.c_str() + eq + 1) || fail(ed.objs[(size_t)k].shown ? "1" : "0");
    }
    if (verb == "expectfog") { /* the view's fog: <type>,<#RRGGBBAA>,<start>,<end> */
        sync_editor(ctx);
        char b[96];
        std::snprintf(b, sizeof b, "%d,#%02X%02X%02X%02X,%.0f,%.0f", ed.env.fog_type, ed.env.fog_color[0], ed.env.fog_color[1], ed.env.fog_color[2], ed.env.fog_color[3],
                      ed.env.fog_start, ed.env.fog_end);
        return arg == b || fail(b);
    }
    if (verb == "expectlight") { /* expectlight:<l>=<type>,<#RRGGBBAA> (the view's time of day) */
        int l = std::atoi(arg.c_str());
        size_t eq = arg.find('=');
        sync_editor(ctx);
        if (l < 0 || l > 7 || eq == std::string::npos) {
            return fail("<l>=<type>,<#RRGGBBAA>");
        }
        const MvEnvLight& li = ed.env.light[l];
        char b[64];
        std::snprintf(b, sizeof b, "%d,#%02X%02X%02X%02X", li.type, li.color[0], li.color[1], li.color[2], li.color[3]);
        return arg.substr(eq + 1) == b || fail(b);
    }
    return false;
}

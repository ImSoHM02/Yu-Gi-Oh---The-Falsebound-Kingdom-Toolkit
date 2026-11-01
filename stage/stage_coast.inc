/* The Stages tab's automatic sand beach and bridges (stage/fkst_coast.h): the derived terrain the pieces, the minimap, the checks and the
 * terrain file are made from; the Stage page's settings; the beach brush of the Terrain tool; the bridges on the map, in 3D, in the
 * outliner and under Selected; their test verbs. Included by stage_tab.cpp after stage3d.inc. */

/* The painted stage with the automatic beach and the crossings; made again when the stage changes (while a stroke paints, at most four
 * times a second: finding the river's lines takes a while) and when the disc's bridge model becomes readable. */
void StagesTab::sync_coast()
{
    FkstVg* v = ctx_ != nullptr ? vgx(*ctx_) : nullptr;
    if (vg_ == nullptr && bmodel_state != 0) {
        bmodel_ = FkstBridgeModel{};
        bmodel_state = 0;
        der_ver = 0;
    }
    if (v != nullptr && bmodel_state == 0) {
        fkst_coast_bridge_model(v, &bmodel_);
        bmodel_state = 1;
        der_ver = 0;
    }
    if (der_ver == version) {
        return;
    }
    double now = ImGui::GetCurrentContext() != nullptr ? ImGui::GetTime() : 0.0;
    if (stroke && now - der_time < 0.25) {
        return;
    }
    der_time = now;
    der_ver = version;
    fkst_coast_derive(st.get(), bmodel_state ? &bmodel_ : nullptr, coast_.get());
    der_has = coast_->beach_cells > 0 || coast_->cross_cells > 0;
    if (der_has) {
        *der_ = *st;
        fkst_coast_apply(der_.get(), coast_.get());
    }
    der_stamp++;
    view_version = 0; /* the map, the checks and the tiles follow */
    check_version = 0;
    tiles_ver = 0;
}

const FkstStage* StagesTab::derived()
{
    sync_coast();
    return der_has ? der_.get() : st.get();
}

int StagesTab::bridges_standing() const
{
    int n = 0;
    for (int i = 0; i < coast_->nb; i++) {
        n += !coast_->b[i].off;
    }
    return n;
}

/* an edit of bridge k by hand (one undo step): its slot made when it has none */
bool StagesTab::bridge_edit(int k, const std::function<void(FkstBridgeEdit&)>& f, bool undo)
{
    sync_coast();
    if (k < 0 || k >= coast_->nb) {
        return false;
    }
    if (undo) {
        push_undo();
    }
    int slot = fkst_coast_edit_slot(st.get(), &coast_->b[k]);
    if (slot < 0) {
        if (ctx_ != nullptr) {
            ctx_->log(Level::Warn, "Stages: no room for more bridges changed by hand (%d).", FKST_BRIDGE_EDITS);
        }
        return false;
    }
    f(st->coast.edit[slot]);
    fkst_coast_tidy(st.get());
    bump();
    return true;
}

/* Carve river beds on the river cells the mod gets (the crossings under the bridges too) */
int StagesTab::carve_rivers()
{
    std::unique_ptr<FkstStage> d(new FkstStage(*derived()));
    int n = fkst_carve_rivers(d.get());
    std::memcpy(st->h, d->h, sizeof st->h);
    return n;
}

/* ---- the Stage page --------------------------------------------------------------------------------------------------------- */

void StagesTab::frame_coast(Context&)
{
    sync_coast();
    std::string sub;
    if (st->coast.beach || st->coast.bridges) {
        int nb = bridges_standing();
        sub = std::to_string(coast_->beach_cells) + " sand, " + std::to_string(nb) + (nb == 1 ? " bridge" : " bridges");
    }
    if (!begin_fold("Beaches and bridges", &fold_coast, sub.empty() ? nullptr : sub.c_str())) {
        end_fold();
        return;
    }
    if (ui::begin_props("##coast", 80)) {
        ui::prop_label("Sand beach");
        bool on = st->coast.beach != 0;
        if (ui::checkbox("Along every coast", &on,
                         "Wasteland cells along the sea, as the game's sea stages have them (stages 0, 3, 10: 2 to 3 cells deep). Field cells "
                         "become sand; other kinds you paint stay. Erase it where you like with the Terrain tool's beach brush.")) {
            push_undo();
            st->coast.beach = on ? 1 : 0;
            bump();
        }
        if (st->coast.beach) {
            ui::prop_label("Width");
            float w = st->coast.beach_w;
            if (ui::slider_float("##beachw", &w, FKST_BEACH_W_MIN, FKST_BEACH_W_MAX, "%.1f cells", ImGui::GetContentRegionAvail().x)) {
                st->coast.beach_w = std::round(w * 10.0f) / 10.0f;
                bump();
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("How far inland the sand reaches from the shoreline, on average; its inner edge wanders as the game's does. The game's "
                            "sea stages: 2.5 (stage 3's mean is 2.6).");
            }
            ui::prop_label("Plays as");
            if (coast_->beach_unavailable) {
                ui::status(ui::Status::Info, ("Stage " + std::to_string(st->tiles) + "'s tiles have no sand: no beach").c_str());
            } else {
                ui::text_fit(std::to_string(coast_->beach_cells) + " cells of wasteland: battles there are fought in arena 4");
            }
        }
        ui::prop_label("Bridges");
        bool br = st->coast.bridges != 0;
        if (ui::checkbox("Where roads cross rivers", &br,
                         "The game's own bridge (stage 14's, by reference) wherever a road you paint crosses a river: turned along the road, as long as "
                         "the river needs, with the river running on under it. Each one can be nudged or removed (Scene: Bridges).")) {
            push_undo();
            st->coast.bridges = br ? 1 : 0;
            bump();
        }
        if (st->coast.bridges) {
            ui::prop_label("Standing");
            int removed = coast_->nb - bridges_standing();
            std::string t = std::to_string(bridges_standing()) + (bridges_standing() == 1 ? " bridge" : " bridges");
            if (removed > 0) {
                t += ", " + std::to_string(removed) + " removed";
            }
            if (bmodel_state == 0 && coast_->nb > 0) {
                t += " (their size needs the disc)";
            }
            ui::text_fit(t);
        }
        ui::end_props();
    }
    end_fold();
}

/* ---- the Terrain tool's beach brush -------------------------------------------------------------------------------------------- */

void StagesTab::frame_beach_brush(Context&)
{
    if (!st->coast.beach) {
        beach_brush = 0;
        return;
    }
    if (ui::begin_props("##beachbrush", 80)) {
        ui::prop_label("Sand beach");
        static const char* const bb[] = { "Leave", "Erase", "Give back" };
        ui::segmented("##bb", &beach_brush, bb, 3);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Leave: the brush paints kinds. Erase: the brush takes the automatic sand off the cells under it (they keep the kind you "
                        "painted). Give back: the automatic sand comes back there.");
        }
        ui::end_props();
    }
}

/* ---- the map ----------------------------------------------------------------------------------------------------------------- */

/* each bridge standing: its deck's outline where it stands (on the picture: fixed colours) */
void StagesTab::draw_bridges_map(ImDrawList* dl)
{
    sync_coast();
    for (int i = 0; i < coast_->nb; i++) {
        const FkstBridge& b = coast_->b[i];
        if (b.off) {
            continue;
        }
        float len = (bmodel_.ok ? bmodel_.len * 2.0f : 180.0f) * b.scale * 0.5f, wd = (bmodel_.ok ? bmodel_.width * 2.0f : 100.0f) * 0.5f;
        float a = b.pyaw * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
        ImVec2 q[4];
        static const float k[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
        for (int j = 0; j < 4; j++) {
            float lx = k[j][0] * len, lz = k[j][1] * wd;
            q[j] = mapview::to_screen(mv, b.px + lx * c + lz * s, b.pz - lx * s + lz * c);
        }
        bool on = pick_kind == PICK_BRIDGE && pick_bridge == i;
        dl->AddQuadFilled(q[0], q[1], q[2], q[3], IM_COL32(150, 110, 70, 200));
        dl->AddQuad(q[0], q[1], q[2], q[3], IM_COL32(0, 0, 0, 200), 2.5f);
        dl->AddQuad(q[0], q[1], q[2], q[3], on ? IM_COL32(255, 220, 60, 255) : IM_COL32(255, 255, 255, 220), 1.2f);
    }
}

/* ---- 3D ------------------------------------------------------------------------------------------------------------------------ */

/* the bridges standing, after the props: the game's bridge where the stage entry puts it (map scale 2), pickable with Scenery and Props */
void StagesTab::coast_objects(Context& ctx)
{
    sync_coast();
    if (ref_stage >= 0 && refst != nullptr) {
        return;
    }
    for (int i = 0; i < coast_->nb; i++) {
        const FkstBridge& b = coast_->b[i];
        if (b.off || !bmodel_.ok) {
            continue;
        }
        s3d::Object o;
        s3d::Asset::parse(bmodel_.ref, o.asset);
        o.tag = st3d::kBridgeTag + i;
        o.name = "Bridge " + std::to_string(i + 1);
        float sc[3];
        fkst_coast_bridge_prop(&b, &bmodel_, o.pos, o.rot, sc);
        for (int k = 0; k < 3; k++) {
            o.scale[k] = sc[k] * 2.0f;
        }
        o.scale_unit = 2.0f;
        o.whole = false;
        o.scalable = false;
        o.move_axes = 5; /* on the ground: its height is the banks' */
        o.turn_axes = 2;
        o.fog = true;
        o.anim_set = 0;
        o.pivot[0] = bmodel_.c[0], o.pivot[1] = 0, o.pivot[2] = bmodel_.c[2];
        o.foot[0] = bmodel_.c[0], o.foot[1] = 0, o.foot[2] = bmodel_.c[2];
        o.selectable = mode == MODE_SCENERY || mode == MODE_PROPS;
        ed.objs.push_back(o);
    }
    (void)ctx;
}

/* a bridge moved or turned in the view: its nudge from the automatic place */
bool StagesTab::coast_edited(const s3d::Object& o)
{
    int i = o.tag - st3d::kBridgeTag;
    if (i < 0 || i >= coast_->nb || !bmodel_.ok) {
        return false;
    }
    const FkstBridge& b = coast_->b[i];
    float m[9];
    mv_euler_to_mtx(o.rot, m);
    float yaw = std::atan2(m[2], m[8]) * 180.0f / 3.14159265f;
    /* the middle: the origin plus the turned, scaled model middle (the scale holds the map's 2) */
    float lx = bmodel_.c[0] * o.scale[0], lz = bmodel_.c[2] * o.scale[2];
    float cx = o.pos[0] + m[0] * lx + m[2] * lz, cz = o.pos[2] + m[6] * lx + m[8] * lz;
    float dx = std::round((cx - b.x) * 10.0f) / 10.0f, dz = std::round((cz - b.z) * 10.0f) / 10.0f;
    float dyaw = std::round((yaw - b.yaw) * 10.0f) / 10.0f;
    while (dyaw > 180.0f) {
        dyaw -= 360.0f;
    }
    while (dyaw <= -180.0f) {
        dyaw += 360.0f;
    }
    float cur_dx = b.px - b.x, cur_dz = b.pz - b.z, cur_dy = b.pyaw - b.yaw;
    if (std::fabs(dx - cur_dx) < 0.05f && std::fabs(dz - cur_dz) < 0.05f && std::fabs(dyaw - cur_dy) < 0.05f) {
        return false;
    }
    return bridge_edit(i, [&](FkstBridgeEdit& e) { e.dx = dx, e.dz = dz, e.dyaw = dyaw; }, false);
}

/* ---- Selected -------------------------------------------------------------------------------------------------------------------- */

void StagesTab::frame_selected_bridge(Context&)
{
    sync_coast();
    if (pick_bridge < 0 || pick_bridge >= coast_->nb) {
        ui::empty_state("Nothing selected", "Click a bridge under Bridges in the Scene list, or in the 3D view with the Scenery or Props tool.");
        return;
    }
    const FkstBridge b = coast_->b[pick_bridge];
    std::string sub = "bridge " + std::to_string(pick_bridge + 1) + (b.off ? ", removed" : "");
    if (begin_fold("Selected", &fold_selected, sub.c_str())) {
        if (ui::begin_props("##bridge", 80)) {
            ui::prop_label("Model");
            ui::text_mono("%s", FKST_BRIDGE_ASSET);
            ImGui::SameLine();
            ui::text_dim("the game's bridge");
            ui::prop("Crossing", "cell %d, %d", b.cx, b.cz);
            ui::prop("River", "%.0f units wide, %.0f degrees from square", b.river_w, b.angle);
            ui::prop("Length", "%.2f times the game's (%.0f units)", b.scale, (bmodel_.ok ? bmodel_.len * 2.0f : 180.0f) * b.scale);
            ui::prop("Height", "%.1f (the banks')", b.y);
            ui::prop_label("Nudge x, z");
            float d[2] = { b.px - b.x, b.pz - b.z };
            if (ui::drag_floatn("##bnudge", d, 2, 1.0f, -320.0f, 320.0f, "%.0f", ImGui::GetContentRegionAvail().x)) {
                bridge_edit(pick_bridge, [&](FkstBridgeEdit& e) { e.dx = std::round(d[0]), e.dz = std::round(d[1]); }, false);
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("World units on x and z from where the crossing puts it; the nudge stays with the crossing as you paint");
            }
            ui::prop_label("Turn");
            float t = b.pyaw - b.yaw;
            if (ui::drag_float("##bturn", &t, 0.5f, -90.0f, 90.0f, "%.1f deg", ImGui::GetContentRegionAvail().x)) {
                bridge_edit(pick_bridge, [&](FkstBridgeEdit& e) { e.dyaw = std::round(t * 10.0f) / 10.0f; }, false);
            }
            if (ImGui::IsItemActivated()) {
                push_undo();
            }
            ui::end_props();
        }
        if (b.warn & (FKST_BRIDGE_TOO_WIDE | FKST_BRIDGE_WIDE | FKST_BRIDGE_ANGLED)) {
            ui::status(ui::Status::Warn, (b.warn & FKST_BRIDGE_TOO_WIDE) ? "Too short for this river: see Checks"
                                            : (b.warn & FKST_BRIDGE_WIDE)    ? "Stretched past the game's longest: see Checks"
                                                                             : "Crosses at an angle: see Checks");
        }
        if (ui::button(b.off ? "Put back" : "Remove", 0, nullptr, b.off ? "Stand the bridge here again" : "No bridge at this crossing (the river still runs on)")) {
            bool off = !b.off;
            bridge_edit(pick_bridge, [&](FkstBridgeEdit& e) { e.off = off ? 1 : 0; }, true);
        }
        ImGui::SameLine();
        if (ui::button("Reset", 0, nullptr, "Back where the crossing puts it", b.px != b.x || b.pz != b.z || b.pyaw != b.yaw)) {
            bridge_edit(pick_bridge, [&](FkstBridgeEdit& e) { e.dx = e.dz = e.dyaw = 0; }, true);
        }
    }
    end_fold();
}

/* ---- test verbs -------------------------------------------------------------------------------------------------------------------- */

bool StagesTab::coast_test(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("stages." + verb + ": " + why);
        return true;
    };
    auto range = [&](int n, const std::string& a) {
        int lo = 0, hi = 1 << 30;
        if (std::sscanf(a.c_str(), "%d,%d", &lo, &hi) == 1) {
            hi = lo;
        }
        return n >= lo && n <= hi;
    };
    if (verb == "beach") { /* on|off */
        push_undo();
        st->coast.beach = arg == "on" ? 1 : 0;
        bump();
        return true;
    }
    if (verb == "beachwidth") { /* <cells> */
        push_undo();
        st->coast.beach_w = std::clamp((float)std::atof(arg.c_str()), FKST_BEACH_W_MIN, FKST_BEACH_W_MAX);
        bump();
        return true;
    }
    if (verb == "bridges") { /* on|off */
        push_undo();
        st->coast.bridges = arg == "on" ? 1 : 0;
        bump();
        return true;
    }
    if (verb == "beachbrush") { /* leave|erase|back */
        beach_brush = arg == "erase" ? 1 : arg == "back" ? 2 : 0;
        return true;
    }
    if (verb == "bridgeoff" || verb == "bridgeon") { /* <n> (1-based) */
        int k = std::atoi(arg.c_str()) - 1;
        return bridge_edit(k, [&](FkstBridgeEdit& e) { e.off = verb == "bridgeoff" ? 1 : 0; }, true) || fail("no bridge " + arg);
    }
    if (verb == "bridgenudge") { /* <n>:<dx>,<dz>[,<dyaw>] */
        int k = 0;
        float dx = 0, dz = 0, dy = 0;
        if (std::sscanf(arg.c_str(), "%d:%f,%f,%f", &k, &dx, &dz, &dy) < 3) {
            return fail("n:dx,dz[,dyaw]");
        }
        return bridge_edit(k - 1, [&](FkstBridgeEdit& e) { e.dx = dx, e.dz = dz, e.dyaw = dy; }, true) || fail("no bridge " + std::to_string(k));
    }
    if (verb == "selectbridge") { /* <n> */
        pick(PICK_BRIDGE, std::atoi(arg.c_str()) - 1, true);
        return true;
    }
    if (verb == "logcoast") {
        sync_coast();
        ctx.log(Level::Info, "[test-ui] coast: beach %d (width %.1f), bridges %d; %d beach cells, %d crossing cells, %d bridges (%d standing), model %s",
                st->coast.beach, st->coast.beach_w, st->coast.bridges, coast_->beach_cells, coast_->cross_cells, coast_->nb, bridges_standing(),
                bmodel_.ok ? "read" : bmodel_.why);
        for (int i = 0; i < coast_->nb; i++) {
            const FkstBridge& b = coast_->b[i];
            ctx.log(Level::Info, "[test-ui] bridge %d: at %.1f, %.1f (y %.2f) turn %.1f scale %.3f, river %.0f wide, %.0f degrees from square, cell %d, %d, %d cells%s%s",
                    i + 1, b.px, b.pz, b.y, b.pyaw, b.scale, b.river_w, b.angle, b.cx, b.cz, b.cells, b.off ? ", removed" : "",
                    b.warn ? ", warned" : "");
        }
        return true;
    }
    if (verb == "expectbeach") { /* <min>[,<max>]: cells the beach makes sand */
        sync_coast();
        return range(coast_->beach_cells, arg) || fail(std::to_string(coast_->beach_cells) + " cells");
    }
    if (verb == "expectcrossing") { /* <min>[,<max>]: road cells made river under the bridges */
        sync_coast();
        return range(coast_->cross_cells, arg) || fail(std::to_string(coast_->cross_cells) + " cells");
    }
    if (verb == "expectbridges") { /* <min>[,<max>]: bridges standing */
        sync_coast();
        return range(bridges_standing(), arg) || fail(std::to_string(bridges_standing()) + " standing");
    }
    if (verb == "expectbridge") { /* <n>:<x>,<z>,<turn>,<scale>[,<tolerance>]: where bridge n stands */
        sync_coast();
        int k = 0;
        float x = 0, z = 0, t = 0, s = 0, tol = 16.0f;
        if (std::sscanf(arg.c_str(), "%d:%f,%f,%f,%f,%f", &k, &x, &z, &t, &s, &tol) < 5) {
            return fail("n:x,z,turn,scale[,tolerance]");
        }
        if (k < 1 || k > coast_->nb) {
            return fail("no bridge " + std::to_string(k));
        }
        const FkstBridge& b = coast_->b[k - 1];
        float dt = std::fabs(b.pyaw - t);
        dt = std::min(dt, std::fabs(180.0f - dt));
        bool ok = std::hypot(b.px - x, b.pz - z) <= tol && dt <= 8.0f && std::fabs(b.scale - s) <= 0.15f;
        char got[160];
        std::snprintf(got, sizeof got, "at %.1f, %.1f turn %.1f scale %.3f", b.px, b.pz, b.pyaw, b.scale);
        return ok || fail(got);
    }
    if (verb == "expectpick" && arg.rfind("bridge", 0) == 0) { /* bridge[:<n>] */
        int k = arg.size() > 7 ? std::atoi(arg.c_str() + 7) - 1 : -1;
        return (pick_kind == PICK_BRIDGE && (k < 0 || pick_bridge == k)) || fail("the pick is not that bridge");
    }
    return false;
}

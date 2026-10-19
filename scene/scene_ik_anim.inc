/*
 * The Scene tab, stage 2: IK chains (sc_ik.h) and animated captures (sc_animenc.h). Methods of SceneTab, included by scene_tab.cpp
 * inside its namespace.
 */

/* ---- IK ------------------------------------------------------------------------------------------------------------------------ */

IkPoseFn SceneTab::pose_fn(SceneObject& o)
{
    return [&o](const std::vector<MvJointEdit>& edits, std::vector<float>& w) {
        int n = mv_model_joint_count(o.model);
        float rot[3] = { o.rot[0], o.rot[1], o.rot[2] }, sc[3] = { o.scale, o.scale, o.scale };

        mv_model_set_transform(o.model, o.pos, rot, sc);
        mv_model_apply_pose(o.model, o.set, o.frame, edits.empty() ? nullptr : edits.data());
        w.resize((size_t)n * 16);
        return n > 0 && mv_model_joint_worlds(o.model, w.data()) != 0;
    };
}

IkResult SceneTab::solve_chain(SceneObject& o, IkChain& c)
{
    IkResult r = ik_solve(o.model, o.edits, c, pose_fn(o));
    dirty = true;
    return r;
}

/* Pinned chains: solved again when their end has left the target (the body or another limb moved). True when anything changed. */
bool SceneTab::pin_solves(SceneObject& o)
{
    bool any = false;
    std::vector<float> w;

    for (IkChain& c : o.ik) {
        if (!c.pinned || c.end < 0 || c.root < 0) {
            continue;
        }
        int n = mv_model_joint_count(o.model);
        w.resize((size_t)n * 16);
        if (c.end >= n || !mv_model_joint_worlds(o.model, w.data())) {
            continue;
        }
        const float* e = &w[(size_t)c.end * 16 + 12];
        float d = std::sqrt((e[0] - c.target[0]) * (e[0] - c.target[0]) + (e[1] - c.target[1]) * (e[1] - c.target[1]) + (e[2] - c.target[2]) * (e[2] - c.target[2]));
        float reach = 0;
        std::vector<int> ch = ik_chain(o.model, c.root, c.end);
        for (size_t i = 1; i < ch.size(); i++) {
            const float* a = &w[(size_t)ch[i - 1] * 16 + 12];
            const float* b = &w[(size_t)ch[i] * 16 + 12];
            reach += std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        }
        if (d <= std::max(reach * 2e-3f, 1e-4f)) {
            continue;
        }
        std::vector<MvJointEdit> before = o.edits;
        ik_solve(o.model, o.edits, c, pose_fn(o));
        any = any || before.size() != o.edits.size() || std::memcmp(before.data(), o.edits.data(), before.size() * sizeof(MvJointEdit)) != 0;
    }
    return any;
}

/* A chain ending at `end`, its root two bones up, its target where the end is now, its pole on the side the middle joint bends to. */
bool SceneTab::add_chain(SceneObject& o, int end)
{
    std::vector<float> w;

    if (o.model == nullptr || end < 0 || end >= mv_model_joint_count(o.model) || !pose_fn(o)(o.edits, w)) {
        return false;
    }
    IkChain c;
    c.end = end;
    c.root = ik_suggest_root(o.model, end, 2, w);
    if (c.root < 0) {
        return false;
    }
    std::memcpy(c.target, &w[(size_t)end * 16 + 12], sizeof(c.target));
    ik_default_pole(o.model, c, w, vp.eye, c.pole);
    o.ik.push_back(c);
    o.ik_sel = (int)o.ik.size() - 1;
    dirty = true;
    return true;
}

void SceneTab::ik_ui(SceneObject& o)
{
    const ui::Palette& p = ui::pal();

    if (sel_joint >= 0 && sel_joint < mv_model_joint_count(o.model)) {
        char b[80];
        std::snprintf(b, sizeof(b), "New chain ending at joint %d", sel_joint);
        if (ui::button(b, 0, nullptr, "An IK chain from a joint above to the selected hand or foot")) {
            if (!add_chain(o, sel_joint)) {
                ik_last = IkResult{};
                ik_last.note = "joint " + std::to_string(sel_joint) + " has no joint above it the IK can turn";
            }
        }
    } else {
        ui::rich("Select the hand or foot joint, then make a chain for it.", 0, ui::Font::Caption, p.dim);
    }
    if (!o.ik.empty()) {
        float row_h = ImGui::GetTextLineHeightWithSpacing();
        float h = std::round(std::min(ui::px(110), row_h * (float)o.ik.size() + ui::px(4)));
        if (ui::begin_well("##ikchains", ImVec2(0, h))) {
            for (size_t i = 0; i < o.ik.size(); i++) {
                const IkChain& c = o.ik[i];
                char l[96];
                std::snprintf(l, sizeof(l), "Joint %d from joint %d, %s%s##ik%zu", c.end, c.root, c.solver == IK_CCD ? "joint by joint" : "two bones",
                              c.pinned ? ", pinned" : "", i);
                if (ImGui::Selectable(l, (int)i == o.ik_sel)) {
                    o.ik_sel = (int)i;
                }
            }
        }
        ui::end_well();
    }
    if (o.ik_sel < 0 || o.ik_sel >= (int)o.ik.size()) {
        return;
    }
    IkChain& c = o.ik[(size_t)o.ik_sel];
    bool solve = false;

    if (ui::begin_props("##ik", 64)) {
        /* the root: any joint above the end */
        std::vector<int> anc = ik_ancestors(o.model, c.end);
        char prev[48];
        std::snprintf(prev, sizeof(prev), "Joint %d (%d up)", c.root, (int)(ik_chain(o.model, c.root, c.end).size() - 1));
        ui::prop_label("Root");
        if (ui::begin_combo("##root", prev, ImGui::GetContentRegionAvail().x)) {
            for (size_t k = 0; k < anc.size(); k++) {
                char l[48];
                std::snprintf(l, sizeof(l), "Joint %d (%zu up)%s", anc[k], k + 1, ik_joint_fixed(o.model, anc[k]) ? ", game IK" : "");
                if (ImGui::Selectable(l, anc[k] == c.root)) {
                    c.root = anc[k];
                    solve = true;
                }
            }
            ImGui::EndCombo();
        }
        static const char* const solvers[2] = { "Two bones (bends at the elbow or knee)", "Joint by joint (longer chains, tails)" };
        static const char* const short_solvers[2] = { "Two bones", "Joint by joint" };
        ui::prop_label("Solver");
        if (ui::begin_combo("##solver", short_solvers[std::clamp(c.solver, 0, 1)], ImGui::GetContentRegionAvail().x)) {
            for (int i = 0; i < 2; i++) {
                if (ImGui::Selectable(solvers[i], c.solver == i)) {
                    c.solver = i;
                    solve = true;
                }
            }
            ImGui::EndCombo();
        }
        ui::prop_label("Target");
        ImGui::SetNextItemWidth(-FLT_MIN);
        solve |= ImGui::DragFloat3("##target", c.target, 0.1f, -100000.0f, 100000.0f, "%.2f");
        if (c.solver == IK_TWO_BONE) {
            ui::prop_label("Bend to");
            ImGui::SetNextItemWidth(-FLT_MIN);
            solve |= ImGui::DragFloat3("##pole", c.pole, 0.1f, -100000.0f, 100000.0f, "%.2f");
        }
        ui::prop_label("");
        if (ui::checkbox("Pinned", &c.pinned, "The chain keeps its end on the target when the model or another limb moves")) {
            dirty = true;
            solve = c.pinned;
        }
        ui::end_props();
    }
    if (c.solver == IK_TWO_BONE) {
        if (ui::button("Bend as now", ui::Button_Small, nullptr, "Put the bend point where the limb bends now")) {
            std::vector<float> w;
            pose_fn(o)(o.edits, w);
            ik_default_pole(o.model, c, w, vp.eye, c.pole);
        }
        ImGui::SameLine(0, ui::px(4));
    }
    if (ui::button("Target to the joint", ui::Button_Small, nullptr, "Move the target onto the chain's end")) {
        std::vector<float> w;
        if (pose_fn(o)(o.edits, w)) {
            std::memcpy(c.target, &w[(size_t)c.end * 16 + 12], sizeof(c.target));
        }
    }
    ImGui::SameLine(0, ui::px(4));
    if (ui::button("Solve", ui::Button_Small)) {
        solve = true;
    }
    ImGui::SameLine(0, ui::px(4));
    if (ui::button("Delete chain", ui::Button_Small)) {
        o.ik.erase(o.ik.begin() + o.ik_sel);
        o.ik_sel = std::min(o.ik_sel, (int)o.ik.size() - 1);
        dirty = true;
        return;
    }
    if (solve) {
        ik_last = solve_chain(o, c);
    }
    if (!ik_last.note.empty() || ik_last.reach > 0) {
        char b[300];
        std::snprintf(b, sizeof(b), "%s%.2f from the target (reach %.1f)%s%s", ik_last.out_of_reach ? "Out of reach: " : "", ik_last.error, ik_last.reach,
                      ik_last.note.empty() ? "" : "; ", ik_last.note.c_str());
        if (ik_last.out_of_reach) {
            ui::icon(ui::Icon::Warning, p.warn);
            ImGui::SameLine(0, ui::px(5));
            ui::rich(b, 0, ui::Font::Caption, p.warn);
        } else {
            ui::rich(b, 0, ui::Font::Caption, p.dim);
        }
    }
    ui::rich("Drag the square in the view (on a plane facing the camera); the circle is the bend point. Pinned chains keep their end on the "
             "target when the model or another limb moves. The result is ordinary joint turns: fine-tune them with the rings. Joints marked "
             "game IK follow the game's own IK and are left alone.",
             0, ui::Font::Caption, p.dim);
}

/* The target square: a drag moves it on the plane through it that faces the camera, and the chain follows. */
bool SceneTab::ik_input()
{
    ImGuiIO& io = ImGui::GetIO();
    SceneObject* o = cur();

    if (o == nullptr || o->model == nullptr || o->ik_sel < 0 || o->ik_sel >= (int)o->ik.size()) {
        ik_drag = false;
        return false;
    }
    IkChain& c = o->ik[(size_t)o->ik_sel];
    if (!ik_drag) {
        float tx, ty;
        bool inside = mpos().x >= vp.vx && mpos().y >= vp.vy && mpos().x < vp.vx + vp.vw && mpos().y < vp.vy + vp.vh;
        if (mcaptured() || !inside || cam_drag || !mclicked() || !vp.project(c.target, tx, ty) ||
            std::fabs(mpos().x - tx) > 9.0f || std::fabs(mpos().y - ty) > 9.0f) {
            return false;
        }
        ik_drag = true;
        return true;
    }
    if (!mdown()) {
        ik_drag = false;
        return true;
    }
    /* the ray under the mouse, the camera's axes from the view matrix rows */
    float nx = ((mpos().x - vp.vx) / vp.vw) * 2.0f - 1.0f, ny = 1.0f - ((mpos().y - vp.vy) / vp.vh) * 2.0f;
    float dv[3] = { nx / vp.p00, ny / vp.p11, -1.0f }, dir[3], n[3] = { vp.V[8], vp.V[9], vp.V[10] };
    for (int k = 0; k < 3; k++) {
        dir[k] = vp.V[0 + k] * dv[0] + vp.V[4 + k] * dv[1] + vp.V[8 + k] * dv[2];
    }
    float den = dir[0] * n[0] + dir[1] * n[1] + dir[2] * n[2];
    float num = (c.target[0] - vp.eye[0]) * n[0] + (c.target[1] - vp.eye[1]) * n[1] + (c.target[2] - vp.eye[2]) * n[2];
    if (std::fabs(den) > 1e-9f && num / den > 0) {
        float t = num / den;
        for (int k = 0; k < 3; k++) {
            c.target[k] = vp.eye[k] + dir[k] * t;
        }
        ik_last = solve_chain(*o, c);
        update_worlds();
        ctrace("[ik] drag mouse %.1f,%.1f target %.2f %.2f %.2f error %.3f", mpos().x, mpos().y, c.target[0], c.target[1], c.target[2], ik_last.error);
    }
    return true;
}

/* ---- animated captures ------------------------------------------------------------------------------------------------------ */

/* The number of frames the settings give (0 and a reason when they give none). */
int SceneTab::anim_plan(std::string& why) const
{
    const SceneObject* o = cur();
    int fps = S.anim_fps == 60 ? 60 : 30;

    if (S.anim_play && o != nullptr && o->model != nullptr && o->set >= 0) {
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(o->model, lens);
        float len = (float)lens[o->set];
        float end = S.anim_end < 0 ? len : std::min(S.anim_end, len);
        float start = std::max(0.0f, std::min(S.anim_start, end));
        int n = (int)std::floor((end - start) * (float)fps / 30.0f + 1e-3f) + (S.anim_loop ? 0 : 1);
        if (n < 1) {
            why = "the range has no frames";
            return 0;
        }
        return n;
    }
    if (S.turn_deg != 0.0f || S.anim_scene) {
        return std::max(1, S.turn_frames);
    }
    why = "nothing moves: play the selected model's set, play the whole scene or turn the camera";
    return 0;
}

void SceneTab::anim_apply_frame(int k)
{
    const SceneObject* sel_o = cur();
    float tf = (float)k * 30.0f / (float)(S.anim_fps == 60 ? 60 : 30);

    for (size_t i = 0; i < objs.size(); i++) {
        SceneObject& o = objs[i];
        if (o.model == nullptr || o.set < 0) {
            continue;
        }
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(o.model, lens);
        float len = (float)lens[o.set];
        if (len <= 0) {
            continue;
        }
        if (&o == sel_o && S.anim_play) {
            o.frame = std::min(len, std::max(0.0f, S.anim_start) + tf);
        } else if (S.anim_scene && i < anim_saved.frames.size()) {
            o.frame = std::fmod(anim_saved.frames[i] + tf * o.speed, len);
        }
        o.playing = false;
    }
    if (S.turn_deg != 0.0f) {
        int n = std::max(1, cap.nframes - (S.anim_loop ? 0 : 1));
        S.yaw = anim_saved.yaw + S.turn_deg * kPi / 180.0f * (float)k / (float)n;
    }
    if (S.animate_scenery) {
        scenery_time = anim_saved.scenery_time + tf;
    }
    update_poses(0);
}

void SceneTab::anim_restore()
{
    for (size_t i = 0; i < objs.size() && i < anim_saved.frames.size(); i++) {
        objs[i].frame = anim_saved.frames[i];
        objs[i].playing = anim_saved.playing[i];
    }
    S.yaw = anim_saved.yaw;
    scenery_time = anim_saved.scenery_time;
    update_poses(0);
}

bool SceneTab::start_anim(Context& ctx, const std::string& path, int w, int h, bool transparent, bool cli)
{
    std::string why;
    int n = anim_plan(why);

    if (n <= 0) {
        ctx.log(Level::Error, "[scene] animated capture refused: %s", why.c_str());
        return false;
    }
    if ((long long)w * h > 3840LL * 2160LL) {
        ctx.log(Level::Error, "[scene] animated capture refused: %dx%d is larger than 3840x2160 in all (each frame is kept until it is written)", w, h);
        return false;
    }
    if (cap.running || write_running) {
        ctx.log(Level::Warn, "[scene] a capture is already running");
        return false;
    }
    AnimWriterSpec ws;
    ws.format = S.anim_format;
    ws.path = path;
    ws.w = w;
    ws.h = h;
    ws.frames = n;
    ws.fps = S.anim_fps == 60 ? 60 : 30;
    ws.gif_transparent = transparent && S.gif_transparent;
    for (int k = 0; k < 3; k++) {
        ws.gif_bg[k] = (uint8_t)std::max(0, std::min(255, (int)std::lround(S.gif_bg[k] * 255.0f)));
    }
    std::string err;
    std::unique_ptr<AnimWriter> wr = anim_writer_open(ws, err);
    if (!wr) {
        ctx.log(Level::Error, "[scene] animated capture: %s", err.c_str());
        return false;
    }
    if (!start_capture(ctx, path, w, h, transparent, cli)) {
        wr->abort();
        return false;
    }
    anim_saved = AnimSaved{};
    for (const SceneObject& o : objs) {
        anim_saved.frames.push_back(o.frame);
        anim_saved.playing.push_back(o.playing);
    }
    anim_saved.yaw = S.yaw;
    anim_saved.scenery_time = scenery_time;
    cap.anim = true;
    cap.nframes = n;
    cap.frame = 0;
    cap.cancel_at = anim_cancel_at;
    cap.writer = std::move(wr);
    cap.t0 = ImGui::GetTime();
    anim_apply_frame(0);
    static const char* const fmts[3] = { "APNG", "GIF", "PNG frames" };
    ctx.log(Level::Info, "[scene] animated capture: %d frames at %d fps, %dx%d, %s%s", n, ws.fps, w, h, fmts[S.anim_format],
            transparent ? ", transparent background" : "");
    return true;
}

void SceneTab::anim_dialog(Context& ctx)
{
    static const char* const ext[3] = { "png", "gif", "png" };
    static const char* const names[3] = { "Animated PNG", "GIF", "PNG frames (name_0000.png, ...)" };
    int w = S.cap_window ? cap.req_w : S.cap_w, h = S.cap_window ? cap.req_h : S.cap_h;
    bool t = S.cap_transparent;
    int f = S.anim_format;

    ctx.save_file_dialog("scene_anim", "Save the animation as", { { names[f], ext[f] } }, ctx.setting("scene_capture_dir"),
                         [this, w, h, t, f](Context& c, const std::string& p) {
                             std::string path = p;
                             if (u8path(path).extension().empty()) {
                                 path += f == ANIM_GIF ? ".gif" : ".png";
                             }
                             c.set_setting("scene_capture_dir", path_u8(u8path(path).parent_path()));
                             start_anim(c, path, w, h, t, false);
                         });
}

void SceneTab::anim_ui(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    static const char* const fmts[3] = { "Animated PNG (APNG)", "GIF", "PNG frames" };
    static const char* const fpss[2] = { "30 fps (the game's rate)", "60 fps (in-between poses)" };
    const SceneObject* o = cur();

    if (ui::begin_props("##animcap", 72)) {
        ui::prop_label("Format");
        if (ui::begin_combo("##fmt", fmts[std::clamp(S.anim_format, 0, 2)], ImGui::GetContentRegionAvail().x)) {
            for (int i = 0; i < 3; i++) {
                if (ImGui::Selectable(fmts[i], S.anim_format == i)) {
                    S.anim_format = i;
                }
            }
            ImGui::EndCombo();
        }
        int fps_i = S.anim_fps == 60 ? 1 : 0;
        ui::prop_label("Rate");
        if (ui::begin_combo("##rate", fpss[fps_i], ImGui::GetContentRegionAvail().x)) {
            for (int i = 0; i < 2; i++) {
                if (ImGui::Selectable(fpss[i], fps_i == i)) {
                    S.anim_fps = i ? 60 : 30;
                }
            }
            ImGui::EndCombo();
        }
        ui::prop_label("");
        ui::checkbox("Play the selected model's set", &S.anim_play);
        if (S.anim_play && o != nullptr && o->model != nullptr && o->set >= 0) {
            int lens[MV_MAX_SETS];
            mv_model_anim_lengths(o->model, lens);
            float range[2] = { S.anim_start, S.anim_end < 0 ? (float)lens[o->set] : S.anim_end };
            ui::prop_label("Frames");
            float bw = ui::button_width("Whole set", ui::Button_Small);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - ui::px(6));
            if (ImGui::DragFloat2("##range", range, 0.5f, 0.0f, (float)lens[o->set], "%.1f")) {
                S.anim_start = std::max(0.0f, range[0]);
                S.anim_end = range[1] >= (float)lens[o->set] ? -1.0f : std::max(S.anim_start, range[1]);
            }
            ImGui::SameLine(0, ui::px(6));
            if (ui::button("Whole set", ui::Button_Small)) {
                S.anim_start = 0;
                S.anim_end = -1;
            }
        } else if (S.anim_play) {
            ui::prop_label("");
            ui::rich("The selected model shows its rest pose: pick an animation set to play.", 0, ui::Font::Caption, p.dim);
        }
        ui::prop_label("");
        ui::checkbox("The other models play too", &S.anim_scene);
        ui::prop_label("Turntable");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::DragFloat("##turn", &S.turn_deg, 1.0f, -3600.0f, 3600.0f, "%.0f degrees");
        if (!(S.anim_play && o != nullptr && o->set >= 0)) {
            ui::prop_label("Length");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::DragInt("##len", &S.turn_frames, 1.0f, 1, 3600, "%d frames");
        }
        ui::prop_label("");
        ui::checkbox("Loop", &S.anim_loop, "Leave out the last frame, which repeats the first");
        if (S.anim_format == ANIM_GIF && S.cap_transparent) {
            ui::prop_label("");
            ui::checkbox("GIF: see-through background (1 bit)", &S.gif_transparent);
            if (!S.gif_transparent) {
                ui::prop_label("Over");
                ImGui::ColorEdit3("##gifbg", S.gif_bg, ImGuiColorEditFlags_NoInputs);
            }
        }
        ui::end_props();
    }
    std::string why;
    int n = anim_plan(why);
    int w = S.cap_window ? cap.req_w : S.cap_w, h = S.cap_window ? cap.req_h : S.cap_h;
    if (n > 0) {
        double raw = (double)w * h * 4 * n;
        double est = raw * (S.anim_format == ANIM_GIF ? 0.12 : 0.3);
        int tiles = ((w + 719) / 720) * ((h + 719) / 720) * (S.cap_transparent ? 2 : 1);
        char b[200];
        std::snprintf(b, sizeof(b), "%d frames of %dx%d (%.1f s), about %.0f MB, roughly %.0f s to make", n, w, h, n / (double)(S.anim_fps == 60 ? 60 : 30),
                      est / 1048576.0, n * tiles * 3.0 / 60.0);
        ui::rich(b, 0, ui::Font::Caption, p.dim);
        if ((long long)w * h > 3840LL * 2160LL) {
            ui::status(ui::Status::Warn, "Larger than 3840x2160 in all: refused for animations");
        } else if (est > 1024.0 * 1048576.0) {
            ui::status(ui::Status::Warn, "That is a big file");
        }
    } else {
        ui::rich(why, 0, ui::Font::Caption, p.dim);
    }
    if (ui::button("Capture animation" TK_ELLIPSIS, 0, nullptr, "Save the animation as a file", !(cap.running || write_running || objs.empty() || n <= 0))) {
        anim_dialog(ctx);
    }
    if (cap.running && cap.anim) {
        ImGui::SameLine(0, ui::px(6));
        if (ui::button("Cancel")) {
            cap.cancel = true;
        }
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, p.accent);
        ImGui::ProgressBar((float)cap.frame / (float)std::max(1, cap.nframes), ImVec2(-FLT_MIN, 0),
                           (std::to_string(cap.frame) + " of " + std::to_string(cap.nframes) + " frames").c_str());
        ImGui::PopStyleColor();
    }
}

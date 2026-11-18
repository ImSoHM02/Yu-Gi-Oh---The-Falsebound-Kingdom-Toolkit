/*
 * The 3D editor's test hooks (DEVELOPING.md "Test hooks", the `3d.` verbs a place tab passes on). Drags and clicks in the view go through the
 * editor's own input code with a stand-in mouse, one step per frame (the platform layer would put the real pointer into ImGui every
 * frame while the window has the focus).
 */
#include "s3d_editor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tk::s3d {

namespace {

bool parse3(const std::string& s, float v[3])
{
    return std::sscanf(s.c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) == 3;
}

bool near3(const float* a, const float* b, float tol)
{
    return std::fabs(a[0] - b[0]) <= tol && std::fabs(a[1] - b[1]) <= tol && std::fabs(a[2] - b[2]) <= tol;
}

/* "<i>:<rest>" */
int index_arg(const std::string& a, std::string& rest)
{
    size_t c = a.find(':');
    rest = c == std::string::npos ? std::string() : a.substr(c + 1);
    return std::atoi(a.substr(0, c).c_str());
}

std::string fmt3(const float* v)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.2f,%.2f,%.2f", v[0], v[1], v[2]);
    return b;
}

} // namespace

bool Editor::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    ctx_ = &ctx;
    auto fail = [&](const std::string& why) {
        ctx.test_fail("3d." + verb + ": " + why);
        return true;
    };
    auto obj = [&](int i) -> Object* { return i >= 0 && i < (int)objs.size() ? &objs[(size_t)i] : nullptr; };
    std::string rest;

    /* ---- selection, tools, settings ---- */
    if (verb == "select") {
        sel.clear();
        marker_sel = -1;
        if (arg != "none") {
            for (size_t p = 0; p < arg.size();) {
                size_t c = arg.find(',', p);
                int i = std::atoi(arg.substr(p, c - p).c_str());
                if (obj(i) == nullptr) {
                    return fail("no object " + std::to_string(i));
                }
                sel.push_back(i);
                p = c == std::string::npos ? arg.size() : c + 1;
            }
        }
        return true;
    }
    if (verb == "selecttag") {
        for (int i = 0; i < (int)objs.size(); i++) {
            if (objs[(size_t)i].tag == std::atoi(arg.c_str())) {
                select_only(i);
                return true;
            }
        }
        return fail("no object with tag " + arg);
    }
    if (verb == "selectmarker") { /* <index> or <kind>,<id> */
        int k = 0, id = 0;
        sel.clear();
        if (std::sscanf(arg.c_str(), "%d,%d", &k, &id) == 2) {
            for (int i = 0; i < (int)markers.size(); i++) {
                if (markers[(size_t)i].kind == k && markers[(size_t)i].id == id) {
                    marker_sel = i;
                    return true;
                }
            }
            return fail("no marker " + arg);
        }
        marker_sel = std::atoi(arg.c_str());
        return (marker_sel >= 0 && marker_sel < (int)markers.size()) || fail("no marker " + arg);
    }
    if (verb == "tool") {
        static const char* const n[] = { "select", "move", "turn", "scale" };
        for (int i = 0; i < 4; i++) {
            if (arg == n[i]) {
                tool = i;
                return true;
            }
        }
        return fail("select|move|turn|scale");
    }
    if (verb == "time") {
        time = std::clamp(std::atoi(arg.c_str()), 0, 2);
        return true;
    }
    if (verb == "snap") { /* snap:grid=1 */
        size_t eq = arg.find('=');
        bool on = eq != std::string::npos && arg.substr(eq + 1) == "1";
        std::string k = arg.substr(0, eq);
        if (k == "grid") {
            snap_grid = on;
        } else if (k == "ground") {
            snap_ground = on;
        } else if (k == "angle") {
            snap_angle = on;
        } else {
            return fail("grid|ground|angle=1|0");
        }
        return true;
    }
    if (verb == "grid") {
        grid = std::max(0.1f, (float)std::atof(arg.c_str()));
        return true;
    }
    if (verb == "anglestep") {
        angle_step = std::max(0.1f, (float)std::atof(arg.c_str()));
        return true;
    }
    if (verb == "showgrid") {
        show_grid = arg == "1";
        return true;
    }
    if (verb == "envlights") {
        env_lights = arg == "1";
        return true;
    }
    if (verb == "envfog") {
        env_fog = arg == "1";
        return true;
    }
    if (verb == "animate") {
        animate = arg == "1";
        return true;
    }

    /* ---- edits (as the fields and handles make them) ---- */
    if (verb == "move" || verb == "setpos" || verb == "setrot" || verb == "scale" || verb == "turn") {
        if (sel.empty() || rules.read_only) {
            return fail(rules.read_only ? "read only" : "nothing selected");
        }
        float v[3] = { 0, 0, 0 };
        int axis = 0;
        float deg = 0;
        if (verb == "turn") {
            if (std::sscanf(arg.c_str(), "%d,%f", &axis, &deg) != 2 || axis < 0 || axis > 2) {
                return fail("turn:<axis 0-2>,<degrees>");
            }
        } else if (verb == "scale" && arg.find(',') == std::string::npos) {
            v[0] = v[1] = v[2] = (float)std::atof(arg.c_str());
        } else if (!parse3(arg, v)) {
            return fail("x,y,z");
        }
        push_undo();
        V3 P = world_pivot(objs[(size_t)sel[0]]); /* turns go round the main object's pivot, as the ring's do */
        for (int i : sel) {
            if (!editable(i)) {
                continue;
            }
            Object& o = objs[(size_t)i];
            V3 piv0 = world_pivot(o);
            if (verb == "move") {
                for (int k = 0; k < 3; k++) {
                    o.pos[k] += v[k];
                }
            } else if (verb == "setpos") {
                std::memcpy(o.pos, v, sizeof v);
            } else if (verb == "setrot") {
                std::memcpy(o.rot, v, sizeof v);
            } else if (verb == "scale") {
                std::memcpy(o.scale, v, sizeof v);
            } else {
                float ax[3] = { axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f }, rr[9], r0[9], r1[9];
                mv_axis_angle_mtx(ax, deg, rr);
                mv_euler_to_mtx(o.rot, r0);
                mv_mtx3_mul(rr, r0, r1);
                mv_mtx_to_euler(r1, o.rot);
                (P + mul3(rr, V3(o.pos) - P)).to(o.pos);
            }
            if (snap_ground && (verb == "move" || verb == "setpos")) {
                drop_to_ground(ctx, o);
            }
            apply_rules(o);
            if (verb == "scale" || verb == "setrot") { /* the object's own pivot stays where it stands, as the fields keep it */
                V3 now = world_pivot(o);
                for (int k = 0; k < 3; k++) {
                    o.pos[k] += piv0[k] - now[k];
                }
                apply_rules(o);
            }
        }
        if (host != nullptr) {
            host->edited(*this, true);
        }
        return true;
    }
    if (verb == "undo") {
        return undo() || fail("nothing to undo");
    }
    if (verb == "redo") {
        return redo() || fail("nothing to redo");
    }
    if (verb == "duplicate") {
        return duplicate_selected(ctx) || fail(msg);
    }
    if (verb == "delete") {
        return delete_selected(ctx) || fail(msg);
    }

    /* ---- camera ---- */
    if (verb == "cam") { /* yaw deg, pitch deg, distance */
        float v[3];
        if (!parse3(arg, v)) {
            return fail("yaw,pitch,dist");
        }
        look_through = false;
        cam.yaw = v[0] * kDeg, cam.pitch = v[1] * kDeg, cam.dist = v[2];
        return true;
    }
    if (verb == "target") {
        float v[3];
        if (!parse3(arg, v)) {
            return fail("x,y,z");
        }
        cam.target = V3(v);
        return true;
    }
    if (verb == "fov") {
        cam.fov = std::clamp((float)std::atof(arg.c_str()), 5.0f, 120.0f);
        return true;
    }
    if (verb == "cammode") {
        cam_mode = arg == "fly" ? 1 : 0;
        return true;
    }
    if (verb == "frameall") {
        frame_all();
        return true;
    }
    if (verb == "framesel") {
        frame_selection();
        return true;
    }
    if (verb == "look") {
        look_through = arg == "1";
        return true;
    }
    if (verb == "fly") { /* fly:<keys wasdqe>,<frames> (the keys held, as with the right button) */
        size_t c = arg.find(',');
        std::string keys = arg.substr(0, c);
        int frames = c == std::string::npos ? 10 : std::atoi(arg.c_str() + c + 1);
        static const char k6[] = "wasdqe";
        tq.push_back([this, keys]() {
            for (int i = 0; i < 6; i++) {
                fly_keys[i] = keys.find(k6[i]) != std::string::npos;
            }
        });
        for (int f = 0; f < frames; f++) {
            tq.push_back([]() {});
        }
        tq.push_back([this]() {
            for (bool& k : fly_keys) {
                k = false;
            }
        });
        return true;
    }

    /* ---- clicks and drags in the view (stand-in mouse) ---- */
    auto stand_in_click = [&](ImVec2 at, bool ctrl) {
        (void)ctrl;
        tq.push_back([this, at]() {
            tm_on = true;
            tm_pos = at;
            tm_down = false;
        });
        tq.push_back([this]() { tm_down = true; });
        tq.push_back([this]() { tm_down = false; });
        tq.push_back([]() {});
        tq.push_back([this]() { tm_on = false; });
    };
    if (verb == "pickobj") { /* a click on the object's triangle nearest the camera (on screen), through the view's picking */
        Object* o = obj(std::atoi(arg.c_str()));
        const S3dMesh* m = o != nullptr ? mesh(ctx, o->asset) : nullptr;
        if (m == nullptr || m->n_tris == 0) {
            return fail("no object with triangles " + arg);
        }
        float r[9];
        mv_euler_to_mtx(o->rot, r);
        float best = 1e30f, bx = 0, by = 0;
        int step = std::max(1, m->n_tris / 4000);
        for (int i = 0; i < m->n_tris; i += step) {
            if (o->part >= 0 && m->part[i] != o->part) {
                continue;
            }
            const float* t = m->v + i * 9;
            V3 c((t[0] + t[3] + t[6]) / 3, (t[1] + t[4] + t[7]) / 3, (t[2] + t[5] + t[8]) / 3);
            c = mul3(r, V3(c.x * o->scale[0], c.y * o->scale[1], c.z * o->scale[2])) + V3(o->pos);
            float sx, sy, z = -vp.to_view(c).z;
            if (!vp.project(c, sx, sy) || sx < vp.vx + 4 || sy < vp.vy + 4 || sx > vp.vx + vp.vw - 4 || sy > vp.vy + vp.vh - 4) {
                continue;
            }
            if (z < best) {
                best = z, bx = sx, by = sy;
            }
        }
        if (best >= 1e30f) {
            return fail("the object is not on screen");
        }
        stand_in_click(ImVec2(bx, by), false);
        return true;
    }
    if (verb == "pickat") { /* fractions of the view */
        float fx = 0.5f, fy = 0.5f;
        std::sscanf(arg.c_str(), "%f,%f", &fx, &fy);
        stand_in_click(ImVec2(vp.vx + vp.vw * fx, vp.vy + vp.vh * fy), false);
        return true;
    }
    if (verb == "pickmarker") {
        int i = std::atoi(arg.c_str());
        float sx, sy;
        if (i < 0 || i >= (int)markers.size() || !vp.project(V3(markers[(size_t)i].pos), sx, sy)) {
            return fail("no marker on screen");
        }
        stand_in_click(ImVec2(sx, sy), false);
        return true;
    }
    if (verb == "handledrag") { /* handledrag:<handle 0-2 axis, 3 plane / uniform>,<dx>,<dy> pixels */
        int h = 0;
        float dx = 0, dy = 0;
        if (std::sscanf(arg.c_str(), "%d,%f,%f", &h, &dx, &dy) != 3) {
            return fail("<handle>,<dx>,<dy>");
        }
        V3 P = pivot();
        float L = handle_len();
        int t = marker_sel >= 0 ? ToolMove : tool;
        V3 at;
        if (t == ToolTurn) {
            int a = std::clamp(h, 0, 2);
            V3 u(a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f);
            V3 v(a == 2 ? 1.0f : 0.0f, a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f);
            /* the point of the ring nearest the camera's side */
            float best = 1e30f;
            for (int i = 0; i < 16; i++) {
                float ang = i / 16.0f * 2 * kPi;
                V3 q = P + (u * std::cos(ang) + v * std::sin(ang)) * L;
                float d = len(q - vp.eye);
                if (d < best) {
                    best = d;
                    at = q;
                }
            }
        } else if (h < 3) {
            float r[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            if (t == ToolScale && !sel.empty()) {
                mv_euler_to_mtx(objs[(size_t)sel[0]].rot, r);
            }
            at = P + V3(r[h], r[3 + h], r[6 + h]) * (0.8f * L);
        } else {
            at = t == ToolScale ? P : P + V3(0.32f * L, 0, 0.32f * L);
        }
        float sx, sy;
        if (!vp.project(at, sx, sy)) {
            return fail("the handle is not on screen");
        }
        tq.push_back([this, sx, sy]() {
            tm_on = true;
            tm_pos = ImVec2(sx, sy);
            tm_down = false;
        });
        tq.push_back([this]() { tm_down = true; });
        for (int k = 1; k <= 8; k++) {
            float f = k / 8.0f;
            tq.push_back([this, sx, sy, dx, dy, f]() { tm_pos = ImVec2(sx + dx * f, sy + dy * f); });
        }
        tq.push_back([this]() { tm_down = false; });
        tq.push_back([]() {});
        tq.push_back([this]() { tm_on = false; });
        return true;
    }
    if (verb == "dragworld" || verb == "clickworld") { /* x0,y0,z0[,x1,y1,z1[,steps]]: the left button at a world point (dragged to another) */
        float v[7] = { 0, 0, 0, 0, 0, 0, 12 };
        int n = std::sscanf(arg.c_str(), "%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
        if (n < 3 || (verb == "dragworld" && n < 6)) {
            return fail("x0,y0,z0[,x1,y1,z1[,steps]]");
        }
        float sx, sy, ex = 0, ey = 0;
        auto in_view = [&](float x, float y) { return x >= vp.vx && y >= vp.vy && x < vp.vx + vp.vw && y < vp.vy + vp.vh; };
        if (!vp.project(V3(v), sx, sy) || (n >= 6 && !vp.project(V3(&v[3]), ex, ey)) || !in_view(sx, sy) || (n >= 6 && !in_view(ex, ey))) {
            return fail("the point is not in the view");
        }
        if (n < 6) {
            stand_in_click(ImVec2(sx, sy), false);
            return true;
        }
        int steps = std::clamp((int)v[6], 1, 600);
        tq.push_back([this, sx, sy]() {
            tm_on = true;
            tm_pos = ImVec2(sx, sy);
            tm_down = false;
        });
        tq.push_back([this]() { tm_down = true; });
        for (int k = 1; k <= steps; k++) {
            float f = (float)k / (float)steps;
            tq.push_back([this, sx, sy, ex, ey, f]() { tm_pos = ImVec2(sx + (ex - sx) * f, sy + (ey - sy) * f); });
        }
        tq.push_back([this]() { tm_down = false; });
        tq.push_back([]() {});
        tq.push_back([this]() { tm_on = false; });
        return true;
    }
    if (verb == "pathworld") { /* x,y,z;x,y,z;...: the left button pressed at the first world point, moved through the others, let go */
        std::vector<ImVec2> s;
        const char* p = arg.c_str();
        auto in_view = [&](float x, float y) { return x >= vp.vx && y >= vp.vy && x < vp.vx + vp.vw && y < vp.vy + vp.vh; };
        while (*p) {
            float w[3];
            if (std::sscanf(p, "%f,%f,%f", &w[0], &w[1], &w[2]) != 3) {
                return fail("x,y,z;x,y,z;...");
            }
            float sx, sy;
            if (!vp.project(V3(w), sx, sy) || !in_view(sx, sy)) {
                return fail("a point is not in the view");
            }
            s.push_back(ImVec2(sx, sy));
            const char* q = std::strchr(p, ';');
            p = q != nullptr ? q + 1 : p + std::strlen(p);
        }
        if (s.size() < 2) {
            return fail("two points at least");
        }
        tq.push_back([this, a = s[0]]() {
            tm_on = true;
            tm_pos = a;
            tm_down = false;
        });
        tq.push_back([this]() { tm_down = true; });
        for (size_t k = 1; k < s.size(); k++) {
            for (int j = 1; j <= 4; j++) {
                float f = (float)j / 4.0f;
                ImVec2 m(s[k - 1].x + (s[k].x - s[k - 1].x) * f, s[k - 1].y + (s[k].y - s[k - 1].y) * f);
                tq.push_back([this, m]() { tm_pos = m; });
            }
        }
        tq.push_back([this]() { tm_down = false; });
        tq.push_back([]() {});
        tq.push_back([this]() { tm_on = false; });
        return true;
    }
    if (verb == "scatter" || verb == "scatterbad") { /* scatter:<asset key>,<x>,<z>,<radius>,<count>,<seed>: Editor::scatter handed to add_many
                                                        (scatterbad: the host must refuse it) */
        char key[64] = "";
        float x = 0, z = 0, rad = 0;
        int cnt = 0, seed = 1;
        Asset a;
        if (std::sscanf(arg.c_str(), "%63[^,],%f,%f,%f,%d,%d", key, &x, &z, &rad, &cnt, &seed) != 6 || !Asset::parse(key, a)) {
            return fail("<asset>,<x>,<z>,<radius>,<count>,<seed>");
        }
        bool ok = add_many(ctx, scatter(ctx, a, -1, V3(x, 0, z), rad, cnt, (uint32_t)seed));
        return verb == "scatter" ? ok || fail(msg) : !ok || fail("the host took them");
    }
    if (verb == "dropasset") { /* dropasset:<fx>,<fy>: the browser's selected asset dropped at that point of the view */
        float fx = 0.5f, fy = 0.5f;
        std::sscanf(arg.c_str(), "%f,%f", &fx, &fy);
        const std::vector<AssetItem>& list = items(browse_cat);
        if (browse_sel < 0 || browse_sel >= (int)list.size() || host == nullptr) {
            return fail("no asset picked");
        }
        V3 at;
        bool g = ground_at(ctx, vp.vx + vp.vw * fx, vp.vy + vp.vh * fy, at);
        float atv[3];
        at.to(atv);
        std::string why = host->refuse_asset(list[(size_t)browse_sel].asset, browse_part);
        push_undo();
        if (!why.empty() || !host->place_asset(*this, list[(size_t)browse_sel].asset, browse_part, g ? atv : nullptr, why)) {
            cancel_undo();
            return fail(why);
        }
        return true;
    }

    /* ---- the browser ---- */
    if (verb == "browse") {
        static const char* const n[] = { "arena", "stage", "buildings", "scene", "monsters", "mod" };
        for (int i = 0; i < CatCount; i++) {
            if (arg == n[i] || arg == std::to_string(i)) {
                browse_cat = i;
                browse_sel = -1;
                browse_part = -1;
                return true;
            }
        }
        return fail("arena|stage|buildings|scene|monsters|mod");
    }
    if (verb == "browsesel") { /* an index of the group or an asset key */
        const std::vector<AssetItem>& list = items(browse_cat);
        Asset a;
        if (Asset::parse(arg, a) && a.kind != Asset::File) {
            for (int i = 0; i < (int)list.size(); i++) {
                if (list[(size_t)i].asset == a) {
                    browse_sel = i;
                    browse_part = -1;
                    browse_scroll = true;
                    return true;
                }
            }
            return fail("not in the group: " + arg);
        }
        if (!arg.empty() && arg.find_first_not_of("0123456789") != std::string::npos) { /* a file of the mod by its path */
            for (int k = 0; k < (int)list.size(); k++) {
                if (list[(size_t)k].asset.key() == arg) {
                    browse_sel = k;
                    browse_part = -1;
                    browse_scroll = true;
                    return true;
                }
            }
            return fail("not in the group: " + arg);
        }
        int i = std::atoi(arg.c_str());
        if (i < 0 || i >= (int)list.size()) {
            return fail("the group has " + std::to_string(list.size()) + " entries");
        }
        browse_sel = i;
        browse_part = -1;
        browse_scroll = true;
        return true;
    }
    if (verb == "browsepart") {
        browse_part = std::atoi(arg.c_str());
        return true;
    }
    if (verb == "filter") {
        std::snprintf(filter, sizeof filter, "%s", arg.c_str());
        return true;
    }
    if (verb == "place") {
        const std::vector<AssetItem>& list = items(browse_cat);
        if (browse_sel < 0 || browse_sel >= (int)list.size() || host == nullptr) {
            return fail("no asset picked");
        }
        float at[3];
        bool has_at = parse3(arg, at);
        std::string why = host->refuse_asset(list[(size_t)browse_sel].asset, browse_part);
        push_undo();
        if (!why.empty() || !host->place_asset(*this, list[(size_t)browse_sel].asset, browse_part, has_at ? at : nullptr, why)) {
            cancel_undo();
            msg = why;
            return fail(why);
        }
        return true;
    }
    if (verb == "placebad") { /* the same, which must be refused */
        const std::vector<AssetItem>& list = items(browse_cat);
        if (browse_sel < 0 || browse_sel >= (int)list.size() || host == nullptr) {
            return fail("no asset picked");
        }
        std::string why = host->refuse_asset(list[(size_t)browse_sel].asset, browse_part);
        if (why.empty()) {
            push_undo();
            if (host->place_asset(*this, list[(size_t)browse_sel].asset, browse_part, nullptr, why)) {
                return fail("was taken");
            }
            cancel_undo();
        }
        ctx.log(Level::Info, "%s: refused as expected: %s.", place_label.c_str(), why.c_str());
        return true;
    }
    if (verb == "thumbsall") { /* every entry of the group asks for its thumbnail (not only the ones on screen) */
        for (const AssetItem& it : items(browse_cat)) {
            thumb(ctx, it.asset, -1);
        }
        return true;
    }
    if (verb == "capture") { /* capture:<png>: the view's picture (looking through the battle camera: its 4:3 picture) */
        cap_path = arg;
        cap_state = 1;
        return true;
    }
    if (verb == "expectcapture") {
        return cap_ok == (arg == "ok") || fail(cap_ok ? "ok" : "fail");
    }
    if (verb == "waitthumbs") {
        wait_thumbs = true;
        tq.push_back([this]() {}); /* idle() is asked again next frame */
        return true;
    }

    /* ---- checks ---- */
    if (verb == "expectsel") {
        std::string s;
        for (size_t i = 0; i < sel.size(); i++) {
            s += (i ? "," : "") + std::to_string(sel[i]);
        }
        return s == (arg == "none" ? std::string() : arg) || fail(s.empty() ? "none" : s);
    }
    if (verb == "expectmarkersel") {
        return marker_sel == std::atoi(arg.c_str()) || fail(std::to_string(marker_sel));
    }
    if (verb == "expectpos" || verb == "expectrot" || verb == "expectscale") {
        int i = index_arg(arg, rest);
        float v[3];
        Object* o = obj(i);
        if (o == nullptr || !parse3(rest, v)) {
            return fail("<i>:x,y,z");
        }
        const float* got = verb == "expectpos" ? o->pos : verb == "expectrot" ? o->rot : o->scale;
        return near3(got, v, verb == "expectscale" ? 0.011f : 0.51f) || fail(fmt3(got));
    }
    if (verb == "expectobjects") {
        return (int)objs.size() == std::atoi(arg.c_str()) || fail(std::to_string(objs.size()));
    }
    if (verb == "expectshown") {
        int n = 0;
        for (const Object& o : objs) {
            n += o.shown && o.asset.kind != Asset::None ? 1 : 0;
        }
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "expectdecor") {
        return (int)decor.size() == std::atoi(arg.c_str()) || fail(std::to_string(decor.size()));
    }
    if (verb == "expectmarkers") {
        return (int)markers.size() == std::atoi(arg.c_str()) || fail(std::to_string(markers.size()));
    }
    if (verb == "expectloaded") { /* objects whose model is loaded */
        int n = 0;
        for (const Object& o : objs) {
            auto it = models.find(o.asset.key());
            n += it != models.end() && it->second.m != nullptr ? 1 : 0;
        }
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "checkparts" || verb == "checkpartsall") {
        /* checkparts:<asset>, checkpartsall:<group>: the meshes as the archive numbers them (the game's numbering of a prop's part,
         * s3d_arcinfo.h) against the drawn tree's numbering (s3d_gfx.h): the same count and, mesh by mesh, the same polygon objects */
        std::vector<Asset> list;
        if (verb == "checkparts") {
            Asset a;
            if (!Asset::parse(arg, a)) {
                return fail("an asset reference");
            }
            list.push_back(a);
        } else {
            static const char* const n[] = { "arena", "stage", "buildings", "scene", "monsters", "mod" };
            int c = -1;
            for (int i = 0; i < CatCount; i++) {
                c = arg == n[i] ? i : c;
            }
            if (c < 0) {
                return fail("arena|stage|buildings|scene|monsters|mod");
            }
            for (const AssetItem& it : items(c)) {
                list.push_back(it.asset);
            }
        }
        int checked = 0, meshes = 0, alone = 0;
        for (const Asset& a : list) {
            std::string why;
            const ArcInfo* ai = arc_info(ctx, a, &why);
            const S3dMesh* m = mesh(ctx, a);
            if (ai == nullptr || !ai->ok) {
                continue; /* not a prop's asset (the archive says why) */
            }
            int np = m != nullptr ? m->n_parts : 0;
            if (np != ai->dobjs) {
                return fail(a.key() + ": the archive numbers " + std::to_string(ai->dobjs) + " meshes, the drawn tree " + std::to_string(np));
            }
            for (int i = 0; i < np; i++) {
                if (m->pobjs[i] != ai->parts[(size_t)i].pobjs) {
                    return fail(a.key() + " mesh " + std::to_string(i) + ": " + std::to_string(ai->parts[(size_t)i].pobjs) + " polygon objects in the archive, " +
                                std::to_string(m->pobjs[i]) + " in the drawn tree");
                }
                alone += ai->parts[(size_t)i].ok ? 1 : 0;
            }
            checked++;
            meshes += np;
            if (verb == "checkparts") {
                std::string bad;
                for (int i = 0; i < np; i++) {
                    if (!ai->parts[(size_t)i].ok) {
                        bad += " " + std::to_string(i);
                    }
                }
                ctx.log(Level::Info, "%s: %s: %d meshes numbered alike (archive and drawn tree), %d joints, %d model set%s; cannot stand alone:%s.",
                        place_label.c_str(), a.key().c_str(), np, ai->joints, ai->model_sets, ai->model_sets == 1 ? "" : "s", bad.empty() ? " none" : bad.c_str());
            }
        }
        ctx.log(Level::Info, "%s: %d asset%s, %d meshes numbered alike; %d can stand alone.", place_label.c_str(), checked, checked == 1 ? "" : "s", meshes, alone);
        return checked > 0 || fail("no asset read");
    }
    if (verb == "saverawall") {
        /* saverawall:<group>=<folder>: every asset of a browser group as its raw archive (<key>.dat, ':' as '_'), and a line per asset
         * with what the archive walk found ("parts <key> <meshes> <joints> <meshes that cannot stand alone>"): a test's input for
         * comparing the numbering with another reader of the same bytes. The files hold disc content: keep them in a scratch folder. */
        size_t e = arg.find('=');
        static const char* const n[] = { "arena", "stage", "buildings", "scene", "monsters", "mod" };
        int c = -1;
        for (int i = 0; i < CatCount; i++) {
            c = arg.substr(0, e) == n[i] ? i : c;
        }
        if (c < 0 || e == std::string::npos) {
            return fail("<group>=<folder>");
        }
        std::string dir = arg.substr(e + 1);
        int saved = 0;
        for (const AssetItem& it : items(c)) {
            std::vector<uint8_t> b;
            if (!asset_raw(ctx, it.asset, b)) {
                continue;
            }
            std::string k = it.asset.key();
            std::replace(k.begin(), k.end(), ':', '_');
            std::replace(k.begin(), k.end(), '/', '_');
            FILE* f = std::fopen((dir + "/" + k + ".dat").c_str(), "wb");
            if (f == nullptr) {
                return fail("cannot write into " + dir);
            }
            std::fwrite(b.data(), 1, b.size(), f);
            std::fclose(f);
            ArcInfo ai;
            tk::s3d::arc_info(b.data(), b.size(), ai);
            std::string bad;
            for (size_t i = 0; i < ai.parts.size(); i++) {
                if (!ai.parts[i].ok) {
                    bad += " " + std::to_string(i);
                }
            }
            ctx.log(Level::Info, "parts %s %d %d %d%s", k.c_str(), ai.ok ? 1 : 0, ai.dobjs, ai.joints, bad.c_str());
            saved++;
        }
        return saved > 0 || fail("nothing saved");
    }
    if (verb == "expectpartok") { /* expectpartok:<asset>,<part>=0|1 (can the mesh stand alone as a prop) */
        size_t c = arg.rfind(','), eq = arg.find('=');
        Asset a;
        if (c == std::string::npos || eq == std::string::npos || !Asset::parse(arg.substr(0, c), a)) {
            return fail("<asset>,<part>=0|1");
        }
        int part = std::atoi(arg.c_str() + c + 1);
        std::string why;
        const ArcInfo* ai = arc_info(ctx, a, &why);
        if (ai == nullptr || part < 0 || part >= (int)ai->parts.size()) {
            return fail("no mesh " + std::to_string(part) + (why.empty() ? std::string() : ": " + why));
        }
        bool ok = ai->parts[(size_t)part].ok;
        ctx.log(Level::Info, "%s: %s mesh %d %s%s.", place_label.c_str(), a.key().c_str(), part, ok ? "can stand alone" : "cannot stand alone: it ",
                ok ? "" : ai->parts[(size_t)part].why.c_str());
        return (int)ok == std::atoi(arg.c_str() + eq + 1) || fail(ok ? "1" : "0: " + ai->parts[(size_t)part].why);
    }
    if (verb == "expectpivot") { /* the main selected object's pivot in the world */
        float v[3];
        if (!parse3(arg, v) || sel.empty()) {
            return fail("x,y,z and a selection");
        }
        float w[3];
        world_pivot(objs[(size_t)sel[0]]).to(w);
        return near3(w, v, 0.6f) || fail(fmt3(w));
    }
    if (verb == "selectgroup") {
        select_group(std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "expectlocked") { /* expectlocked:<object>=0|1 */
        size_t eq = arg.find('=');
        Object* o = obj(std::atoi(arg.c_str()));
        return (o != nullptr && eq != std::string::npos && (int)o->locked == std::atoi(arg.c_str() + eq + 1)) || fail(o == nullptr ? "no object" : o->locked ? "1" : "0");
    }
    if (verb == "expectparts") { /* meshes of the browser's selected asset, counted from the triangles and from the drawn tree */
        const std::vector<AssetItem>& list = items(browse_cat);
        if (browse_sel < 0 || browse_sel >= (int)list.size()) {
            return fail("no asset picked");
        }
        const S3dMesh* m = mesh(ctx, list[(size_t)browse_sel].asset);
        MvModel* mm = model(ctx, list[(size_t)browse_sel].asset);
        int a = m != nullptr ? m->n_parts : -1, b = s3d_model_part_count(mm);
        if (a != b) {
            return fail("the triangles count " + std::to_string(a) + " meshes, the drawn tree " + std::to_string(b));
        }
        ctx.log(Level::Info, "%s: %s has %d meshes, %d triangles, box %.0f %.0f %.0f to %.0f %.0f %.0f.", place_label.c_str(),
                list[(size_t)browse_sel].asset.key().c_str(), a, m != nullptr ? m->n_tris : 0, m != nullptr ? m->bmin[0] : 0.0f,
                m != nullptr ? m->bmin[1] : 0.0f, m != nullptr ? m->bmin[2] : 0.0f, m != nullptr ? m->bmax[0] : 0.0f, m != nullptr ? m->bmax[1] : 0.0f,
                m != nullptr ? m->bmax[2] : 0.0f);
        return arg.empty() || a == std::atoi(arg.c_str()) || fail(std::to_string(a));
    }
    if (verb == "expectitems") {
        return (int)items(browse_cat).size() == std::atoi(arg.c_str()) || fail(std::to_string(items(browse_cat).size()));
    }
    if (verb == "expectitem") { /* expectitem:<index>=<text in the label> */
        size_t eq = arg.find('=');
        int i = std::atoi(arg.substr(0, eq).c_str());
        const std::vector<AssetItem>& list = items(browse_cat);
        if (i < 0 || i >= (int)list.size() || eq == std::string::npos) {
            return fail("<index>=<text>");
        }
        return list[(size_t)i].label.find(arg.substr(eq + 1)) != std::string::npos || fail(list[(size_t)i].label);
    }
    if (verb == "expectthumbs") { /* at least n thumbnails ready */
        int n = 0;
        for (const auto& t : thumbs) {
            n += t.second.state == 2 ? 1 : 0;
        }
        ctx.log(Level::Info, "%s: %d thumbnails ready (%d made this run).", place_label.c_str(), n, thumbs_made);
        return n >= std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "expectgroupthumbs") { /* at least n entries of the current group have their thumbnail */
        int n = 0, all = (int)items(browse_cat).size();
        std::string missing;
        for (const AssetItem& it : items(browse_cat)) {
            auto t = thumbs.find(thumb_key(it.asset, -1));
            bool ok = t != thumbs.end() && t->second.state == 2;
            n += ok ? 1 : 0;
            if (!ok && missing.size() < 200) {
                missing += " " + it.asset.key();
            }
        }
        ctx.log(Level::Info, "%s: %d of the group's %d thumbnails ready%s%s.", place_label.c_str(), n, all, missing.empty() ? "" : "; not:", missing.c_str());
        return n >= std::atoi(arg.c_str()) || fail(std::to_string(n) + " of " + std::to_string(all));
    }
    if (verb == "expectthumbsnew") { /* exactly n thumbnails rendered this run (the rest came from the cache) */
        return thumbs_made == std::atoi(arg.c_str()) || fail(std::to_string(thumbs_made));
    }
    if (verb == "expectreadonly") {
        return rules.read_only == (arg == "1") || fail(rules.read_only ? "1" : "0");
    }
    if (verb == "expectthumbsmade") {
        return thumbs_made >= std::atoi(arg.c_str()) || fail(std::to_string(thumbs_made));
    }
    if (verb == "expectundo") {
        return (int)undo_stack.size() == std::atoi(arg.c_str()) || fail(std::to_string(undo_stack.size()));
    }
    if (verb == "expectredo") {
        return (int)redo_stack.size() == std::atoi(arg.c_str()) || fail(std::to_string(redo_stack.size()));
    }
    if (verb == "expectbudget") {
        return budget_used == (uint64_t)std::strtoull(arg.c_str(), nullptr, 0) || fail(std::to_string(budget_used));
    }
    if (verb == "expectover") {
        return (budget_used > budget_limit) == (arg == "1") || fail(std::to_string(budget_used));
    }
    if (verb == "expectlook") {
        return look_through == (arg == "1") || fail(look_through ? "1" : "0");
    }
    if (verb == "expecttool") {
        static const char* const n[] = { "select", "move", "turn", "scale" };
        return arg == n[tool] || fail(n[tool]);
    }
    if (verb == "expecttime") {
        return time == std::atoi(arg.c_str()) || fail(std::to_string(time));
    }
    if (verb == "expecteye") { /* the picture's eye, 1 unit */
        V3 e, a;
        float f, v[3];
        current_camera(e, a, f);
        float ev[3] = { e.x, e.y, e.z };
        return (parse3(arg, v) && near3(ev, v, 1.0f)) || fail(fmt3(ev));
    }
    if (verb == "camlog") {
        V3 e, a;
        float f;
        current_camera(e, a, f);
        ctx.log(Level::Info, "%s: camera eye %.1f %.1f %.1f, target %.1f %.1f %.1f, fov %.2f%s.", place_label.c_str(), e.x, e.y, e.z, a.x, a.y, a.z, f,
                look_through ? " (the battle camera)" : "");
        return true;
    }
    return false;
}

} // namespace tk::s3d

/*
 * Scene files and pose presets (sc_doc.h). JSON written by hand, read with the importer's small JSON reader (mv_json.h).
 *
 *   { "format": "fk_scene", "version": 1,
 *     "camera": { "yaw", "pitch", "distance", "target": [x, y, z], "fov", "frame_all" },
 *     "background": { "kind": "solid|gradient|image|arena|stage", "top": [r, g, b], "bottom": [r, g, b], "image": "path",
 *                     "fit": "cover|contain|stretch", "arena", "stage", "time", "env_lights", "env_fog", "rare", "animate", "hide_place" },
 *     "lights": { "lit", "ambient", "diffuse", "yaw", "pitch", "follow_camera",
 *                 "fill": { "on", "color": [r, g, b], "strength", "yaw", "pitch", "follow_camera" } },
 *     "capture": { "window", "width", "height", "transparent" },
 *     "objects": [ { "group", "id", "position": [..], "rotation": [..], "scale", "visible", "set", "frame", "playing", "speed", "keep_held",
 *                    "joints": [ { "joint", "rotation": [..], "scale": [..] } ] } ] }
 *
 * A pose preset: { "format": "fk_pose", "version": 1, "group", "id", "set", "frame", "joints": [ ... ] }.
 */
#include "sc_doc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "mv_json.h"

namespace tk {
namespace {

const char* const k_bg_names[] = { "solid", "gradient", "image", "arena", "stage" };
const char* const k_fit_names[] = { "cover", "contain", "stretch" };

std::string jstr(const std::string& s)
{
    std::string o = "\"";

    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += (char)c;
        } else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        } else {
            o += (char)c;
        }
    }
    return o + "\"";
}

std::string num(float v)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%.6g", v);
    return b;
}

std::string vec3(const float* v)
{
    return "[" + num(v[0]) + ", " + num(v[1]) + ", " + num(v[2]) + "]";
}

const char* tf(bool b)
{
    return b ? "true" : "false";
}

std::string joints_json(const std::vector<std::pair<int, MvJointEdit>>& js, const char* indent)
{
    std::string o = "[";

    for (size_t i = 0; i < js.size(); i++) {
        o += i == 0 ? "\n" : ",\n";
        o += indent;
        o += "{ \"joint\": " + std::to_string(js[i].first) + ", \"rotation\": " + vec3(js[i].second.rot) + ", \"scale\": " + vec3(js[i].second.scale);
        const float* t = js[i].second.trans;
        if (t[0] != 0.0f || t[1] != 0.0f || t[2] != 0.0f) {
            o += ", \"translation\": " + vec3(t);
        }
        o += " }";
    }
    if (!js.empty()) {
        o += "\n";
        o += std::string(indent).substr(0, std::strlen(indent) > 2 ? std::strlen(indent) - 2 : 0);
    }
    return o + "]";
}

std::string ik_json(const std::vector<IkChain>& ik)
{
    if (ik.empty()) {
        return "";
    }
    std::string o = ",\n      \"ik\": [";
    for (size_t i = 0; i < ik.size(); i++) {
        const IkChain& c = ik[i];
        o += i == 0 ? "\n" : ",\n";
        o += "        { \"end\": " + std::to_string(c.end) + ", \"root\": " + std::to_string(c.root) + ", \"solver\": \"" +
             (c.solver == IK_CCD ? "ccd" : "two_bone") + "\", \"target\": " + vec3(c.target) + ", \"pole\": " + vec3(c.pole) +
             ", \"pinned\": " + tf(c.pinned) + " }";
    }
    return o + "\n      ]";
}

std::vector<std::pair<int, MvJointEdit>> edited(const std::vector<MvJointEdit>& e)
{
    std::vector<std::pair<int, MvJointEdit>> o;

    for (size_t i = 0; i < e.size(); i++) {
        if (!mv_edit_is_identity(&e[i])) {
            o.push_back({ (int)i, e[i] });
        }
    }
    return o;
}

bool write_file(const std::string& path, const std::string& text, std::string& err)
{
    std::ofstream f(path, std::ios::binary);

    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f << text;
    f.close();
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    return true;
}

MjVal* read_json(const std::string& path, std::string& err)
{
    std::ifstream f(path, std::ios::binary);

    if (!f) {
        err = "cannot open " + path;
        return nullptr;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string t = ss.str();
    char e[200] = "";
    MjVal* v = mj_parse(t.data(), t.size(), e, sizeof(e));

    if (v == nullptr) {
        err = path + ": " + e;
    }
    return v;
}

void rd3(const MjVal* a, float* out)
{
    for (int i = 0; i < 3 && a != nullptr && i < mj_len(a); i++) {
        out[i] = (float)mj_num(mj_at(a, i), out[i]);
    }
}

bool rdb(const MjVal* v, bool def)
{
    return v != nullptr && v->t == MJ_BOOL ? v->num != 0 : def;
}

int name_index(const char* s, const char* const* names, int n, int def)
{
    for (int i = 0; s != nullptr && i < n; i++) {
        if (std::strcmp(s, names[i]) == 0) {
            return i;
        }
    }
    return def;
}

void rd_joints(const MjVal* arr, std::vector<std::pair<int, MvJointEdit>>& out)
{
    for (int i = 0; i < mj_len(arr); i++) {
        const MjVal* j = mj_at(arr, i);
        MvJointEdit e{ { 0, 0, 0 }, { 1, 1, 1 } };
        int idx = mj_int(mj_get(j, "joint"), -1);

        if (idx < 0) {
            continue;
        }
        rd3(mj_get(j, "rotation"), e.rot);
        rd3(mj_get(j, "scale"), e.scale);
        rd3(mj_get(j, "translation"), e.trans);
        out.push_back({ idx, e });
    }
}

} // namespace

bool scene_save(const std::string& path, const SceneSettings& s, const std::vector<SceneObject>& objs, std::string& err)
{
    std::string o;

    o += "{\n  \"format\": \"fk_scene\",\n  \"version\": 1,\n";
    o += "  \"camera\": { \"yaw\": " + num(s.yaw) + ", \"pitch\": " + num(s.pitch) + ", \"distance\": " + num(s.dist) + ", \"target\": " + vec3(s.target) +
         ", \"fov\": " + num(s.fov) + ", \"frame_all\": " + tf(s.frame_all_on_open) + " },\n";
    o += "  \"background\": { \"kind\": \"" + std::string(k_bg_names[s.bg]) + "\", \"top\": " + vec3(s.bg_top) + ", \"bottom\": " + vec3(s.bg_bottom) +
         ", \"image\": " + jstr(s.bg_image) + ", \"fit\": \"" + k_fit_names[s.bg_fit] + "\", \"arena\": " + std::to_string(s.arena) +
         ", \"stage\": " + std::to_string(s.stage) + ", \"time\": " + std::to_string(s.time) + ", \"env_lights\": " + tf(s.env_lights) +
         ", \"env_fog\": " + tf(s.env_fog) + ", \"rare\": " + tf(s.rare) + ", \"animate\": " + tf(s.animate_scenery) +
         ", \"hide_place\": " + tf(s.hide_place) + " },\n";
    o += "  \"lights\": { \"lit\": " + std::string(tf(s.lit)) + ", \"ambient\": " + num(s.ambient) + ", \"diffuse\": " + num(s.diffuse) +
         ", \"yaw\": " + num(s.light_yaw) + ", \"pitch\": " + num(s.light_pitch) + ", \"follow_camera\": " + tf(s.light_follows) +
         ",\n    \"fill\": { \"on\": " + tf(s.fill_on) + ", \"color\": " + vec3(s.fill_color) + ", \"strength\": " + num(s.fill_strength) +
         ", \"yaw\": " + num(s.fill_yaw) + ", \"pitch\": " + num(s.fill_pitch) + ", \"follow_camera\": " + tf(s.fill_follows) + " } },\n";
    o += "  \"capture\": { \"window\": " + std::string(tf(s.cap_window)) + ", \"width\": " + std::to_string(s.cap_w) + ", \"height\": " +
         std::to_string(s.cap_h) + ", \"transparent\": " + tf(s.cap_transparent) + " },\n";
    o += "  \"animation\": { \"format\": " + std::to_string(s.anim_format) + ", \"fps\": " + std::to_string(s.anim_fps) + ", \"whole_scene\": " +
         tf(s.anim_scene) + ", \"play\": " + tf(s.anim_play) + ", \"start\": " + num(s.anim_start) + ", \"end\": " + num(s.anim_end) +
         ", \"loop\": " + tf(s.anim_loop) + ", \"turntable\": " + num(s.turn_deg) + ", \"turntable_frames\": " + std::to_string(s.turn_frames) +
         ", \"gif_transparent\": " + tf(s.gif_transparent) + ", \"gif_background\": " + vec3(s.gif_bg) + " },\n";
    o += "  \"objects\": [";
    for (size_t i = 0; i < objs.size(); i++) {
        const SceneObject& b = objs[i];

        o += i == 0 ? "\n" : ",\n";
        o += "    { \"group\": " + std::to_string(b.group) + ", \"id\": " + std::to_string(b.id) + ", \"position\": " + vec3(b.pos) +
             ", \"rotation\": " + vec3(b.rot) + ", \"scale\": " + num(b.scale) + ", \"visible\": " + tf(b.visible) + ", \"set\": " +
             std::to_string(b.set) + ", \"frame\": " + num(b.frame) + ", \"playing\": " + tf(b.playing) + ", \"speed\": " + num(b.speed) +
             (b.keep_held ? ", \"keep_held\": true" : "") + ",\n      \"joints\": " + joints_json(edited(b.edits), "        ") + ik_json(b.ik) + " }";
    }
    o += objs.empty() ? "]\n}\n" : "\n  ]\n}\n";
    return write_file(path, o, err);
}

bool scene_load(const std::string& path, SceneSettings& s, std::vector<SceneObject>& objs, std::string& err)
{
    MjVal* v = read_json(path, err);

    if (v == nullptr) {
        return false;
    }
    if (std::strcmp(mj_str(mj_get(v, "format"), ""), "fk_scene") != 0) {
        err = path + " is not a scene file";
        mj_free(v);
        return false;
    }
    SceneSettings n;
    const MjVal* c = mj_get(v, "camera");
    n.yaw = (float)mj_num(mj_get(c, "yaw"), n.yaw);
    n.pitch = (float)mj_num(mj_get(c, "pitch"), n.pitch);
    n.dist = (float)mj_num(mj_get(c, "distance"), n.dist);
    rd3(mj_get(c, "target"), n.target);
    n.fov = (float)mj_num(mj_get(c, "fov"), n.fov);
    n.frame_all_on_open = rdb(mj_get(c, "frame_all"), n.frame_all_on_open);
    const MjVal* b = mj_get(v, "background");
    n.bg = name_index(mj_str(mj_get(b, "kind"), nullptr), k_bg_names, 5, n.bg);
    rd3(mj_get(b, "top"), n.bg_top);
    rd3(mj_get(b, "bottom"), n.bg_bottom);
    n.bg_image = mj_str(mj_get(b, "image"), "");
    n.bg_fit = name_index(mj_str(mj_get(b, "fit"), nullptr), k_fit_names, 3, n.bg_fit);
    n.arena = mj_int(mj_get(b, "arena"), n.arena);
    n.stage = mj_int(mj_get(b, "stage"), n.stage);
    n.time = mj_int(mj_get(b, "time"), n.time);
    n.env_lights = rdb(mj_get(b, "env_lights"), n.env_lights);
    n.env_fog = rdb(mj_get(b, "env_fog"), n.env_fog);
    n.rare = rdb(mj_get(b, "rare"), n.rare);
    n.animate_scenery = rdb(mj_get(b, "animate"), n.animate_scenery);
    n.hide_place = rdb(mj_get(b, "hide_place"), n.hide_place);
    const MjVal* l = mj_get(v, "lights");
    const MjVal* fl = mj_get(l, "fill");
    n.fill_on = rdb(mj_get(fl, "on"), n.fill_on);
    rd3(mj_get(fl, "color"), n.fill_color);
    n.fill_strength = (float)mj_num(mj_get(fl, "strength"), n.fill_strength);
    n.fill_yaw = (float)mj_num(mj_get(fl, "yaw"), n.fill_yaw);
    n.fill_pitch = (float)mj_num(mj_get(fl, "pitch"), n.fill_pitch);
    n.fill_follows = rdb(mj_get(fl, "follow_camera"), n.fill_follows);
    n.lit = rdb(mj_get(l, "lit"), n.lit);
    n.ambient = (float)mj_num(mj_get(l, "ambient"), n.ambient);
    n.diffuse = (float)mj_num(mj_get(l, "diffuse"), n.diffuse);
    n.light_yaw = (float)mj_num(mj_get(l, "yaw"), n.light_yaw);
    n.light_pitch = (float)mj_num(mj_get(l, "pitch"), n.light_pitch);
    n.light_follows = rdb(mj_get(l, "follow_camera"), n.light_follows);
    const MjVal* an = mj_get(v, "animation");
    n.anim_format = std::max(0, std::min(2, mj_int(mj_get(an, "format"), n.anim_format)));
    n.anim_fps = mj_int(mj_get(an, "fps"), n.anim_fps) == 60 ? 60 : 30;
    n.anim_scene = rdb(mj_get(an, "whole_scene"), n.anim_scene);
    n.anim_play = rdb(mj_get(an, "play"), n.anim_play);
    n.anim_start = (float)mj_num(mj_get(an, "start"), n.anim_start);
    n.anim_end = (float)mj_num(mj_get(an, "end"), n.anim_end);
    n.anim_loop = rdb(mj_get(an, "loop"), n.anim_loop);
    n.turn_deg = (float)mj_num(mj_get(an, "turntable"), n.turn_deg);
    n.turn_frames = std::max(1, mj_int(mj_get(an, "turntable_frames"), n.turn_frames));
    n.gif_transparent = rdb(mj_get(an, "gif_transparent"), n.gif_transparent);
    rd3(mj_get(an, "gif_background"), n.gif_bg);
    const MjVal* cp = mj_get(v, "capture");
    n.cap_window = rdb(mj_get(cp, "window"), n.cap_window);
    n.cap_w = mj_int(mj_get(cp, "width"), n.cap_w);
    n.cap_h = mj_int(mj_get(cp, "height"), n.cap_h);
    n.cap_transparent = rdb(mj_get(cp, "transparent"), n.cap_transparent);
    if (n.arena < 0 || n.arena >= MV_ARENAS) {
        n.arena = 0;
    }
    if (n.stage < 0 || n.stage >= MV_STAGES) {
        n.stage = 0;
    }
    if (n.time < 0 || n.time > 2) {
        n.time = 0;
    }

    std::vector<SceneObject> no;
    const MjVal* arr = mj_get(v, "objects");
    for (int i = 0; i < mj_len(arr); i++) {
        const MjVal* o = mj_at(arr, i);
        SceneObject x;
        std::vector<std::pair<int, MvJointEdit>> js;

        x.group = mj_int(mj_get(o, "group"), 0);
        x.id = mj_int(mj_get(o, "id"), 0);
        rd3(mj_get(o, "position"), x.pos);
        rd3(mj_get(o, "rotation"), x.rot);
        x.scale = (float)mj_num(mj_get(o, "scale"), 1.0);
        x.visible = rdb(mj_get(o, "visible"), true);
        x.set = mj_int(mj_get(o, "set"), 0);
        x.frame = (float)mj_num(mj_get(o, "frame"), 0.0);
        x.playing = rdb(mj_get(o, "playing"), false);
        x.speed = (float)mj_num(mj_get(o, "speed"), 1.0);
        x.keep_held = rdb(mj_get(o, "keep_held"), false);
        rd_joints(mj_get(o, "joints"), js);
        const MjVal* ik = mj_get(o, "ik");
        for (int k = 0; k < mj_len(ik); k++) {
            const MjVal* c = mj_at(ik, k);
            IkChain ch;
            ch.end = mj_int(mj_get(c, "end"), -1);
            ch.root = mj_int(mj_get(c, "root"), -1);
            ch.solver = std::strcmp(mj_str(mj_get(c, "solver"), ""), "ccd") == 0 ? IK_CCD : IK_TWO_BONE;
            rd3(mj_get(c, "target"), ch.target);
            rd3(mj_get(c, "pole"), ch.pole);
            ch.pinned = rdb(mj_get(c, "pinned"), false);
            if (ch.end >= 0 && ch.root >= 0) {
                x.ik.push_back(ch);
            }
        }
        for (auto& j : js) {
            if (j.first >= (int)x.edits.size()) {
                x.edits.resize((size_t)j.first + 1, MvJointEdit{ { 0, 0, 0 }, { 1, 1, 1 } });
            }
            x.edits[(size_t)j.first] = j.second;
        }
        no.push_back(std::move(x));
    }
    mj_free(v);
    s = n;
    objs = std::move(no);
    return true;
}

bool pose_save(const std::string& path, int group, int id, const ScenePose& p, std::string& err)
{
    std::string o = "{\n  \"format\": \"fk_pose\",\n  \"version\": 1,\n  \"group\": " + std::to_string(group) + ",\n  \"id\": " + std::to_string(id) +
                    ",\n  \"set\": " + std::to_string(p.set) + ",\n  \"frame\": " + num(p.frame) + ",\n  \"joints\": " + joints_json(p.joints, "    ") +
                    "\n}\n";
    return write_file(path, o, err);
}

bool pose_load(const std::string& path, int& group, int& id, ScenePose& p, std::string& err)
{
    MjVal* v = read_json(path, err);

    if (v == nullptr) {
        return false;
    }
    if (std::strcmp(mj_str(mj_get(v, "format"), ""), "fk_pose") != 0) {
        err = path + " is not a pose file";
        mj_free(v);
        return false;
    }
    group = mj_int(mj_get(v, "group"), 0);
    id = mj_int(mj_get(v, "id"), 0);
    p = ScenePose{};
    p.set = mj_int(mj_get(v, "set"), 0);
    p.frame = (float)mj_num(mj_get(v, "frame"), 0.0);
    rd_joints(mj_get(v, "joints"), p.joints);
    mj_free(v);
    return true;
}

} // namespace tk

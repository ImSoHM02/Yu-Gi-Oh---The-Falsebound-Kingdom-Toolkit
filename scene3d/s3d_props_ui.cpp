/*
 * Props in the shared 3D editor (s3d_props.h PropsEdit): objects, edits, placing, the Props frame, the selected prop's fields, the
 * meters and the "props." test actions. Where a prop stands: arena pieces are modelled where they stand in their own arena (far from
 * their origin), buildings and monsters round their own middle; so a prop's handles stand on the middle of its model's box (or of its
 * mesh's box) and a drop puts the bottom middle of that box on the ground under the pointer; the offset goes into the prop's position.
 */
#include "s3d_props.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "mv_gltfprop.h"
#include "tk_modelpane.h"
#include "tk_docks.h"
#include "tk_ui.h"

namespace tk::s3d {

namespace {

const char* const k_times[3] = { "Day", "Evening", "Night" }; /* the game's three environments, as show = [day, evening, night] */

std::string thousands(int v)
{
    return ui::thousands((unsigned long long)std::max(0, v));
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

} // namespace

std::string PropsEdit::group_label(const PropGroup& g)
{
    return g.name.empty() ? "Group " + std::to_string(g.id) : g.name;
}

void PropsEdit::edit(const std::function<void()>& f)
{
    if (changing) {
        changing();
    }
    f();
    if (changed) {
        changed();
    }
}

void PropsEdit::apply(const std::function<void()>& f)
{
    f();
    if (changed) {
        changed();
    }
}

int PropsEdit::group_for_new(const Editor& ed, const PropsPlace& pl) const
{
    if (ed.active_group >= 0 && pl.group(ed.active_group) != nullptr) {
        return ed.active_group;
    }
    return pl.groups.empty() ? 0 : pl.groups.front().id;
}

/* ---- objects ----------------------------------------------------------------------------------------------------------------------- */

void PropsEdit::fill(Editor& ed, Context& ctx, const PropsPlace* pl, const PropsReport* rep)
{
    ed.groups.clear();
    if (pl == nullptr) {
        return;
    }
    int t = std::clamp(ed.time, 0, 2);
    for (const PropGroup& g : pl->groups) {
        OutlinerGroup h;
        h.id = g.id;
        h.label = group_label(g);
        h.dim = !g.show[t];
        if (rep != nullptr) {
            auto it = rep->placement.find(g.id);
            auto np = rep->group_props.find(g.id);
            int n = np != rep->group_props.end() ? np->second : 0;
            if (n == 0) {
                h.note = "no props";
            } else if (it != rep->placement.end() && it->second >= 0) {
                h.note = "placement " + std::to_string(it->second);
            } else {
                h.note = "left out";
            }
        }
        ed.groups.push_back(h);
    }
    for (const Prop& p : pl->props) {
        Object o;
        Asset::parse(p.asset, o.asset);
        o.part = p.part;
        o.tag = kPropTag + p.id;
        o.group = p.group;
        o.name = "Prop " + std::to_string(p.id);
        std::memcpy(o.pos, p.pos, sizeof o.pos);
        std::memcpy(o.rot, p.rot, sizeof o.rot);
        for (int k = 0; k < 3; k++) {
            o.scale[k] = p.scale[k] * world_scale;
        }
        o.scale_unit = world_scale;
        const PropGroup* g = pl->group(p.group);
        o.shown = g == nullptr || g->show[t];
        o.fog = g == nullptr || g->fog;
        o.whole = false;
        o.scalable = true;
        o.anim_set = 0;
        V3 lo, hi;
        if (o.asset.kind != Asset::None && ed.object_box(ctx, o, lo, hi)) {
            V3 c = (lo + hi) * 0.5f;
            c.to(o.pivot);
            o.foot[0] = c.x, o.foot[1] = lo.y, o.foot[2] = c.z;
        }
        ed.objs.push_back(o);
    }
}

bool PropsEdit::take_edits(const Editor& ed, PropsPlace& pl) const
{
    bool any = false;
    for (const Object& o : ed.objs) {
        if (!is_prop(o)) {
            continue;
        }
        Prop* p = pl.prop(o.tag - kPropTag);
        if (p == nullptr) {
            continue;
        }
        for (int k = 0; k < 3; k++) {
            float sc = o.scale[k] / world_scale;
            if (p->pos[k] != o.pos[k] || p->rot[k] != o.rot[k] || p->scale[k] != sc) {
                any = true;
            }
            p->pos[k] = o.pos[k];
            p->rot[k] = o.rot[k];
            p->scale[k] = sc;
        }
    }
    return any;
}

void PropsEdit::check(Editor& ed, Context& ctx, const PropsPlace* pl, const PropsBase& base, PropsReport& out)
{
    props_check(pl, base,
                [&](const std::string& asset, std::string& why) -> const ArcInfo* {
                    Asset a;
                    if (!Asset::parse(asset, a)) {
                        why = "not a reference";
                        return nullptr;
                    }
                    if (a.kind == Asset::File && doc.files.count(a.file) == 0) {
                        why = "the file " + a.file + " is not in the mod";
                        return nullptr;
                    }
                    return ed.arc_info(ctx, a, &why);
                },
                out);
}

/* ---- placing and editing ----------------------------------------------------------------------------------------------------------- */

std::string PropsEdit::refuse(Editor& ed, Context& ctx, const Asset& a, int part)
{
    std::string why;
    if (!props_asset_ok(a.key(), why)) {
        return why;
    }
    const ArcInfo* ai = ed.arc_info(ctx, a, &why);
    if (ai == nullptr) {
        return "The asset cannot be read (" + why + ").";
    }
    if (!ai->ok) {
        return "Not a prop's archive: " + ai->why + ".";
    }
    if (part >= (int)ai->parts.size()) {
        return "The asset has no mesh " + std::to_string(part) + ".";
    }
    if (part >= 0 && !ai->parts[(size_t)part].ok) {
        return "Mesh " + std::to_string(part) + " cannot stand alone as a prop: it " + ai->parts[(size_t)part].why + ".";
    }
    return std::string();
}

bool PropsEdit::place(Editor& ed, Context& ctx, PropsPlace& pl, const Asset& a0, int part, const float* at, std::string& why)
{
    Asset a = a0;
    why = refuse(ed, ctx, a, part);
    if (!why.empty()) {
        return false;
    }
    int id = pl.new_prop_id();
    if (id < 0) {
        why = "Every prop number (0 to 4095) is taken on this place.";
        return false;
    }
    if (a.kind == Asset::File && doc.files.count(a.file) == 0) {
        /* a file of the mod that is not a prop's yet (an arena's own piece): copied as props/<name> */
        std::vector<uint8_t> b;
        if (!ed.asset_raw(ctx, a, b)) {
            why = "the file is not read";
            return false;
        }
        a.file = doc.add_file(a.file, b);
    }
    Prop p;
    p.id = id;
    p.asset = a.key();
    p.part = part;
    p.group = group_for_new(ed, pl);
    for (int k = 0; k < 3; k++) {
        p.scale[k] = 1.0f;
    }
    /* the bottom middle of the model's box onto the ground point (drop where you click) */
    Object o;
    o.asset = a;
    o.part = part;
    for (int k = 0; k < 3; k++) {
        o.scale[k] = world_scale;
    }
    V3 lo, hi, g;
    float foot[3] = { 0, 0, 0 };
    if (ed.object_box(ctx, o, lo, hi)) {
        V3 c = (lo + hi) * 0.5f;
        foot[0] = c.x, foot[1] = lo.y, foot[2] = c.z;
    }
    if (at != nullptr) {
        g = V3(at);
    } else {
        ed.ground_at_center(ctx, g);
    }
    if (ed.snap_grid && ed.grid > 0) {
        g.x = std::round(g.x / ed.grid) * ed.grid;
        g.z = std::round(g.z / ed.grid) * ed.grid;
    }
    for (int k = 0; k < 3; k++) {
        p.pos[k] = g[k] - foot[k] * world_scale;
    }
    apply([&]() {
        pl.need_group(p.group);
        pl.props.push_back(p);
        pl.tidy();
    });
    ed.sel.clear();
    ed.marker_sel = -1;
    ed.active_group = p.group;
    /* the host rebuilds its objects on `changed`; select the new prop there */
    for (int i = 0; i < (int)ed.objs.size(); i++) {
        if (ed.objs[(size_t)i].tag == kPropTag + id) {
            ed.sel.push_back(i);
        }
    }
    ctx.log(Level::Info, "%s: prop %d shows %s%s in %s.", ed.place_label.c_str(), id, p.asset.c_str(), part >= 0 ? (" mesh " + std::to_string(part)).c_str() : "",
            group_label(*pl.group(p.group)).c_str());
    return true;
}

bool PropsEdit::duplicate(Editor& ed, PropsPlace& pl, const std::vector<int>& sel, std::string& why)
{
    std::vector<Prop> copies;
    std::vector<int> ids;
    int next = pl.new_prop_id();
    for (int i : sel) {
        if (i < 0 || i >= (int)ed.objs.size() || !is_prop(ed.objs[(size_t)i])) {
            continue;
        }
        const Prop* p = pl.prop(ed.objs[(size_t)i].tag - kPropTag);
        if (p == nullptr) {
            continue;
        }
        if (next < 0 || next > FK_PROPS_INDEX_MAX) {
            why = "Every prop number (0 to 4095) is taken on this place.";
            break;
        }
        Prop c = *p;
        c.id = next++;
        c.pos[0] += 40.0f; /* beside the original */
        copies.push_back(c);
        ids.push_back(c.id);
    }
    if (copies.empty()) {
        if (why.empty()) {
            why = "Select props to duplicate.";
        }
        return false;
    }
    apply([&]() {
        for (const Prop& c : copies) {
            pl.props.push_back(c);
        }
        pl.tidy();
    });
    ed.sel.clear();
    ed.marker_sel = -1;
    for (int i = 0; i < (int)ed.objs.size(); i++) {
        for (int id : ids) {
            if (ed.objs[(size_t)i].tag == kPropTag + id) {
                ed.sel.push_back(i);
            }
        }
    }
    return true;
}

bool PropsEdit::remove(Editor& ed, PropsPlace& pl, const std::vector<int>& sel)
{
    std::vector<int> ids;
    for (int i : sel) {
        if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
            ids.push_back(ed.objs[(size_t)i].tag - kPropTag);
        }
    }
    if (ids.empty()) {
        return false;
    }
    apply([&]() {
        pl.props.erase(std::remove_if(pl.props.begin(), pl.props.end(), [&](const Prop& p) { return std::find(ids.begin(), ids.end(), p.id) != ids.end(); }),
                       pl.props.end());
    });
    ed.sel.clear();
    return true;
}

bool PropsEdit::add_file(Editor& ed, Context& ctx, PropsPlace& pl, const std::string& path, std::string& why)
{
    std::vector<uint8_t> b;
    if (!read_file(path, b)) {
        why = "cannot be read";
        return false;
    }
    ArcInfo ai;
    if (!arc_info(b.data(), b.size(), ai)) {
        why = "not a prop's archive: " + ai.why;
        return false;
    }
    if (b.size() > FK_SCENE_ROOM) {
        why = "larger than the scene buffer";
        return false;
    }
    std::string p = doc.add_file(path, b);
    Asset a;
    a.kind = Asset::File;
    a.file = p;
    ed.forget_model(a);
    return place(ed, ctx, pl, a, -1, nullptr, why);
}

/* ---- props from glTF ---------------------------------------------------------------------------------------------------------------- */

namespace {

const char* const k_tex_formats[4] = { "Automatic", "CMPR", "RGB5A3", "RGBA8" };
const int k_tex_format_ids[4] = { -1, 14, 5, 6 };

int tex_format_index(int fmt)
{
    for (int i = 0; i < 4; i++) {
        if (k_tex_format_ids[i] == fmt) {
            return i;
        }
    }
    return 0;
}

std::string file_name(const std::string& path)
{
    size_t sl = path.find_last_of("/\\");
    return sl == std::string::npos ? path : path.substr(sl + 1);
}

/* the glTF's model file: its bytes and the converter's report; false and why when it is refused */
bool convert_gltf(const GltfSource& g, std::vector<uint8_t>& out, PropsEdit::GltfReport& rep, std::string& why)
{
    MvPropOptions po;
    MvPropReport r;
    char err[400] = "", sum[600];
    size_t n = 0;

    mv_prop_options_default(&po);
    po.scale = g.scale;
    po.tex_format = g.tex_format;
    po.no_mipmaps = g.mipmaps ? 0 : 1;
    uint8_t* b = mv_gltf_prop(g.src.c_str(), &po, &n, &r, err, sizeof err);
    rep = PropsEdit::GltfReport{};
    for (const char* p = r.lines; *p != '\0';) {
        const char* nl = std::strchr(p, '\n');
        std::string l(p, nl != nullptr ? (size_t)(nl - p) : std::strlen(p));
        if (!l.empty()) {
            rep.lines.push_back(l);
        }
        p = nl != nullptr ? nl + 1 : p + std::strlen(p);
    }
    rep.warnings = r.warnings;
    if (b == nullptr) {
        why = err;
        return false;
    }
    out.assign(b, b + n);
    std::free(b);
    ArcInfo ai;
    if (!arc_info(out.data(), out.size(), ai)) {
        why = "the converted model is not a prop's archive: " + ai.why; /* a converter fault: the game would refuse it */
        return false;
    }
    mv_prop_summary(&r, sum, sizeof sum);
    rep.summary = sum;
    return true;
}

} // namespace

namespace {

std::string bytes_hash(const std::vector<uint8_t>& b)
{
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) {
        h = (h ^ c) * 1099511628211ull;
    }
    char s[24];
    std::snprintf(s, sizeof s, "%016llx", (unsigned long long)h);
    return s;
}

std::string sources_file(Context& ctx)
{
    return ctx.user_dir() + "/gltf_sources.txt";
}

} // namespace

void PropsEdit::remember_source(Context& ctx, const std::string& file)
{
    auto g = doc.gltf.find(file);
    auto b = doc.files.find(file);
    if (g == doc.gltf.end() || b == doc.files.end() || g->second.src.empty()) {
        return;
    }
    std::ofstream o(std::filesystem::path(std::u8string((const char8_t*)sources_file(ctx).data(), sources_file(ctx).size())), std::ios::app | std::ios::binary);
    if (o) {
        o << bytes_hash(b->second) << '\t' << file_name(file) << '\t' << g->second.src << '\n';
    }
}

bool PropsEdit::find_source(Context& ctx, const std::string& file)
{
    auto g = doc.gltf.find(file);
    if (g == doc.gltf.end()) {
        return false;
    }
    if (!g->second.src.empty()) {
        return true; /* the stage project's, or found before */
    }
    auto b = doc.files.find(file);
    if (b == doc.files.end()) {
        return false;
    }
    std::string key = bytes_hash(b->second) + '\t' + file_name(file) + '\t';
    if (!source_looked.insert(file + '\t' + key).second) {
        return false; /* looked up before for these bytes */
    }
    std::vector<uint8_t> t;
    if (!read_file(sources_file(ctx), t)) {
        return false;
    }
    std::string text(t.begin(), t.end()), found;
    for (size_t p = 0; p < text.size();) {
        size_t nl = text.find('\n', p);
        std::string l = text.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        p = nl == std::string::npos ? text.size() : nl + 1;
        if (l.compare(0, key.size(), key) == 0) {
            found = l.substr(key.size()); /* the last record of these bytes wins */
        }
    }
    if (!found.empty() && found.back() == '\r') {
        found.pop_back();
    }
    g->second.src = found;
    return !found.empty();
}

bool PropsEdit::reimport_or_ask(Editor& ed, Context& ctx, const std::string& file, std::string& why)
{
    auto it = doc.gltf.find(file);
    if (it == doc.gltf.end()) {
        why = file + " was not made from a glTF";
        return false;
    }
    if (find_source(ctx, file)) {
        return reimport(ed, ctx, file, why);
    }
    if (ctx.dialog_open()) {
        why = "a dialog is open";
        return false;
    }
    PropsEdit* self = this;
    Editor* e = &ed;
    ctx.open_file_dialog("props_gltf_source", ("Which glTF is " + file + " made from?").c_str(), { { "glTF model (*.gltf, *.glb)", "gltf;glb" } },
                         ctx.setting("props_gltf_dir"), [self, e, file](Context& c, const std::string& path) {
                             auto g = self->doc.gltf.find(file);
                             if (g == self->doc.gltf.end()) {
                                 return;
                             }
                             g->second.src = path;
                             std::string w;
                             if (!self->reimport(*e, c, file, w)) {
                                 c.log(Level::Error, "Props: %s: %s.", path.c_str(), w.c_str());
                             }
                         });
    ctx.log(Level::Info, "Props: %s: its glTF is not known on this computer; choose it.", file.c_str());
    return true;
}

bool PropsEdit::add_gltf(Editor& ed, Context& ctx, PropsPlace* pl, const std::string& path, std::string& why, std::string* out)
{
    GltfSource g;
    g.src = path;
    float s = (float)std::atof(ctx.setting("props_gltf_scale", "10").c_str());
    g.scale = s > 0 ? s : 10.0f;
    g.tex_format = std::atoi(ctx.setting("props_gltf_tex", "-1").c_str());
    g.mipmaps = ctx.setting("props_gltf_mip", "1") != "0";
    std::vector<uint8_t> b;
    GltfReport rep;
    if (!convert_gltf(g, b, rep, why)) {
        for (const std::string& l : rep.lines) {
            ctx.log(Level::Info, "Props: %s: %s", file_name(path).c_str(), l.c_str());
        }
        return false;
    }
    std::string stem = file_name(path);
    size_t dot = stem.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        stem = stem.substr(0, dot);
    }
    if (changing) { /* one undo step (the host's) for the file and its prop */
        changing();
    } else {
        ed.push_undo();
    }
    std::string p = doc.add_file(stem + ".dat", b);
    doc.file_from[p] = file_name(path);
    doc.gltf[p] = g;
    gltf_reports[p] = rep;
    remember_source(ctx, p);
    for (const std::string& l : rep.lines) {
        ctx.log(l.rfind("warning:", 0) == 0 ? Level::Warn : Level::Info, "Props: %s: %s", file_name(path).c_str(), l.c_str());
    }
    ctx.log(Level::Info, "Props: %s converted as %s: %s.", file_name(path).c_str(), p.c_str(), rep.summary.c_str());
    if (out != nullptr) {
        *out = p;
    }
    Asset a;
    a.kind = Asset::File;
    a.file = p;
    ed.forget_model(a);
    if (pl != nullptr) {
        return place(ed, ctx, *pl, a, -1, nullptr, why);
    }
    if (changed) {
        changed();
    }
    return true;
}

bool PropsEdit::reimport(Editor& ed, Context& ctx, const std::string& file, std::string& why, bool quiet)
{
    auto it = doc.gltf.find(file);
    if (it == doc.gltf.end()) {
        why = file + " was not made from a glTF";
        return false;
    }
    if (!find_source(ctx, file)) {
        why = "the glTF of " + file + " is not known on this computer";
        return false;
    }
    std::vector<uint8_t> b;
    GltfReport rep;
    if (!convert_gltf(it->second, b, rep, why)) {
        gltf_reports[file] = rep;
        return false;
    }
    if (changing && !quiet) {
        changing();
    }
    doc.files[file] = b;
    gltf_reports[file] = rep;
    remember_source(ctx, file);
    Asset a;
    a.kind = Asset::File;
    a.file = file;
    ed.forget_model(a);
    boxes.clear(); /* the props' boxes are the model's */
    for (const std::string& l : rep.lines) {
        ctx.log(l.rfind("warning:", 0) == 0 ? Level::Warn : Level::Info, "Props: %s: %s", file_name(it->second.src).c_str(), l.c_str());
    }
    ctx.log(Level::Info, "Props: %s re-imported from %s: %s.", file.c_str(), it->second.src.c_str(), rep.summary.c_str());
    if (changed && !quiet) {
        changed();
    }
    return true;
}

void PropsEdit::mod_actions(Context& ctx, Editor& ed, PropsPlace* pl)
{
    if (ui::button("Add glTF" TK_ELLIPSIS, ui::Button_Small, nullptr,
                   "A model of your own (.gltf or .glb) as a prop: converted into a model file of the mod (props/<name>.dat) and placed",
                   !ctx.dialog_open() && !ed.rules.read_only)) {
        PropsEdit* self = this;
        Editor* e = &ed;
        bool have = pl != nullptr, battle = have && pl->battle;
        int pid = have ? pl->id : 0;
        ctx.open_file_dialog("props_gltf", "Choose a glTF model for a prop", { { "glTF model (*.gltf, *.glb)", "gltf;glb" } }, ctx.setting("props_gltf_dir"),
                             [self, e, have, battle, pid](Context& c, const std::string& path) {
                                 std::string why;
                                 size_t sl = path.find_last_of("/\\");
                                 c.set_setting("props_gltf_dir", sl == std::string::npos ? std::string() : path.substr(0, sl));
                                 if (!self->add_gltf(*e, c, have ? &self->doc.get(battle, pid) : nullptr, path, why)) {
                                     c.log(Level::Error, "Props: %s: %s.", path.c_str(), why.c_str());
                                 }
                             });
    }
    ImGui::SameLine();
    float s = (float)std::atof(ctx.setting("props_gltf_scale", "10").c_str());
    int tf = std::atoi(ctx.setting("props_gltf_tex", "-1").c_str());
    char b[120];
    std::snprintf(b, sizeof b, "%g units per metre, textures %s", s > 0 ? s : 10.0f, tex_format_index(tf) == 0 ? "automatic" : k_tex_formats[tex_format_index(tf)]);
    ImGui::AlignTextToFramePadding();
    ui::text_fit(b, ImGui::GetContentRegionAvail().x, ui::pal().dim, false);
    if (ImGui::IsItemHovered()) {
        ui::tooltip("How Add glTF converts: 1 m of the model becomes this many units (a base building is about 90 x 44 x 60, a monster about "
                    "25 tall). Pick a file made from a glTF to change them, then Re-import.");
    }
}

void PropsEdit::mod_item(Context& ctx, Editor& ed, const Asset& a, float width)
{
    auto it = doc.gltf.find(a.file);
    if (it == doc.gltf.end()) {
        return;
    }
    find_source(ctx, a.file);
    GltfSource& g = it->second;
    ImGui::PushID(a.file.c_str());
    {
        ui::FontScope fs(ui::Font::Caption);
        ui::text_fit(g.src.empty() ? std::string("Its glTF is not known on this computer: Re-import asks for it") : "From " + g.src, width,
                     ui::pal().dim);
    }
    bool opts_changed = false;
    if (ui::begin_props("##gltfopt", 74)) {
        ui::prop_label("Scale");
        float s = g.scale;
        if (ui::drag_float("##gsc", &s, 0.05f, 0.01f, 1000.0f, "%.2f units/m", std::max(ui::px(60), width - ui::px(82)))) {
            g.scale = std::clamp(s, 0.01f, 1000.0f);
            opts_changed = true;
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Model units per metre of the glTF (10: a 1 m cube is 10 units; a base building is about 90 x 44 x 60)");
        }
        ui::prop_label("Textures");
        int ti = tex_format_index(g.tex_format);
        if (ui::begin_combo("##gtf", k_tex_formats[ti], std::max(ui::px(60), width - ui::px(82)))) {
            for (int i = 0; i < 4; i++) {
                if (ImGui::Selectable(k_tex_formats[i], ti == i) && ti != i) {
                    g.tex_format = k_tex_format_ids[i];
                    opts_changed = true;
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Automatic: CMPR for opaque textures, RGB5A3 for textures with alpha. RGBA8 keeps every colour at four times "
                        "CMPR's bytes.");
        }
        ui::prop_label("Mip levels");
        bool mip = g.mipmaps;
        if (ui::checkbox("##gmip", &mip, "Smaller copies of each texture for the distance (as the game's scenery has)")) {
            g.mipmaps = mip;
            opts_changed = true;
        }
        ui::end_props();
    }
    if (opts_changed) { /* the next Add glTF takes them too */
        char b[32];
        std::snprintf(b, sizeof b, "%g", g.scale);
        ctx.set_setting("props_gltf_scale", b);
        ctx.set_setting("props_gltf_tex", std::to_string(g.tex_format));
        ctx.set_setting("props_gltf_mip", g.mipmaps ? "1" : "0");
    }
    auto rp = gltf_reports.find(a.file);
    if (rp != gltf_reports.end()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
        {
            ui::FontScope fs(ui::Font::Caption);
            ui::text_dim("%s", rp->second.summary.c_str());
        }
        int shown = 0;
        for (const std::string& l : rp->second.lines) {
            if (l.rfind("warning: ", 0) == 0 && shown++ < 2) {
                ui::status(ui::Status::Warn, l.substr(9).c_str());
            }
        }
        if (shown > 2) {
            ui::text_dim("%d more warnings in the report", shown - 2);
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
}

void PropsEdit::mod_item_actions(Context& ctx, Editor& ed, const Asset& a)
{
    auto it = doc.gltf.find(a.file);
    if (it == doc.gltf.end()) {
        return;
    }
    const GltfSource& g = it->second;
    ImGui::PushID(a.file.c_str());
    ImGui::SameLine();
    if (ui::button("Re-import", ui::Button_Small, nullptr,
                   (g.src.empty() ? std::string("Choose the glTF this file was made from (this computer does not know it) and convert it again")
                                  : "Convert " + file_name(g.src) + " again (an edited model, or the options below): every prop that uses it shows the new model")
                       .c_str(),
                   !ed.rules.read_only)) {
        std::string why;
        if (!reimport_or_ask(ed, ctx, a.file, why)) {
            ctx.log(Level::Error, "Props: %s: %s.", g.src.c_str(), why.c_str());
        }
    }
    auto rp = gltf_reports.find(a.file);
    if (rp != gltf_reports.end()) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        if (ui::link("Report", "Every line of the last conversion")) {
            ImGui::OpenPopup("##gltfrep");
        }
        if (ImGui::BeginPopup("##gltfrep")) {
            ImGui::TextUnformatted((file_name(g.src) + " as " + a.file).c_str());
            ui::text_dim("%s", rp->second.summary.c_str());
            for (const std::string& l : rp->second.lines) {
                if (l.rfind("warning: ", 0) == 0) {
                    ui::status(ui::Status::Warn, l.substr(9).c_str());
                } else {
                    ImGui::TextUnformatted(l.c_str());
                }
            }
            ImGui::EndPopup();
        }
    }
    ImGui::PopID();
}

void PropsEdit::mod_assets(std::vector<AssetItem>& out) const
{
    for (const auto& f : doc.files) {
        bool have = false;
        for (const AssetItem& it : out) {
            have = have || (it.asset.kind == Asset::File && it.asset.file == f.first);
        }
        if (have) {
            continue;
        }
        AssetItem it;
        it.asset.kind = Asset::File;
        it.asset.file = f.first;
        auto fr = doc.file_from.find(f.first);
        it.label = fr != doc.file_from.end() ? fr->second : f.first;
        it.short_label = it.label;
        if (doc.gltf.count(f.first) != 0) { /* made from a glTF: named by its file in the mod (two scales of one glTF are two files) */
            std::string stem = f.first.substr(f.first.find_last_of('/') + 1);
            stem = stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".dat") == 0 ? stem.substr(0, stem.size() - 4) : stem;
            it.short_label = stem;
            it.label = stem + " (from " + it.label + ")";
        }
        it.size = (uint32_t)f.second.size();
        out.push_back(it);
    }
}

bool PropsEdit::asset_bytes(const Asset& a, std::vector<uint8_t>& out) const
{
    auto it = doc.files.find(a.file);
    if (a.kind != Asset::File || it == doc.files.end()) {
        return false;
    }
    out = it->second;
    return true;
}

/* ---- panels ------------------------------------------------------------------------------------------------------------------------ */

namespace {

const char* const kDlTip = "Display lists of every prop: the geometry the game draws every frame, 8 MB a place, all mods together (the game leaves "
                           "the props past it out); a single mesh counts its own";

/* "Display lists 2.4 of 8 MB" (MB of 1,048,576 bytes, as the game counts them) */
std::string dl_meter_text(const PropsReport& rep)
{
    double mb = (double)rep.dl / 1048576.0;
    char b[64];
    if (rep.dl > 0 && mb < 0.01) {
        std::snprintf(b, sizeof b, "Display lists 0.01 of %u MB", FK_PROPS_DL_BYTES >> 20);
    } else {
        std::snprintf(b, sizeof b, mb < 1.0 ? "Display lists %.2f of %u MB" : "Display lists %.1f of %u MB", mb, FK_PROPS_DL_BYTES >> 20);
    }
    return b;
}

/* at the budget: a prop is left out for it, or the props fill it */
bool dl_full(const PropsReport& rep)
{
    return !rep.dl_left_out.empty() || rep.dl >= FK_PROPS_DL_BYTES;
}

} // namespace

void PropsEdit::meters(const PropsReport& rep, float width)
{
    struct M {
        const char* name;
        long long v, lim;
    } ms[5] = { { "Props", rep.props, FK_PROPS_PER_PLACE }, { "Monsters", rep.monsters, FK_PROPS_MONSTERS }, { "Meshes", rep.meshes, FK_PROPS_MESHES },
                { "Joints", rep.joints, FK_PROPS_JOINTS }, { "Display lists", (long long)rep.dl, (long long)FK_PROPS_DL_BYTES } };
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    float gap = std::round(ui::px(12)), cw = std::floor((w - gap * 4) / 5);
    ImVec2 start = ImGui::GetCursorScreenPos();
    float h = std::round(ui::px(4));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < 5; i++) {
        float x = start.x + i * (cw + gap);
        ImGui::SetCursorScreenPos(ImVec2(x, start.y));
        char b[80];
        if (i == 4) {
            std::snprintf(b, sizeof b, "%s", dl_meter_text(rep).c_str());
        } else {
            std::snprintf(b, sizeof b, "%s %s of %s", ms[i].name, thousands((int)ms[i].v).c_str(), thousands((int)ms[i].lim).c_str());
        }
        bool full = i == 4 ? dl_full(rep) : ms[i].v >= ms[i].lim;
        ui::text_fit(b, cw, full ? ui::status_color(ui::Status::Warn) : ui::pal().dim);
        if (ImGui::IsItemHovered()) {
            static const char* const tips[5] = { "Props on this place, all mods together (the game leaves the props past the limit out)",
                                                 "Monster props on this place (each animates its own skeleton)",
                                                 "Meshes of every prop (each is drawn every frame); a single mesh counts one",
                                                 "Joints of every prop (each copy builds its own); a single mesh counts eight", kDlTip };
            ui::tooltip(tips[i]);
        }
        ImVec2 p(x, ImGui::GetCursorScreenPos().y);
        dl->AddRectFilled(p, ImVec2(p.x + cw, p.y + h), ui::pal().well, 2.0f);
        dl->AddRect(p, ImVec2(p.x + cw, p.y + h), ui::pal().line, 2.0f);
        float f = std::min(1.0f, (float)ms[i].v / (float)ms[i].lim);
        dl->AddRectFilled(p, ImVec2(p.x + cw * f, p.y + h), full ? ui::status_color(ui::Status::Warn) : ui::pal().dim, 2.0f);
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + ImGui::GetTextLineHeightWithSpacing() + h));
    ImGui::Dummy(ImVec2(w, ui::px(2)));
}

void PropsEdit::meter_items(const PropsReport& rep, std::vector<ui::Meter>& out)
{
    struct M {
        const char* name;
        long long v, lim;
        const char* tip;
    } ms[4] = { { "Props", rep.props, FK_PROPS_PER_PLACE, "Props on this place, all mods together (the game leaves the props past the limit out)" },
                { "Monsters", rep.monsters, FK_PROPS_MONSTERS, "Monster props on this place (each animates its own skeleton)" },
                { "Meshes", rep.meshes, FK_PROPS_MESHES, "Meshes of every prop (each is drawn every frame); a single mesh counts one" },
                { "Joints", rep.joints, FK_PROPS_JOINTS, "Joints of every prop (each copy builds its own); a single mesh counts eight" } };
    for (const M& m : ms) {
        ui::Meter o;
        o.text = std::string(m.name) + " " + ui::thousands((unsigned long long)m.v) + " of " + ui::thousands((unsigned long long)m.lim);
        o.frac = (float)m.v / (float)m.lim;
        o.limit = m.v >= m.lim;
        o.tip = m.tip;
        out.push_back(o);
    }
    ui::Meter o;
    o.text = dl_meter_text(rep);
    o.frac = (float)((double)rep.dl / (double)FK_PROPS_DL_BYTES);
    o.limit = dl_full(rep);
    o.tip = kDlTip;
    out.push_back(o);
}

void PropsEdit::frame(Context& ctx, Editor& ed, PropsPlace& pl, const PropsBase& base, const PropsReport& rep, bool* fold, bool can_edit)
{
    std::string sub = std::to_string(pl.props.size()) + " prop" + (pl.props.size() == 1 ? "" : "s") + ", " + std::to_string(pl.groups.size()) + " group" +
                      (pl.groups.size() == 1 ? "" : "s");
    if (!begin_fold("Props", fold, sub.c_str())) {
        end_fold();
        return;
    }
    ui::rich("~~Free placements: " + props_free_text(base) + ". Each group of props fills one.~~");
    int ag = ed.active_group >= 0 && pl.group(ed.active_group) != nullptr ? ed.active_group : (pl.groups.empty() ? -1 : pl.groups.front().id);
    /* the groups */
    if (ui::begin_table("##pgroups", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Group");
        ImGui::TableSetupColumn("Props", ImGuiTableColumnFlags_WidthFixed, ui::px(44));
        ImGui::TableSetupColumn("Placement", ImGuiTableColumnFlags_WidthFixed, ui::px(84));
        static const char* const hd[] = { "Group", "Props", "Placement" };
        static const bool right[] = { false, true, false };
        ui::table_headers(hd, 3, right);
        for (const PropGroup& g : pl.groups) {
            ImGui::PushID(g.id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ui::selectable_row("##g", g.id == ag)) {
                ed.select_group(g.id, ImGui::GetIO().KeyCtrl);
            }
            ImGui::SameLine();
            ui::text_fit(group_label(g), 0, g.show[std::clamp(ed.time, 0, 2)] ? 0 : ui::pal().dim);
            ImGui::TableNextColumn();
            int n = 0;
            for (const Prop& p : pl.props) {
                n += p.group == g.id ? 1 : 0;
            }
            ui::cell_right(std::to_string(n).c_str(), ui::Font::MonoCaption);
            ImGui::TableNextColumn();
            auto it = rep.placement.find(g.id);
            if (n == 0) {
                ui::text_fit("none", 0, ui::pal().dim);
            } else if (it != rep.placement.end() && it->second >= 0) {
                ui::text_mono("%d", it->second);
            } else {
                ui::text_fit("left out", 0, ui::status_color(ui::Status::Error));
            }
            ImGui::PopID();
        }
        ui::end_table();
    }
    ImGui::BeginDisabled(!can_edit);
    if (ui::button("New group", ui::Button_Small, nullptr, "A group of its own (it fills a placement of its own; its props share their models)",
                   pl.new_group_id() >= 0)) {
        int g = pl.new_group_id();
        edit([&]() { pl.need_group(g).name = "Group " + std::to_string(g); });
        ed.active_group = g;
        ed.sel.clear();
    }
    ImGui::SameLine();
    if (ui::button("Move selected here", ui::Button_Small, nullptr, "Put the selected props into this group", ag >= 0 && !ed.sel.empty())) {
        edit([&]() {
            for (int i : ed.sel) {
                if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
                    if (Prop* p = pl.prop(ed.objs[(size_t)i].tag - kPropTag)) {
                        p->group = ag;
                    }
                }
            }
        });
    }
    ImGui::SameLine();
    if (ui::button("Add file" TK_ELLIPSIS, ui::Button_Small, nullptr, "A model archive of your own (.dat) as a prop: copied into the mod folder's props/",
                   !ctx.dialog_open())) {
        PropsEdit* self = this;
        Editor* e = &ed;
        bool battle = pl.battle;
        int pid = pl.id;
        ctx.open_file_dialog("props_file", "Choose a model archive for a prop", { { "HSD archive", "dat" } }, ctx.setting("props_file_dir"),
                             [self, e, battle, pid](Context& c, const std::string& path) {
                                 std::string why;
                                 size_t sl = path.find_last_of("/\\");
                                 c.set_setting("props_file_dir", sl == std::string::npos ? std::string() : path.substr(0, sl));
                                 self->changing ? self->changing() : (void)0;
                                 if (!self->add_file(*e, c, self->doc.get(battle, pid), path, why)) {
                                     c.log(Level::Error, "Props: %s: %s.", path.c_str(), why.c_str());
                                 }
                             });
    }
    ImGui::EndDisabled();
    /* the active group's settings */
    PropGroup* g = ag >= 0 ? pl.group(ag) : nullptr;
    if (g != nullptr) {
        if (ui::begin_props("##pgrp", 84)) {
            ui::prop_heading(group_label(*g).c_str());
            ImGui::BeginDisabled(!can_edit);
            ui::prop_label("Name");
            char buf[64];
            std::snprintf(buf, sizeof buf, "%s", name_edit == g->id ? name_buf : g->name.c_str());
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (ImGui::InputText("##pgname", buf, sizeof buf)) {
                std::snprintf(name_buf, sizeof name_buf, "%s", buf);
                name_edit = g->id;
            }
            if (ImGui::IsItemDeactivated() && name_edit == g->id) {
                std::string nn = name_buf;
                name_edit = -1;
                if (nn != g->name) {
                    edit([&]() { g->name = nn; });
                    g = pl.group(ag);
                }
            }
            ui::prop_label("Placement");
            std::string pv = g->place < 0 ? "The first free one" : std::to_string(g->place);
            if (ui::begin_combo("##pgplace", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                if (ImGui::Selectable("The first free one", g->place < 0)) {
                    edit([&]() { g->place = -1; });
                }
                for (int i = 0; i < 20; i++) {
                    std::string why;
                    bool ok = props_placement_usable(base, i, &why);
                    std::string l = std::to_string(i) + (!ok ? "  (" + why + ")" : base.piece[i] ? "  holds a piece (replace it)" : "  free");
                    if (ImGui::Selectable((l + "##pp" + std::to_string(i)).c_str(), g->place == i, ok ? 0 : ImGuiSelectableFlags_Disabled)) {
                        int v = i;
                        edit([&]() { g->place = v; });
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The scenery placement the group's props fill. A placement that holds a piece of the place needs Replace.");
            }
            ui::prop_label("Replace");
            bool rp = g->replace;
            if (ui::checkbox("##pgrep", &rp, "The group may take a placement that holds a piece (the piece is left out)")) {
                edit([&]() { g->replace = rp; });
            }
            ui::prop_label("Shown");
            for (int t = 0; t < 3; t++) {
                if (t > 0) {
                    ImGui::SameLine();
                }
                bool v = g->show[t];
                if (ui::checkbox((std::string(k_times[t]) + "##pgs" + std::to_string(t)).c_str(), &v, "Shown at this time of day")) {
                    int tt = t;
                    edit([&]() { g->show[tt] = v; });
                }
            }
            ui::prop_label("Fog, shadow");
            bool fg = g->fog, sh = g->shadow;
            if (ui::checkbox("Fog##pgfog", &fg, "The props take the place's fog")) {
                edit([&]() { g->fog = fg; });
            }
            ImGui::SameLine();
            if (ui::checkbox("Shadow##pgsh", &sh, "The props go into the shadow pass")) {
                edit([&]() { g->shadow = sh; });
            }
            ImGui::EndDisabled();
            ui::end_props();
        }
        if (ui::button("Select its props", ui::Button_Small, nullptr, "Select every prop of the group in the view")) {
            ed.select_group(g->id);
        }
        ImGui::SameLine();
        int gid = g->id;
        bool has = false;
        for (const Prop& p : pl.props) {
            has = has || p.group == gid;
        }
        if (ui::button("Remove group", ui::Button_Small, nullptr, has ? "Its props go to the first other group" : "Take the empty group out", can_edit &&
                                                                                                                                           (pl.groups.size() > 1 || !has))) {
            edit([&]() {
                int to = -1;
                for (const PropGroup& o : pl.groups) {
                    if (o.id != gid && to < 0) {
                        to = o.id;
                    }
                }
                for (Prop& p : pl.props) {
                    if (p.group == gid) {
                        p.group = to;
                    }
                }
                pl.groups.erase(std::remove_if(pl.groups.begin(), pl.groups.end(), [&](const PropGroup& x) { return x.id == gid; }), pl.groups.end());
            });
            ed.active_group = -1;
        }
    } else {
        ui::empty_state("No props yet", world_scale > 1.0f ? "Place any model from Assets: whole pieces, single meshes, monsters, cut-scene models or a "
                                                             "file of your own; or paint many with Scatter."
                                                           : "Switch the asset browser to **Props** and place any model: whole pieces, single meshes, "
                                                             "monsters, cut-scene models or a file of your own.");
    }
    if (frame_extra) {
        frame_extra();
    }
    end_fold();
}

void PropsEdit::selected(Context& ctx, Editor& ed, PropsPlace& pl, const Prop& p0, const PropsReport& rep)
{
    Prop p = p0;
    if (ui::begin_props("##propsel", 70)) {
        ui::prop_label("Asset");
        {
            ui::FontScope fs(ui::Font::Mono);
            ui::text_fit(p.asset + (p.part >= 0 ? "  mesh " + std::to_string(p.part) : std::string()));
        }
        ui::prop_label("Group");
        const PropGroup* g = pl.group(p.group);
        std::string gv = g != nullptr ? group_label(*g) : "Group " + std::to_string(p.group);
        if (ui::begin_combo("##propgrp", gv.c_str(), ImGui::GetContentRegionAvail().x)) {
            for (const PropGroup& o : pl.groups) {
                if (ImGui::Selectable((group_label(o) + "##pg" + std::to_string(o.id)).c_str(), o.id == p.group)) {
                    int to = o.id;
                    edit([&]() {
                        for (int i : ed.sel) {
                            if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
                                if (Prop* q = pl.prop(ed.objs[(size_t)i].tag - kPropTag)) {
                                    q->group = to;
                                }
                            }
                        }
                    });
                    ed.active_group = to;
                }
            }
            ImGui::EndCombo();
        }
        ed.transform_fields(ctx);
        if (blocks_ui != 0) {
            ui::prop_label("Blocks units");
            bool on = blocks(ed, ctx, p);
            std::string tip = blocks_ui == 2 ? blocks_note
                                             : "Its footprint becomes wall cells in the terrain, so units walk round it. By default on for the game's buildings (every base "
                                               "building model), off for everything else (trees, rocks, torches, monsters, arena pieces): switch it on for any other building.";
            if (ui::checkbox("##propblocks", &on, tip.c_str(), blocks_ui == 1)) {
                int v = on ? 1 : 0;
                edit([&]() {
                    for (int i : ed.sel) {
                        if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
                            if (Prop* q = pl.prop(ed.objs[(size_t)i].tag - kPropTag)) {
                                q->blocks = v;
                            }
                        }
                    }
                });
            }
            ImGui::SameLine();
            if (blocks_ui == 2) {
                ui::text_dim("unavailable");
            } else if (p.blocks < 0) {
                ui::text_dim("the default");
            } else if (ui::button("Default", ui::Button_Small, nullptr, "Back to the default: on for the game's buildings, off for everything else")) {
                edit([&]() {
                    for (int i : ed.sel) {
                        if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
                            if (Prop* q = pl.prop(ed.objs[(size_t)i].tag - kPropTag)) {
                                q->blocks = -1;
                            }
                        }
                    }
                });
            }
        }
        ui::end_props();
    }
    if (blocks_ui == 2) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
        ui::status(ui::Status::Info, blocks_note.c_str());
        ImGui::PopTextWrapPos();
    }
    for (const PropsReport::Line& l : rep.lines) {
        if (l.prop == p.id) {
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
            ui::status(l.level >= 2 ? ui::Status::Error : ui::Status::Warn, l.text.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    if (!rep.dl_left_out.empty() && rep.dl_left_out[0] != p.id && std::find(rep.dl_left_out.begin(), rep.dl_left_out.end(), p.id) != rep.dl_left_out.end()) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
        ui::status(ui::Status::Warn, "The game leaves this prop out: the place's props would pass 8 MB of display lists.");
        ImGui::PopTextWrapPos();
    }
}

/* ---- "blocks units" ---------------------------------------------------------------------------------------------------------------- */

bool PropsEdit::box(Editor& ed, Context& ctx, const Asset& a, int part, V3& lo, V3& hi)
{
    std::string k = a.key() + "#" + std::to_string(part);
    auto it = boxes.find(k);
    if (it == boxes.end()) {
        if (ctx.engine_busy()) {
            return false; /* not cached: asked again later */
        }
        Object o;
        o.asset = a;
        o.part = part;
        BoxSlot b;
        b.ok = a.kind != Asset::None && ed.object_box(ctx, o, b.lo, b.hi);
        it = boxes.emplace(k, b).first;
    }
    lo = it->second.lo, hi = it->second.hi;
    return it->second.ok;
}

bool PropsEdit::footprint(Editor& ed, Context& ctx, const Prop& p, float& x, float& z, float& hx, float& hz, float& deg)
{
    Asset a;
    V3 lo, hi;
    if (!Asset::parse(p.asset, a) || !box(ed, ctx, a, p.part, lo, hi)) {
        return false;
    }
    float s[3];
    for (int k = 0; k < 3; k++) {
        s[k] = p.scale[k] * world_scale;
    }
    float m[9];
    mv_euler_to_mtx(p.rot, m);
    /* the box's middle in the plane, turned and scaled as the model is; its turn about the vertical (as a base's heading is read) */
    float mx = (lo.x + hi.x) * 0.5f * s[0], my = (lo.y + hi.y) * 0.5f * s[1], mz = (lo.z + hi.z) * 0.5f * s[2];
    x = p.pos[0] + m[0] * mx + m[1] * my + m[2] * mz;
    z = p.pos[2] + m[6] * mx + m[7] * my + m[8] * mz;
    hx = (hi.x - lo.x) * 0.5f * std::fabs(s[0]);
    hz = (hi.z - lo.z) * 0.5f * std::fabs(s[2]);
    deg = std::atan2(m[2], m[8]) * 180.0f / 3.14159265f;
    return hx > 0 && hz > 0;
}

bool PropsEdit::blocks(Editor& ed, Context& ctx, const Prop& p)
{
    (void)ed, (void)ctx;
    return p.blocks >= 0 ? p.blocks != 0 : props_blocks_default(p.asset);
}

/* ---- the scatter brush ------------------------------------------------------------------------------------------------------------- */

void PropsEdit::stroke_begin(uint32_t seed)
{
    stroke_on = true;
    stopped.clear();
    stroke_count = 0;
    stroke_rng = seed * 2654435761u + 0x9E3779B9u;
    if (stroke_rng == 0) {
        stroke_rng = 1;
    }
    stroke_has_last = false;
}

int PropsEdit::stroke_end()
{
    stroke_on = false;
    return stroke_count;
}

int PropsEdit::stroke_dab(Editor& ed, Context& ctx, PropsPlace& pl, const PropsBase& base, float x, float z)
{
    if (!stroke_on) {
        return 0;
    }
    float r = std::max(4.0f, brush.radius);
    if (stroke_has_last && std::hypot(x - stroke_last[0], z - stroke_last[1]) < r * 0.5f) {
        return 0; /* the next dab once the brush has moved half its size */
    }
    stroke_last[0] = x, stroke_last[1] = z;
    stroke_has_last = true;
    auto rnd = [this]() {
        stroke_rng ^= stroke_rng << 13;
        stroke_rng ^= stroke_rng >> 17;
        stroke_rng ^= stroke_rng << 5;
        return (float)(stroke_rng & 0xFFFFFF) / (float)0x1000000;
    };
    /* where each prop stands on the ground: its box's middle (its position for a model that cannot be read) */
    auto middle = [&](const Prop& p, float& mx, float& mz) {
        float hx, hz, deg;
        if (!footprint(ed, ctx, p, mx, mz, hx, hz, deg)) {
            mx = p.pos[0], mz = p.pos[2];
        }
    };
    auto in_brush = [&](const Prop& p) {
        if (brush.assets.empty()) {
            return true;
        }
        for (const auto& b : brush.assets) {
            if (b.first.key() == p.asset && b.second == p.part) {
                return true;
            }
        }
        return false;
    };
    if (brush.mode == 1) {
        std::vector<int> ids;
        for (const Prop& p : pl.props) {
            float mx, mz;
            middle(p, mx, mz);
            if (in_brush(p) && std::hypot(mx - x, mz - z) <= r) {
                ids.push_back(p.id);
            }
        }
        if (ids.empty()) {
            return 0;
        }
        apply([&]() {
            pl.props.erase(std::remove_if(pl.props.begin(), pl.props.end(), [&](const Prop& p) { return std::find(ids.begin(), ids.end(), p.id) != ids.end(); }),
                           pl.props.end());
        });
        ed.sel.clear();
        stroke_count += (int)ids.size();
        return (int)ids.size();
    }
    if (brush.assets.empty()) {
        stopped = "Add an asset to the brush first (select one in Assets, then Add).";
        stroke_on = false;
        return 0;
    }
    float density = std::clamp(brush.density, 0.05f, 50.0f);
    float spacing = 100.0f / std::sqrt(density) * 0.6f; /* about the mean distance the density gives, a little less */
    int want = std::max(1, (int)std::lround(density * 3.14159265f * r * r / 10000.0f));
    std::vector<std::pair<float, float>> taken;
    for (const Prop& p : pl.props) {
        float mx, mz;
        middle(p, mx, mz);
        if (std::hypot(mx - x, mz - z) <= r + spacing) {
            taken.emplace_back(mx, mz);
        }
    }
    int group = group_for_new(ed, pl);
    std::vector<Prop> made;
    int next = pl.new_prop_id();
    for (int tries = 0; tries < want * 4 && (int)made.size() < want; tries++) {
        float ang = rnd() * 6.2831853f, d = r * std::sqrt(rnd());
        float px = x + std::cos(ang) * d, pz = z + std::sin(ang) * d;
        bool near = false;
        for (const auto& t : taken) {
            near = near || std::hypot(t.first - px, t.second - pz) < spacing;
        }
        size_t pick = std::min(brush.assets.size() - 1, (size_t)(rnd() * (float)brush.assets.size()));
        float sc = brush.size_min + (brush.size_max - brush.size_min) * rnd();
        float turn = brush.turn ? std::round(rnd() * 360.0f - 180.0f) : 0.0f;
        if (near) {
            continue;
        }
        if (next < 0 || next > FK_PROPS_INDEX_MAX) {
            stopped = "Every prop number (0 to 4095) is taken on this place.";
            break;
        }
        const Asset& a = brush.assets[pick].first;
        int part = brush.assets[pick].second;
        Prop p;
        p.id = next++;
        p.asset = a.key();
        p.part = part;
        p.group = group;
        p.rot[1] = turn == -0.0f ? 0.0f : turn;
        for (int k = 0; k < 3; k++) {
            p.scale[k] = std::round(sc * 1000.0f) / 1000.0f;
        }
        /* the bottom middle of its box onto the ground (as a drop puts it) */
        V3 lo, hi;
        float foot[3] = { 0, 0, 0 };
        if (box(ed, ctx, a, part, lo, hi)) {
            foot[0] = (lo.x + hi.x) * 0.5f, foot[1] = lo.y, foot[2] = (lo.z + hi.z) * 0.5f;
        }
        float m[9];
        mv_euler_to_mtx(p.rot, m);
        float f[3];
        for (int k = 0; k < 3; k++) {
            f[k] = foot[k] * p.scale[k] * world_scale;
        }
        float gy = 0;
        if (!ground || !ground(px, pz, gy)) {
            gy = 0;
        }
        p.pos[0] = std::round((px - (m[0] * f[0] + m[1] * f[1] + m[2] * f[2])) * 10.0f) / 10.0f;
        p.pos[1] = std::round((gy - (m[3] * f[0] + m[4] * f[1] + m[5] * f[2])) * 10.0f) / 10.0f;
        p.pos[2] = std::round((pz - (m[6] * f[0] + m[7] * f[1] + m[8] * f[2])) * 10.0f) / 10.0f;
        made.push_back(p);
        taken.emplace_back(px, pz);
    }
    if (made.empty()) {
        if (!stopped.empty()) {
            stroke_on = false;
        }
        return 0;
    }
    /* the place's limits as the game counts them: keep what fits, stop the stroke past a limit */
    PropsReport before;
    check(ed, ctx, &pl, base, before);
    auto pb = before.placement.find(group);
    bool group_was_in = pb == before.placement.end() || pb->second >= 0 || before.group_props[group] == 0;
    PropsPlace trial = pl;
    trial.need_group(group);
    for (const Prop& p : made) {
        trial.props.push_back(p);
    }
    trial.tidy();
    PropsReport rep;
    check(ed, ctx, &trial, base, rep);
    std::vector<int> drop;
    for (int id : rep.left_out) {
        for (const Prop& p : made) {
            if (p.id == id) {
                drop.push_back(id);
                for (const auto& l : rep.lines) {
                    if (l.prop == id && stopped.empty()) {
                        stopped = l.text;
                    }
                }
            }
        }
    }
    auto pa = rep.placement.find(group);
    if (group_was_in && pa != rep.placement.end() && pa->second < 0) {
        /* the group would lose its placement (the scene buffer): none of this dab */
        for (const Prop& p : made) {
            drop.push_back(p.id);
        }
        for (const auto& l : rep.lines) {
            if (l.group == group && l.prop < 0 && stopped.empty()) {
                stopped = l.text;
            }
        }
    }
    made.erase(std::remove_if(made.begin(), made.end(), [&](const Prop& p) { return std::find(drop.begin(), drop.end(), p.id) != drop.end(); }), made.end());
    if (!drop.empty()) {
        if (stopped.empty() && !rep.dl_left_out.empty()) {
            stopped = "the place's props would pass 8 MB of display lists";
        }
        if (stopped.empty()) {
            stopped = "the place's limits are reached";
        }
        stroke_on = false;
    }
    if (made.empty()) {
        return 0;
    }
    apply([&]() {
        pl.need_group(group);
        for (const Prop& p : made) {
            pl.props.push_back(p);
        }
        pl.tidy();
    });
    ed.active_group = group;
    stroke_count += (int)made.size();
    return (int)made.size();
}

void PropsEdit::brush_panel(Context& ctx, Editor& ed, const std::function<bool(Asset&, int&)>& pick)
{
    static const char* const modes[2] = { "Paint", "Erase" };
    ui::segmented("##brmode", &brush.mode, modes, 2);
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Paint scatters the brush's assets on the ground; Erase takes props of those assets out (every prop when the list is empty)");
    }
    /* the brush's assets */
    int remove_at = -1;
    if (ui::begin_table("##brassets", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(0, ui::px(24) * (float)std::max<size_t>(2, std::min<size_t>(5, brush.assets.size() + 1))))) {
        ImGui::TableSetupColumn("Asset");
        ImGui::TableSetupColumn("##rm", ImGuiTableColumnFlags_WidthFixed, ui::px(64));
        static const char* const hd[] = { "Brush assets", "" };
        ui::table_headers(hd, 2);
        for (size_t i = 0; i < brush.assets.size(); i++) {
            ImGui::PushID((int)i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            {
                ui::FontScope fs(ui::Font::MonoCaption);
                ui::text_fit(brush.assets[i].first.key() + (brush.assets[i].second >= 0 ? "  mesh " + std::to_string(brush.assets[i].second) : std::string()));
            }
            ImGui::TableNextColumn();
            if (ui::button("Remove", ui::Button_Small, nullptr, "Take the asset off the brush")) {
                remove_at = (int)i;
            }
            ImGui::PopID();
        }
        ui::end_table();
    }
    if (remove_at >= 0) {
        brush.assets.erase(brush.assets.begin() + remove_at);
    }
    Asset a;
    int part = -1;
    bool have = pick && pick(a, part);
    std::string why = have ? refuse(ed, ctx, a, part) : std::string("Select an asset in Assets first");
    if (ui::button("Add the selected asset", ui::Button_Small, nullptr, why.empty() ? "Put the asset selected in Assets (and its mesh) on the brush" : why.c_str(),
                   have && why.empty())) {
        bool dup = false;
        for (const auto& b : brush.assets) {
            dup = dup || (b.first == a && b.second == part);
        }
        if (!dup) {
            brush.assets.emplace_back(a, part);
        }
    }
    if (ui::begin_props("##brprops", 84)) {
        ui::prop_label("Radius");
        ui::slider_float("##brrad", &brush.radius, 16.0f, 480.0f, "%.0f units", ImGui::GetContentRegionAvail().x);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("The brush's radius on the ground, in world units (a cell is 32)");
        }
        ui::prop_label("Density");
        ui::slider_float("##brden", &brush.density, 0.2f, 20.0f, "%.1f per 100 x 100", ImGui::GetContentRegionAvail().x);
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Props per 100 x 100 world units; props keep about that spacing from every other prop");
        }
        ui::prop_label("Size");
        float sz[2] = { brush.size_min, brush.size_max };
        if (ui::drag_floatn("##brsize", sz, 2, 0.01f, 0.05f, 20.0f, "%.2f", ImGui::GetContentRegionAvail().x)) {
            brush.size_min = std::min(sz[0], sz[1]);
            brush.size_max = std::max(sz[0], sz[1]);
        }
        if (ImGui::IsItemHovered()) {
            ui::tooltip("Each prop's scale is picked between these two (1 is the model's size on the map)");
        }
        ui::prop_label("Turn");
        ui::checkbox("Random turn##brturn", &brush.turn, "Each prop turned at random about the vertical");
        ui::end_props();
    }
    if (!stopped.empty()) {
        ui::banner(ui::Status::Warn, "The stroke stopped", stopped);
    }
}

/* ---- test hooks -------------------------------------------------------------------------------------------------------------------- */

bool PropsEdit::test_action(Context& ctx, Editor& ed, PropsPlace& pl, const PropsBase& base, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("props." + verb + ": " + why);
        return true;
    };
    size_t eq = arg.find('=');
    std::string a = arg.substr(0, eq), b = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
    auto parse3 = [](const std::string& s, float v[3]) { return std::sscanf(s.c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) == 3; };
    PropsReport rep;
    if (verb.rfind("expect", 0) == 0 || verb == "log") {
        check(ed, ctx, &pl, base, rep);
    }
    if (verb == "place") { /* place:<asset>[,<part>][=x,y,z]: a prop of the asset with its foot at the point (else the middle of the view) */
        Asset as;
        int part = -1;
        std::string ref = a;
        size_t c = a.rfind(',');
        if (c != std::string::npos) {
            ref = a.substr(0, c), part = std::atoi(a.c_str() + c + 1);
        }
        if (!Asset::parse(ref, as)) {
            return fail("<asset>[,<part>][=x,y,z]");
        }
        float at[3];
        bool has = parse3(b, at);
        std::string why;
        ed.push_undo();
        if (!place(ed, ctx, pl, as, part, has ? at : nullptr, why)) {
            ed.undo();
            return fail(why);
        }
        return true;
    }
    if (verb == "placebad") { /* the same, which must be refused */
        Asset as;
        int part = -1;
        std::string ref = a;
        size_t c = a.rfind(',');
        if (c != std::string::npos) {
            ref = a.substr(0, c), part = std::atoi(a.c_str() + c + 1);
        }
        std::string why = Asset::parse(ref, as) ? refuse(ed, ctx, as, part) : std::string("not a reference");
        if (why.empty()) {
            return fail("was taken");
        }
        ctx.log(Level::Info, "Props: refused as expected: %s", why.c_str());
        return true;
    }
    if (verb == "addfile") {
        std::string why;
        ed.push_undo();
        return add_file(ed, ctx, pl, arg, why) || fail(why);
    }
    /* ---- props from glTF ---- */
    if (verb == "gltfoptions") { /* gltfoptions:scale=<units per metre>,texture=auto|cmpr|rgb5a3|rgba8,mipmaps=0|1: what Add glTF uses */
        std::string rest = arg;
        while (!rest.empty()) {
            size_t c = rest.find(',');
            std::string kv = rest.substr(0, c), k = kv.substr(0, kv.find('=')), v = kv.find('=') == std::string::npos ? "" : kv.substr(kv.find('=') + 1);
            rest = c == std::string::npos ? std::string() : rest.substr(c + 1);
            if (k == "scale") {
                ctx.set_setting("props_gltf_scale", v);
            } else if (k == "texture") {
                ctx.set_setting("props_gltf_tex", std::to_string(mv_prop_tex_format_parse(v.c_str())));
            } else if (k == "mipmaps") {
                ctx.set_setting("props_gltf_mip", v == "0" ? "0" : "1");
            } else {
                return fail("unknown option " + k);
            }
        }
        return true;
    }
    if (verb == "addgltf" || verb == "addgltfbad") { /* addgltf:<file.gltf|.glb>: converted and placed; addgltfbad: must be refused */
        std::string why, p;
        bool ok = add_gltf(ed, ctx, &pl, arg, why, &p);
        if (verb == "addgltfbad") {
            ctx.log(Level::Info, "Props: refused as expected: %s.", why.c_str());
            return ok ? fail("it was converted") : true;
        }
        if (ok) {
            ctx.log(Level::Info, "Props: added %s.", p.c_str());
        }
        return ok || fail(why);
    }
    if (verb == "reimport") { /* reimport:<path in the mod> */
        std::string why;
        return reimport_or_ask(ed, ctx, arg, why) || fail(why); /* without a known glTF: TK_TEST_PICK_PROPS_GLTF_SOURCE answers */
    }
    if (verb == "setgltf") { /* setgltf:<path in the mod>=scale,<f> | texture,<name> | mipmaps,0|1 (the picked file's options) */
        auto it = doc.gltf.find(a);
        size_t c = b.find(',');
        if (it == doc.gltf.end() || c == std::string::npos) {
            return fail("no glTF file " + a);
        }
        std::string k = b.substr(0, c), v = b.substr(c + 1);
        if (k == "scale") {
            it->second.scale = (float)std::atof(v.c_str());
        } else if (k == "texture") {
            it->second.tex_format = mv_prop_tex_format_parse(v.c_str());
        } else if (k == "mipmaps") {
            it->second.mipmaps = v != "0";
        }
        return true;
    }
    if (verb == "expectgltfunknown") { /* expectgltfunknown:<path in the mod>: made from a glTF this computer does not know */
        auto it = doc.gltf.find(arg);
        if (it == doc.gltf.end()) {
            return fail(arg + " was not made from a glTF");
        }
        return !find_source(ctx, arg) || fail(arg + " comes from " + it->second.src);
    }
    if (verb == "expectgltf") { /* expectgltf:<path in the mod>=<text the source path holds> */
        find_source(ctx, a);
        auto it = doc.gltf.find(a);
        if (it == doc.gltf.end()) {
            return fail(a + " has no glTF source");
        }
        return it->second.src.find(b) != std::string::npos || fail(a + " comes from " + it->second.src);
    }
    if (verb == "expectreport") { /* expectreport:<path in the mod>=<text of a line or of the summary> */
        auto it = gltf_reports.find(a);
        if (it == gltf_reports.end()) {
            return fail(a + " has no report");
        }
        bool found = it->second.summary.find(b) != std::string::npos;
        for (const std::string& l : it->second.lines) {
            found = found || l.find(b) != std::string::npos;
        }
        return found || fail(a + ": no line holds \"" + b + "\" (" + it->second.summary + ")");
    }
    if (verb == "gltfreport") { /* gltfreport:<path in the mod>: the report into the log */
        auto it = gltf_reports.find(arg);
        if (it == gltf_reports.end()) {
            return fail(arg + " has no report");
        }
        ctx.log(Level::Info, "Props: report of %s: %s", arg.c_str(), it->second.summary.c_str());
        for (const std::string& l : it->second.lines) {
            ctx.log(Level::Info, "Props: report of %s: %s", arg.c_str(), l.c_str());
        }
        return true;
    }
    if (verb == "newgroup") { /* newgroup:<name> */
        int g = pl.new_group_id();
        if (g < 0) {
            return fail("20 groups");
        }
        edit([&]() { pl.need_group(g).name = arg.empty() ? "Group " + std::to_string(g) : arg; });
        ed.active_group = g;
        ed.sel.clear();
        return true;
    }
    if (verb == "group") { /* group:<g>,<member>=<value>: name, place (-1 the first free), replace, show (1,1,0), fog, shadow */
        int g = -1;
        char m[16] = "";
        if (std::sscanf(a.c_str(), "%d,%15s", &g, m) != 2 || pl.group(g) == nullptr) {
            return fail("<g>,<member>=<value> on an existing group");
        }
        std::string mm = m;
        PropGroup* G = pl.group(g);
        if (mm == "name") {
            edit([&]() { G->name = b; });
        } else if (mm == "place") {
            edit([&]() { G->place = std::atoi(b.c_str()); });
        } else if (mm == "replace" || mm == "fog" || mm == "shadow") {
            bool v = b == "1" || b == "true";
            edit([&]() { (mm == "replace" ? G->replace : mm == "fog" ? G->fog : G->shadow) = v; });
        } else if (mm == "show") {
            int s[3] = { 1, 1, 1 };
            if (std::sscanf(b.c_str(), "%d,%d,%d", &s[0], &s[1], &s[2]) != 3) {
                return fail("show=<0|1>,<0|1>,<0|1>");
            }
            edit([&]() {
                for (int k = 0; k < 3; k++) {
                    G->show[k] = s[k] != 0;
                }
            });
        } else {
            return fail("name|place|replace|show|fog|shadow");
        }
        return true;
    }
    if (verb == "selectgroup") {
        ed.select_group(std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "togroup") { /* the selected props into group g (made when missing) */
        int g = std::atoi(arg.c_str());
        if (g < 0 || g >= FK_PROPS_GROUPS) {
            return fail("a group, 0 to 19");
        }
        int n = 0;
        edit([&]() {
            pl.need_group(g);
            for (int i : ed.sel) {
                if (i >= 0 && i < (int)ed.objs.size() && is_prop(ed.objs[(size_t)i])) {
                    if (Prop* p = pl.prop(ed.objs[(size_t)i].tag - kPropTag)) {
                        p->group = g;
                        n++;
                    }
                }
            }
        });
        return n > 0 || fail("no prop selected");
    }
    if (verb == "removegroup") {
        int g = std::atoi(arg.c_str());
        if (pl.group(g) == nullptr) {
            return fail("no group " + arg);
        }
        edit([&]() {
            int to = -1;
            for (const PropGroup& o : pl.groups) {
                if (o.id != g && to < 0) {
                    to = o.id;
                }
            }
            for (Prop& p : pl.props) {
                if (p.group == g) {
                    p.group = to < 0 ? 0 : to;
                }
            }
            pl.groups.erase(std::remove_if(pl.groups.begin(), pl.groups.end(), [&](const PropGroup& x) { return x.id == g; }), pl.groups.end());
            pl.tidy();
        });
        return true;
    }
    if (verb == "selectprop") { /* selectprop:<number>[,<number>...] */
        ed.sel.clear();
        ed.marker_sel = -1;
        for (size_t p = 0; p < arg.size();) {
            size_t c = arg.find(',', p);
            int id = std::atoi(arg.substr(p, c - p).c_str());
            bool found = false;
            for (int i = 0; i < (int)ed.objs.size(); i++) {
                if (ed.objs[(size_t)i].tag == kPropTag + id) {
                    ed.sel.push_back(i);
                    found = true;
                }
            }
            if (!found) {
                return fail("no prop " + std::to_string(id) + " in the view");
            }
            p = c == std::string::npos ? arg.size() : c + 1;
        }
        return true;
    }
    if (verb == "log") {
        ctx.log(Level::Info, "Props: %s: %d props, %d monsters, %d meshes, %d joints, %llu display-list bytes, scenery %llu bytes; %d error(s), %d warning(s).",
                pl.key().c_str(), rep.props, rep.monsters, rep.meshes, rep.joints, (unsigned long long)rep.dl, (unsigned long long)rep.scene, rep.errors(),
                rep.warnings());
        for (const auto& l : rep.lines) {
            ctx.log(l.level >= 2 ? Level::Warn : Level::Info, "Props: %s.", l.text.c_str());
        }
        for (const auto& g : rep.placement) {
            ctx.log(Level::Info, "Props: %s group %d fills placement %d (about %llu bytes).", pl.key().c_str(), g.first, g.second,
                    (unsigned long long)rep.group_bytes[g.first]);
        }
        for (const Prop& p : pl.props) {
            V3 mid(p.pos);
            for (const Object& o : ed.objs) {
                if (o.tag == kPropTag + p.id) {
                    mid = Editor::world_pivot(o);
                }
            }
            ctx.log(Level::Info, "Props: prop %d %s%s group %d pos %.2f %.2f %.2f rot %.1f %.1f %.1f scale %.3f %.3f %.3f middle %.2f %.2f %.2f.", p.id,
                    p.asset.c_str(), p.part >= 0 ? (" part " + std::to_string(p.part)).c_str() : "", p.group, p.pos[0], p.pos[1], p.pos[2], p.rot[0],
                    p.rot[1], p.rot[2], p.scale[0], p.scale[1], p.scale[2], mid.x, mid.y, mid.z);
        }
        return true;
    }
    if (verb == "expectcount") {
        return (int)pl.props.size() == std::atoi(arg.c_str()) || fail(std::to_string(pl.props.size()));
    }
    if (verb == "expectgroups") {
        return (int)pl.groups.size() == std::atoi(arg.c_str()) || fail(std::to_string(pl.groups.size()));
    }
    if (verb == "expectprop") { /* expectprop:<n>=<asset>[,<part>][,g<group>] */
        const Prop* p = pl.prop(std::atoi(a.c_str()));
        if (p == nullptr) {
            return fail("no prop " + a);
        }
        std::string got = p->asset + (p->part >= 0 ? "," + std::to_string(p->part) : std::string());
        if (b.find(",g") != std::string::npos) {
            got += ",g" + std::to_string(p->group);
        }
        return got == b || fail(got);
    }
    if (verb == "expectpos" || verb == "expectrot" || verb == "expectscale") { /* <n>=x,y,z */
        const Prop* p = pl.prop(std::atoi(a.c_str()));
        float v[3];
        if (p == nullptr || !parse3(b, v)) {
            return fail("<n>=x,y,z");
        }
        const float* w = verb == "expectpos" ? p->pos : verb == "expectrot" ? p->rot : p->scale;
        char t[96];
        std::snprintf(t, sizeof t, "%.3f,%.3f,%.3f", w[0], w[1], w[2]);
        float tol = verb == "expectscale" ? 0.002f : 0.6f;
        return (std::fabs(w[0] - v[0]) <= tol && std::fabs(w[1] - v[1]) <= tol && std::fabs(w[2] - v[2]) <= tol) || fail(t);
    }
    if (verb == "expectplacement") { /* <g>=<placement or -1> */
        auto it = rep.placement.find(std::atoi(a.c_str()));
        int got = it != rep.placement.end() ? it->second : -2;
        return got == std::atoi(b.c_str()) || fail(std::to_string(got));
    }
    if (verb == "expectmeters") { /* props,monsters,meshes,joints */
        char t[64];
        std::snprintf(t, sizeof t, "%d,%d,%d,%d", rep.props, rep.monsters, rep.meshes, rep.joints);
        return arg == t || fail(t);
    }
    if (verb == "expectdl") { /* <display-list bytes kept>,<props left out for the budget> */
        char t[64];
        std::snprintf(t, sizeof t, "%llu,%d", (unsigned long long)rep.dl, (int)rep.dl_left_out.size());
        return arg == t || fail(t);
    }
    if (verb == "expectdlfirst") { /* the first prop left out for the budget (-1 none) */
        int got = rep.dl_left_out.empty() ? -1 : rep.dl_left_out[0];
        return got == std::atoi(arg.c_str()) || fail(std::to_string(got));
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        int n = verb == "expecterrors" ? rep.errors() : rep.warnings();
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n) + (rep.lines.empty() ? std::string() : ": " + rep.lines[0].text));
    }
    if (verb == "expectline") { /* a report line holds the text */
        for (const auto& l : rep.lines) {
            if (l.text.find(arg) != std::string::npos) {
                return true;
            }
        }
        return fail(rep.lines.empty() ? std::string("no lines") : rep.lines[0].text);
    }
    if (verb == "expectfree") {
        std::string f = props_free_text(base);
        return f == arg || fail(f);
    }
    if (verb == "expectshown") { /* expectshown:<n>=0|1 at the view's time of day */
        for (const Object& o : ed.objs) {
            if (o.tag == kPropTag + std::atoi(a.c_str())) {
                return (int)o.shown == std::atoi(b.c_str()) || fail(o.shown ? "1" : "0");
            }
        }
        return fail("no prop " + a + " in the view");
    }
    if (verb == "expectfoot" || verb == "expectmiddle") { /* <n>=x,y,z: where the prop's box stands on the ground / its middle (the handles) */
        float v[3];
        if (!parse3(b, v)) {
            return fail("<n>=x,y,z");
        }
        for (const Object& o : ed.objs) {
            if (o.tag == kPropTag + std::atoi(a.c_str())) {
                V3 w = Editor::world_point(o, verb == "expectfoot" ? o.foot : o.pivot);
                char t[96];
                std::snprintf(t, sizeof t, "%.2f,%.2f,%.2f", w.x, w.y, w.z);
                return (std::fabs(w.x - v[0]) <= 0.6f && std::fabs(w.y - v[1]) <= 0.6f && std::fabs(w.z - v[2]) <= 0.6f) || fail(t);
            }
        }
        return fail("no prop " + a + " in the view");
    }
    if (verb == "markmiddle" || verb == "expectsamemiddle") { /* <n>: remember where the prop's middle stands / check it has not moved */
        static std::map<int, V3> marks;
        int id = std::atoi(arg.c_str());
        for (const Object& o : ed.objs) {
            if (o.tag == kPropTag + id) {
                V3 w = Editor::world_pivot(o);
                if (verb == "markmiddle") {
                    marks[id] = w;
                    return true;
                }
                char t[120];
                V3 m = marks[id];
                std::snprintf(t, sizeof t, "%.2f,%.2f,%.2f, was %.2f,%.2f,%.2f", w.x, w.y, w.z, m.x, m.y, m.z);
                return len(w - m) <= 0.6f || fail(t);
            }
        }
        return fail("no prop " + arg + " in the view");
    }
    if (verb == "expectfile") { /* a model file of the mod's own is held under this path */
        return doc.files.count(arg) != 0 || fail("not held");
    }
    if (verb == "blocks") { /* blocks:<n>=0|1|auto (a map stage: its footprint as wall cells) */
        Prop* p = pl.prop(std::atoi(a.c_str()));
        if (p == nullptr || (b != "0" && b != "1" && b != "auto")) {
            return fail("<n>=0|1|auto on an existing prop");
        }
        int v = b == "auto" ? -1 : std::atoi(b.c_str());
        edit([&]() { pl.prop(std::atoi(a.c_str()))->blocks = v; });
        return true;
    }
    if (verb == "logbox") { /* <n>: the prop's box at its size (world units) and whether it blocks units */
        const Prop* p = pl.prop(std::atoi(arg.c_str()));
        Asset as;
        V3 lo, hi;
        if (p == nullptr || !Asset::parse(p->asset, as) || !box(ed, ctx, as, p->part, lo, hi)) {
            return fail("no prop " + arg + " with a model");
        }
        float w = (hi.x - lo.x) * std::fabs(p->scale[0]) * world_scale, d = (hi.z - lo.z) * std::fabs(p->scale[2]) * world_scale,
              h = (hi.y - lo.y) * std::fabs(p->scale[1]) * world_scale;
        ctx.log(Level::Info, "Props: prop %d %s box %.1f x %.1f, %.1f tall; blocks units %d (by default %d).", p->id, p->asset.c_str(), w, d, h,
                (int)blocks(ed, ctx, *p), (int)props_blocks_default(p->asset));
        return true;
    }
    if (verb == "expectblocks") { /* <n>=0|1: whether it blocks units (its setting, or the default) */
        const Prop* p = pl.prop(std::atoi(a.c_str()));
        if (p == nullptr) {
            return fail("no prop " + a);
        }
        bool on = blocks(ed, ctx, *p);
        return (int)on == std::atoi(b.c_str()) || fail(on ? "1" : "0");
    }
    if (verb == "brushasset") { /* brushasset:<reference>[,<mesh>] | none: put an asset on the scatter brush (none: empty it) */
        if (arg == "none") {
            brush.assets.clear();
            return true;
        }
        Asset as;
        int part = -1;
        std::string ref = arg;
        size_t c = arg.rfind(',');
        if (c != std::string::npos) {
            ref = arg.substr(0, c), part = std::atoi(arg.c_str() + c + 1);
        }
        if (!Asset::parse(ref, as)) {
            return fail("<reference>[,<mesh>]|none");
        }
        std::string why = refuse(ed, ctx, as, part);
        if (!why.empty()) {
            return fail(why);
        }
        brush.assets.emplace_back(as, part);
        return true;
    }
    if (verb == "brush") { /* brush:radius=<units>|density=<per 100x100>|size=<min>,<max>|turn=0|1|mode=paint|erase */
        if (a == "radius") {
            brush.radius = (float)std::atof(b.c_str());
        } else if (a == "density") {
            brush.density = (float)std::atof(b.c_str());
        } else if (a == "size") {
            float s0 = 1, s1 = 1;
            if (std::sscanf(b.c_str(), "%f,%f", &s0, &s1) != 2) {
                return fail("size=<min>,<max>");
            }
            brush.size_min = std::min(s0, s1), brush.size_max = std::max(s0, s1);
        } else if (a == "turn") {
            brush.turn = b == "1";
        } else if (a == "mode") {
            brush.mode = b == "erase" ? 1 : 0;
        } else {
            return fail("radius|density|size|turn|mode");
        }
        return true;
    }
    if (verb == "expectstroke") { /* <n>[,<max>]: props the last stroke added or removed */
        int lo = 0, hi = -1;
        int k = std::sscanf(arg.c_str(), "%d,%d", &lo, &hi);
        if (k < 1) {
            return fail("<n>[,<max>]");
        }
        if (k == 1) {
            hi = lo;
        }
        return (stroke_count >= lo && stroke_count <= hi) || fail(std::to_string(stroke_count));
    }
    if (verb == "expectstopped") { /* <text>|none: why the last stroke stopped */
        if (arg == "none") {
            return stopped.empty() || fail(stopped);
        }
        return stopped.find(arg) != std::string::npos || fail(stopped.empty() ? std::string("it did not stop") : stopped);
    }
    return false;
}

} // namespace tk::s3d

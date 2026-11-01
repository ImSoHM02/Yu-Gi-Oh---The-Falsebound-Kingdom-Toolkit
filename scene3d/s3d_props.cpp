/*
 * Props: the document, data/props.toml and the checks (s3d_props.h). The checks follow what the game does when it loads a mod's props:
 * each prop in number order within its group, the groups in number order; a prop without a usable asset or mesh is left out, then the
 * limits per place (props, monster props, meshes, joints) leave the extra props out; each group with props fills the placement it asks
 * for, or the first free one, while the place's scenery stays inside the scene buffer.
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
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace tk::s3d {

namespace {

fs::path u8p(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

std::string from_u8(const fs::path& p)
{
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(u8p(path), std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

/* the shortest text that reads back as the same float */
std::string num(float v)
{
    if (v == 0.0f) {
        return "0";
    }
    char b[32];
    for (int p = 1; p <= 9; p++) {
        std::snprintf(b, sizeof b, "%.*g", p, (double)v);
        if (std::strtof(b, nullptr) == v) {
            break;
        }
    }
    std::string s = b;
    /* TOML has no "1e+03": write such numbers out */
    if (s.find('e') != std::string::npos) {
        std::snprintf(b, sizeof b, "%.6f", (double)v);
        s = b;
        while (!s.empty() && s.back() == '0') {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.') {
            s.pop_back();
        }
    }
    return s;
}

std::string vec(const float v[3])
{
    return "[" + num(v[0]) + ", " + num(v[1]) + ", " + num(v[2]) + "]";
}

std::string quote(const std::string& s)
{
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
        }
        o += c;
    }
    return o + "\"";
}

/* ---- a small reader for the lines data/props.toml uses ---- */

struct Val {
    enum { None, Str, Int, Num, Bool, Arr } kind = None;
    std::string s;
    double n = 0;
    bool b = false;
    std::vector<Val> items;
};

void ws(const std::string& t, size_t& i)
{
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) {
        i++;
    }
}

bool parse_val(const std::string& t, size_t& i, Val& v)
{
    ws(t, i);
    if (i >= t.size()) {
        return false;
    }
    if (t[i] == '"') {
        v.kind = Val::Str;
        for (i++; i < t.size() && t[i] != '"'; i++) {
            if (t[i] == '\\' && i + 1 < t.size()) {
                i++;
            }
            v.s += t[i];
        }
        if (i >= t.size()) {
            return false;
        }
        i++;
        return true;
    }
    if (t[i] == '[') {
        v.kind = Val::Arr;
        i++;
        for (;;) {
            ws(t, i);
            if (i < t.size() && t[i] == ']') {
                i++;
                return true;
            }
            Val e;
            if (!parse_val(t, i, e)) {
                return false;
            }
            v.items.push_back(e);
            ws(t, i);
            if (i < t.size() && t[i] == ',') {
                i++;
            } else if (i >= t.size() || t[i] != ']') {
                return false;
            }
        }
    }
    if (t.compare(i, 4, "true") == 0) {
        v.kind = Val::Bool, v.b = true, i += 4;
        return true;
    }
    if (t.compare(i, 5, "false") == 0) {
        v.kind = Val::Bool, v.b = false, i += 5;
        return true;
    }
    size_t s = i;
    while (i < t.size() && (std::isdigit((unsigned char)t[i]) || t[i] == '-' || t[i] == '+' || t[i] == '.' || t[i] == 'e' || t[i] == 'E' || t[i] == '_')) {
        i++;
    }
    if (i == s) {
        return false;
    }
    std::string n = t.substr(s, i - s);
    n.erase(std::remove(n.begin(), n.end(), '_'), n.end());
    char* end = nullptr;
    v.n = std::strtod(n.c_str(), &end);
    if (end == nullptr || *end != '\0') {
        return false;
    }
    v.kind = n.find_first_of(".eE") == std::string::npos ? Val::Int : Val::Num;
    return true;
}

bool as_num(const Val& v, float& out)
{
    if (v.kind != Val::Int && v.kind != Val::Num) {
        return false;
    }
    out = (float)v.n;
    return std::isfinite(out);
}

} // namespace

/* ---- the document ------------------------------------------------------------------------------------------------------------------ */

std::string PropsPlace::key() const
{
    return std::string(battle ? "props.arena." : "props.stage.") + std::to_string(id);
}

PropGroup* PropsPlace::group(int g)
{
    for (PropGroup& x : groups) {
        if (x.id == g) {
            return &x;
        }
    }
    return nullptr;
}

const PropGroup* PropsPlace::group(int g) const
{
    for (const PropGroup& x : groups) {
        if (x.id == g) {
            return &x;
        }
    }
    return nullptr;
}

PropGroup& PropsPlace::need_group(int g)
{
    if (PropGroup* x = group(g)) {
        return *x;
    }
    PropGroup n;
    n.id = g;
    groups.push_back(n);
    std::sort(groups.begin(), groups.end(), [](const PropGroup& a, const PropGroup& b) { return a.id < b.id; });
    return *group(g);
}

Prop* PropsPlace::prop(int pid)
{
    for (Prop& p : props) {
        if (p.id == pid) {
            return &p;
        }
    }
    return nullptr;
}

const Prop* PropsPlace::prop(int pid) const
{
    for (const Prop& p : props) {
        if (p.id == pid) {
            return &p;
        }
    }
    return nullptr;
}

int PropsPlace::new_prop_id() const
{
    /* on a map stage the numbers from kStageBridgeProps on are the Stages tab's automatic bridges' (written with the stage's entry) */
    const int top = battle ? FK_PROPS_INDEX_MAX : kStageBridgeProps - 1;
    int hi = -1;
    for (const Prop& p : props) {
        hi = std::max(hi, p.id);
    }
    if (hi < top) {
        return hi + 1;
    }
    for (int i = 0; i <= top; i++) {
        if (prop(i) == nullptr) {
            return i;
        }
    }
    return -1;
}

int PropsPlace::new_group_id() const
{
    for (int g = 0; g < (battle ? FK_PROPS_GROUPS : kStageBridgeGroup); g++) { /* a map stage's last group is the automatic bridges' */
        if (group(g) == nullptr) {
            return g;
        }
    }
    return -1;
}

void PropsPlace::tidy()
{
    for (const Prop& p : props) {
        need_group(p.group);
    }
    std::sort(props.begin(), props.end(), [](const Prop& a, const Prop& b) { return a.id < b.id; });
    std::sort(groups.begin(), groups.end(), [](const PropGroup& a, const PropGroup& b) { return a.id < b.id; });
}

PropsPlace* PropsDoc::find(bool battle, int id)
{
    for (PropsPlace& p : places) {
        if (p.battle == battle && p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

const PropsPlace* PropsDoc::find(bool battle, int id) const
{
    for (const PropsPlace& p : places) {
        if (p.battle == battle && p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

PropsPlace& PropsDoc::get(bool battle, int id)
{
    if (PropsPlace* p = find(battle, id)) {
        return *p;
    }
    PropsPlace n;
    n.battle = battle;
    n.id = id;
    places.push_back(n);
    std::sort(places.begin(), places.end(), [](const PropsPlace& a, const PropsPlace& b) { return a.battle != b.battle ? a.battle : a.id < b.id; });
    return *find(battle, id);
}

void PropsDoc::remove_place(bool battle, int id)
{
    places.erase(std::remove_if(places.begin(), places.end(), [&](const PropsPlace& p) { return p.battle == battle && p.id == id; }), places.end());
}

void PropsDoc::move_place(bool battle, int from, int to)
{
    if (from == to) {
        return;
    }
    remove_place(battle, to);
    if (PropsPlace* p = find(battle, from)) {
        p->id = to;
    }
    std::sort(places.begin(), places.end(), [](const PropsPlace& a, const PropsPlace& b) { return a.battle != b.battle ? a.battle : a.id < b.id; });
}

int PropsDoc::count() const
{
    int n = 0;
    for (const PropsPlace& p : places) {
        n += (int)p.props.size();
    }
    return n;
}

void PropsDoc::clear()
{
    places.clear();
    files.clear();
    file_from.clear();
    gltf.clear();
}

std::string gltf_source_line(const std::string& path, const GltfSource& g, bool with_src)
{
    const char* tf = g.tex_format == 14 ? "cmpr" : g.tex_format == 5 ? "rgb5a3" : g.tex_format == 6 ? "rgba8" : "auto";
    return "# gltf " + quote(path) + (with_src && !g.src.empty() ? " = " + quote(g.src) : std::string()) + " scale=" + num(g.scale) +
           " texture=" + tf + " mipmaps=" + (g.mipmaps ? "1" : "0");
}

bool parse_gltf_source_line(const std::string& line, std::string& path, GltfSource& g)
{
    size_t i = 0;
    ws(line, i);
    if (line.compare(i, 7, "# gltf ") != 0) {
        return false;
    }
    i += 7;
    Val a, b;
    if (!parse_val(line, i, a) || a.kind != Val::Str || a.s.empty()) {
        return false;
    }
    path = a.s;
    g = GltfSource{};
    ws(line, i);
    if (i < line.size() && line[i] == '=') { /* a project's line: the glTF's path (a mod folder's line has none) */
        i++;
        if (!parse_val(line, i, b) || b.kind != Val::Str) {
            return false;
        }
        g.src = b.s;
    }
    std::istringstream rest(line.substr(i));
    std::string tok;
    while (rest >> tok) {
        size_t eq = tok.find('=');
        std::string k = tok.substr(0, eq), v = eq == std::string::npos ? std::string() : tok.substr(eq + 1);
        if (k == "scale") {
            float f = (float)std::atof(v.c_str());
            g.scale = f > 0 ? f : g.scale;
        } else if (k == "texture") {
            g.tex_format = v == "cmpr" ? 14 : v == "rgb5a3" ? 5 : v == "rgba8" ? 6 : -1;
        } else if (k == "mipmaps") {
            g.mipmaps = v != "0";
        }
    }
    return true;
}

std::string PropsDoc::toml() const
{
    std::string o;
    bool any = false;
    for (const PropsPlace& pl : places) {
        if (pl.empty()) {
            continue;
        }
        if (!any) {
            o += "# Props: models placed on the game's places, each with a position (world units), a turn (degrees) and a scale per axis.\n"
                 "# Each group fills one free scenery placement of its place.\n";
            any = true;
            /* the model files made from glTF files, and how (the toolkit's Re-import; the game reads no such line) */
            for (const std::string& f : used_files()) {
                auto g = gltf.find(f);
                if (g != gltf.end()) {
                    o += gltf_source_line(f, g->second, false) + "\n"; /* the options only: a mod folder holds no path of the computer */
                }
            }
        }
        o += "\n[" + pl.key() + "]\n";
        for (const PropGroup& g : pl.groups) {
            std::string p = "group." + std::to_string(g.id) + ".";
            if (!g.name.empty()) {
                o += "# " + p.substr(0, p.size() - 1) + " = " + quote(g.name) + "\n";
            }
            if (g.place >= 0) {
                o += p + "place = " + std::to_string(g.place) + "\n";
            }
            if (g.replace) {
                o += p + "replace = true\n";
            }
            if (!(g.show[0] && g.show[1] && g.show[2])) {
                o += p + "show = [" + std::string(g.show[0] ? "true" : "false") + ", " + (g.show[1] ? "true" : "false") + ", " + (g.show[2] ? "true" : "false") + "]\n";
            }
            if (!g.fog) {
                o += p + "fog = false\n";
            }
            if (g.shadow) {
                o += p + "shadow = true\n";
            }
        }
        for (const Prop& pr : pl.props) {
            std::string p = "prop." + std::to_string(pr.id) + ".";
            o += p + "asset = " + quote(pr.asset) + "\n";
            if (pr.part >= 0) {
                o += p + "part = " + std::to_string(pr.part) + "\n";
            }
            if (pr.pos[0] != 0 || pr.pos[1] != 0 || pr.pos[2] != 0) {
                o += p + "pos = " + vec(pr.pos) + "\n";
            }
            if (pr.rot[0] != 0 || pr.rot[1] != 0 || pr.rot[2] != 0) {
                o += p + "rot = " + vec(pr.rot) + "\n";
            }
            if (pr.scale[0] == pr.scale[1] && pr.scale[1] == pr.scale[2]) {
                if (pr.scale[0] != 1) {
                    o += p + "scale = " + num(pr.scale[0]) + "\n";
                }
            } else {
                o += p + "scale = " + vec(pr.scale) + "\n";
            }
            if (pr.group != 0) {
                o += p + "group = " + std::to_string(pr.group) + "\n";
            }
            if (pr.blocks >= 0) { /* the toolkit's own setting (the game reads no such member) */
                o += "# " + p + "blocks = " + (pr.blocks ? "true" : "false") + "\n";
            }
        }
    }
    return o;
}

bool props_asset_ok(const std::string& s, std::string& why)
{
    Asset a;
    if (s.empty()) {
        why = "no asset";
        return false;
    }
    if (s.find(':') != std::string::npos) {
        if (!Asset::parse(s, a)) {
            why = "\"" + s + "\" is not a reference (battle:<arena>:<piece>, local:<stage>:<piece>, scene:<n>, monster:<id>)";
            return false;
        }
        if (a.kind == Asset::Battle && (a.a > 18 || a.p > 19)) {
            why = "\"" + s + "\": an arena piece is battle:<arena 0-18>:<piece 0-19> (the disc's arenas)";
            return false;
        }
        if (a.kind == Asset::Local && (a.a > 26 || a.p > 19)) {
            why = "\"" + s + "\": a stage piece is local:<stage 0-26>:<piece 0-19> (the disc's stages)";
            return false;
        }
        if (a.kind == Asset::Scene && a.a > 23) {
            why = "\"" + s + "\": a cut-scene model is scene:<0-23>";
            return false;
        }
        if (a.kind == Asset::Monster && a.a > 186) {
            why = "\"" + s + "\": a monster is monster:<id 0-186> (its record of the disc's monster archive)";
            return false;
        }
        return true;
    }
    /* a file of the mod: a relative path inside its folder */
    if (s[0] == '/' || s[0] == '\\' || s.find("..") != std::string::npos || (s.size() > 1 && s[1] == ':') || s.find('\\') != std::string::npos) {
        why = "\"" + s + "\" is not a path inside the mod's folder (forward slashes, no ..)";
        return false;
    }
    return true;
}

int PropsDoc::read_toml(const std::string& text, const std::string& file, std::vector<std::string>& problems)
{
    std::istringstream in(text);
    std::string line;
    int ln = 0, read = 0;
    PropsPlace* pl = nullptr;
    std::set<std::string> seen; /* places read from this text (a section heading twice adds to it) */
    auto bad = [&](const std::string& t) { problems.push_back(file + ": line " + std::to_string(ln) + ": " + t); };
    while (std::getline(in, line)) {
        ln++;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        size_t i = 0;
        ws(line, i);
        if (i >= line.size()) {
            continue;
        }
        if (line[i] == '#') {
            /* a model file made from a glTF: # gltf "<path in the mod>" = "<the glTF>" scale=.. texture=.. mipmaps=.. */
            {
                std::string gp;
                GltfSource gs;
                if (parse_gltf_source_line(line, gp, gs)) {
                    { GltfSource& e = gltf[gp]; std::string keep = e.src; e = gs; if (e.src.empty()) { e.src = keep; } }
                    continue;
                }
            }
            /* the toolkit's group names: # group.<g> = "name" */
            int g = -1, used = 0;
            if (pl != nullptr && std::sscanf(line.c_str() + i, "# group.%d =%n", &g, &used) == 1 && used > 0 && g >= 0 && g < FK_PROPS_GROUPS) {
                size_t k = i + (size_t)used;
                Val v;
                if (parse_val(line, k, v) && v.kind == Val::Str) {
                    pl->need_group(g).name = v.s;
                }
            }
            /* and "blocks units": # prop.<n>.blocks = true|false */
            int pn = -1;
            used = 0;
            if (pl != nullptr && std::sscanf(line.c_str() + i, "# prop.%d.blocks =%n", &pn, &used) == 1 && used > 0 && pn >= 0 && pn <= FK_PROPS_INDEX_MAX) {
                size_t k = i + (size_t)used;
                Val v;
                if (parse_val(line, k, v) && v.kind == Val::Bool) {
                    Prop* p = pl->prop(pn);
                    if (p == nullptr) {
                        Prop np;
                        np.id = pn;
                        pl->props.push_back(np);
                        p = &pl->props.back();
                    }
                    p->blocks = v.b ? 1 : 0;
                }
            }
            continue;
        }
        if (line[i] == '[') {
            size_t e = line.find(']', i);
            std::string sec = e == std::string::npos ? std::string() : line.substr(i + 1, e - i - 1);
            pl = nullptr;
            char kind[16] = "";
            int id = -1, used = 0;
            if (sec.rfind("props.", 0) != 0) {
                continue; /* another section */
            }
            if (std::sscanf(sec.c_str(), "props.%15[a-z].%d%n", kind, &id, &used) != 2 || (size_t)used != sec.size() ||
                (std::strcmp(kind, "arena") != 0 && std::strcmp(kind, "stage") != 0)) {
                bad("[" + sec + "]: a props section is [props.arena.<0-49>] or [props.stage.<0-28>]");
                continue;
            }
            bool battle = kind[0] == 'a';
            if (id < 0 || id > (battle ? 49 : 28)) {
                bad("[" + sec + "]: the " + std::string(battle ? "arena is 0 to 49" : "stage is 0 to 28"));
                continue;
            }
            if (seen.insert(sec).second) {
                remove_place(battle, id);
                read++;
            }
            pl = &get(battle, id);
            continue;
        }
        if (pl == nullptr) {
            continue;
        }
        size_t eq = line.find('=', i);
        if (eq == std::string::npos) {
            bad("not a key = value line");
            continue;
        }
        std::string key = line.substr(i, eq - i);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) {
            key.pop_back();
        }
        size_t vi = eq + 1;
        Val v;
        if (!parse_val(line, vi, v)) {
            bad(key + ": the value cannot be read");
            continue;
        }
        ws(line, vi);
        if (vi < line.size() && line[vi] != '#') {
            bad(key + ": text after the value");
            continue;
        }
        char what[16] = "", member[16] = "";
        int n = -1, used = 0;
        if (std::sscanf(key.c_str(), "%15[a-z].%d.%15[a-z]%n", what, &n, member, &used) != 3 || (size_t)used != key.size() ||
            (std::strcmp(what, "prop") != 0 && std::strcmp(what, "group") != 0)) {
            bad(key + ": an entry is prop.<n>.<asset|part|pos|rot|scale|group> or group.<g>.<place|replace|show|fog|shadow>");
            continue;
        }
        std::string m = member;
        if (what[0] == 'g') {
            if (n < 0 || n >= FK_PROPS_GROUPS) {
                bad(key + ": groups are 0 to 19");
                continue;
            }
            PropGroup& g = pl->need_group(n);
            if (m == "place") {
                if (v.kind != Val::Int || v.n < 0 || v.n > 19) {
                    bad(key + " needs a placement, 0 to 19");
                    continue;
                }
                g.place = (int)v.n;
            } else if (m == "replace" || m == "fog" || m == "shadow") {
                if (v.kind != Val::Bool) {
                    bad(key + " needs true or false");
                    continue;
                }
                (m == "replace" ? g.replace : m == "fog" ? g.fog : g.shadow) = v.b;
            } else if (m == "show") {
                if (v.kind != Val::Arr || v.items.size() != 3 || v.items[0].kind != Val::Bool || v.items[1].kind != Val::Bool || v.items[2].kind != Val::Bool) {
                    bad(key + " needs [day, evening, night], each true or false");
                    continue;
                }
                for (int k = 0; k < 3; k++) {
                    g.show[k] = v.items[(size_t)k].b;
                }
            } else {
                bad(key + ": unknown member (place, replace, show, fog, shadow)");
            }
            continue;
        }
        if (n < 0 || n > FK_PROPS_INDEX_MAX) {
            bad(key + ": prop numbers are 0 to 4095");
            continue;
        }
        Prop* p = pl->prop(n);
        if (p == nullptr) {
            Prop np;
            np.id = n;
            pl->props.push_back(np);
            p = &pl->props.back();
        }
        if (m == "asset") {
            std::string why;
            if (v.kind != Val::Str || v.s.empty()) {
                bad(key + " needs \"battle:<arena>:<piece>\", \"local:<stage>:<piece>\", \"scene:<n>\", \"monster:<id>\" or a file of the mod");
                continue;
            }
            if (!props_asset_ok(v.s, why)) {
                bad(key + ": " + why);
                continue;
            }
            p->asset = v.s;
        } else if (m == "part") {
            if (v.kind != Val::Int || v.n < 0 || v.n > 65535) {
                bad(key + " needs the number of one mesh of the asset, from 0");
                continue;
            }
            p->part = (int)v.n;
        } else if (m == "group") {
            if (v.kind != Val::Int || v.n < 0 || v.n >= FK_PROPS_GROUPS) {
                bad(key + " needs a group, 0 to 19");
                continue;
            }
            p->group = (int)v.n;
        } else if (m == "pos" || m == "rot" || m == "scale") {
            float t[3];
            bool ok = true;
            if (m == "scale" && v.kind != Val::Arr && as_num(v, t[0])) {
                t[1] = t[2] = t[0];
            } else if (v.kind == Val::Arr && v.items.size() == 3) {
                for (int k = 0; k < 3; k++) {
                    ok = ok && as_num(v.items[(size_t)k], t[k]);
                }
            } else {
                ok = false;
            }
            for (int k = 0; ok && k < 3; k++) {
                ok = m == "pos" ? std::fabs(t[k]) <= FK_PROPS_POS_MAX
                     : m == "rot" ? std::fabs(t[k]) <= 3600.0f
                                  : std::fabs(t[k]) >= FK_PROPS_SCALE_MIN && std::fabs(t[k]) <= FK_PROPS_SCALE_MAX;
            }
            if (!ok) {
                bad(key + (m == "pos" ? " needs [x, y, z] in world units, at most 100000 from the centre"
                           : m == "rot" ? " needs [x, y, z] in degrees (-3600 to 3600)"
                                        : " needs [x, y, z] or one number, 0.001 to 1000 (a minus sign mirrors)"));
                continue;
            }
            std::memcpy(m == "pos" ? p->pos : m == "rot" ? p->rot : p->scale, t, sizeof t);
        } else {
            bad(key + ": unknown member (asset, part, pos, rot, scale, group)");
        }
    }
    /* a prop without an asset is left out (the game's rule) */
    for (PropsPlace& p : places) {
        p.props.erase(std::remove_if(p.props.begin(), p.props.end(), [](const Prop& x) { return x.asset.empty(); }), p.props.end());
        p.tidy();
    }
    return read;
}

int PropsDoc::read_mod(const std::string& dir, std::vector<std::string>& problems)
{
    std::error_code ec;
    std::vector<std::string> tomls;
    for (const auto& e : fs::directory_iterator(u8p(dir) / "data", ec)) {
        if (e.is_regular_file() && e.path().extension() == ".toml") {
            tomls.push_back(from_u8(e.path()));
        }
    }
    std::sort(tomls.begin(), tomls.end());
    int n = 0;
    for (const std::string& t : tomls) {
        std::vector<uint8_t> b;
        if (!read_file(t, b)) {
            continue;
        }
        std::string text(b.begin(), b.end());
        if (text.find("[props.") == std::string::npos) {
            continue;
        }
        if (text.find("[new_stage.") != std::string::npos) {
            continue; /* a stage entry's own props are its automatic bridges: the Stages tab makes them again from the stage */
        }
        n += read_toml(text, "data/" + from_u8(u8p(t).filename()), problems);
    }
    for (const PropsPlace& pl : places) {
        for (const Prop& p : pl.props) {
            if (p.asset.find(':') != std::string::npos || files.count(p.asset) != 0) {
                continue;
            }
            std::vector<uint8_t> b;
            if (read_file(dir + "/" + p.asset, b)) {
                files[p.asset] = b;
                file_from[p.asset] = p.asset;
            } else {
                problems.push_back(pl.key() + ".prop." + std::to_string(p.id) + ": the file " + p.asset + " cannot be read");
            }
        }
    }
    return n;
}

std::string PropsDoc::add_file(const std::string& from, const std::vector<uint8_t>& bytes)
{
    std::string name = from_u8(u8p(from).filename());
    std::string clean;
    for (char c : name) {
        clean += (std::isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-') ? c : '_';
    }
    if (clean.empty() || clean[0] == '.') {
        clean = "model" + clean;
    }
    std::string stem = clean, ext;
    size_t dot = clean.rfind('.');
    if (dot != std::string::npos) {
        stem = clean.substr(0, dot), ext = clean.substr(dot);
    }
    for (int k = 1;; k++) {
        std::string p = "props/" + (k == 1 ? stem : stem + "_" + std::to_string(k)) + ext;
        auto it = files.find(p);
        if (it == files.end() || it->second == bytes) {
            files[p] = bytes;
            file_from[p] = name;
            return p;
        }
    }
}

std::vector<std::string> PropsDoc::used_files() const
{
    std::set<std::string> s;
    for (const PropsPlace& pl : places) {
        for (const Prop& p : pl.props) {
            if (p.asset.find(':') == std::string::npos && files.count(p.asset) != 0) {
                s.insert(p.asset);
            }
        }
    }
    return std::vector<std::string>(s.begin(), s.end());
}

std::string PropsDoc::snapshot(int kind) const
{
    /* every place, the empty ones too (a group just made), as the file writes them */
    std::string o;
    for (const PropsPlace& pl : places) {
        if ((kind == 1 && !pl.battle) || (kind == 2 && pl.battle)) {
            continue;
        }
        o += "[" + pl.key() + "]\n";
        for (const PropGroup& g : pl.groups) {
            o += "# group." + std::to_string(g.id) + " = " + quote(g.name) + "\n";
        }
        PropsDoc one;
        one.places.push_back(pl);
        std::string t = one.toml();
        size_t s = t.find("[" + pl.key() + "]\n");
        if (s != std::string::npos) {
            o += t.substr(s + pl.key().size() + 3);
        }
    }
    return o;
}

void PropsDoc::restore(const std::string& s, int kind)
{
    std::vector<std::string> problems;
    if (kind == 0) {
        places.clear();
        read_toml(s, "undo", problems);
        return;
    }
    /* one kind only: the other kind's places stay as they are */
    bool battle = kind == 1;
    places.erase(std::remove_if(places.begin(), places.end(), [&](const PropsPlace& p) { return p.battle == battle; }), places.end());
    PropsDoc tmp;
    tmp.read_toml(s, "undo", problems);
    for (PropsPlace& p : tmp.places) {
        if (p.battle == battle) {
            places.push_back(std::move(p));
        }
    }
    std::stable_sort(places.begin(), places.end(), [](const PropsPlace& a, const PropsPlace& b) { return a.battle != b.battle ? a.battle : a.id < b.id; });
}

uint64_t PropsDoc::fingerprint() const
{
    std::string t = toml();
    uint64_t k = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; i++) {
            k = (k ^ ((const uint8_t*)p)[i]) * 1099511628211ull;
        }
    };
    mix(t.data(), t.size());
    for (const std::string& f : used_files()) {
        auto it = files.find(f);
        mix(f.data(), f.size());
        if (it != files.end()) {
            mix(it->second.data(), it->second.size());
        }
    }
    return k;
}

PropsDoc& shared_props_doc()
{
    static PropsDoc doc;
    return doc;
}

bool props_blocks_default(const std::string& asset)
{
    Asset a;
    return Asset::parse(asset, a) && a.kind == Asset::Local && a.p >= 10 && a.p <= 17; /* a base building */
}

/* ---- placements -------------------------------------------------------------------------------------------------------------------- */

bool props_placement_usable(const PropsBase& b, int i, std::string* why)
{
    auto no = [&](const char* w) {
        if (why != nullptr) {
            *why = w;
        }
        return false;
    };
    if (i < 0 || i > 19) {
        return no("placements are 0 to 19");
    }
    if (b.battle) {
        if (i == 19) {
            return no("a battle never draws placement 19");
        }
        if (b.id == 10 && i == 2) {
            return no("arena 10's placement 2 holds its screens (drawn as pictures, not as a model)");
        }
        if ((b.like == 14 || b.like == 17 || b.like == 18) && i < 2) {
            return no("placements 0 and 1 take the God-summon tint in this arena");
        }
        return true;
    }
    if (i == 9) {
        return no("on a map placement 9 is the sky");
    }
    if (i >= 10 && i <= 17) {
        return no("on a map placements 10 to 17 are the base buildings");
    }
    if (i == 19) {
        return no("on a map placement 19 is the pointer");
    }
    return true;
}

std::string props_free_text(const PropsBase& b)
{
    std::string o;
    int run = -1;
    auto flush = [&](int end) {
        if (run < 0) {
            return;
        }
        if (!o.empty()) {
            o += ", ";
        }
        o += end - run >= 2 ? std::to_string(run) + "-" + std::to_string(end) : end == run ? std::to_string(run) : std::to_string(run) + ", " + std::to_string(end);
        run = -1;
    };
    for (int i = 0; i <= 20; i++) {
        bool f = i < 20 && !b.piece[i] && props_placement_usable(b, i, nullptr);
        if (f && run < 0) {
            run = i;
        } else if (!f && run >= 0) {
            flush(i - 1);
        }
    }
    return o.empty() ? std::string("none") : o;
}

/* ---- the checks -------------------------------------------------------------------------------------------------------------------- */

int PropsReport::errors() const
{
    int n = 0;
    for (const Line& l : lines) {
        n += l.level >= 2 ? 1 : 0;
    }
    return n;
}

int PropsReport::warnings() const
{
    return (int)lines.size() - errors();
}

void props_check(const PropsPlace* pl, const PropsBase& base, const PropsInfoFn& info, PropsReport& out)
{
    out = PropsReport();
    for (int i = 0; i < 20; i++) {
        if (base.piece[i]) {
            out.pieces += (base.piece_size[i] + 31u) & ~31u;
        }
    }
    out.scene = out.pieces;
    if (pl == nullptr) {
        return;
    }
    std::string pn = pl->key();
    auto line = [&](int level, const std::string& t, int prop, int group) {
        PropsReport::Line l;
        l.level = level, l.text = t, l.prop = prop, l.group = group;
        out.lines.push_back(l);
    };
    struct Kept {
        const Prop* p;
        const ArcInfo* a;
    };
    std::map<int, std::vector<Kept>> kept;
    for (const PropGroup& g : pl->groups) {
        for (const Prop& p : pl->props) {
            if (p.group != g.id) {
                continue;
            }
            std::string pp = pn + ".prop." + std::to_string(p.id), why;
            if (!props_asset_ok(p.asset, why)) {
                line(2, pp + ": " + why + "; the prop is left out", p.id, g.id);
                out.left_out.push_back(p.id);
                continue;
            }
            const ArcInfo* a = info(p.asset, why);
            if (a == nullptr || !a->ok) {
                line(2, pp + ": " + p.asset + ": " + (why.empty() ? std::string("cannot be read") : why) + "; the prop is left out", p.id, g.id);
                out.left_out.push_back(p.id);
                continue;
            }
            if (p.part >= 0) {
                if (p.part >= (int)a->parts.size()) {
                    line(2, pp + ": " + p.asset + " has " + std::to_string(a->dobjs) + " mesh" + (a->dobjs == 1 ? "" : "es") + " (parts 0 to " +
                                std::to_string(a->dobjs - 1) + "), not part " + std::to_string(p.part) + "; the prop is left out",
                         p.id, g.id);
                    out.left_out.push_back(p.id);
                    continue;
                }
                if (!a->parts[(size_t)p.part].ok) {
                    line(2, pp + ": " + p.asset + ", part " + std::to_string(p.part) + " " + a->parts[(size_t)p.part].why + "; the prop is left out", p.id, g.id);
                    out.left_out.push_back(p.id);
                    continue;
                }
            }
            bool monster = p.asset.rfind("monster:", 0) == 0;
            if (out.props >= FK_PROPS_PER_PLACE) {
                line(2, pp + ": the place already has " + std::to_string(FK_PROPS_PER_PLACE) + " props, the limit; the prop is left out", p.id, g.id);
                out.left_out.push_back(p.id);
                continue;
            }
            if (monster && out.monsters >= FK_PROPS_MONSTERS) {
                line(2, pp + ": the place already has " + std::to_string(FK_PROPS_MONSTERS) + " monster props, the limit; the prop is left out", p.id, g.id);
                out.left_out.push_back(p.id);
                continue;
            }
            int pm = p.part >= 0 ? 1 : a->dobjs, pj = p.part >= 0 ? 8 : a->joints;
            if (out.meshes + pm > FK_PROPS_MESHES || out.joints + pj > FK_PROPS_JOINTS) {
                line(2, pp + ": the place's props would pass " + std::to_string(FK_PROPS_MESHES) + " meshes or " + std::to_string(FK_PROPS_JOINTS) +
                            " joints; the prop is left out",
                     p.id, g.id);
                out.left_out.push_back(p.id);
                continue;
            }
            uint32_t pd = p.part >= 0 ? a->parts[(size_t)p.part].dl_bytes : a->dl_bytes;
            if (out.dl + pd > FK_PROPS_DL_BYTES) {
                /* one warning for the place below, naming every prop this leaves out */
                out.dl_left_out.push_back(p.id);
                out.left_out.push_back(p.id);
                continue;
            }
            out.meshes += pm;
            out.joints += pj;
            out.dl += pd;
            out.props++;
            out.monsters += monster ? 1 : 0;
            kept[g.id].push_back({ &p, a });
        }
    }
    if (!out.dl_left_out.empty()) {
        size_t n = out.dl_left_out.size();
        std::string which;
        for (size_t i = 0; i < n && i < 8; i++) {
            which += (i ? ", " : "") + std::string("prop.") + std::to_string(out.dl_left_out[i]);
        }
        if (n > 8) {
            which += " and " + std::to_string(n - 8) + " more";
        }
        line(1, pn + ": the props would pass 8 MB of display lists (the geometry drawn every frame); the game leaves " + std::to_string(n) + " prop" +
                    (n == 1 ? "" : "s") + " out: " + which,
             out.dl_left_out[0], -1);
    }
    /* each group's combined model: its assets once each, a joint and a model set per prop (and per model set of its asset), a path of
     * joints for a single mesh; an estimate a little above what the game builds */
    std::map<int, uint64_t> bytes;
    for (auto& k : kept) {
        std::set<std::string> assets;
        uint64_t b = 0x40;
        for (const Kept& x : k.second) {
            if (assets.insert(x.p->asset).second) {
                b += (x.a->size + 31u) & ~31u;
            }
            b += 0xA0ull * (uint64_t)std::max(1, x.a->model_sets);
            if (x.p->part >= 0) {
                b += 0x60ull * (uint64_t)x.a->parts[(size_t)x.p->part].depth + 0x40;
            }
        }
        bytes[k.first] = b;
        out.group_props[k.first] = (int)k.second.size();
    }
    out.group_bytes = bytes;
    /* the placements, as the game lays the place out */
    int taken[20];
    for (int i = 0; i < 20; i++) {
        taken[i] = base.piece[i] ? -1 : 0;
    }
    uint64_t total = out.pieces;
    for (const PropGroup& g : pl->groups) {
        std::string gp = pn + ".group." + std::to_string(g.id);
        out.placement[g.id] = -1;
        if (kept.count(g.id) == 0) {
            if (g.place >= 0 || g.replace) {
                line(1, gp + " has no props; it takes no placement", -1, g.id);
            }
            continue;
        }
        int at = -1;
        if (g.place >= 0) {
            std::string why;
            int r = g.place;
            if (!props_placement_usable(base, r, &why)) {
                line(2, gp + ".place = " + std::to_string(r) + ": " + why + "; the group is left out", -1, g.id);
                continue;
            }
            if (taken[r] > 0) {
                line(1, gp + ".place = " + std::to_string(r) + ": group " + std::to_string(taken[r] - 1) + " takes it; this group takes the first free placement",
                     -1, g.id);
            } else if (taken[r] < 0 && !g.replace) {
                line(2, gp + ".place = " + std::to_string(r) + " holds a piece of the place; let the group replace it, or leave the placement to the game; the group is left out",
                     -1, g.id);
                continue;
            } else {
                at = r;
            }
        }
        for (int j = 0; at < 0 && j < 20; j++) {
            if (taken[j] == 0 && props_placement_usable(base, j, nullptr)) {
                at = j;
            }
        }
        if (at < 0) {
            line(2, gp + ": the place has no free placement left (each group fills one); the group is left out", -1, g.id);
            continue;
        }
        uint64_t old = taken[at] < 0 ? (base.piece_size[at] + 31u) & ~31u : 0, add = (bytes[g.id] + 31u) & ~31u;
        if (total - old + add > FK_SCENE_ROOM) {
            char b[200];
            std::snprintf(b, sizeof b, ": the place's scenery would pass the scene buffer (about %llu of %u bytes); the group is left out",
                          (unsigned long long)(total - old + add), FK_SCENE_ROOM);
            line(2, gp + b, -1, g.id);
            continue;
        }
        total = total - old + add;
        taken[at] = g.id + 1;
        out.placement[g.id] = at;
    }
    out.scene = total;
}

} // namespace tk::s3d

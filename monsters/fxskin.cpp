/*
 * Effect skins: checks, the mod-folder files and reading them back (fxskin.h).
 */
#include "fxskin.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "mv_texenc.h"
#include "newmon.h"

namespace fs = std::filesystem;

namespace tk {

namespace {

void append32(std::vector<uint8_t>& b, uint32_t v)
{
    for (int s = 24; s >= 0; s -= 8) {
        b.push_back((uint8_t)(v >> s));
    }
}

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string strip_comment(const std::string& v)
{
    bool q = false;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == '"') {
            q = !q;
        } else if (v[i] == '#' && !q) {
            return trim(v.substr(0, i));
        }
    }
    return trim(v);
}

std::string unquote(const std::string& v)
{
    if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v.back() == v[0]) {
        return v.substr(1, v.size() - 2);
    }
    return std::string();
}

bool pow2(int v)
{
    return v >= 4 && v <= 1024 && (v & (v - 1)) == 0;
}

fs::path from_u8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

std::string tex_path(const FxSkin& k, int n)
{
    return "skins/" + k.name + "/texture" + std::to_string(n) + ".png";
}

} // namespace

const char* fxskin_patch_path()
{
    return "mod:skins";
}

bool fxskin_png_ok(const std::vector<uint8_t>& png, int* w, int* h, std::string& why)
{
    MvImage im{};
    char err[200] = "";
    if (png.size() > FXSKIN_PNG_MAX) {
        why = "the file is over 8 MB";
        return false;
    }
    if (!mv_png_read_mem(png.data(), png.size(), &im, err, sizeof err)) {
        why = std::string("not a PNG the game can read: ") + err;
        return false;
    }
    bool ok = pow2(im.w) && pow2(im.h);
    if (w != nullptr) {
        *w = im.w;
    }
    if (h != nullptr) {
        *h = im.h;
    }
    if (!ok) {
        why = "its sides are " + std::to_string(im.w) + " x " + std::to_string(im.h) + ": the game takes powers of two from 4 to 1024";
    }
    mv_image_free(&im);
    return ok;
}

std::vector<FxIssue> fxskin_check(const FxSet& s)
{
    std::vector<FxIssue> v;
    auto add = [&](int level, const std::string& t) {
        FxIssue i;
        i.level = level;
        i.text = t;
        v.push_back(i);
    };
    std::set<std::string> names;
    for (const FxSkin& k : s.skins) {
        std::string why;
        if (!nmon_key_ok(k.name, why)) {
            add(2, "skin \"" + k.name + "\": " + why);
        } else if (!names.insert(k.name).second) {
            add(2, "two skins are named " + k.name);
        }
        for (const auto& t : k.textures) {
            if (t.first < 0 || t.first >= FXSKIN_TEXTURES) {
                add(2, k.name + ": texture " + std::to_string(t.first) + " is not one of the battle effect textures (0 to 65)");
            } else if (!fxskin_png_ok(t.second, nullptr, nullptr, why)) {
                add(2, k.name + ": texture " + std::to_string(t.first) + ": " + why);
            }
        }
        if (k.hue < -180.0f || k.hue > 180.0f) {
            add(2, k.name + ": the hue turns -180 to 180 degrees");
        }
        if (k.textures.empty() && !k.has_tint && k.hue == 0.0f) {
            add(1, k.name + ": the skin changes nothing (no texture, tint or hue)");
        }
    }
    std::set<int> mons;
    for (const FxMonster& m : s.monsters) {
        std::string mn = "monster " + std::to_string(m.monster);
        if (m.monster < 0 || m.monster > FXSKIN_MONSTER_LAST) {
            add(2, mn + " is not a monster of the game (0 to 186; new monsters take their skin in the New monsters tab)");
        } else if (!mons.insert(m.monster).second) {
            add(2, mn + " is listed twice");
        }
        if (m.basic_effect > NMON_BASIC_EFFECT_LAST) {
            add(2, mn + ": basic_effect " + std::to_string(m.basic_effect) + " is past the last module (0 to 182)");
        } else if (m.basic_effect > 182) {
            add(1, mn + ": basic_effect " + std::to_string(m.basic_effect) + " holds no module: the basic attack shows no effect");
        }
        if (!m.skin.empty() && names.count(m.skin) == 0) {
            add(1, mn + ": no skin here is named \"" + m.skin + "\": another installed mod must define it");
        }
        if (m.basic_effect < 0 && m.skin.empty()) {
            add(1, mn + ": nothing to change (its own module, no skin)");
        }
    }
    return v;
}

std::string fxskin_toml(const FkdDb* db, const FxSet& s)
{
    std::string o = "# Effect skins: pictures of their own for the battle effect textures (Texture/EFFECT.MRG, images 0 to 65) and a tint,\n"
                    "# used while a monster's attack effects run; and the monsters' basic-attack modules and skins.\n";
    char line[300];
    for (const FxSkin& k : s.skins) {
        o += "\n[effect_skin." + k.name + "]\n";
        for (const auto& t : k.textures) {
            o += "texture." + std::to_string(t.first) + " = \"" + tex_path(k, t.first) + "\"\n";
        }
        if (k.has_tint) {
            if (k.tint[3] != 255) {
                std::snprintf(line, sizeof line, "tint = [%d, %d, %d, %d]\n", k.tint[0], k.tint[1], k.tint[2], k.tint[3]);
            } else {
                std::snprintf(line, sizeof line, "tint = [%d, %d, %d]\n", k.tint[0], k.tint[1], k.tint[2]);
            }
            o += line;
        }
        if (k.hue != 0.0f) {
            if (k.hue == std::floor(k.hue)) {
                std::snprintf(line, sizeof line, "hue = %d\n", (int)k.hue);
            } else {
                std::snprintf(line, sizeof line, "hue = %.2f\n", k.hue);
            }
            o += line;
        }
        o += k.tint_screen ? "" : "tint_screen = false\n";
        o += k.tint_models ? "" : "tint_models = false\n";
        o += k.basic ? "" : "basic = false\n";
        o += k.special ? "" : "special = false\n";
    }
    for (const FxMonster& m : s.monsters) {
        char nm[96] = "";
        if (db != nullptr) {
            fkd_row_name(db, nmon_table(), m.monster, nm, sizeof nm);
        }
        o += "\n[monster." + std::to_string(m.monster) + "]" + (nm[0] ? std::string("  # ") + nm : std::string()) + "\n";
        if (m.basic_effect >= 0) {
            o += "basic_effect = " + std::to_string(m.basic_effect) + "\n";
        }
        if (!m.skin.empty()) {
            o += "effect_skin = \"" + m.skin + "\"\n";
        }
    }
    return o;
}

std::vector<uint8_t> fxskin_bundle(const FkdDb* db, const FxSet& s)
{
    std::string toml = fxskin_toml(db, s);
    std::vector<std::pair<std::string, const std::vector<uint8_t>*>> files;
    std::vector<uint8_t> tb(toml.begin(), toml.end());
    files.push_back({ FXSKIN_TOML_FILE, &tb });
    for (const FxSkin& k : s.skins) {
        for (const auto& t : k.textures) {
            files.push_back({ tex_path(k, t.first), &t.second });
        }
    }
    std::vector<uint8_t> b = { 'F', 'K', 'M', 'B' };
    append32(b, (uint32_t)files.size());
    for (const auto& f : files) {
        b.push_back((uint8_t)(f.first.size() >> 8));
        b.push_back((uint8_t)f.first.size());
        b.insert(b.end(), f.first.begin(), f.first.end());
        append32(b, (uint32_t)f.second->size());
        b.insert(b.end(), f.second->begin(), f.second->end());
    }
    return b;
}

uint64_t fxskin_hash(const FxSet& s)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; i++) {
            h = (h ^ ((const uint8_t*)p)[i]) * 1099511628211ull;
        }
    };
    std::string t = fxskin_toml(nullptr, s);
    mix(t.data(), t.size());
    for (const FxSkin& k : s.skins) {
        for (const auto& x : k.textures) {
            mix(x.second.data(), x.second.size());
        }
    }
    return h;
}

bool fxskin_read_mod(const std::string& dir, FxSet& out, std::string& why)
{
    std::vector<fs::path> files;
    std::error_code ec;
    fs::path root = from_u8(dir);
    out = FxSet();
    for (const auto& e : fs::directory_iterator(root / "data", ec)) {
        if (e.is_regular_file() && e.path().extension() == ".toml") {
            files.push_back(e.path());
        }
    }
    if (ec || files.empty()) {
        why = "the folder has no data/*.toml files";
        return false;
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& fp : files) {
        std::ifstream f(fp, std::ios::binary);
        std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()), line;
        FxSkin* skin = nullptr;
        FxMonster* mon = nullptr;
        size_t pos = 0;
        int line_no = 0;
        while (pos < txt.size()) {
            size_t e = txt.find('\n', pos);
            line = trim(txt.substr(pos, e == std::string::npos ? std::string::npos : e - pos));
            pos = e == std::string::npos ? txt.size() : e + 1;
            line_no++;
            if (line.empty() || line[0] == '#') {
                continue;
            }
            if (line[0] == '[') {
                skin = nullptr;
                mon = nullptr;
                std::string sec = trim(line.substr(1, line.find(']') - 1));
                if (sec.rfind("effect_skin.", 0) == 0) {
                    std::string name = sec.substr(12);
                    auto it = std::find_if(out.skins.begin(), out.skins.end(), [&](const FxSkin& k) { return k.name == name; });
                    if (it == out.skins.end()) {
                        out.skins.push_back(FxSkin());
                        out.skins.back().name = name;
                        skin = &out.skins.back();
                    } else {
                        skin = &*it;
                    }
                } else if (sec.rfind("monster.", 0) == 0 && sec.find('.', 8) == std::string::npos) {
                    char* end = nullptr;
                    long id = std::strtol(sec.c_str() + 8, &end, 0);
                    if (end != nullptr && *end == '\0') {
                        auto it = std::find_if(out.monsters.begin(), out.monsters.end(), [&](const FxMonster& m) { return m.monster == (int)id; });
                        if (it == out.monsters.end()) {
                            out.monsters.push_back(FxMonster());
                            out.monsters.back().monster = (int)id;
                            mon = &out.monsters.back();
                        } else {
                            mon = &*it;
                        }
                    }
                }
                continue;
            }
            size_t eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            std::string k = trim(line.substr(0, eq)), v = strip_comment(line.substr(eq + 1));
            std::string where = "data/" + fp.filename().string() + " line " + std::to_string(line_no);
            if (skin != nullptr) {
                if (k.rfind("texture.", 0) == 0) {
                    int n = std::atoi(k.c_str() + 8);
                    std::string rel = unquote(v);
                    std::ifstream pf(root / from_u8(rel), std::ios::binary);
                    if (rel.empty() || rel.find("..") != std::string::npos || !pf) {
                        why = where + ": " + rel + " cannot be read";
                        return false;
                    }
                    skin->textures[n].assign(std::istreambuf_iterator<char>(pf), std::istreambuf_iterator<char>());
                    skin->tex_from[n] = rel;
                } else if (k == "tint") {
                    int c[4] = { 255, 255, 255, 255 }, n = 0;
                    std::string body = v.size() >= 2 ? v.substr(1, v.size() - 2) : std::string();
                    size_t p = 0;
                    while (p < body.size() && n < 4) {
                        size_t comma = body.find(',', p);
                        c[n++] = std::atoi(trim(body.substr(p, comma == std::string::npos ? std::string::npos : comma - p)).c_str());
                        p = comma == std::string::npos ? body.size() : comma + 1;
                    }
                    skin->has_tint = true;
                    std::copy(c, c + 4, skin->tint);
                } else if (k == "hue") {
                    skin->hue = (float)std::atof(v.c_str());
                } else if (k == "tint_screen" || k == "tint_models" || k == "basic" || k == "special") {
                    bool b = v == "true";
                    (k == "tint_screen" ? skin->tint_screen : k == "tint_models" ? skin->tint_models : k == "basic" ? skin->basic : skin->special) = b;
                }
            } else if (mon != nullptr) {
                if (k == "basic_effect") {
                    mon->basic_effect = std::atoi(v.c_str());
                } else if (k == "effect_skin") {
                    mon->skin = unquote(v);
                }
            }
        }
    }
    /* [monster.N] sections that set neither member are other table edits, not this file's */
    out.monsters.erase(std::remove_if(out.monsters.begin(), out.monsters.end(), [](const FxMonster& m) { return m.basic_effect < 0 && m.skin.empty(); }),
                       out.monsters.end());
    if (out.skins.empty() && out.monsters.empty()) {
        why = "the folder's data files have no effect skin and no monster's basic_effect or effect_skin";
        return false;
    }
    return true;
}

} // namespace tk

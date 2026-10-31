/* New missions in the Scripts tab (new_mission.h). */
#include "new_mission.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>

#include "tk_ui.h"

#include <functional>

namespace tk {

namespace {

const char* const k_hero_story[3] = { "Yugi", "Kaiba", "Joey" };
const int k_retail[3] = { 22, 21, 10 };
const int k_hero[3] = { 55, 27, 1 };

int be16(const uint8_t* p)
{
    return p[0] << 8 | p[1];
}

void put16(uint8_t* p, int v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

std::string toml_str(const std::string& t)
{
    std::string o = "\"";

    for (char c : t) {
        if (c == '\\' || c == '"') {
            o += '\\';
            o += c;
        } else if (c == '\n') {
            o += "\\n";
        } else {
            o += c;
        }
    }
    return o + "\"";
}

uint8_t* unit_of(NewMission& m, int u)
{
    return m.def + 6 + NM_UNIT_SIZE * u;
}

const uint8_t* unit_of(const NewMission& m, int u)
{
    return m.def + 6 + NM_UNIT_SIZE * u;
}

bool has_marshal(const uint8_t* u)
{
    return u[1] < FKS_MARSHAL_COUNT;
}

std::string marshal_label(const FksNames* names, int id)
{
    const char* n = names != nullptr ? fks_marshal_name(names, id) : nullptr;
    char b[16];

    if (id >= FKS_MARSHAL_COUNT) {
        return "none";
    }
    std::snprintf(b, sizeof b, "0x%02X", id);
    return n != nullptr && n[0] != '\0' ? std::string(n) : std::string("marshal ") + b;
}

std::string monster_label(const FksNames* names, int id)
{
    const char* n = names != nullptr ? fks_monster_name(names, id) : nullptr;
    char b[16];

    if (id == 0xFF) {
        return "none";
    }
    std::snprintf(b, sizeof b, id > 0xFF ? "%d" : "0x%02X", id);
    return n != nullptr && n[0] != '\0' ? std::string(n) : std::string("monster ") + b;
}

} // namespace

int nm_enemy_monster(const NewMission& m, int u, int k)
{
    auto it = m.mon_wide.find(u * 3 + k);
    return it != m.mon_wide.end() ? it->second : unit_of(m, u)[2 + 5 * k + 1];
}

void nm_set_enemy_monster(NewMission& m, int u, int k, int id)
{
    if (id > 0xFF) {
        m.mon_wide[u * 3 + k] = id;
        unit_of(m, u)[2 + 5 * k + 1] = 0xFF; /* the byte cannot hold it; the mod folder writes the id */
    } else {
        m.mon_wide.erase(u * 3 + k);
        unit_of(m, u)[2 + 5 * k + 1] = (uint8_t)id;
    }
}

bool nm_monster_id_ok(int id, std::string& why)
{
    if (id == 0xFF || (id >= 0 && id <= 0xB0)) {
        return true;
    }
    if (id >= FKS_NEWMON_FIRST && id <= FKS_NEWMON_LAST && !fks_monster_reserved(id)) {
        return true; /* a new monster: the mod must define it (nm_undefined_monsters) */
    }
    why = id >= FKS_NEWMON_FIRST && id <= FKS_NEWMON_LAST ? std::to_string(id) + " is a reserved id: the game never defines a monster there"
                                                           : "a monster is a roster monster (0 to 176), a new monster (187 to 9999) or 255 (none)";
    return false;
}

std::vector<std::string> nm_undefined_monsters(const NewMission& m, const FksNames* names)
{
    std::vector<std::string> v;
    for (int u = 0; u < 8; u++) {
        if (!has_marshal(unit_of(m, u))) {
            continue;
        }
        for (int k = 0; k < 3; k++) {
            int id = nm_enemy_monster(m, u, k);
            if (id >= FKS_NEWMON_FIRST && id != 0xFF && !fks_is_new_monster(names, id)) {
                v.push_back("E" + std::to_string(u) + " monster " + std::to_string(k + 1) + ": " + std::to_string(id) +
                            " is no new monster with a fixed id in the New monsters tab: the game leaves the slot empty unless an installed mod defines it");
            }
        }
    }
    return v;
}

namespace {

std::string skill_label(const FksNames* names, int id)
{
    const char* n = names != nullptr && id != 0xFF ? fks_skill_name(names, id) : nullptr;

    if (id == 0xFF) {
        return "none";
    }
    return n != nullptr && n[0] != '\0' ? std::string(n) : "card " + std::to_string(id);
}

/* a combo over ids [0, count) plus "none" (none_value), filtered by a typed text */
bool id_combo(const char* id, int* value, int count, int none_value, const std::function<std::string(int)>& label, float width,
              const std::vector<int>* extra = nullptr)
{
    bool changed = false;
    std::string pv = label(*value);

    if (ui::begin_combo(id, pv.c_str(), width > 0 ? width : ImGui::GetContentRegionAvail().x + width)) {
        static char filter[64];

        if (ImGui::IsWindowAppearing()) {
            filter[0] = '\0';
            ImGui::SetKeyboardFocusHere();
        }
        ui::input_filter("##f", "Filter", filter, sizeof filter, -1.0f);
        std::string f = filter;
        std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        auto item = [&](int v) {
            std::string l = label(v);
            std::string ll = l;
            char hex[12];

            std::transform(ll.begin(), ll.end(), ll.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            std::snprintf(hex, sizeof hex, v > 0xFF ? "%d" : "0x%02x", v);
            if (!f.empty() && ll.find(f) == std::string::npos && std::string(hex).find(f) == std::string::npos) {
                return;
            }
            std::string row = l + "##" + std::to_string(v);

            if (ImGui::Selectable(row.c_str(), v == *value)) {
                *value = v;
                changed = true;
            }
        };
        item(none_value);
        for (int v = 0; v < count; v++) {
            item(v);
        }
        if (extra != nullptr) {
            for (int v : *extra) {
                item(v);
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

/* a plain semibold sub-heading over a hairline, outside a property sheet */
void sub_heading(const char* title)
{
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    {
        ui::FontScope f(ui::Font::BodyBold);
        ImGui::TextUnformatted(title);
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    float y = std::floor(p.y - ui::px(2)) + 0.5f;

    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, y), ImVec2(p.x + ImGui::GetContentRegionAvail().x, y), ui::pal().line2, 1.0f);
    ImGui::Dummy(ImVec2(1, ui::px(2)));
}

} // namespace

int nm_retail_count(int story)
{
    return story >= 0 && story < 3 ? k_retail[story] : 0;
}

std::string nm_name(int story, int index)
{
    char b[8];

    std::snprintf(b, sizeof b, "%c%02d", "ysj"[story >= 0 && story < 3 ? story : 0], index + 1);
    return b;
}

int nm_hero(const FksNames* names, int story)
{
    int m = names != nullptr ? fks_start_marshal(names, story, 0) : -1;

    return m >= 0 ? m : k_hero[story >= 0 && story < 3 ? story : 0];
}

void nm_blank_def(uint8_t def[NM_DEF_SIZE])
{
    std::memset(def, 0, NM_DEF_SIZE);
    def[0] = 0;   /* stage */
    def[1] = 8;   /* teams */
    put16(def + 2, 0xFFFF);
    put16(def + 4, 0x0001);
    for (int u = 0; u < 8; u++) {
        uint8_t* p = def + 6 + NM_UNIT_SIZE * u;

        p[1] = 0xFF; /* no marshal: no unit */
        for (int k = 0; k < 3; k++) {
            p[2 + 5 * k + 1] = 0xFF;
            p[2 + 5 * k + 2] = p[2 + 5 * k + 3] = p[2 + 5 * k + 4] = 0xFF;
        }
    }
}

void nm_skeleton_lines(NewMission& m)
{
    m.lines.clear();
    m.lines[0x4000] = "Take the enemy's fort.";
    m.lines[0x4001] = std::string(k_hero_story[m.story]) + "'s team is beaten.";
    m.lines[0x4002] = "Our camp falls to the enemy.";
    m.lines[0x4003] = "The time runs out.";
    m.lines[0x4004] = "A new road lies ahead.\nWe march at dawn!";
    m.lines[0x4005] = "The fort is ours!";
    m.lines[0x4006] = "We have to fall back... for now.";
}

std::string nm_skeleton(const NewMission& m, const FksNames* names)
{
    const int hero = nm_hero(names, m.story);
    char b[400];
    std::string t;

    t += "; " + nm_name(m.story, m.index) + ": a new mission of " + k_hero_story[m.story] +
         "'s story, after the last mission of the game (written from the toolkit's blank skeleton).\n"
         "; Sections: modes 0 and 1 stay empty; mode 2 is the story hub's part (it must fade in: the hub starts black); mode 3 sets\n"
         "; up the map; mode 4 is the main loop (it runs every frame up to its skip; each test calls a block when it holds); then the\n"
         "; blocks. Messages 0x4000 and up are this mission's own lines (the Mission view).\n\n";
    std::snprintf(b, sizeof b, ".header day_sounds=1 mission=%d start=1,9,0 end=2,21,0 h08=3 prices=500,500,300,400,200,200,300 h10=0\n",
                  m.index + 1);
    t += b;
    for (int i = 0; i < 8; i++) {
        const char* own = i == 0 ? "enemy" : i == 1 ? "player" : "none";
        int att = i == 0 ? 2 : i == 1 ? 0 : 255, kind = i <= 1 ? 1 : 255, value = i == 0 ? 700 : i == 1 ? 500 : 0;

        std::snprintf(b, sizeof b,
                      ".node %d owner=%s attitude=%d kind=%d facility_a=none facility_b=none value=%d card=none chance=0 shop=none,none,none "
                      "pad=00,00,00,00,00 %s\n",
                      i, own, att, kind, value, i == 7 ? "reward=0" : "tag=0");
        t += b;
    }
    t += ".reward skills=none,none,none\n";
    t += ".messages win=0x4000,none,none lose=0x4001,0x4002,0x4003\n";
    for (int i = 0; i < 16; i++) {
        std::snprintf(b, sizeof b, ".place %d tag=%d,%d mode=base base=%d x=0 z=0\n", i, i / 8, i, i < 8 ? 1 : 0);
        t += b;
    }
    t += ".entry hub=hub map=main tail=00,00,00,00\n\n";
    t += ".code\n";
    auto cmd = [&](const char* name, const std::string& args, const char* comment = nullptr) {
        std::snprintf(b, sizeof b, "    %-18s %s", name, args.c_str());
        std::string l = b;

        if (comment != nullptr) {
            while (l.size() < 62) {
                l += ' ';
            }
            l += "; ";
            l += comment;
        }
        t += l + "\n";
    };
    const std::string face = "face=" + std::to_string(hero);
    cmd("marker", "mode=0");
    cmd("skip", "");
    cmd("marker", "mode=1");
    cmd("skip", "");
    cmd("marker", "mode=2", "the story hub's part");
    cmd("map_windows", "mode=close");
    cmd("load_picture", "kind=marshal id=" + std::to_string(hero), "the hero's portrait for the hub's lines");
    cmd("wait", "frames=0");
    cmd("fade_black", "dir=in frames=30");
    cmd("dialogue", "msg=0x4004 slot=0 kind=marshal " + face);
    cmd("dialogue", "msg=none slot=clear kind=marshal face=255");
    cmd("map_windows", "mode=open");
    t += "hub:\n";
    cmd("skip", "", "the hub waits here for START");
    cmd("marker", "mode=3", "the map's set-up");
    cmd("map_windows", "mode=close");
    cmd("camera_base", "base=1 frames=1");
    cmd("fade_black", "dir=in frames=30");
    cmd("popup", "mode=conditions", "the briefing: the win and loss conditions");
    cmd("map_windows", "mode=open");
    cmd("goto", "target=main");
    t += "main:\n";
    cmd("marker", "mode=4", "the main loop");
    cmd("if_unit_down", "side=player unit=" + std::to_string(hero) + " taken=lose not_taken=next", "the hero's team beaten");
    cmd("if_time_up", "taken=lose not_taken=next");
    cmd("if_base_owner", "base=1 owner=enemy taken=lose not_taken=next", "the player's base lost");
    cmd("if_base_owner", "base=0 owner=player taken=win not_taken=next", "the enemy's base taken");
    cmd("skip", "");
    t += "win:\n";
    cmd("marker", "mode=5");
    cmd("map_windows", "mode=close");
    cmd("dialogue", "msg=0x4005 slot=0 kind=marshal " + face);
    cmd("dialogue", "msg=none slot=clear kind=marshal face=255");
    cmd("fade_black", "dir=out frames=30");
    cmd("map_windows", "mode=open");
    cmd("end_mission", "result=won");
    t += "lose:\n";
    cmd("marker", "mode=6");
    cmd("map_windows", "mode=close");
    cmd("dialogue", "msg=0x4006 slot=0 kind=marshal " + face);
    cmd("dialogue", "msg=none slot=clear kind=marshal face=255");
    cmd("fade_black", "dir=out frames=30");
    cmd("map_windows", "mode=open");
    cmd("end_mission", "result=lost");
    return t;
}

bool nm_line_ok(const std::string& text, std::string& why)
{
    if (text.empty()) {
        why = "the line is empty";
        return false;
    }
    if (text.size() > 250) {
        why = "the line has " + std::to_string(text.size()) + " characters (250 at most)";
        return false;
    }
    for (size_t i = 0; i < text.size(); i++) {
        unsigned char c = (unsigned char)text[i];

        if (c != '\n' && (c < 0x20 || c > 0x7E)) {
            why = c >= 0x80 ? "a character outside plain ASCII at position " + std::to_string(i + 1) + " (the game's font is reached with ASCII)"
                            : "a control character at position " + std::to_string(i + 1);
            return false;
        }
    }
    return true;
}

bool nm_key_ok(const std::string& key, std::string& why)
{
    if (key.empty() || key.size() > 47) {
        why = "a key has 1 to 47 characters";
        return false;
    }
    for (char c : key) {
        if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') {
            why = std::string("a key takes letters, digits, '_' and '-' only (not '") + c + "')";
            return false;
        }
    }
    return true;
}

int nm_next_id(const NewMission& m)
{
    for (int id = FKS_MOD_MSG_FIRST; id <= FKS_MOD_MSG_LAST; id++) {
        if (m.lines.find(id) == m.lines.end()) {
            return id;
        }
    }
    return -1;
}

std::string nm_members_toml(const NewMission& m)
{
    char b[200];
    std::string t;

    if (!m.title.empty()) {
        t += "title = " + toml_str(m.title) + "\n";
    }
    if (!m.key.empty()) {
        t += "key = " + toml_str(m.key) + "\n";
    }
    for (const auto& ic : m.icons) {
        std::snprintf(b, sizeof b, "icon.%d.x = %d\nicon.%d.y = %d\nicon.%d.image = %d\n", ic.first, ic.second.x, ic.first, ic.second.y, ic.first,
                      ic.second.image);
        t += b;
    }
    std::snprintf(b, sizeof b, "stage = %d\ndeploy_max = %d\nallowed = 0x%04X\nrequired = 0x%04X\n", m.def[0], m.def[1], be16(m.def + 2), be16(m.def + 4));
    t += b;
    for (int u = 0; u < 8; u++) {
        const uint8_t* p = unit_of(m, u);

        if (!has_marshal(p)) {
            continue;
        }
        std::snprintf(b, sizeof b, "enemy.%d.marshal = %d\nenemy.%d.marshal_level = %d\n", u, p[1], u, p[0]);
        t += b;
        for (int k = 0; k < 3; k++) {
            const uint8_t* q = p + 2 + 5 * k;

            std::snprintf(b, sizeof b, "enemy.%d.monster.%d.id = %d\nenemy.%d.monster.%d.level = %d\n", u, k, nm_enemy_monster(m, u, k), u, k, q[0]);
            t += b;
            for (int s = 0; s < 3; s++) {
                std::snprintf(b, sizeof b, "enemy.%d.monster.%d.skill.%d = %d\n", u, k, s, q[2 + s]);
                t += b;
            }
        }
    }
    return t;
}

std::string nm_lines_toml(const NewMission& m)
{
    char b[16];
    std::string t;

    for (const auto& kv : m.lines) {
        std::snprintf(b, sizeof b, "0x%04X = ", kv.first);
        t += b + toml_str(kv.second) + "\n";
    }
    return t;
}

uint64_t nm_hash(const NewMission& m)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const unsigned char* c = (const unsigned char*)p;

        for (size_t i = 0; i < n; i++) {
            h = (h ^ c[i]) * 1099511628211ull;
        }
    };
    mix(m.title.data(), m.title.size());
    mix(m.key.data(), m.key.size() + 1);
    for (const auto& ic : m.icons) {
        int v4[4] = { ic.first, ic.second.x, ic.second.y, ic.second.image };
        mix(v4, sizeof v4);
    }
    mix(m.def, sizeof m.def);
    for (const auto& kv : m.mon_wide) {
        int v2[2] = { kv.first, kv.second };
        mix(v2, sizeof v2);
    }
    for (const auto& kv : m.lines) {
        mix(&kv.first, sizeof kv.first);
        mix(kv.second.data(), kv.second.size() + 1);
    }
    return h;
}

bool nm_set_member(NewMission& m, const std::string& key, const std::string& value, std::string& why)
{
    char* e = nullptr;
    long v = std::strtol(value.c_str(), &e, 0);
    bool num = e != nullptr && *e == '\0' && !value.empty();
    int u = -1, k = -1, s = -1;

    if (key == "key") {
        if (!value.empty() && !nm_key_ok(value, why)) {
            return false;
        }
        m.key = value;
        return true;
    }
    {
        int n = -1;
        char part[8] = "";

        if (std::sscanf(key.c_str(), "icon.%d.%7s", &n, part) == 2) {
            if (n < NM_ICON_FIRST || n > NM_ICON_LAST) {
                why = "a new mission's own icons are 20 to 31";
                return false;
            }
            if (!num) {
                why = "a number is expected";
                return false;
            }
            std::string pt = part;
            long lo = 0, hi = pt == "x" ? 639 : pt == "y" ? 479 : 19;

            if (pt == "image") {
                lo = 1;
            } else if (pt != "x" && pt != "y") {
                why = "unknown member " + key;
                return false;
            }
            if (v < lo || v > hi) {
                why = "out of range (" + std::to_string(lo) + " to " + std::to_string(hi) + ")";
                return false;
            }
            NewMission::Icon& ic = m.icons[n];

            (pt == "x" ? ic.x : pt == "y" ? ic.y : ic.image) = (int)v;
            return true;
        }
    }
    if (key == "title") {
        if (!value.empty() && !nm_line_ok(value, why)) {
            return false;
        }
        m.title = value;
        return true;
    }
    if (!num) {
        why = "a number is expected";
        return false;
    }
    auto range = [&](long lo, long hi) {
        if (v < lo || v > hi) {
            why = "out of range (" + std::to_string(lo) + " to " + std::to_string(hi) + ")";
            return false;
        }
        return true;
    };
    if (key == "stage") {
        if (!range(0, 28)) {
            return false;
        }
        m.def[0] = (uint8_t)v;
    } else if (key == "deploy_max") {
        if (!range(0, 10)) {
            return false;
        }
        m.def[1] = (uint8_t)v;
    } else if (key == "allowed" || key == "required") {
        if (!range(0, 0xFFFF)) {
            return false;
        }
        put16(m.def + (key == "allowed" ? 2 : 4), (int)v);
    } else if (std::sscanf(key.c_str(), "enemy.%d.monster.%d.skill.%d", &u, &k, &s) == 3 && u >= 0 && u < 8 && k >= 0 && k < 3 && s >= 0 && s < 3) {
        if (v != 0xFF && !range(0, FKS_SKILL_COUNT - 1)) {
            return false;
        }
        unit_of(m, u)[2 + 5 * k + 2 + s] = (uint8_t)v;
    } else if (std::sscanf(key.c_str(), "enemy.%d.monster.%d.", &u, &k) == 2 && u >= 0 && u < 8 && k >= 0 && k < 3) {
        uint8_t* q = unit_of(m, u) + 2 + 5 * k;

        if (key.size() > 3 && key.compare(key.size() - 3, 3, ".id") == 0) {
            if (!nm_monster_id_ok((int)v, why)) {
                return false;
            }
            nm_set_enemy_monster(m, u, k, (int)v);
            (void)q;
        } else if (key.size() > 6 && key.compare(key.size() - 6, 6, ".level") == 0) {
            if (!range(0, 99)) {
                return false;
            }
            q[0] = (uint8_t)v;
        } else {
            why = "unknown member " + key;
            return false;
        }
    } else if (std::sscanf(key.c_str(), "enemy.%d.", &u) == 1 && u >= 0 && u < 8) {
        if (key == "enemy." + std::to_string(u) + ".marshal") {
            if (!range(0, 255)) {
                return false;
            }
            unit_of(m, u)[1] = (uint8_t)v;
        } else if (key == "enemy." + std::to_string(u) + ".marshal_level") {
            if (!range(0, 99)) {
                return false;
            }
            unit_of(m, u)[0] = (uint8_t)v;
        } else {
            why = "unknown member " + key;
            return false;
        }
    } else {
        why = "unknown member " + key;
        return false;
    }
    return true;
}

bool nm_draw_entry(NewMission& m, const FksNames* names, float width, float height, const std::vector<std::string>& stage_names,
                   const std::vector<int>& line_uses, int* goto_line_of_id)
{
    bool changed = false;
    const ui::Palette& P = ui::pal();
    const float gap = std::round(ui::px(12));
    const float left_w = std::floor((width - gap) * 0.5f);

    (void)goto_line_of_id;
    ImGui::BeginChild("##nmleft", ImVec2(left_w, height), ImGuiChildFlags_NavFlattened);
    {
        ui::FrameOpts fo;
        std::string sub = std::string(k_hero_story[m.story]) + "'s story " "\xC2\xB7" " mission " + std::to_string(m.index + 1);

        fo.sub = sub.c_str();
        if (ui::begin_frame("Mission", fo)) {
            if (ui::begin_props("##nmprops", 96)) {
                ui::prop_label("Title");
                static char title[256];
                std::snprintf(title, sizeof title, "%s", m.title.c_str());
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputTextWithHint("##nmtitle", "What the story's map shows when the mission starts", title, sizeof title)) {
                    m.title = title;
                    changed = true;
                }
                std::string why;
                if (!m.title.empty() && !nm_line_ok(m.title, why)) {
                    ui::status(ui::Status::Error, why.c_str());
                } else if (m.title.empty()) {
                    ui::status(ui::Status::Info, "No title: the story's map shows a blank one");
                }

                ui::prop_label("Key");
                static char keybuf[64];
                std::snprintf(keybuf, sizeof keybuf, "%s", m.key.c_str());
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputTextWithHint("##nmkey", "Your mod's name and the mission: MyMod-tower", keybuf, sizeof keybuf)) {
                    m.key = keybuf;
                    changed = true;
                }
                ui::tooltip("What a save remembers the mission by: keep it when you update the mod. 1 to 47 letters, digits, _ and -.");
                if (!m.key.empty() && !nm_key_ok(m.key, why)) {
                    ui::status(ui::Status::Error, why.c_str());
                } else if (m.key.empty()) {
                    ui::status(ui::Status::Info, "No key: saves know the mission by its mod folder and script path");
                }

                ui::prop_label("Stage");
                {
                    int st = m.def[0];
                    std::string pv = st < (int)stage_names.size() ? stage_names[(size_t)st] : "stage " + std::to_string(st);

                    if (ui::begin_combo("##nmstage", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                        for (int k = 0; k <= 28; k++) {
                            std::string l = (k < (int)stage_names.size() ? stage_names[(size_t)k] : "stage " + std::to_string(k)) + "##st" + std::to_string(k);

                            if (ImGui::Selectable(l.c_str(), k == st)) {
                                m.def[0] = (uint8_t)k;
                                changed = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ui::tooltip("The map: its terrain, scenery and bases. Stages 27 and 28 are new stages, which a stage mod brings.");
                }
                ui::prop_label("Teams");
                {
                    int d = m.def[1];

                    ImGui::SetNextItemWidth(ui::px(120));
                    if (ImGui::InputInt("##nmteams", &d) && d >= 0 && d <= 10) {
                        m.def[1] = (uint8_t)d;
                        changed = true;
                    }
                    ui::tooltip("How many of the player's units can be sent (0 to 10)");
                }
                ui::end_props();
            }
            /* allowed / required: the story's ten marshal slots */
            sub_heading("Units");
            {
                int allowed = be16(m.def + 2), required = be16(m.def + 4);

                if (ui::begin_table("##nmunits", 3, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Start unit");
                    ImGui::TableSetupColumn("Allowed", ImGuiTableColumnFlags_WidthFixed, ui::px(70));
                    ImGui::TableSetupColumn("Must go", ImGuiTableColumnFlags_WidthFixed, ui::px(70));
                    static const char* const hd[] = { "Start unit", "Allowed", "Must go" };
                    ui::table_headers(hd, 3);
                    for (int slot = 0; slot < 10; slot++) {
                        int mid = names != nullptr ? fks_start_marshal(names, m.story, slot) : -1;
                        std::string nm = mid >= 0 ? marshal_label(names, mid) : "slot " + std::to_string(slot);
                        bool a = (allowed >> slot & 1) != 0, r = (required >> slot & 1) != 0;

                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ui::text_fit(std::to_string(slot) + "  " + nm);
                        ImGui::TableNextColumn();
                        if (ui::checkbox(("##al" + std::to_string(slot)).c_str(), &a, "May be sent on the mission")) {
                            allowed ^= 1 << slot;
                            put16(m.def + 2, allowed);
                            changed = true;
                        }
                        ImGui::TableNextColumn();
                        if (ui::checkbox(("##rq" + std::to_string(slot)).c_str(), &r, "Always sent (marked GO, cannot be taken off)")) {
                            required ^= 1 << slot;
                            put16(m.def + 4, required);
                            changed = true;
                        }
                    }
                    ui::end_table();
                }
                if ((required & ~allowed & 0x3FF) != 0) {
                    ui::status(ui::Status::Warn, "A unit that must go is not allowed");
                }
            }
            /* the mission's own hub icons */
            sub_heading("Hub icons");
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ui::v4(P.dim));
                ImGui::TextWrapped("Location icons of this mission on the story's map (640 x 480), shown and hidden by icon_show and icon_hide "
                                   "with their number (20 to 31). The picture is one of the game's icons (1 to 19).");
                ImGui::PopStyleColor();
                int next = -1, remove = -1;

                for (int n = NM_ICON_FIRST; n <= NM_ICON_LAST && next < 0; n++) {
                    if (m.icons.find(n) == m.icons.end()) {
                        next = n;
                    }
                }
                if (ui::button("Add an icon", ui::Button_Small, nullptr, "An own location icon (number 20 to 31)", next >= 0)) {
                    m.icons[next] = NewMission::Icon();
                    changed = true;
                }
                if (!m.icons.empty() && ui::begin_table("##nmicons", 5, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Icon", ImGuiTableColumnFlags_WidthFixed, ui::px(40));
                    ImGui::TableSetupColumn("x");
                    ImGui::TableSetupColumn("y");
                    ImGui::TableSetupColumn("Picture");
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::px(24));
                    static const char* const hd[] = { "Icon", "x", "y", "Picture", "" };
                    ui::table_headers(hd, 5);
                    for (auto& ic : m.icons) {
                        std::string sfx = "##ic" + std::to_string(ic.first);

                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        {
                            ui::FontScope f(ui::Font::MonoCaption);
                            ImGui::AlignTextToFramePadding();
                            ImGui::Text("%d", ic.first);
                        }
                        int* vals[3] = { &ic.second.x, &ic.second.y, &ic.second.image };
                        const int lo[3] = { 0, 0, 1 }, hi[3] = { 639, 479, 19 };

                        for (int k = 0; k < 3; k++) {
                            ImGui::TableNextColumn();
                            int v = *vals[k];

                            ImGui::SetNextItemWidth(-1);
                            if (ImGui::InputInt((sfx + std::to_string(k)).c_str(), &v, 0) && v >= lo[k] && v <= hi[k]) {
                                *vals[k] = v;
                                changed = true;
                            }
                        }
                        ImGui::TableNextColumn();
                        if (ui::icon_button(("##icrm" + std::to_string(ic.first)).c_str(), ui::Icon::Close, "Remove this icon", true, ui::Button_Ghost)) {
                            remove = ic.first;
                        }
                    }
                    ui::end_table();
                }
                if (remove >= 0) {
                    m.icons.erase(remove);
                    changed = true;
                }
            }
        }
        ui::end_frame();
    }
    ImGui::Dummy(ImVec2(1, ui::px(6)));
    /* the enemy army */
    {
        ui::FrameOpts fo;
        int count = 0;

        for (int u = 0; u < 8; u++) {
            count += has_marshal(unit_of(m, u)) ? 1 : 0;
        }
        std::string sub = std::to_string(count) + " of 8";
        fo.sub = sub.c_str();
        if (ui::begin_frame("Enemy army", fo)) {
            if (count == 0) {
                ui::status(ui::Status::Warn, "No enemy units: the enemy's bases start empty. Give unit 0 a marshal.");
            }
            for (const std::string& w : nm_undefined_monsters(m, names)) {
                ui::status(ui::Status::Warn, w.c_str());
            }
            if (ui::begin_table("##nmenemy", 3, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Unit", ImGuiTableColumnFlags_WidthFixed, ui::px(40));
                ImGui::TableSetupColumn("Marshal");
                ImGui::TableSetupColumn("Monsters");
                static const char* const hd[] = { "Unit", "Marshal", "Monsters" };
                ui::table_headers(hd, 3);
                for (int u = 0; u < 8; u++) {
                    const uint8_t* p = unit_of(m, u);
                    std::string mons;

                    for (int k = 0; k < 3 && has_marshal(p); k++) {
                        int id = nm_enemy_monster(m, u, k);

                        if (id != 0xFF) {
                            mons += (mons.empty() ? "" : ", ") + monster_label(names, id) + " " + std::to_string(p[2 + 5 * k]);
                        }
                    }
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    if (ui::selectable_row(("##eu" + std::to_string(u)).c_str(), m.enemy_sel == u)) {
                        m.enemy_sel = u;
                    }
                    ImGui::SameLine();
                    {
                        ui::FontScope f(ui::Font::MonoCaption);
                        ImGui::TextUnformatted(("E" + std::to_string(u)).c_str());
                    }
                    ImGui::TableNextColumn();
                    ui::text_fit(has_marshal(p) ? marshal_label(names, p[1]) + " " + std::to_string(p[0]) : std::string("none"), 0,
                                 has_marshal(p) ? 0 : P.dim);
                    ImGui::TableNextColumn();
                    ui::text_fit(mons, 0);
                }
                ui::end_table();
            }
            /* the selected unit */
            int u = std::clamp(m.enemy_sel, 0, 7);
            uint8_t* p = unit_of(m, u);

            sub_heading(("Unit E" + std::to_string(u)).c_str());
            if (ui::begin_props("##nmunit", 96)) {
                ui::prop_label("Marshal");
                int mv = p[1] < FKS_MARSHAL_COUNT ? p[1] : 0xFF;
                ImGui::PushItemWidth(-ui::px(70));
                if (id_combo("##nmmarshal", &mv, FKS_MARSHAL_COUNT, 0xFF, [&](int v) { return marshal_label(names, v); }, -ui::px(78))) {
                    p[1] = (uint8_t)mv;
                    changed = true;
                }
                ImGui::PopItemWidth();
                ImGui::SameLine();
                {
                    int lv = p[0];
                    ImGui::SetNextItemWidth(ui::px(70));
                    if (ImGui::InputInt("##nmmlv", &lv, 0) && lv >= 0 && lv <= 99) {
                        p[0] = (uint8_t)lv;
                        changed = true;
                    }
                    ui::tooltip("The marshal's level (0 to 99; +30 for every story the player has cleared)");
                }
                for (int k = 0; k < 3 && has_marshal(p); k++) {
                    uint8_t* q = p + 2 + 5 * k;
                    std::string lab = "Monster " + std::to_string(k + 1);
                    int id = nm_enemy_monster(m, u, k);
                    std::vector<int> extra; /* the new monsters with a fixed id (the New monsters tab) */
                    for (int i = 0; i < fks_new_monster_count(names); i++) {
                        extra.push_back(fks_new_monster_at(names, i));
                    }

                    ui::prop_label(lab.c_str());
                    if (id_combo(("##nmmon" + std::to_string(k)).c_str(), &id, 0xB1, 0xFF, [&](int v) { return monster_label(names, v); }, -ui::px(78),
                                 &extra)) {
                        nm_set_enemy_monster(m, u, k, id);
                        changed = true;
                    }
                    ImGui::SameLine();
                    int lv = q[0];
                    ImGui::SetNextItemWidth(ui::px(70));
                    if (ImGui::InputInt(("##nmlv" + std::to_string(k)).c_str(), &lv, 0) && lv >= 0 && lv <= 99) {
                        q[0] = (uint8_t)lv;
                        changed = true;
                    }
                    ui::tooltip("The monster's level (0 to 99)");
                    if (id != 0xFF) {
                        ui::prop_label("Cards");
                        for (int s = 0; s < 3; s++) {
                            int c = q[2 + s];
                            float w = (ImGui::GetContentRegionAvail().x - ui::px(16)) / (float)(3 - s);

                            if (s > 0) {
                                ImGui::SameLine(0, ui::px(8));
                            }
                            if (id_combo(("##nmsk" + std::to_string(k) + std::to_string(s)).c_str(), &c, FKS_SKILL_COUNT, 0xFF,
                                         [&](int v) { return skill_label(names, v); }, w)) {
                                q[2 + s] = (uint8_t)c;
                                changed = true;
                            }
                        }
                    }
                }
                ui::end_props();
            }
            if (!has_marshal(p)) {
                ui::text_dim("A unit without a marshal is not in the army.");
            }
        }
        ui::end_frame();
    }
    ImGui::EndChild();
    ImGui::SameLine(0, gap);

    /* the lines */
    ImGui::BeginChild("##nmright", ImVec2(width - left_w - gap, height), ImGuiChildFlags_NavFlattened);
    {
        ui::FrameOpts fo;
        std::string sub = std::to_string(m.lines.size());

        fo.sub = sub.c_str();
        fo.height = -1;
        if (ui::begin_frame("Lines", fo)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::v4(P.dim));
            ImGui::TextWrapped("The mission's own text: the script names these ids (msg=0x4000, the briefing's conditions). A line break is a new "
                               "line in the window.");
            ImGui::PopStyleColor();
            int next = nm_next_id(m);
            if (ui::button("Add a line", ui::Button_Small, nullptr, "A new message id for this mission", next >= 0)) {
                m.lines[next] = "New line.";
                changed = true;
            }
            int remove = -1;

            if (ui::begin_table("##nmlines", 3, ImGuiTableFlags_SizingStretchProp, ImVec2(0, std::max(ui::px(80), ImGui::GetContentRegionAvail().y)))) {
                ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, ui::px(64));
                ImGui::TableSetupColumn("Text");
                ImGui::TableSetupColumn("Used", ImGuiTableColumnFlags_WidthFixed, ui::px(64));
                static const char* const hd[] = { "Id", "Text", "Used" };
                ui::table_headers(hd, 3);
                for (auto& kv : m.lines) {
                    char id[12];

                    std::snprintf(id, sizeof id, "0x%04X", kv.first);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    {
                        ui::FontScope f(ui::Font::MonoCaption);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(id);
                    }
                    ImGui::TableNextColumn();
                    static char buf[512];
                    std::snprintf(buf, sizeof buf, "%s", kv.second.c_str());
                    int nl = 1 + (int)std::count(kv.second.begin(), kv.second.end(), '\n');
                    ImGui::SetNextItemWidth(-1);
                    if (ImGui::InputTextMultiline((std::string("##ln") + id).c_str(), buf, sizeof buf,
                                                  ImVec2(-1, ImGui::GetTextLineHeight() * (float)std::max(1, nl) + ImGui::GetStyle().FramePadding.y * 2))) {
                        kv.second = buf;
                        changed = true;
                    }
                    std::string why;
                    if (!nm_line_ok(kv.second, why)) {
                        ui::status(ui::Status::Error, why.c_str());
                    }
                    ImGui::TableNextColumn();
                    int uses = 0;
                    size_t idx = (size_t)(kv.first - FKS_MOD_MSG_FIRST);
                    if (idx < line_uses.size()) {
                        uses = line_uses[idx];
                    }
                    if (uses == 0) {
                        ImGui::TextColored(ui::v4(P.dim), "unused");
                        ImGui::SameLine();
                        if (ui::icon_button((std::string("##rm") + id).c_str(), ui::Icon::Close, "Remove this line", true, ui::Button_Ghost)) {
                            remove = kv.first;
                        }
                    } else {
                        ImGui::Text("%d", uses);
                    }
                }
                ui::end_table();
            }
            if (remove >= 0) {
                m.lines.erase(remove);
                changed = true;
            }
        }
        ui::end_frame();
    }
    ImGui::EndChild();
    return changed;
}


/* ---- reading a mod folder back ------------------------------------------------------------------------------------------------ */

namespace {

std::string read_all(const std::string& path, bool* ok)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    std::string s;
    char buf[4096];
    size_t n;

    *ok = f != nullptr;
    if (f == nullptr) {
        return s;
    }
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        s.append(buf, n);
    }
    std::fclose(f);
    return s;
}

std::string trim_ws(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");

    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

/* a TOML basic string ("..." with \n \t \" \\ escapes), or the raw value */
bool toml_value(const std::string& v, std::string& out, bool* is_str)
{
    *is_str = false;
    if (v.empty() || v[0] != '"') {
        size_t h = v.find('#');

        out = trim_ws(h == std::string::npos ? v : v.substr(0, h));
        return !out.empty();
    }
    out.clear();
    for (size_t i = 1; i < v.size(); i++) {
        char c = v[i];

        if (c == '"') {
            *is_str = true;
            return true;
        }
        if (c == '\\' && i + 1 < v.size()) {
            char e = v[++i];

            out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
        } else {
            out += c;
        }
    }
    return false;
}

int story_of_key(const std::string& k)
{
    if (k == "yugi" || k == "0") {
        return 0;
    }
    if (k == "seto" || k == "kaiba" || k == "1") {
        return 1;
    }
    if (k == "joey" || k == "2") {
        return 2;
    }
    return -1;
}

} // namespace

bool nm_read_mod(const std::string& dir, std::vector<NmLoaded>& out, std::string& why)
{
    bool ok = false;
    std::string toml = read_all(dir + "/data/mission.toml", &ok);
    NmLoaded* cur = nullptr;
    size_t pos = 0;
    int line_no = 0;

    out.clear();
    if (!ok) {
        why = "the folder has no data/mission.toml";
        return false;
    }
    while (pos < toml.size()) {
        size_t e = toml.find('\n', pos);
        std::string l = trim_ws(toml.substr(pos, e == std::string::npos ? std::string::npos : e - pos));

        pos = e == std::string::npos ? toml.size() : e + 1;
        line_no++;
        if (l.empty() || l[0] == '#') {
            continue;
        }
        if (l[0] == '[') {
            char story[16] = "";
            int n = -1;

            cur = nullptr;
            if (std::sscanf(l.c_str(), "[mission.%15[a-z0-9].%d]", story, &n) == 2 && story_of_key(story) >= 0 && n >= 0 && n < 256) {
                NmLoaded nl;

                nl.m.story = story_of_key(story);
                nl.m.index = n;
                nm_blank_def(nl.m.def);
                out.push_back(nl);
                cur = &out.back();
            }
            continue;
        }
        size_t eq = l.find('=');

        if (cur == nullptr || eq == std::string::npos) {
            continue;
        }
        std::string key = trim_ws(l.substr(0, eq)), val, w;
        bool is_str = false;

        if (!toml_value(trim_ws(l.substr(eq + 1)), val, &is_str)) {
            why = "data/mission.toml line " + std::to_string(line_no) + ": a value that cannot be read";
            return false;
        }
        if (key == "script") {
            cur->script_path = val;
        } else if (!nm_set_member(cur->m, key, val, w)) {
            why = "data/mission.toml line " + std::to_string(line_no) + ": " + key + ": " + w;
            return false;
        }
    }
    /* only the sections with a script are new missions (the others edit a retail mission's entry) */
    out.erase(std::remove_if(out.begin(), out.end(), [](const NmLoaded& n) { return n.script_path.empty(); }), out.end());
    if (out.empty()) {
        why = "data/mission.toml has no new mission (a [mission.<story>.<n>] section with a script)";
        return false;
    }
    for (NmLoaded& n : out) {
        bool rd = false;
        std::string b = read_all(dir + "/" + n.script_path, &rd);

        if (!rd || b.size() != FKS_LSC_SIZE) {
            why = n.script_path + (rd ? ": not a mission script (16,688 bytes)" : ": cannot be read");
            return false;
        }
        n.lsc.assign(b.begin(), b.end());
    }
    /* the lines */
    std::string text = read_all(dir + "/data/text.toml", &ok);
    bool in_text = false;

    pos = 0;
    while (ok && pos < text.size()) {
        size_t e = text.find('\n', pos);
        std::string l = trim_ws(text.substr(pos, e == std::string::npos ? std::string::npos : e - pos));

        pos = e == std::string::npos ? text.size() : e + 1;
        if (l.empty() || l[0] == '#') {
            continue;
        }
        if (l[0] == '[') {
            in_text = l.rfind("[text]", 0) == 0;
            continue;
        }
        size_t eq = l.find('=');

        if (!in_text || eq == std::string::npos) {
            continue;
        }
        char* end = nullptr;
        std::string k = trim_ws(l.substr(0, eq)), val;
        long id = std::strtol(k.c_str(), &end, 0);
        bool is_str = false;

        if (end == nullptr || *end != '\0' || id < FKS_MOD_MSG_FIRST || id > FKS_MOD_MSG_LAST || !toml_value(trim_ws(l.substr(eq + 1)), val, &is_str) ||
            !is_str) {
            continue;
        }
        /* the mission whose script names the id (a message field holds it big-endian) */
        NmLoaded* owner = &out[0];
        for (NmLoaded& n : out) {
            for (size_t o = 0x9C; o + 1 < n.lsc.size(); o++) {
                if (n.lsc[o] == (uint8_t)(id >> 8) && n.lsc[o + 1] == (uint8_t)id) {
                    owner = &n;
                    break;
                }
            }
        }
        owner->m.lines[(int)id] = val;
    }
    return true;
}

} // namespace tk

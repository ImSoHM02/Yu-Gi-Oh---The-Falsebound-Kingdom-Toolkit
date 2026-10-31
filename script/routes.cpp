/* Enemy routes: the model, the TOML text and the checks (routes.h). */
#include "routes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tk::routes {

const char* after_word(int a)
{
    return a == AFTER_STAY ? "stay" : a == AFTER_LOOP ? "loop" : "ai";
}

const char* start_word(int s)
{
    return s == START_MISSION ? "mission" : "ai";
}

bool Mission::empty() const
{
    for (const Unit& u : unit) {
        if (!u.routes.empty()) {
            return false;
        }
    }
    return true;
}

bool Mission::operator==(const Mission& o) const
{
    for (int i = 0; i < RT_UNITS; i++) {
        if (!(unit[i] == o.unit[i])) {
            return false;
        }
    }
    return true;
}

void Doc::prune()
{
    for (auto it = m.begin(); it != m.end();) {
        it = it->second.empty() ? m.erase(it) : std::next(it);
    }
}

std::string num_text(float v)
{
    char b[32];

    if (std::fabs(v - std::round(v)) < 1e-4f) {
        std::snprintf(b, sizeof b, "%d", (int)std::lround(v));
    } else {
        std::snprintf(b, sizeof b, "%.2f", v);
        size_t n = std::strlen(b);
        while (n > 0 && b[n - 1] == '0') {
            b[--n] = '\0';
        }
    }
    return b;
}

std::string point_text(const Point& p)
{
    if (p.base >= 0) {
        return "\"base:" + std::to_string(p.base) + "\"";
    }
    return "[" + num_text(p.x) + ", " + num_text(p.z) + "]";
}

namespace {

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

bool all_digits(const std::string& s)
{
    return !s.empty() && s.size() <= 4 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/* ---- a small TOML reader: what the mod reader accepts for these entries (dotted keys, strings, numbers, arrays nested once) ---- */

struct Val {
    enum T { NONE, NUM, STR, ARR, BOOL } t = NONE;
    double num = 0;
    bool integer = false;
    std::string str;
    std::vector<Val> arr;
};

struct Reader {
    const std::string& s;
    size_t i = 0;
    int line = 1;
    std::string err;

    explicit Reader(const std::string& t) : s(t) {}
    bool end() const { return i >= s.size(); }
    char peek() const { return i < s.size() ? s[i] : '\0'; }
    void skip_inline()
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
            i++;
        }
    }
    void skip_comment()
    {
        if (peek() == '#') {
            while (i < s.size() && s[i] != '\n') {
                i++;
            }
        }
    }
    /* spaces, line breaks and comments (inside arrays) */
    void skip_all()
    {
        for (;;) {
            skip_inline();
            skip_comment();
            if (peek() == '\n') {
                i++;
                line++;
                continue;
            }
            break;
        }
    }
    void to_line_end()
    {
        while (i < s.size() && s[i] != '\n') {
            i++;
        }
    }
    bool string(std::string& out)
    {
        char q = s[i++];

        out.clear();
        while (i < s.size() && s[i] != q) {
            if (s[i] == '\n') {
                err = "a string runs past the end of its line";
                return false;
            }
            if (q == '"' && s[i] == '\\' && i + 1 < s.size()) {
                char c = s[i + 1];
                out.push_back(c == 'n' ? '\n' : c == 't' ? '\t' : c);
                i += 2;
                continue;
            }
            out.push_back(s[i++]);
        }
        if (i >= s.size()) {
            err = "a string has no closing quote";
            return false;
        }
        i++;
        return true;
    }
    bool value(Val& v, int depth)
    {
        char c = peek();

        if (c == '"' || c == '\'') {
            v.t = Val::STR;
            return string(v.str);
        }
        if (c == '[') {
            if (depth >= 2) {
                err = "arrays nested more than one level";
                return false;
            }
            i++;
            v.t = Val::ARR;
            for (;;) {
                skip_all();
                if (peek() == ']') {
                    i++;
                    return true;
                }
                Val e;
                if (!value(e, depth + 1)) {
                    return false;
                }
                v.arr.push_back(e);
                skip_all();
                if (peek() == ',') {
                    i++;
                    continue;
                }
                if (peek() == ']') {
                    i++;
                    return true;
                }
                err = "an array item is not followed by ',' or ']'";
                return false;
            }
        }
        if (s.compare(i, 4, "true") == 0 || s.compare(i, 5, "false") == 0) {
            v.t = Val::BOOL;
            v.num = s[i] == 't' ? 1 : 0;
            i += s[i] == 't' ? 4 : 5;
            return true;
        }
        std::string tok;
        while (i < s.size() && (std::isdigit((unsigned char)s[i]) || std::strchr("+-._eE", s[i]) != nullptr)) {
            if (s[i] != '_') {
                tok.push_back(s[i]);
            }
            i++;
        }
        if (tok.empty()) {
            err = "a value is neither a number, a string nor an array";
            return false;
        }
        char* e = nullptr;
        v.t = Val::NUM;
        v.num = std::strtod(tok.c_str(), &e);
        v.integer = tok.find_first_of(".eE") == std::string::npos;
        if (e == nullptr || *e != '\0') {
            err = "\"" + tok + "\" is not a number";
            return false;
        }
        return true;
    }
    /* a dotted key up to `stop` ('=' or ']'): its parts */
    bool key(char stop, std::vector<std::string>& parts)
    {
        std::string cur;
        bool any = false;

        parts.clear();
        for (;;) {
            skip_inline();
            char c = peek();
            if (c == '"' || c == '\'') {
                if (!string(cur)) {
                    return false;
                }
                any = true;
                skip_inline();
                c = peek();
            } else {
                while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-')) {
                    cur.push_back(s[i++]);
                    any = true;
                }
                skip_inline();
                c = peek();
            }
            if (!any) {
                err = "a key is missing";
                return false;
            }
            parts.push_back(cur);
            cur.clear();
            any = false;
            if (c == '.') {
                i++;
                continue;
            }
            if (c == stop) {
                i++;
                return true;
            }
            err = std::string("a key has a character it cannot have ('") + (c == '\n' || c == '\0' ? ' ' : c) + "')";
            return false;
        }
    }
};

struct Pending {
    std::string mission;
    int unit = -1;
    int line = 0;
    bool refused = false;
    std::map<int, Route> routes;
    std::map<int, bool> has_points;
};

std::string val_text(const Val& v)
{
    char b[64];

    switch (v.t) {
    case Val::NUM:
        std::snprintf(b, sizeof b, "%g", v.num);
        return b;
    case Val::STR:
        return "\"" + v.str + "\"";
    case Val::ARR:
        return "an array";
    case Val::BOOL:
        return v.num != 0 ? "true" : "false";
    default:
        return "nothing";
    }
}

/* one point of a points array */
bool parse_point(const Val& v, Point& p, std::string& why)
{
    if (v.t == Val::STR) {
        if (v.str.size() == 6 && v.str.compare(0, 5, "base:") == 0 && v.str[5] >= '0' && v.str[5] <= '7') {
            p.base = v.str[5] - '0';
            return true;
        }
        why = "\"" + v.str + "\" is not a point: a point is [x, z] or \"base:0\" to \"base:7\"";
        return false;
    }
    if (v.t != Val::ARR || v.arr.size() != 2 || v.arr[0].t != Val::NUM || v.arr[1].t != Val::NUM) {
        why = val_text(v) + " is not a point: a point is [x, z] (two numbers) or \"base:0\" to \"base:7\"";
        return false;
    }
    p.base = -1;
    p.x = (float)v.arr[0].num;
    p.z = (float)v.arr[1].num;
    if (std::fabs(p.x) > RT_LIMIT || std::fabs(p.z) > RT_LIMIT) {
        why = "a coordinate of [" + num_text(p.x) + ", " + num_text(p.z) + "] is outside -1408 to 1408 (the map's border)";
        return false;
    }
    return true;
}

} // namespace

bool parse_mission_name(const std::string& name, int& story, int& index)
{
    story = -1;
    index = -1;
    if (name.size() == 3 && std::strchr("ysjYSJ", name[0]) != nullptr && std::isdigit((unsigned char)name[1]) && std::isdigit((unsigned char)name[2])) {
        story = name[0] == 'y' || name[0] == 'Y' ? 0 : name[0] == 's' || name[0] == 'S' ? 1 : 2;
        index = (name[1] - '0') * 10 + (name[2] - '0') - 1;
        return index >= 0;
    }
    if (name.empty() || name.size() > 47) {
        return false;
    }
    for (char c : name) {
        if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') {
            return false;
        }
    }
    return true;
}

void from_toml(const std::string& text, const std::string& file_label, std::vector<Entry>& out, std::vector<std::string>& refused)
{
    Reader r(text);
    std::vector<std::string> section;
    std::vector<Pending> pend;
    auto refuse = [&](Pending* p, int line, const std::string& why) {
        char b[64];
        std::snprintf(b, sizeof b, " line %d: ", line);
        refused.push_back(file_label + b + why + (p != nullptr ? "; the entry is not used" : ""));
        if (p != nullptr) {
            p->refused = true;
        }
    };

    for (;;) {
        r.skip_all();
        if (r.end()) {
            break;
        }
        int line = r.line;
        if (r.peek() == '[') {
            r.i++;
            if (r.peek() == '[') { /* an array of tables: not ours */
                section.clear();
                section.push_back("[[");
                r.to_line_end();
                continue;
            }
            std::vector<std::string> parts;
            if (!r.key(']', parts)) {
                section.clear();
                r.to_line_end();
                continue;
            }
            section = parts;
            r.skip_inline();
            r.skip_comment();
            continue;
        }
        std::vector<std::string> parts;
        Val v;
        bool ok = r.key('=', parts);
        if (ok) {
            r.skip_inline();
            ok = r.value(v, 0);
        }
        if (ok) {
            r.skip_inline();
            r.skip_comment();
            if (!r.end() && r.peek() != '\n') {
                ok = false;
                r.err = "something follows the value on its line";
            }
        }
        std::vector<std::string> full = section;
        full.insert(full.end(), parts.begin(), parts.end());
        if (full.empty() || full[0] != "enemy_route") {
            if (!ok) {
                r.to_line_end();
            }
            continue;
        }
        /* enemy_route.<mission>.<unit>.route.<r>.<member> */
        Pending* p = nullptr;
        if (full.size() >= 3) {
            for (Pending& q : pend) {
                if (lower(q.mission) == lower(full[1]) && std::to_string(q.unit) == full[2]) {
                    p = &q;
                }
            }
            if (p == nullptr && all_digits(full[2])) {
                Pending q;
                q.mission = full[1];
                q.unit = std::atoi(full[2].c_str());
                q.line = line;
                pend.push_back(q);
                p = &pend.back();
            }
        }
        if (!ok) {
            refuse(p, line, r.err);
            r.to_line_end();
            continue;
        }
        int st, ix;
        if (full.size() < 3) {
            refuse(nullptr, line, "an enemy_route entry needs a mission and a unit ([enemy_route.<mission>.<unit>])");
            continue;
        }
        if (!parse_mission_name(full[1], st, ix)) {
            refuse(p, line, "\"" + full[1] + "\" is not a mission name (y01..y38, s01..s37, j01..j26, or a mission's key: letters, digits, '_' and '-')");
            continue;
        }
        if (p == nullptr || !all_digits(full[2]) || p->unit < 0 || p->unit >= RT_UNITS) {
            refuse(p, line, "unit " + full[2] + " is not an enemy unit (0 to 7)");
            continue;
        }
        if (full.size() != 6 || full[3] != "route") {
            refuse(p, line, "the members of an enemy_route entry are route.<r>.points, .weight, .after and .start");
            continue;
        }
        if (!all_digits(full[4]) || std::atoi(full[4].c_str()) >= RT_MAX_ROUTES) {
            refuse(p, line, "route " + full[4] + " is not a route number (0 to 7)");
            continue;
        }
        int rn = std::atoi(full[4].c_str());
        Route& rt = p->routes[rn];
        const std::string& mem = full[5];
        if (mem == "points") {
            if (v.t != Val::ARR || v.arr.empty()) {
                refuse(p, line, "route." + full[4] + ".points is not an array of 1 to 32 points");
                continue;
            }
            if (v.arr.size() > RT_MAX_POINTS) {
                refuse(p, line, "route." + full[4] + ".points has " + std::to_string(v.arr.size()) + " points; a route has 32 at most");
                continue;
            }
            rt.pts.clear();
            bool good = true;
            for (size_t k = 0; k < v.arr.size() && good; k++) {
                Point pt;
                std::string why;
                if (!parse_point(v.arr[k], pt, why)) {
                    refuse(p, line, "route." + full[4] + ".points, point " + std::to_string(k) + ": " + why);
                    good = false;
                }
                rt.pts.push_back(pt);
            }
            p->has_points[rn] = good;
        } else if (mem == "weight") {
            if (v.t != Val::NUM || !v.integer || v.num < 1 || v.num > RT_WEIGHT_MAX) {
                refuse(p, line, "route." + full[4] + ".weight is " + val_text(v) + "; a weight is an integer from 1 to 1000");
                continue;
            }
            rt.weight = (int)v.num;
        } else if (mem == "after") {
            if (v.t != Val::STR || (v.str != "ai" && v.str != "stay" && v.str != "loop")) {
                refuse(p, line, "route." + full[4] + ".after is " + val_text(v) + "; it is \"ai\", \"stay\" or \"loop\"");
                continue;
            }
            rt.after = v.str == "stay" ? AFTER_STAY : v.str == "loop" ? AFTER_LOOP : AFTER_AI;
        } else if (mem == "start") {
            if (v.t != Val::STR || (v.str != "ai" && v.str != "mission")) {
                refuse(p, line, "route." + full[4] + ".start is " + val_text(v) + "; it is \"ai\" or \"mission\"");
                continue;
            }
            rt.start = v.str == "mission" ? START_MISSION : START_AI;
        } else {
            refuse(p, line, "route." + full[4] + "." + mem + " is not a member: they are points, weight, after and start");
        }
    }
    for (const Pending& p : pend) {
        if (p.refused) {
            continue;
        }
        Entry e;
        e.mission = p.mission;
        e.unit = p.unit;
        e.line = p.line;
        for (const auto& kv : p.routes) {
            auto hp = p.has_points.find(kv.first);
            if (hp == p.has_points.end() || !hp->second) {
                char b[160];
                std::snprintf(b, sizeof b, " line %d: enemy_route.%s.%d.route.%d has a weight or an after rule but no points; it is not used", p.line,
                              p.mission.c_str(), p.unit, kv.first);
                refused.push_back(file_label + b);
                continue;
            }
            e.routes.routes.push_back(kv.second);
        }
        /* the same entry again (another file, or a later section of this one): the last one is used */
        for (auto it = out.begin(); it != out.end(); ++it) {
            if (lower(it->mission) == lower(e.mission) && it->unit == e.unit) {
                out.erase(it);
                break;
            }
        }
        out.push_back(e);
    }
}

std::string to_toml(const Doc& d, const std::map<std::string, std::string>& sections)
{
    struct Sec {
        int story, index;
        std::string name;
        const Mission* m;
    };
    std::vector<Sec> v;

    for (const auto& kv : d.m) {
        auto it = sections.find(kv.first);
        if (it == sections.end() || it->second.empty() || kv.second.empty()) {
            continue;
        }
        Sec s;
        if (!parse_mission_name(it->second, s.story, s.index) || s.story < 0) {
            s.story = 3;
            s.index = 0;
        }
        s.name = it->second;
        s.m = &kv.second;
        v.push_back(s);
    }
    std::sort(v.begin(), v.end(), [](const Sec& a, const Sec& b) {
        if (a.story != b.story) {
            return a.story < b.story;
        }
        if (a.index != b.index) {
            return a.index < b.index;
        }
        return lower(a.name) < lower(b.name);
    });
    std::string t = "# Enemy routes (written by the Falsebound Kingdom Toolkit): per mission and enemy unit, the routes its team may walk; one is\n"
                    "# chosen at random when the mission starts.\n";
    for (const Sec& s : v) {
        for (int u = 0; u < RT_UNITS; u++) {
            const Unit& un = s.m->unit[u];
            if (un.routes.empty()) {
                continue;
            }
            t += "\n[enemy_route." + s.name + "." + std::to_string(u) + "]\n";
            for (size_t r = 0; r < un.routes.size(); r++) {
                const Route& rt = un.routes[r];
                std::string pre = "route." + std::to_string(r) + ".";
                t += pre + "points = [";
                for (size_t k = 0; k < rt.pts.size(); k++) {
                    t += (k > 0 ? ", " : "") + point_text(rt.pts[k]);
                }
                t += "]\n";
                t += pre + "weight = " + std::to_string(rt.weight) + "\n";
                if (rt.after != AFTER_AI) {
                    t += pre + "after = \"" + after_word(rt.after) + "\"\n";
                }
                if (rt.start != START_AI) {
                    t += pre + "start = \"" + start_word(rt.start) + "\"\n";
                }
            }
        }
    }
    return t;
}

/* ---- the checks ---------------------------------------------------------------------------------------------------------- */

bool segment_wall(const FkmStage* s, float ax, float az, float bx, float bz, float* wx, float* wz)
{
    if (s == nullptr || !s->has_terrain) {
        return false;
    }
    float dx = bx - ax, dz = bz - az;
    int steps = (int)std::ceil(std::sqrt(dx * dx + dz * dz) / 4.0f);

    if (steps < 1) {
        steps = 1;
    }
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float x = ax + dx * t, z = az + dz * t;

        if (fkm_cell_at(s, x, z, nullptr, nullptr, 1) == FKM_WALL) {
            if (wx != nullptr) {
                *wx = x;
            }
            if (wz != nullptr) {
                *wz = z;
            }
            return true;
        }
    }
    return false;
}

bool point_pos(const Point& p, const FkmStage* stage, float& x, float& z)
{
    if (p.base < 0) {
        x = p.x;
        z = p.z;
        return true;
    }
    if (stage == nullptr || !stage->has_bases || p.base >= FKM_BASES || stage->base[p.base].type == 0xFF) {
        return false;
    }
    x = stage->base[p.base].x;
    z = stage->base[p.base].z;
    return true;
}

bool start_pos(const MissionInfo& mi, int unit, float& x, float& z)
{
    if (unit < 0 || unit >= RT_UNITS) {
        return false;
    }
    if (mi.start_mode[unit] == 1) {
        x = mi.start_x[unit];
        z = mi.start_z[unit];
        return true;
    }
    if (mi.start_mode[unit] == 0) {
        Point p;
        p.base = mi.start_base[unit];
        return point_pos(p, mi.stage, x, z);
    }
    return false;
}

void count_levels(const std::vector<Diag>& d, int counts[4])
{
    counts[0] = counts[1] = counts[2] = counts[3] = 0;
    for (const Diag& x : d) {
        if (x.level >= 0 && x.level < 4) {
            counts[x.level]++;
        }
    }
}

namespace {

const char* owner_text(int o)
{
    return o == 0 ? "a player base" : o == 1 ? "an enemy base" : o == 2 ? "a third party's base" : "a neutral base";
}

std::string pt_desc(const Point& p, int k)
{
    if (p.base >= 0) {
        return "point " + std::to_string(k) + " (base " + std::to_string(p.base) + ")";
    }
    return "point " + std::to_string(k) + " (" + num_text(p.x) + ", " + num_text(p.z) + ")";
}

float seg_dist(float ax, float az, float bx, float bz, float px, float pz, float& cx, float& cz)
{
    float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
    float t = l2 > 0 ? ((px - ax) * dx + (pz - az) * dz) / l2 : 0;

    t = std::clamp(t, 0.0f, 1.0f);
    cx = ax + dx * t;
    cz = az + dz * t;
    return std::hypot(px - cx, pz - cz);
}

} // namespace

void check(const Mission& m, const MissionInfo& mi, std::vector<Diag>& out, std::vector<Mark>& marks)
{
    const FkmStage* st = mi.stage;
    const bool terrain = st != nullptr && st->has_terrain;
    const bool bases = st != nullptr && st->has_bases;

    for (int u = 0; u < RT_UNITS; u++) {
        const Unit& un = m.unit[u];
        if (un.routes.empty()) {
            continue;
        }
        auto add = [&](int level, int r, int point, int seg, bool xy, float x, float z, const std::string& msg) {
            Diag d;
            d.level = level;
            d.unit = u;
            d.route = r;
            d.point = point;
            d.seg = seg;
            d.has_xy = xy;
            d.x = x;
            d.z = z;
            d.msg = msg;
            out.push_back(d);
        };
        if (mi.present_known && !mi.present[u]) {
            add(LV_REFUSED, -1, -1, -1, false, 0, 0,
                "the mission has no enemy unit " + std::to_string(u) + " (an empty slot of its enemy army): the game does not use its routes");
            continue;
        }
        if (un.routes.size() > RT_MAX_ROUTES) {
            add(LV_REFUSED, -1, -1, -1, false, 0, 0, std::to_string(un.routes.size()) + " routes: a unit has 8 at most");
        }
        float sx = 0, sz = 0;
        const bool has_start = start_pos(mi, u, sx, sz);
        const float team_r = mi.team_radius[u];

        for (int r = 0; r < (int)un.routes.size(); r++) {
            const Route& rt = un.routes[(size_t)r];
            const int n = (int)rt.pts.size();

            if (n == 0) {
                add(LV_REFUSED, r, -1, -1, false, 0, 0, "no points yet: the game does not use a route without points");
                continue;
            }
            if (n > RT_MAX_POINTS) {
                add(LV_REFUSED, r, -1, -1, false, 0, 0, std::to_string(n) + " points: a route has 32 at most; the game does not use it");
            }
            if (rt.weight < 1 || rt.weight > RT_WEIGHT_MAX) {
                add(LV_REFUSED, r, -1, -1, false, 0, 0, "weight " + std::to_string(rt.weight) + ": a weight is 1 to 1000; the game does not use the route");
            }
            /* the points */
            std::vector<float> px((size_t)n), pz((size_t)n);
            std::vector<char> known((size_t)n);
            for (int k = 0; k < n; k++) {
                const Point& p = rt.pts[(size_t)k];
                float x = 0, z = 0;
                known[(size_t)k] = point_pos(p, st, x, z) ? 1 : 0;
                px[(size_t)k] = x;
                pz[(size_t)k] = z;
                if (p.base >= 0) {
                    if (p.base >= FKM_BASES) {
                        add(LV_REFUSED, r, k, -1, false, 0, 0, "point " + std::to_string(k) + " names base " + std::to_string(p.base) + "; bases are 0 to 7");
                    } else if (bases && !known[(size_t)k]) {
                        add(LV_WARN, r, k, -1, false, 0, 0,
                            pt_desc(p, k) + ": the stage has no base " + std::to_string(p.base) + ", so the team skips this point");
                        Mark mk;
                        mk.unit = u;
                        mk.route = r;
                        mk.point = k;
                        mk.base = p.base;
                        mk.kind = MK_MISSING;
                        marks.push_back(mk);
                    }
                    continue;
                }
                if (std::fabs(p.x) > RT_LIMIT || std::fabs(p.z) > RT_LIMIT) {
                    add(LV_REFUSED, r, k, -1, true, std::clamp(p.x, -RT_LIMIT, RT_LIMIT), std::clamp(p.z, -RT_LIMIT, RT_LIMIT),
                        pt_desc(p, k) + " is past the map's border (-1408 to 1408); the game does not use the route");
                    continue;
                }
                int cx = 0, cz = 0;
                if (terrain && fkm_cell_at(st, p.x, p.z, &cx, &cz, 1) == FKM_WALL) {
                    char b[160];
                    std::snprintf(b, sizeof b, " is on a wall cell (column %d, row %d of stage %d's terrain); the game does not use the route", cx, cz,
                                  mi.stage_id);
                    add(LV_REFUSED, r, k, -1, true, p.x, p.z, pt_desc(p, k) + b);
                }
            }
            /* the base points: what the game does with the team there (an own base that is the current point is walked through, except
             * as the last point of a route that does not loop; any other base is entered) */
            for (int k = 0; k < n; k++) {
                const Point& p = rt.pts[(size_t)k];
                if (p.base < 0 || p.base >= FKM_BASES || !known[(size_t)k]) {
                    continue;
                }
                const int own = mi.owner[p.base];
                const bool last = k == n - 1;
                Mark mk;
                mk.unit = u;
                mk.route = r;
                mk.point = k;
                mk.base = p.base;
                mk.x = px[(size_t)k];
                mk.z = pz[(size_t)k];
                if (own == 1 && (!last || rt.after == AFTER_LOOP)) {
                    mk.kind = MK_PASS;
                    add(LV_INFO, r, k, -1, true, mk.x, mk.z, pt_desc(p, k) + " is an enemy base at the start: the team walks through it to the next point");
                } else if (own == 1) {
                    mk.kind = MK_GARRISON;
                    add(LV_INFO, r, k, -1, true, mk.x, mk.z,
                        pt_desc(p, k) + " is an enemy base at the start and the last point: the team is garrisoned there" +
                            (rt.after == AFTER_AI ? " (then its AI decides)" : ""));
                } else {
                    mk.kind = MK_ENTER;
                    std::string what = own == 0 ? "the team attacks it (a battle with its garrison, or it takes it when empty)"
                                                : own == 2 ? "the team attacks it (a battle, or it takes it when empty)"
                                                           : "the team takes it";
                    std::string then;
                    if (!last || rt.after == AFTER_LOOP) {
                        then = rt.start == START_MISSION ? "; after that it leaves on its own toward the next point"
                                                         : "; after that it waits in the base until its AI sends it out (start \"mission\" makes it leave on its own)";
                    }
                    add(LV_INFO, r, k, -1, true, mk.x, mk.z, pt_desc(p, k) + " is " + owner_text(own) + " at the start: " + what + then);
                }
                marks.push_back(mk);
            }
            /* the lines: from the unit's start to point 0, between the points, and back to point 0 for a loop */
            struct Seg {
                int seg, a, b; /* a = -1: the unit's start */
            };
            std::vector<Seg> segs;
            segs.push_back({ RT_SEG_START, -1, 0 });
            for (int k = 0; k + 1 < n; k++) {
                segs.push_back({ k, k, k + 1 });
            }
            if (rt.after == AFTER_LOOP && n > 1) {
                segs.push_back({ n - 1, n - 1, 0 });
            }
            for (const Seg& sg : segs) {
                float ax, az, bx, bz;
                if (sg.a < 0) {
                    if (!has_start) {
                        continue;
                    }
                    ax = sx;
                    az = sz;
                } else {
                    if (!known[(size_t)sg.a]) {
                        continue;
                    }
                    ax = px[(size_t)sg.a];
                    az = pz[(size_t)sg.a];
                }
                if (!known[(size_t)sg.b]) {
                    continue;
                }
                bx = px[(size_t)sg.b];
                bz = pz[(size_t)sg.b];
                const Point* pa = sg.a >= 0 ? &rt.pts[(size_t)sg.a] : nullptr;
                const Point& pb = rt.pts[(size_t)sg.b];
                const bool both_xy = pa != nullptr && pa->base < 0 && pb.base < 0;
                std::string from = sg.a < 0 ? std::string(mi.start_mode[u] == 0 ? "the unit's base " + std::to_string(mi.start_base[u]) : "the unit's start")
                                            : pt_desc(*pa, sg.a);
                float wx, wz;
                if (terrain && segment_wall(st, ax, az, bx, bz, &wx, &wz)) {
                    std::string msg = "the way from " + from + " to " + pt_desc(pb, sg.b) + " crosses a wall cell at (" + num_text(std::round(wx)) + ", " +
                                      num_text(std::round(wz)) + "); the team stops there and goes on to the next point (after 5 s at most)";
                    if (!both_xy) {
                        msg += (sg.a < 0 ? "; the game does not check the way from the unit's start"
                                         : "; the game does not check lines that end at a base point");
                    }
                    add(both_xy ? LV_GAME_WARN : LV_WARN, r, -1, sg.seg, true, wx, wz, msg);
                }
                /* bases the line passes close to without naming them: the team is taken in */
                if (!bases) {
                    continue;
                }
                for (int b = 0; b < FKM_BASES; b++) {
                    const FkmBase& fb = st->base[b];
                    if (fb.type == 0xFF) {
                        continue;
                    }
                    if (pb.base == b || (pa != nullptr && pa->base == b) || (sg.a < 0 && mi.start_mode[u] == 0 && mi.start_base[u] == b)) {
                        continue;
                    }
                    const float reach = (float)fb.radius * 10.0f + team_r;
                    float cx, cz;
                    const float d = seg_dist(ax, az, bx, bz, fb.x, fb.z, cx, cz);
                    if (d >= reach) {
                        continue;
                    }
                    const int own = mi.owner[b];
                    std::string what = own == 1 ? "garrisoned there" : own == 0 ? "attacks it" : own == 2 ? "attacks it" : "takes it";
                    char b2[200];
                    std::snprintf(b2, sizeof b2, " passes %.0f from base %d (%s; its radius %d and the team's %.0f make %.0f): the team touches it and %s", d, b,
                                  owner_text(own), fb.radius * 10, team_r, reach, what.c_str());
                    add(LV_WARN, r, -1, sg.seg, true, cx, cz, "the way from " + from + " to " + pt_desc(pb, sg.b) + b2);
                    Mark mk;
                    mk.unit = u;
                    mk.route = r;
                    mk.point = sg.b;
                    mk.base = b;
                    mk.kind = MK_TAKEN;
                    mk.x = cx;
                    mk.z = cz;
                    marks.push_back(mk);
                }
            }
        }
    }
}

} // namespace tk::routes

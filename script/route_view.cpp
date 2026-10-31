/* The Scripts tab's route editor (route_view.h). */
#include "route_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "tk_ui.h"

namespace tk {

using namespace routes;

namespace {

ImU32 rgb(int r, int g, int b, int a = 255)
{
    return IM_COL32(r, g, b, a);
}

/* the map picture's fixed colours for the checks and the plates (Map Picture Exception) */
const ImU32 kRefused = IM_COL32(255, 70, 60, 255);
const ImU32 kWarn = IM_COL32(255, 190, 40, 255);
const ImU32 kOther = IM_COL32(200, 200, 200, 150);

void plate(ImDrawList* dl, ImVec2 at, const char* text, ImU32 col)
{
    ImFont* f = ui::font(ui::Font::MonoCaption);
    float fs = f->FontSize;
    ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, text);
    float pad = ui::px(2.0f);

    dl->AddRectFilled(ImVec2(at.x - pad, at.y - 1), ImVec2(at.x + ts.x + pad, at.y + ts.y + 1), rgb(12, 12, 12, 180), ui::px(2.0f));
    dl->AddText(f, fs, at, col, text);
}

void dashed(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thick, float dash)
{
    float len = std::hypot(b.x - a.x, b.y - a.y);
    int n = std::max(1, (int)(len / dash));

    for (int i = 0; i < n; i += 2) {
        float t0 = (float)i / n, t1 = std::min(1.0f, (float)(i + 1) / n);
        dl->AddLine(ImVec2(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0), ImVec2(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1), col, thick);
    }
}

void arrow(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float size)
{
    float dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);

    if (l < size * 4) {
        return;
    }
    dx /= l;
    dy /= l;
    ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    ImVec2 tip(m.x + dx * size, m.y + dy * size);
    ImVec2 l1(m.x - dx * size - dy * size * 0.8f, m.y - dy * size + dx * size * 0.8f);
    ImVec2 r1(m.x - dx * size + dy * size * 0.8f, m.y - dy * size - dx * size * 0.8f);
    dl->AddTriangleFilled(tip, l1, r1, col);
}

void cross(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float thick)
{
    dl->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), rgb(10, 10, 10, 220), thick + 2);
    dl->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + s, c.y - s), rgb(10, 10, 10, 220), thick + 2);
    dl->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), col, thick);
    dl->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + s, c.y - s), col, thick);
}

std::string share_text(const Unit& u, int r)
{
    int total = 0;

    for (const Route& x : u.routes) {
        total += std::max(0, x.weight);
    }
    char b[32];
    std::snprintf(b, sizeof b, "%d%%", total > 0 ? (int)std::lround(100.0 * std::max(0, u.routes[(size_t)r].weight) / total) : 0);
    return b;
}

int base_under(const FkmStage* stage, float x, float z, float reach)
{
    int best = -1;
    float bd = 1e9f;

    if (stage == nullptr || !stage->has_bases) {
        return -1;
    }
    for (int i = 0; i < FKM_BASES; i++) {
        const FkmBase& b = stage->base[i];
        if (b.type == 0xFF) {
            continue;
        }
        float d = std::hypot(x - b.x, z - b.z);
        if (d <= std::max((float)b.radius * 10.0f, reach) && d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

const char* mark_word(int kind)
{
    return kind == MK_PASS ? "walks through" : kind == MK_GARRISON ? "garrisoned" : kind == MK_ENTER ? "enters" : kind == MK_TAKEN ? "taken in" : "skipped";
}

} // namespace

ImU32 RouteView::route_color(int r)
{
    static const ImU32 c[RT_MAX_ROUTES] = {
        IM_COL32(255, 214, 10, 255),  /* yellow */
        IM_COL32(255, 140, 30, 255),  /* orange */
        IM_COL32(235, 95, 235, 255),  /* magenta */
        IM_COL32(40, 225, 235, 255),  /* cyan */
        IM_COL32(175, 135, 255, 255), /* violet */
        IM_COL32(255, 150, 190, 255), /* pink */
        IM_COL32(215, 180, 120, 255), /* tan */
        IM_COL32(190, 255, 110, 255), /* lime */
    };
    return c[(r % RT_MAX_ROUTES + RT_MAX_ROUTES) % RT_MAX_ROUTES];
}

/* ---- the edits ------------------------------------------------------------------------------------------------------------- */

bool RouteView::add_route(Mission& m, int unit, int& route_out)
{
    if (unit < 0 || unit >= RT_UNITS || m.unit[unit].routes.size() >= RT_MAX_ROUTES) {
        return false;
    }
    m.unit[unit].routes.push_back(Route());
    route_out = (int)m.unit[unit].routes.size() - 1;
    return true;
}

bool RouteView::delete_route(Mission& m, int unit, int route)
{
    if (unit < 0 || unit >= RT_UNITS || route < 0 || route >= (int)m.unit[unit].routes.size()) {
        return false;
    }
    m.unit[unit].routes.erase(m.unit[unit].routes.begin() + route);
    return true;
}

bool RouteView::add_point(Mission& m, int unit, int route, const Point& p, int at)
{
    if (unit < 0 || unit >= RT_UNITS || route < 0 || route >= (int)m.unit[unit].routes.size()) {
        return false;
    }
    std::vector<Point>& v = m.unit[unit].routes[(size_t)route].pts;
    if (v.size() >= RT_MAX_POINTS) {
        return false;
    }
    if (at < 0 || at > (int)v.size()) {
        at = (int)v.size();
    }
    v.insert(v.begin() + at, p);
    return true;
}

bool RouteView::move_point(Mission& m, int unit, int route, int k, const Point& p)
{
    if (unit < 0 || unit >= RT_UNITS || route < 0 || route >= (int)m.unit[unit].routes.size()) {
        return false;
    }
    std::vector<Point>& v = m.unit[unit].routes[(size_t)route].pts;
    if (k < 0 || k >= (int)v.size()) {
        return false;
    }
    v[(size_t)k] = p;
    return true;
}

bool RouteView::delete_point(Mission& m, int unit, int route, int k)
{
    if (unit < 0 || unit >= RT_UNITS || route < 0 || route >= (int)m.unit[unit].routes.size()) {
        return false;
    }
    std::vector<Point>& v = m.unit[unit].routes[(size_t)route].pts;
    if (k < 0 || k >= (int)v.size()) {
        return false;
    }
    v.erase(v.begin() + k);
    return true;
}

Point RouteView::point_at(const FkmStage* stage, float x, float z, bool snap, float reach)
{
    Point p;
    int b = snap ? base_under(stage, x, z, reach) : -1;

    if (b >= 0) {
        p.base = b;
        return p;
    }
    p.x = std::clamp(std::round(x), -RT_LIMIT, RT_LIMIT);
    p.z = std::clamp(std::round(z), -RT_LIMIT, RT_LIMIT);
    return p;
}

int RouteView::insert_index(const Route& r, const MissionInfo& mi, float x, float z, float within, float* px, float* pz)
{
    int best = -1;
    float bd = within;
    const int n = (int)r.pts.size();
    const int segs = r.after == AFTER_LOOP && n > 2 ? n : n - 1;

    for (int k = 0; k < segs; k++) {
        float ax, az, bx, bz;
        if (!point_pos(r.pts[(size_t)k], mi.stage, ax, az) || !point_pos(r.pts[(size_t)((k + 1) % n)], mi.stage, bx, bz)) {
            continue;
        }
        float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
        float t = l2 > 0 ? std::clamp(((x - ax) * dx + (z - az) * dz) / l2, 0.0f, 1.0f) : 0;
        float cx = ax + dx * t, cz = az + dz * t;
        float d = std::hypot(x - cx, z - cz);
        /* not at the ends: a click there adds after the last point or selects the point */
        if (d < bd && t > 0.05f && t < 0.95f) {
            bd = d;
            best = k + 1;
            if (px != nullptr) {
                *px = cx;
            }
            if (pz != nullptr) {
                *pz = cz;
            }
        }
    }
    return best;
}

/* ---- the view -------------------------------------------------------------------------------------------------------------- */

void RouteView::draw(const Mission& m, const MissionInfo& mi, const RouteCtx& rc, mapview::State& view, float width, float height, RouteOut& out)
{
    const FkmStage* stage = mi.stage;
    const float side_w = std::round(ui::px(320));
    const float gap = std::round(ui::px(10));
    const float map_w = std::max(ui::px(160), width - side_w - gap);
    const float info_h = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ui::px(6);
    const bool editable = !rc.section.empty();
    Mission work = m;
    bool changed = false, begin = false;

    if (sel_unit >= 0 && mi.present_known && !mi.present[sel_unit]) {
        sel_unit = -1;
    }
    if (sel_unit < 0) {
        for (int u = 0; u < RT_UNITS && sel_unit < 0; u++) {
            if (!m.unit[u].routes.empty()) {
                sel_unit = u;
            }
        }
        for (int u = 0; u < RT_UNITS && sel_unit < 0; u++) {
            if (!mi.present_known || mi.present[u]) {
                sel_unit = u;
            }
        }
    }
    const int su = sel_unit;
    const Unit* cu = su >= 0 ? &m.unit[su] : nullptr;
    if (cu != nullptr && sel_route >= (int)cu->routes.size()) {
        sel_route = (int)cu->routes.size() - 1;
    }
    if (cu != nullptr && cu->routes.empty()) {
        sel_route = 0;
    }
    const Route* cr = cu != nullptr && sel_route >= 0 && sel_route < (int)cu->routes.size() ? &cu->routes[(size_t)sel_route] : nullptr;
    if (cr == nullptr || sel_point >= (int)cr->pts.size()) {
        sel_point = cr != nullptr ? (int)cr->pts.size() - 1 : -1;
    }

    std::vector<Diag> diags;
    std::vector<Mark> marks;
    check(m, mi, diags, marks);

    /* ---- the markers: the enemy units' starts and the selected unit's points ---- */
    std::vector<mapview::Marker> mk;
    for (int u = 0; u < RT_UNITS; u++) {
        float x, z;
        if (!start_pos(mi, u, x, z)) {
            continue;
        }
        mapview::Marker k;
        k.id = 1000 + u;
        k.x = x;
        k.z = z;
        k.size = 9;
        k.shape = mapview::Shape::Diamond;
        k.fill = mapview::side_color(1);
        k.label = "E" + std::to_string(u);
        k.selected = u == su;
        k.dim = mi.present_known && !mi.present[u];
        k.tooltip = "Enemy unit " + std::to_string(u) + (rc.unit_name[u].empty() ? "" : ": " + rc.unit_name[u]) +
                    (k.dim ? "\nAn empty slot of the mission's enemy army: it cannot have routes." : "\nClick to edit its routes.");
        if (mi.start_mode[u] == 0) {
            /* in a base: around the base's mark, as the Units and bases mode draws them */
            int n = 0, nth = 0;
            for (int o2 = 0; o2 < RT_UNITS; o2++) {
                if (mi.start_mode[o2] == 0 && mi.start_base[o2] == mi.start_base[u]) {
                    nth += o2 < u ? 1 : 0;
                    n++;
                }
            }
            const float ks = std::max(0.01f, mapview::scale(view));
            const float ang = (float)nth / (float)std::max(1, n) * 6.2831853f - 1.5707963f;
            const float rr = ui::px(n > 1 ? 9.0f + 1.6f * (float)n : 11.0f) / ks;
            k.x += std::cos(ang) * rr;
            k.z += std::sin(ang) * rr;
        }
        mk.push_back(k);
    }
    if (cu != nullptr) {
        for (int r = 0; r < (int)cu->routes.size(); r++) {
            const Route& rt = cu->routes[(size_t)r];
            for (int k = 0; k < (int)rt.pts.size(); k++) {
                float x, z;
                if (!point_pos(rt.pts[(size_t)k], stage, x, z)) {
                    continue;
                }
                mapview::Marker p;
                p.id = 100 + r * RT_MAX_POINTS + k;
                p.x = x;
                p.z = z;
                p.size = r == sel_route ? 8 : 6;
                p.shape = rt.pts[(size_t)k].base >= 0 ? mapview::Shape::Square : mapview::Shape::Circle;
                p.fill = route_color(r);
                p.draggable = editable && r == sel_route;
                p.selected = r == sel_route && k == sel_point;
                char tip[200];
                std::snprintf(tip, sizeof tip, "Route %d, point %d: %s%s", r, k,
                              rt.pts[(size_t)k].base >= 0 ? ("base " + std::to_string(rt.pts[(size_t)k].base)).c_str()
                                                          : ("x " + num_text(x) + ", z " + num_text(z)).c_str(),
                              r == sel_route ? "\nDrag to move it (into a base to snap to it); Delete removes the selected point." : "\nClick to select this route.");
                p.tooltip = tip;
                mk.push_back(p);
            }
        }
    }
    mapview::Options o;
    o.left = mapview::LeftGround::Tool;
    o.snap = 1;
    o.label_min_px = 0; /* the units' labels always */
    for (int b = 0; b < FKM_BASES; b++) {
        o.base_fill[b] = mapview::side_color(mi.owner[b] <= 2 ? mi.owner[b] : 3);
    }

    /* ---- the map ---- */
    ImGui::BeginGroup();
    mapview::Result r = mapview::draw("##routemap", view, stage, mk, ImVec2(map_w, std::max(ui::px(120), height - info_h)), o);
    const float k_scale = std::max(0.01f, mapview::scale(view));
    float hover_ix = 0, hover_iz = 0;
    int hover_insert = -1;

    r.dl->PushClipRect(r.rect_min, r.rect_max, true);
    /* other units' routes faint, then the selected unit's, the selected route last */
    for (int pass = 0; pass < 3; pass++) {
        for (int u = 0; u < RT_UNITS; u++) {
            if ((pass == 0) != (u != su)) {
                continue;
            }
            const Unit& un = m.unit[u];
            for (int rr = 0; rr < (int)un.routes.size(); rr++) {
                if (pass > 0 && ((pass == 2) != (rr == sel_route))) {
                    continue;
                }
                const Route& rt = un.routes[(size_t)rr];
                const ImU32 col = pass == 0 ? kOther : route_color(rr);
                const float th = pass == 0 ? 1.0f : pass == 1 ? ui::px(2.0f) : ui::px(3.0f);
                std::vector<ImVec2> sp;
                for (const Point& p : rt.pts) {
                    float x, z;
                    if (point_pos(p, stage, x, z)) {
                        sp.push_back(mapview::to_screen(view, x, z));
                    }
                }
                float sx, sz;
                if (!sp.empty() && start_pos(mi, u, sx, sz) && pass > 0) {
                    dashed(r.dl, mapview::to_screen(view, sx, sz), sp[0], ui::with_alpha(col, 0.8f), th * 0.7f, ui::px(5));
                }
                for (size_t i = 0; i + 1 < sp.size(); i++) {
                    r.dl->AddLine(sp[i], sp[i + 1], rgb(10, 10, 10, pass == 0 ? 90 : 200), th + 2.0f);
                    r.dl->AddLine(sp[i], sp[i + 1], col, th);
                    if (pass == 2) {
                        arrow(r.dl, sp[i], sp[i + 1], col, ui::px(5));
                    }
                }
                if (rt.after == AFTER_LOOP && sp.size() > 2) {
                    dashed(r.dl, sp.back(), sp[0], col, th, ui::px(6));
                    if (pass == 2) {
                        arrow(r.dl, sp.back(), sp[0], col, ui::px(5));
                    }
                }
                if (pass == 0) {
                    for (const ImVec2& q : sp) {
                        r.dl->AddCircleFilled(q, ui::px(2.0f), kOther, 8);
                    }
                }
            }
        }
    }
    /* the points again over the lines, and the numbers of the selected route */
    if (cu != nullptr) {
        for (int rr = 0; rr < (int)cu->routes.size(); rr++) {
            const Route& rt = cu->routes[(size_t)rr];
            for (int k = 0; k < (int)rt.pts.size(); k++) {
                float x, z;
                if (!point_pos(rt.pts[(size_t)k], stage, x, z)) {
                    continue;
                }
                ImVec2 c = mapview::to_screen(view, x, z);
                float rad = ui::px(rr == sel_route ? 5.0f : 4.0f);
                if (rt.pts[(size_t)k].base >= 0) {
                    r.dl->AddRect(ImVec2(c.x - rad - 2, c.y - rad - 2), ImVec2(c.x + rad + 2, c.y + rad + 2), route_color(rr), 0, 0, ui::px(2.0f));
                } else {
                    r.dl->AddCircleFilled(c, rad, route_color(rr), 16);
                    r.dl->AddCircle(c, rad, rgb(10, 10, 10, 230), 16, 1.0f);
                }
                if (rr == sel_route && k == sel_point) {
                    r.dl->AddCircle(c, rad + ui::px(4.0f), rgb(255, 255, 255), 20, 2.0f);
                }
                if (rr == sel_route) {
                    char b[8];
                    std::snprintf(b, sizeof b, "%d", k);
                    plate(r.dl, ImVec2(c.x + rad + ui::px(3), c.y - rad - ui::px(10)), b, route_color(rr));
                }
            }
        }
    }
    /* the checks on the map: the selected unit's refusals and warnings, the base rules of its selected route */
    for (const Diag& d : diags) {
        if (d.unit != su || !d.has_xy || d.level > LV_WARN) {
            continue;
        }
        ImVec2 c = mapview::to_screen(view, d.x, d.z);
        if (d.level == LV_REFUSED) {
            r.dl->AddCircle(c, ui::px(9), kRefused, 20, 2.0f);
            cross(r.dl, c, ui::px(5), kRefused, 2.0f);
        } else if (d.point < 0) {
            cross(r.dl, c, ui::px(4.5f), kWarn, 2.0f);
        }
    }
    for (const Mark& mk2 : marks) {
        if (mk2.unit != su || mk2.kind == MK_MISSING) {
            continue;
        }
        if (mk2.kind == MK_TAKEN) {
            if (mk2.base >= 0 && stage != nullptr) {
                const FkmBase& b = stage->base[mk2.base];
                ImVec2 bc = mapview::to_screen(view, b.x, b.z);
                float rad = ((float)b.radius * 10.0f + mi.team_radius[su]) * k_scale;
                r.dl->AddCircle(bc, rad, kWarn, 40, 1.5f);
                if (mk2.route == sel_route) {
                    plate(r.dl, ImVec2(bc.x + ui::px(10), bc.y + ui::px(6)), "taken in", kWarn);
                }
            }
            r.dl->AddCircleFilled(mapview::to_screen(view, mk2.x, mk2.z), ui::px(3.5f), kWarn, 12);
            continue;
        }
        if (mk2.route != sel_route) {
            continue;
        }
        ImVec2 c = mapview::to_screen(view, mk2.x, mk2.z);
        if (mk2.kind == MK_PASS) {
            r.dl->AddCircle(c, ui::px(16), route_color(mk2.route), 28, 1.5f);
        }
        plate(r.dl, ImVec2(c.x + ui::px(12), c.y + ui::px(6)), mark_word(mk2.kind), mk2.kind == MK_PASS ? route_color(mk2.route) : rgb(245, 245, 245));
    }
    /* the start rule beside the selected unit */
    if (cr != nullptr) {
        float x, z;
        if (start_pos(mi, su, x, z)) {
            /* centred under the unit's start (its base's ring) */
            const char* t = cr->start == START_MISSION ? "leaves at the mission's start" : "waits for its AI";
            ImFont* f = ui::font(ui::Font::MonoCaption);
            ImVec2 ts = f->CalcTextSizeA(f->FontSize, 1e9f, 0, t);
            ImVec2 c = mapview::to_screen(view, x, z);
            float below = ui::px(22);
            if (mi.start_mode[su] == 0 && stage != nullptr && mi.start_base[su] >= 0 && mi.start_base[su] < FKM_BASES) {
                below = std::max(below, (float)stage->base[mi.start_base[su]].radius * 10.0f * k_scale + ui::px(6));
            }
            plate(r.dl, ImVec2(c.x - ts.x * 0.5f, c.y + below), t, route_color(sel_route));
        }
    }
    /* insertion: the pointer near one of the selected route's lines */
    if (editable && cr != nullptr && r.hovered && r.hover_marker < 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && cr->pts.size() < RT_MAX_POINTS) {
        hover_insert = insert_index(*cr, mi, r.mx, r.mz, ui::px(7) / k_scale, &hover_ix, &hover_iz);
        if (hover_insert >= 0) {
            ImVec2 c = mapview::to_screen(view, hover_ix, hover_iz);
            r.dl->AddCircleFilled(c, ui::px(5), rgb(255, 255, 255, 220), 16);
            r.dl->AddLine(ImVec2(c.x - ui::px(3), c.y), ImVec2(c.x + ui::px(3), c.y), rgb(10, 10, 10), 1.5f);
            r.dl->AddLine(ImVec2(c.x, c.y - ui::px(3)), ImVec2(c.x, c.y + ui::px(3)), rgb(10, 10, 10), 1.5f);
        }
    }
    /* a dragged point over a base: the base it snaps to */
    if (dragging && r.dragging >= 0 && snap_bases) {
        int b = base_under(stage, r.drag_x, r.drag_z, ui::px(12) / k_scale);
        if (b >= 0) {
            ImVec2 bc = mapview::to_screen(view, stage->base[b].x, stage->base[b].z);
            r.dl->AddCircle(bc, ui::px(14), rgb(255, 255, 255), 24, 2.0f);
        }
    }
    r.dl->PopClipRect();

    /* ---- the mouse ---- */
    if (r.clicked_marker >= 1000) {
        int u = r.clicked_marker - 1000;
        if (!mi.present_known || mi.present[u]) {
            sel_unit = u;
            sel_route = 0;
            sel_point = -1;
        }
    } else if (r.clicked_marker >= 100) {
        int rr = (r.clicked_marker - 100) / RT_MAX_POINTS, k = (r.clicked_marker - 100) % RT_MAX_POINTS;
        sel_route = rr;
        sel_point = k;
    }
    if (editable && su >= 0 && r.drag_started && r.dragging >= 100 && r.dragging < 1000) {
        dragging = true;
        drag_id = r.dragging;
        sel_route = (drag_id - 100) / RT_MAX_POINTS;
        sel_point = (drag_id - 100) % RT_MAX_POINTS;
        begin = true;
    }
    if (dragging && r.dragging == drag_id && r.dragging >= 0) {
        const int rr = (drag_id - 100) / RT_MAX_POINTS, k = (drag_id - 100) % RT_MAX_POINTS;
        Point p = point_at(stage, r.drag_x, r.drag_z, false);
        if (r.drag_ended && snap_bases) {
            p = point_at(stage, r.drag_x, r.drag_z, true, ui::px(12) / k_scale);
        }
        if (move_point(work, su, rr, k, p)) {
            changed = true;
        }
        if (r.drag_ended) {
            dragging = false;
            drag_id = -1;
        }
    }
    if (editable && su >= 0 && (r.clicked_ground || r.clicked_base >= 0)) {
        /* a click adds a point to the selected route (a new route when the unit has none): on one of its lines it is inserted there */
        float x = r.clicked_base >= 0 && stage != nullptr ? stage->base[r.clicked_base].x : r.mx;
        float z = r.clicked_base >= 0 && stage != nullptr ? stage->base[r.clicked_base].z : r.mz;
        int rr = sel_route;
        if (work.unit[su].routes.empty() && add_route(work, su, rr)) {
            sel_route = rr;
            changed = begin = true;
        }
        if (rr >= 0 && rr < (int)work.unit[su].routes.size()) {
            Point p = r.clicked_base >= 0 && snap_bases ? Point{ r.clicked_base, 0, 0 } : point_at(stage, x, z, snap_bases, ui::px(6) / k_scale);
            int at = r.clicked_base >= 0 ? -1 : insert_index(work.unit[su].routes[(size_t)rr], mi, x, z, ui::px(7) / k_scale);
            if (add_point(work, su, rr, p, at)) {
                sel_point = at >= 0 ? at : (int)work.unit[su].routes[(size_t)rr].pts.size() - 1;
                changed = begin = true;
            }
        }
    }
    const bool keys_here = (r.hovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) && !ImGui::GetIO().WantTextInput;
    if (editable && keys_here && su >= 0 && sel_point >= 0 && (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) {
        if (delete_point(work, su, sel_route, sel_point)) {
            sel_point = std::max(-1, sel_point - 1);
            changed = begin = true;
        }
    }
    if (keys_here && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        if (ImGui::GetIO().KeyShift) {
            out.redo = true;
        } else {
            out.undo = true;
        }
    }
    if (keys_here && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        out.redo = true;
    }
    /* the readout */
    {
        ui::FontScope fs(ui::Font::Caption);
        std::string ht = mapview::hover_text(r, stage);
        if (r.hover_base >= 0 && stage != nullptr) {
            char b[96];
            std::snprintf(b, sizeof b, " \xC2\xB7 base %d (radius %d)", r.hover_base, stage->base[r.hover_base].radius * 10);
            ht += b;
        }
        if (ht.empty()) {
            ht = !editable ? rc.no_routes_why
                           : "Click: add a point to the selected route (on its line: insert one). Drag a point; into a base it snaps to it. Delete removes "
                             "the selected point.";
        }
        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", ui::fit(ht, map_w).c_str());
    }
    mapview::legend(stage);
    ImGui::EndGroup();

    /* ---- the side column ---- */
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##routeside", ImVec2(side_w, height), ImGuiChildFlags_NavFlattened);
    {
        ui::FrameOpts fo;
        fo.sub = rc.section.empty() ? nullptr : rc.section.c_str();
        if (ui::begin_frame("Enemy routes", fo)) {
            if (!editable) {
                ui::empty_state("No routes here", rc.no_routes_why);
                if (rc.offer_key && ui::button("Set a key", ui::Button_Small, nullptr, "Give the mission its save key (the mod's name and the mission), which routes name it by")) {
                    out.set_key = true;
                }
            } else if (ui::begin_table("##rtunits", 3, 0, ImVec2(0, 0))) {
                ImGui::TableSetupColumn("Unit", ImGuiTableColumnFlags_WidthFixed, ui::px(36));
                ImGui::TableSetupColumn("Marshal", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Routes", ImGuiTableColumnFlags_WidthFixed, ui::px(50));
                static const char* const hd[] = { "Unit", "Marshal", "Routes" };
                static const bool right[] = { false, false, true };
                ui::table_headers(hd, 3, right);
                for (int u = 0; u < RT_UNITS; u++) {
                    const bool absent = mi.present_known && !mi.present[u];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::BeginDisabled(absent && m.unit[u].routes.empty());
                    std::string id = "##rtu" + std::to_string(u);
                    if (ui::selectable_row(id.c_str(), su == u)) {
                        sel_unit = u;
                        sel_route = 0;
                        sel_point = -1;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    {
                        ui::FontScope f(ui::Font::MonoCaption);
                        ImGui::TextColored(ui::v4(absent ? ui::pal().dim : ui::pal().text), "E%d", u);
                    }
                    ImGui::TableNextColumn();
                    ui::text_fit(absent ? std::string("empty slot") : rc.unit_name[u].empty() ? std::string("-") : rc.unit_name[u], 0,
                                 absent ? ui::pal().dim : 0);
                    ImGui::TableNextColumn();
                    if (!m.unit[u].routes.empty()) {
                        ui::cell_right(std::to_string(m.unit[u].routes.size()).c_str());
                    }
                }
                ui::end_table();
            }
        }
        ui::end_frame();
    }
    if (editable && su >= 0) {
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        std::string title = "Unit E" + std::to_string(su) + "###rtunit";
        ui::FrameOpts fo;
        std::string sub = std::to_string(cu->routes.size()) + " of 8";
        fo.sub = sub.c_str();
        if (ui::begin_frame(title.c_str(), fo)) {
            if (!cu->routes.empty() && ui::begin_table("##rtroutes", 3, 0, ImVec2(0, 0))) {
                ImGui::TableSetupColumn("Route", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Points", ImGuiTableColumnFlags_WidthFixed, ui::px(44));
                ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed, ui::px(64));
                static const char* const hd[] = { "Route", "Points", "Weight" };
                static const bool right[] = { false, true, true };
                ui::table_headers(hd, 3, right);
                for (int rr = 0; rr < (int)cu->routes.size(); rr++) {
                    const Route& rt = cu->routes[(size_t)rr];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    std::string id = "##rtr" + std::to_string(rr);
                    if (ui::selectable_row(id.c_str(), rr == sel_route)) {
                        sel_route = rr;
                        sel_point = (int)rt.pts.size() - 1;
                    }
                    if (ImGui::IsItemHovered()) {
                        std::string tip = std::string("After the last point: ") + after_word(rt.after) + "; starts: " +
                                          (rt.start == START_MISSION ? "at the mission's start" : "when its AI sends it out");
                        ui::tooltip(tip.c_str());
                    }
                    ImGui::SameLine();
                    ImVec2 c = ImGui::GetCursorScreenPos();
                    float sw = ui::px(10);
                    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(c.x, c.y + ui::px(3)), ImVec2(c.x + sw, c.y + ui::px(3) + sw), route_color(rr), ui::px(2));
                    ImGui::Dummy(ImVec2(sw + ui::px(4), sw));
                    ImGui::SameLine();
                    std::string rl = "Route " + std::to_string(rr) + (rt.after != AFTER_AI ? std::string(", ") + after_word(rt.after) : "") +
                                     (rt.start == START_MISSION ? ", mission start" : "");
                    ui::text_fit(rl);
                    ImGui::TableNextColumn();
                    ui::cell_right(std::to_string(rt.pts.size()).c_str());
                    ImGui::TableNextColumn();
                    ui::cell_right((std::to_string(rt.weight) + " (" + share_text(*cu, rr) + ")").c_str());
                }
                ui::end_table();
            }
            if (ui::button("Add route", ui::Button_Small, nullptr, "A new route for this unit (8 at most); then click on the map to add its points",
                           cu->routes.size() < RT_MAX_ROUTES)) {
                int rr;
                if (add_route(work, su, rr)) {
                    sel_route = rr;
                    sel_point = -1;
                    changed = begin = true;
                }
            }
            ImGui::SameLine();
            if (ui::button("Delete route", ui::Button_Small, nullptr, "Delete the selected route (Undo brings it back)", cr != nullptr)) {
                if (delete_route(work, su, sel_route)) {
                    sel_route = std::max(0, sel_route - 1);
                    sel_point = -1;
                    changed = begin = true;
                }
            }
            ImGui::SameLine();
            ui::checkbox("Snap to bases", &snap_bases, "A point clicked or dropped inside a base becomes that base (\"base:<n>\"): the team walks to the base's position");
            if (cr != nullptr) {
                Route& wr = work.unit[su].routes[(size_t)sel_route];
                if (ui::begin_props("##rtprops", 64)) {
                    ui::prop_label("Weight");
                    int w = cr->weight;
                    ImGui::SetNextItemWidth(ui::px(80));
                    if (ImGui::InputInt("##rtw", &w, 1, 10) && w >= 1 && w <= RT_WEIGHT_MAX && w != cr->weight) {
                        wr.weight = w;
                        changed = true;
                        begin = !weight_editing;
                    }
                    weight_editing = ImGui::IsItemActive();
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip("1 to 1000: the route's share of the random choice at the mission's start");
                    }
                    ImGui::SameLine();
                    ui::text_dim("%s of the choices", share_text(*cu, sel_route).c_str());
                    ui::prop_label("After");
                    static const char* const afters[] = { "AI", "Stay", "Loop" };
                    int a = cr->after;
                    if (ui::segmented("##rta", &a, afters, 3) && a != cr->after) {
                        wr.after = a;
                        changed = begin = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip("After the last point: AI, its own AI takes over; Stay, it stops at the last point and stays; Loop, it walks the route "
                                    "again from point 0 (a patrol)");
                    }
                    ui::prop_label("Start");
                    static const char* const starts[] = { "AI", "Mission" };
                    int s = cr->start;
                    if (ui::segmented("##rts", &s, starts, 2) && s != cr->start) {
                        wr.start = s;
                        changed = begin = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip("When the route starts: AI, when the unit's own AI first sends it out (a garrison its AI keeps at home never starts); "
                                    "Mission, at once when the mission's play starts (the team leaves its base on its own)");
                    }
                    ui::end_props();
                }
                /* the points */
                if (ui::begin_table("##rtpts", 3, 0, ImVec2(0, std::min(ui::px(220), ImGui::GetFrameHeight() * (float)(cr->pts.size() + 1) + ui::px(4))))) {
                    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, ui::px(22));
                    ImGui::TableSetupColumn("Point", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Here", ImGuiTableColumnFlags_WidthFixed, ui::px(90));
                    static const char* const hd[] = { "#", "Point", "There" };
                    ui::table_headers(hd, 3);
                    for (int k = 0; k < (int)cr->pts.size(); k++) {
                        const Point& p = cr->pts[(size_t)k];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        std::string id = "##rtp" + std::to_string(k);
                        if (ui::selectable_row(id.c_str(), k == sel_point)) {
                            sel_point = k;
                        }
                        ImGui::SameLine();
                        ui::text_mono("%d", k);
                        ImGui::TableNextColumn();
                        int lv = -1;
                        for (const Diag& d : diags) {
                            if (d.unit == su && d.route == sel_route && d.point == k && d.level <= LV_WARN && (lv < 0 || d.level < lv)) {
                                lv = d.level;
                            }
                        }
                        std::string t = p.base >= 0 ? "base " + std::to_string(p.base) : num_text(p.x) + ", " + num_text(p.z);
                        ui::text_fit(t, 0, lv == LV_REFUSED ? ui::pal().err : lv >= 0 ? ui::pal().warn : 0);
                        ImGui::TableNextColumn();
                        std::string w;
                        for (const Mark& mk2 : marks) {
                            if (mk2.unit == su && mk2.route == sel_route && mk2.point == k && mk2.kind != MK_TAKEN) {
                                w = mark_word(mk2.kind);
                            }
                        }
                        if (!w.empty()) {
                            ui::text_fit(w, 0, ui::pal().dim);
                        }
                    }
                    ui::end_table();
                }
                if (sel_point >= 0 && sel_point < (int)cr->pts.size()) {
                    const Point& p = cr->pts[(size_t)sel_point];
                    if (ui::begin_props("##rtpprops", 64)) {
                        ui::prop_label("Point");
                        static const char* const kinds[] = { "x, z", "Base" };
                        int kind = p.base >= 0 ? 1 : 0;
                        if (ui::segmented("##rtpk", &kind, kinds, 2) && kind != (p.base >= 0 ? 1 : 0)) {
                            Point np;
                            float x = 0, z = 0;
                            if (kind == 1) {
                                np.base = 0;
                                if (point_pos(p, stage, x, z)) {
                                    int b = base_under(stage, x, z, 1e9f);
                                    np.base = b >= 0 ? b : 0;
                                }
                            } else if (point_pos(p, stage, x, z)) {
                                np = point_at(stage, x + 40, z, false);
                            }
                            move_point(work, su, sel_route, sel_point, np);
                            changed = begin = true;
                        }
                        if (p.base >= 0) {
                            ui::prop_label("Base");
                            std::string pv = std::to_string(p.base);
                            if (ui::begin_combo("##rtpb", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                                for (int b = 0; b < FKM_BASES; b++) {
                                    bool exists = stage == nullptr || !stage->has_bases || stage->base[b].type != 0xFF;
                                    static const char* const own[] = { "player", "enemy", "other" };
                                    std::string item = std::to_string(b) + (exists ? std::string(" (") + (mi.owner[b] <= 2 ? own[mi.owner[b]] : "neutral") + ")" : " (not on this stage)");
                                    if (ImGui::Selectable(item.c_str(), b == p.base)) {
                                        Point np;
                                        np.base = b;
                                        move_point(work, su, sel_route, sel_point, np);
                                        changed = begin = true;
                                    }
                                }
                                ImGui::EndCombo();
                            }
                        } else {
                            int xz[2] = { (int)std::lround(p.x), (int)std::lround(p.z) };
                            ui::prop_label("x, z");
                            ImGui::SetNextItemWidth(-1);
                            if (ImGui::DragInt2("##rtpxz", xz, 2.0f, -1408, 1408)) {
                                Point np;
                                np.x = (float)std::clamp(xz[0], -1408, 1408);
                                np.z = (float)std::clamp(xz[1], -1408, 1408);
                                move_point(work, su, sel_route, sel_point, np);
                                changed = true;
                                begin = !xz_editing;
                            }
                            xz_editing = ImGui::IsItemActive();
                        }
                        ui::end_props();
                    }
                    if (ui::button("Delete point", ui::Button_Small, nullptr, "Delete the selected point (Delete)")) {
                        if (delete_point(work, su, sel_route, sel_point)) {
                            sel_point = std::max(-1, sel_point - 1);
                            changed = begin = true;
                        }
                    }
                }
            } else {
                ui::text_dim("Click on the map to start a route.");
            }
        }
        ui::end_frame();
    }
    if (editable) {
        /* the checks of the mission's routes */
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        int counts[4];
        count_levels(diags, counts);
        char sub[96];
        std::snprintf(sub, sizeof sub, "%d refused \xC2\xB7 %d warnings", counts[LV_REFUSED], counts[LV_GAME_WARN] + counts[LV_WARN]);
        ui::FrameOpts fo;
        fo.sub = sub;
        if (ui::begin_frame("Checks###rtchecks", fo)) {
            int shown = 0;
            for (size_t i = 0; i < diags.size(); i++) {
                const Diag& d = diags[i];
                if (d.level > LV_WARN) {
                    continue;
                }
                shown++;
                ImGui::PushID((int)i);
                ui::Status s = d.level == LV_REFUSED ? ui::Status::Error : ui::Status::Warn;
                std::string who = "E" + std::to_string(d.unit) + (d.route >= 0 ? ", route " + std::to_string(d.route) : std::string());
                std::string kind = d.level == LV_REFUSED ? "refused by the game" : d.level == LV_GAME_WARN ? "the game warns" : "the game does not check this";
                ImVec2 at = ImGui::GetCursorScreenPos();
                ui::icon(s == ui::Status::Error ? ui::Icon::Error : ui::Icon::Warning, ui::status_color(s));
                ImGui::SameLine();
                ImGui::BeginGroup();
                ui::rich("**" + who + "** ~~(" + kind + ")~~: " + d.msg, ImGui::GetContentRegionAvail().x);
                ImGui::EndGroup();
                ImVec2 end = ImGui::GetItemRectMax();
                ImGui::SetCursorScreenPos(at);
                if (ImGui::InvisibleButton("##go", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(1.0f, end.y - at.y)))) {
                    sel_unit = d.unit;
                    if (d.route >= 0) {
                        sel_route = d.route;
                    }
                    if (d.point >= 0) {
                        sel_point = d.point;
                    }
                    if (d.has_xy) {
                        mapview::center_on(view, d.x, d.z);
                    }
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip("Select it on the map");
                }
                ImGui::PopID();
            }
            if (shown == 0) {
                ui::status(ui::Status::Ok, m.empty() ? "No routes in this mission yet" : "The game takes every route of this mission");
            }
        }
        ui::end_frame();
        /* the pending entry: one for all missions' routes */
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        if (ui::begin_frame("Mod folder###rtpatch")) {
            if (rc.patch_state == 1) {
                ui::status(ui::Status::Ok, "In the patch");
            } else if (rc.patch_state == 2) {
                ui::status(ui::Status::Warn, "The patch has an older version");
            } else {
                ui::status(ui::Status::Info, "Not in the patch");
            }
            std::string what = std::string(RT_FILE) + ": this mission's routes" +
                               (rc.other_missions > 0 ? " and those of " + std::to_string(rc.other_missions) + " other mission" + (rc.other_missions == 1 ? "" : "s") : "");
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(ui::v4(ui::pal().dim), "%s. Only a mod folder carries routes.", what.c_str());
            ImGui::PopTextWrapPos();
            const char* lbl = rc.patch_state == 2 ? "Update routes in the patch" : "Add routes to the patch";
            if (ui::button(lbl, ui::Button_None, nullptr,
                           "Put every mission's routes into the Patch tab's pending list as one entry (data/routes.toml in the mod folder)",
                           counts[LV_REFUSED] == 0 && rc.patch_state != 1)) {
                out.add_to_patch = true;
            }
            if (counts[LV_REFUSED] > 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ui::tooltip("Mend the refused routes first: the game would leave them out");
            }
            ImGui::SameLine();
            if (ui::link("Open from a mod folder" TK_ELLIPSIS, "Read the routes (and the new missions) of a mod folder")) {
                out.open_folder = true;
            }
        }
        ui::end_frame();
    }
    ImGui::EndChild();

    if (changed) {
        out.changed = true;
        out.begin = begin;
        out.edited = work;
    }
}

} // namespace tk

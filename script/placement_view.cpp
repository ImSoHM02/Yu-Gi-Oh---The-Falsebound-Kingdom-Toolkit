/* The Scripts tab's Map view (placement_view.h). */
#include "placement_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "tk_ui.h"

#include <functional>

namespace tk {

namespace {

const char* const kOwners[] = { "player", "enemy", "other", "none" };

int owner_index(int owner)
{
    return owner >= 0 && owner <= 2 ? owner : 3;
}

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");

    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

/* the code part of a line (before a ';' comment) split into words */
std::vector<std::string> words(const std::string& body)
{
    std::vector<std::string> w;
    std::string code = body.substr(0, body.find(';'));
    size_t i = 0;

    while (i < code.size()) {
        while (i < code.size() && (code[i] == ' ' || code[i] == '\t')) {
            i++;
        }
        size_t j = i;

        while (j < code.size() && code[j] != ' ' && code[j] != '\t') {
            j++;
        }
        if (j > i) {
            w.push_back(code.substr(i, j - i));
        }
        i = j;
    }
    return w;
}

bool num(const std::string& v, int& out)
{
    char* e = nullptr;
    long n;

    if (v.empty()) {
        return false;
    }
    n = std::strtol(v.c_str(), &e, 0);
    if (e == nullptr || *e != '\0') {
        return false;
    }
    out = (int)n;
    return true;
}

std::string value_of(const std::vector<std::string>& w, const char* key)
{
    size_t kl = std::strlen(key);

    for (const std::string& t : w) {
        if (t.size() > kl && t.compare(0, kl, key) == 0 && t[kl] == '=') {
            return t.substr(kl + 1);
        }
    }
    return std::string();
}

std::string unit_name(int i)
{
    char b[8];

    std::snprintf(b, sizeof b, "%c%d", i < 8 ? 'P' : 'E', i & 7);
    return b;
}

std::string where_text(const PlaceRow& p)
{
    char b[64];

    if (p.mode == 0) {
        std::snprintf(b, sizeof b, "in base %d", p.base);
    } else if (p.mode == 1) {
        std::snprintf(b, sizeof b, "x %d, z %d", p.x, p.z);
    } else {
        std::snprintf(b, sizeof b, "mode %d (not placed)", p.mode);
    }
    return b;
}

/* the base a world point is in: inside its radius, or within 12 px of its mark */
int base_at(const FkmStage* stage, const mapview::State& v, float x, float z)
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
        float reach = mapview::scale(v) > 0 ? std::max(b.radius * 10.0f, ui::px(12.0f) / mapview::scale(v)) : b.radius * 10.0f;

        if (d <= reach && d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

} // namespace

void PlacementView::parse(const std::vector<sted::Line>& lines, PlaceRow place[FKS_PLACE_COUNT], NodeRow node[FKS_NODE_COUNT])
{
    for (int i = 0; i < FKS_PLACE_COUNT; i++) {
        place[i] = PlaceRow();
    }
    for (int i = 0; i < FKS_NODE_COUNT; i++) {
        node[i] = NodeRow();
    }
    for (size_t li = 0; li < lines.size(); li++) {
        const std::string& body = lines[li].body;
        size_t p = body.find_first_not_of(" \t");

        if (p == std::string::npos || body[p] != '.') {
            continue;
        }
        std::vector<std::string> w = words(body);
        int idx = -1;

        if (w.size() < 2 || !num(w[1], idx)) {
            continue;
        }
        if (w[0] == ".place" && idx >= 0 && idx < FKS_PLACE_COUNT) {
            PlaceRow& r = place[idx];
            std::string m = value_of(w, "mode");

            r.line = (int)li;
            r.mode = m == "base" ? 0 : m == "map" ? 1 : 0;
            if (m != "base" && m != "map") {
                num(m, r.mode);
            }
            num(value_of(w, "base"), r.base);
            num(value_of(w, "x"), r.x);
            num(value_of(w, "z"), r.z);
        } else if (w[0] == ".node" && idx >= 0 && idx < FKS_NODE_COUNT) {
            NodeRow& r = node[idx];
            std::string o = value_of(w, "owner");

            r.line = (int)li;
            r.owner = o == "player" ? 0 : o == "enemy" ? 1 : o == "other" ? 2 : o == "none" ? 0xFF : 0xFF;
            if (o != "player" && o != "enemy" && o != "other" && o != "none") {
                num(o, r.owner);
            }
            num(value_of(w, "attitude"), r.attitude);
            num(value_of(w, "kind"), r.kind);
            num(value_of(w, "value"), r.value);
        }
    }
}

std::string PlacementView::set_key(const std::string& body, const char* key, const std::string& value)
{
    size_t code_end = body.find(';');
    std::string code = body.substr(0, code_end), rest = code_end == std::string::npos ? std::string() : body.substr(code_end);
    size_t kl = std::strlen(key);

    for (size_t i = 0; i + kl < code.size(); i++) {
        if ((i == 0 || code[i - 1] == ' ' || code[i - 1] == '\t') && code.compare(i, kl, key) == 0 && code[i + kl] == '=') {
            size_t j = i + kl + 1;

            while (j < code.size() && code[j] != ' ' && code[j] != '\t') {
                j++;
            }
            return code.substr(0, i + kl + 1) + value + code.substr(j) + rest;
        }
    }
    std::string c = code;

    while (!c.empty() && (c.back() == ' ' || c.back() == '\t')) {
        c.pop_back();
    }
    std::string pad = code.size() > c.size() ? code.substr(c.size()) : std::string(rest.empty() ? "" : " ");

    return c + " " + key + "=" + value + pad + rest;
}

void PlacementView::drop_place(const std::vector<sted::Line>& lines, const FkmStage* stage, int i, float x, float z, PlaceOut& out)
{
    PlaceRow place[FKS_PLACE_COUNT];
    NodeRow node[FKS_NODE_COUNT];

    parse(lines, place, node);
    if (i < 0 || i >= FKS_PLACE_COUNT) {
        return;
    }
    PlaceRow& p = place[i];
    int b = base_at(stage, view, x, z);
    std::string body;

    if (p.line < 0) {
        int after = -1;

        for (int k = 0; k < FKS_PLACE_COUNT; k++) {
            after = std::max(after, place[k].line);
        }
        body = ".place " + std::to_string(i) + " tag=" + std::to_string(i / 8) + "," + std::to_string(i) + " mode=base base=0 x=0 z=0";
        PlaceEdit e;

        e.after = after;
        e.body = body;
        if (b >= 0) {
            e.body = set_key(e.body, "base", std::to_string(b));
        } else {
            e.body = set_key(set_key(set_key(e.body, "mode", "map"), "x", std::to_string((int)std::lround(x))), "z", std::to_string((int)std::lround(z)));
        }
        out.edits.push_back(e);
    } else {
        body = lines[(size_t)p.line].body;
        if (b >= 0) {
            body = set_key(set_key(body, "mode", "base"), "base", std::to_string(b));
        } else {
            body = set_key(set_key(set_key(body, "mode", "map"), "x", std::to_string((int)std::lround(x))), "z", std::to_string((int)std::lround(z)));
        }
        if (body == lines[(size_t)p.line].body) {
            return;
        }
        PlaceEdit e;

        e.line = p.line;
        e.body = body;
        out.edits.push_back(e);
    }
    out.begin = out.commit = true;
}

void PlacementView::set_node(const std::vector<sted::Line>& lines, int base, const char* key, int value, PlaceOut& out)
{
    PlaceRow place[FKS_PLACE_COUNT];
    NodeRow node[FKS_NODE_COUNT];

    parse(lines, place, node);
    if (base < 0 || base >= FKS_NODE_COUNT || node[base].line < 0) {
        return;
    }
    std::string v;

    if (std::strcmp(key, "owner") == 0) {
        v = value == 0 ? "player" : value == 1 ? "enemy" : value == 2 ? "other" : "none";
    } else {
        v = std::to_string(value);
    }
    std::string body = set_key(lines[(size_t)node[base].line].body, key, v);

    /* a base that comes into play gets the usual defaults where the line has none (retail bases in play: attitude 1..5) */
    if (std::strcmp(key, "owner") == 0 && value != 0xFF) {
        if (node[base].attitude > 5) {
            body = set_key(body, "attitude", "2");
        }
        if (node[base].kind == 0xFF) {
            body = set_key(body, "kind", "0");
        }
    }

    if (body != lines[(size_t)node[base].line].body) {
        PlaceEdit e;

        e.line = node[base].line;
        e.body = body;
        out.edits.push_back(e);
        out.begin = out.commit = true;
    }
}

void PlacementView::draw(const std::vector<sted::Line>& lines, const FkmStage* stage, int stage_id, const std::string& stage_note,
                         const FksNames* names, const bool* enemy_present, float width, float height, PlaceOut& out)
{
    PlaceRow place[FKS_PLACE_COUNT];
    NodeRow node[FKS_NODE_COUNT];
    const float side_w = std::round(ui::px(260));
    const float gap = std::round(ui::px(10));
    const float map_w = std::max(ui::px(160), width - side_w - gap);
    const float info_h = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ui::px(6);

    parse(lines, place, node);

    /* ---- the markers: placements in a base fan out around it ---- */
    std::vector<mapview::Marker> mk;
    int in_base[FKS_NODE_COUNT] = {};
    int nth[FKS_PLACE_COUNT] = {};

    for (int i = 0; i < FKS_PLACE_COUNT; i++) {
        if (place[i].mode == 0 && place[i].base >= 0 && place[i].base < FKS_NODE_COUNT) {
            nth[i] = in_base[place[i].base]++;
        }
    }
    for (int i = 0; i < FKS_PLACE_COUNT; i++) {
        const PlaceRow& p = place[i];
        mapview::Marker m;
        float x = 0, z = 0;

        if (p.mode == 0) {
            if (stage == nullptr || !stage->has_bases || p.base >= FKM_BASES || stage->base[p.base].type == 0xFF) {
                continue;
            }
            const float k = std::max(0.01f, mapview::scale(view));
            const int n = in_base[p.base];
            const float ang = (float)nth[i] / (float)std::max(1, n) * 6.2831853f - 1.5707963f;
            const float rr = ui::px(n > 1 ? 9.0f + 1.6f * (float)n : 11.0f) / k;

            x = stage->base[p.base].x + std::cos(ang) * rr;
            z = stage->base[p.base].z + std::sin(ang) * rr;
        } else if (p.mode == 1) {
            x = (float)p.x;
            z = (float)p.z;
        } else {
            continue;
        }
        if (dragging && drag_place == i) {
            continue; /* drawn at the pointer below */
        }
        m.id = i;
        m.x = x;
        m.z = z;
        m.size = 9;
        m.shape = i < 8 ? mapview::Shape::Circle : mapview::Shape::Diamond;
        m.fill = mapview::side_color(i < 8 ? 0 : 1);
        m.label = unit_name(i);
        m.draggable = true;
        m.selected = sel_place == i;
        m.dim = i >= 8 && enemy_present != nullptr && !enemy_present[i - 8];
        m.tooltip = std::string(i < 8 ? "Player" : "Enemy") + " unit " + std::to_string(i & 7) + ": " + where_text(p) +
                    (m.dim ? "\nThe mission's enemy army has no unit " + std::to_string(i & 7) + ": nothing starts here." : "") +
                    "\nDrag it into a base or onto the ground.";
        mk.push_back(m);
    }
    mapview::Options o;

    o.layers = layers;
    o.snap = 1;
    o.selected_base = sel_base;
    for (int b = 0; b < FKS_NODE_COUNT; b++) {
        o.base_fill[b] = mapview::side_color(node[b].owner <= 2 ? node[b].owner : 3);
        if (node[b].kind == 1) {
            o.base_label[b] = "HQ";
        }
    }

    /* ---- the map ---- */
    ImGui::BeginGroup();
    ImVec2 at = ImGui::GetCursorScreenPos();
    mapview::Result r = mapview::draw("##placemap", view, stage, mk, ImVec2(map_w, std::max(ui::px(120), height - info_h)), o);

    if (r.drag_started) {
        dragging = true;
        drag_place = r.dragging;
        sel_place = r.dragging;
        sel_base = -1;
    }
    if (dragging && r.dragging >= 0 && !r.drag_ended) {
        /* the dragged unit follows the pointer; the base it would land in is outlined */
        ImVec2 c = mapview::to_screen(view, r.drag_x, r.drag_z);
        int b = base_at(stage, view, r.drag_x, r.drag_z);

        r.dl->PushClipRect(r.rect_min, r.rect_max, true);
        if (b >= 0) {
            ImVec2 bc = mapview::to_screen(view, stage->base[b].x, stage->base[b].z);

            r.dl->AddCircle(bc, ui::px(14), IM_COL32(255, 255, 255, 255), 24, 2.0f);
        }
        r.dl->AddCircleFilled(c, ui::px(6.5f), mapview::side_color(drag_place < 8 ? 0 : 1), 20);
        r.dl->AddCircle(c, ui::px(6.5f), IM_COL32(255, 255, 255, 255), 20, 2.0f);
        r.dl->PopClipRect();
    }
    if (r.drag_ended && dragging) {
        float wx, wz;

        mapview::to_world(view, ImGui::GetIO().MousePos, wx, wz);
        wx = std::clamp(wx, -FKM_UNIT_LIMIT, FKM_UNIT_LIMIT);
        wz = std::clamp(wz, -FKM_UNIT_LIMIT, FKM_UNIT_LIMIT);
        drop_place(lines, stage, drag_place, wx, wz, out);
        dragging = false;
        drag_place = -1;
    }
    if (r.clicked_marker >= 0) {
        sel_place = r.clicked_marker;
        sel_base = -1;
    }
    if (r.clicked_base >= 0) {
        sel_base = r.clicked_base;
        sel_place = -1;
    }
    if (r.clicked_ground) {
        sel_place = sel_base = -1;
    }
    (void)at;
    /* the readout and the legend */
    {
        ui::FontScope fs(ui::Font::Caption);
        std::string ht = mapview::hover_text(r, stage);

        if (r.hover_base >= 0 && stage != nullptr) {
            char b[96];

            std::snprintf(b, sizeof b, " \xC2\xB7 base %d (type %d, battles in arena %d)", r.hover_base, stage->base[r.hover_base].type,
                          fkm_base_arena(stage->base[r.hover_base].type));
            ht += b;
        }
        if (ht.empty()) {
            ht = stage_note.empty() ? "Wheel: zoom. Right or middle drag: pan. Drag a unit into a base or onto the ground." : stage_note;
        }
        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", ui::fit(ht, map_w).c_str());
    }
    mapview::legend(stage);
    ImGui::EndGroup();

    /* ---- the side column: the selection and the list ---- */
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##placeside", ImVec2(side_w, height), ImGuiChildFlags_NavFlattened);
    if (sel_base >= 0 && sel_base < FKS_NODE_COUNT) {
        const NodeRow& n = node[sel_base];
        std::string title = "Base " + std::to_string(sel_base);
        ui::FrameOpts fo;

        if (ui::begin_frame(title.c_str(), fo)) {
            if (ui::begin_props("##baseprops", 72)) {
                ui::prop_label("Owner");
                int oi = owner_index(n.owner);

                if (ui::begin_combo("##owner", kOwners[oi], ImGui::GetContentRegionAvail().x)) {
                    for (int k = 0; k < 4; k++) {
                        if (ImGui::Selectable(kOwners[k], k == oi)) {
                            set_node(lines, sel_base, "owner", k == 3 ? 0xFF : k, out);
                        }
                    }
                    ImGui::EndCombo();
                }
                ui::prop_label("Kind");
                bool hq = n.kind == 1;

                if (ui::checkbox("Headquarters", &hq, "kind=1: the side's headquarters")) {
                    set_node(lines, sel_base, "kind", hq ? 1 : 0, out);
                }
                ui::prop_label("Attitude");
                {
                    static const char* const att[] = { "0 (subjugated)", "1", "2", "3", "4", "5 (rebellious)" };
                    std::string pv = n.attitude >= 0 && n.attitude <= 5 ? att[n.attitude] : std::to_string(n.attitude) + " (not 0 to 5)";

                    if (ui::begin_combo("##att", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                        for (int k = 0; k <= 5; k++) {
                            if (ImGui::Selectable(att[k], k == n.attitude)) {
                                set_node(lines, sel_base, "attitude", k, out);
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip("The base window's scale, 0 (subjugated) to 5 (rebellious): a player garrison heals twice a minute at 0 and every "
                                    "second minute at 5, an enemy garrison the other way round");
                    }
                }
                ui::prop_label("Gold");
                {
                    int g = n.value;

                    ImGui::SetNextItemWidth(ui::px(90));
                    ImGui::InputInt("##gold", &g, 0);
                    if (ImGui::IsItemDeactivatedAfterEdit() && g >= 0 && g <= 65535 && g != n.value) {
                        set_node(lines, sel_base, "value", g, out);
                    }
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip("value: the gold the player receives for taking the base (\"... G Received\")");
                    }
                }
                if (stage != nullptr && stage->has_bases && sel_base < FKM_BASES) {
                    const FkmBase& b = stage->base[sel_base];

                    if (b.type == 0xFF) {
                        ui::prop("Stage", "no base in this slot");
                    } else {
                        ui::prop("Type", "%d (arena %d)", b.type, fkm_base_arena(b.type));
                        ui::prop("Position", "x %.0f, z %.0f", b.x, b.z);
                    }
                }
                ui::end_props();
            }
            if (n.line >= 0 && ui::link("Show the line")) {
                out.goto_line = n.line;
            }
            ui::text_dim("The stage decides where its bases stand.");
        }
        ui::end_frame();
    } else if (sel_place >= 0 && sel_place < FKS_PLACE_COUNT) {
        const PlaceRow& p = place[sel_place];
        std::string title = std::string(sel_place < 8 ? "Player" : "Enemy") + " unit " + std::to_string(sel_place & 7);
        ui::FrameOpts fo;

        if (ui::begin_frame(title.c_str(), fo)) {
            if (ui::begin_props("##placeprops", 72)) {
                ui::prop_label("Starts");
                static const char* const modes[] = { "In a base", "On map" };
                int m = p.mode == 1 ? 1 : 0;

                if (ui::segmented("##pmode", &m, modes, 2) && p.line >= 0) {
                    PlaceEdit e;

                    e.line = p.line;
                    e.body = set_key(lines[(size_t)p.line].body, "mode", m == 1 ? "map" : "base");
                    if (m == 1 && p.x == 0 && p.z == 0 && stage != nullptr && stage->has_bases && p.base < FKM_BASES) {
                        e.body = set_key(set_key(e.body, "x", std::to_string((int)std::lround(stage->base[p.base].x + 60))), "z",
                                         std::to_string((int)std::lround(stage->base[p.base].z)));
                    }
                    out.edits.push_back(e);
                    out.begin = out.commit = true;
                }
                if (p.mode == 0) {
                    ui::prop_label("Base");
                    std::string pv = std::to_string(p.base);

                    if (ui::begin_combo("##pbase", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
                        for (int b = 0; b < FKS_NODE_COUNT; b++) {
                            bool exists = stage == nullptr || !stage->has_bases || stage->base[b].type != 0xFF;
                            std::string item = std::to_string(b) + (exists ? "" : " (not on this stage)");

                            if (ImGui::Selectable(item.c_str(), b == p.base) && p.line >= 0) {
                                PlaceEdit e;

                                e.line = p.line;
                                e.body = set_key(lines[(size_t)p.line].body, "base", std::to_string(b));
                                out.edits.push_back(e);
                                out.begin = out.commit = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                } else if (p.mode == 1) {
                    int xz[2] = { p.x, p.z };

                    ui::prop_label("x, z");
                    ImGui::SetNextItemWidth(-1);
                    if (ImGui::DragInt2("##pxz", xz, 2.0f, -1408, 1408) && p.line >= 0) {
                        PlaceEdit e;

                        e.line = p.line;
                        e.body = set_key(set_key(lines[(size_t)p.line].body, "x", std::to_string(xz[0])), "z", std::to_string(xz[1]));
                        out.edits.push_back(e);
                        out.begin = !xz_editing; /* one Undo step for the whole drag of the field */
                        out.commit = true;
                    }
                    xz_editing = ImGui::IsItemActive();
                }
                ui::end_props();
            }
            if (p.line >= 0 && ui::link("Show the line")) {
                out.goto_line = p.line;
            }
        }
        ui::end_frame();
    } else {
        ui::FrameOpts fo;

        if (ui::begin_frame("Map", fo)) {
            if (stage_id >= 0 && ui::begin_props("##mapprops", 72)) {
                ui::prop("Stage", "%d", stage_id);
                if (stage != nullptr && stage->has_bases) {
                    ui::prop("Bases", "%d", stage->base_count);
                }
                ui::end_props();
            }
            ui::text_dim("Click a unit or a base to edit it.");
        }
        ui::end_frame();
    }
    ImGui::Dummy(ImVec2(1, ui::px(6)));
    {
        ui::FrameOpts fo;

        fo.sub = "16";
        fo.height = -1;
        if (ui::begin_frame("Units", fo)) {
            if (ui::begin_table("##placelist", 2, 0, ImVec2(0, std::max(ui::px(60), ImGui::GetContentRegionAvail().y)))) {
                ImGui::TableSetupColumn("Unit", ImGuiTableColumnFlags_WidthFixed, ui::px(40));
                ImGui::TableSetupColumn("Starts", ImGuiTableColumnFlags_WidthStretch);
                static const char* const hd[] = { "Unit", "Starts" };
                ui::table_headers(hd, 2);
                for (int i = 0; i < FKS_PLACE_COUNT; i++) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    std::string id = "##pl" + std::to_string(i);

                    if (ui::selectable_row(id.c_str(), sel_place == i)) {
                        sel_place = i;
                        sel_base = -1;
                    }
                    ImGui::SameLine();
                    {
                        ui::FontScope f(ui::Font::MonoCaption);
                        ImGui::TextColored(ui::v4(i < 8 ? ui::pal().text : ui::pal().text), "%s", unit_name(i).c_str());
                    }
                    ImGui::TableNextColumn();
                    bool absent = i >= 8 && enemy_present != nullptr && !enemy_present[i - 8];

                    ui::text_fit(where_text(place[i]) + (absent ? " (no such enemy)" : ""), 0, absent ? ui::pal().dim : 0);
                }
                ui::end_table();
            }
        }
        ui::end_frame();
    }
    ImGui::EndChild();
    (void)names;
}

} // namespace tk

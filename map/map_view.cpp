/* The map view (map_view.h). */
#include "map_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "tk_ui.h"

namespace tk::mapview {

namespace {

constexpr float kMapSize = 2.0f * FKM_HALF;

ImU32 rgb(int r, int g, int b, int a = 255)
{
    return IM_COL32(r, g, b, a);
}

ImU32 shade(ImU32 c, float f)
{
    int r = (int)((c >> IM_COL32_R_SHIFT & 0xFF) * f), g = (int)((c >> IM_COL32_G_SHIFT & 0xFF) * f), b = (int)((c >> IM_COL32_B_SHIFT & 0xFF) * f);

    return rgb(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255), c >> IM_COL32_A_SHIFT & 0xFF);
}

float vh(const FkmStage* s, int x, int z)
{
    float h = s->height[std::clamp(z, 0, FKM_VERTS - 1) * FKM_VERTS + std::clamp(x, 0, FKM_VERTS - 1)];

    return h == h ? h : 0.0f;
}

void fit_to(State& st, ImVec2 size)
{
    st.cx = st.cz = 0;
    st.zoom = std::max(0.02f, std::min(size.x, size.y) / (kMapSize * 1.04f));
}

/* the marker's pick radius in pixels */
float pick_radius(const Marker& m)
{
    return std::max(ui::px(m.size), ui::px(6.0f)) + ui::px(2.0f);
}

void draw_shape(ImDrawList* dl, Shape sh, ImVec2 c, float r, ImU32 fill, ImU32 outline, float thick)
{
    switch (sh) {
    case Shape::Square:
        dl->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), fill);
        dl->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), outline, 0, 0, thick);
        break;
    case Shape::Diamond: {
        ImVec2 p[4] = {ImVec2(c.x, c.y - r * 1.25f), ImVec2(c.x + r * 1.25f, c.y), ImVec2(c.x, c.y + r * 1.25f), ImVec2(c.x - r * 1.25f, c.y)};

        dl->AddConvexPolyFilled(p, 4, fill);
        dl->AddPolyline(p, 4, outline, ImDrawFlags_Closed, thick);
        break;
    }
    case Shape::Triangle: {
        ImVec2 p[3] = {ImVec2(c.x, c.y - r * 1.2f), ImVec2(c.x + r * 1.1f, c.y + r * 0.85f), ImVec2(c.x - r * 1.1f, c.y + r * 0.85f)};

        dl->AddConvexPolyFilled(p, 3, fill);
        dl->AddPolyline(p, 3, outline, ImDrawFlags_Closed, thick);
        break;
    }
    default:
        dl->AddCircleFilled(c, r, fill, 20);
        dl->AddCircle(c, r, outline, 20, thick);
        break;
    }
}

/* a label on a small plate so it reads over any ground */
void plate_text(ImDrawList* dl, ImVec2 at, const char* text, ImU32 col)
{
    ImFont* f = ui::font(ui::Font::MonoCaption);
    float fs = f->FontSize;
    ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, text);
    float pad = ui::px(2.0f);

    dl->AddRectFilled(ImVec2(at.x - pad, at.y - 1), ImVec2(at.x + ts.x + pad, at.y + ts.y + 1), rgb(12, 12, 12, 170), ui::px(2.0f));
    dl->AddText(f, fs, at, col, text);
}

void dashed_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float dash)
{
    auto seg = [&](ImVec2 p, ImVec2 q) {
        float len = std::hypot(q.x - p.x, q.y - p.y);
        int n = std::max(1, (int)(len / dash));

        for (int i = 0; i < n; i += 2) {
            float t0 = (float)i / n, t1 = std::min(1.0f, (float)(i + 1) / n);

            dl->AddLine(ImVec2(p.x + (q.x - p.x) * t0, p.y + (q.y - p.y) * t0), ImVec2(p.x + (q.x - p.x) * t1, p.y + (q.y - p.y) * t1), col, 1.0f);
        }
    };
    seg(a, ImVec2(b.x, a.y));
    seg(ImVec2(b.x, a.y), b);
    seg(b, ImVec2(a.x, b.y));
    seg(ImVec2(a.x, b.y), a);
}

} // namespace

ImU32 kind_color(FkmKind k)
{
    switch (k) {
    case FKM_KIND_ROAD: return rgb(196, 170, 120);
    case FKM_KIND_FIELD: return rgb(140, 178, 92);
    case FKM_KIND_WASTELAND: return rgb(170, 140, 104);
    case FKM_KIND_FOREST: return rgb(70, 128, 70);
    case FKM_KIND_MOUNTAIN: return rgb(140, 128, 118);
    case FKM_KIND_WATER: return rgb(72, 120, 176);
    case FKM_KIND_TOWN: return rgb(186, 150, 150);
    case FKM_KIND_WALL: return rgb(48, 44, 42);
    default: return rgb(176, 96, 176);
    }
}

ImU32 side_color(int side)
{
    switch (side) {
    case 0: return rgb(70, 150, 255);
    case 1: return rgb(240, 80, 70);
    case 2: return rgb(80, 205, 120);
    default: return rgb(225, 225, 225);
    }
}

ImU32 cell_color(const FkmStage* s, int cx, int cz, const Layers& l)
{
    int id;
    ImU32 c;

    if (s == nullptr || !s->has_terrain) {
        return rgb(120, 140, 100);
    }
    id = s->cell[cz * FKM_CELLS + cx];
    c = l.terrain ? kind_color(fkm_kind_of(id)) : rgb(150, 150, 140);
    if (l.heights && id != FKM_WALL) {
        float h00 = vh(s, cx, cz), h10 = vh(s, cx + 1, cz), h01 = vh(s, cx, cz + 1), h11 = vh(s, cx + 1, cz + 1);
        float mean = 0.25f * (h00 + h10 + h01 + h11);
        float range = s->max_h - s->min_h;
        float t = range > 1e-3f ? (mean - s->min_h) / range : 0.5f;
        /* slope lit from the upper left: falling to the right and downward is lit */
        float sx = (h10 + h11 - h00 - h01) * 0.5f, sz = (h01 + h11 - h00 - h10) * 0.5f;
        float lit = std::clamp(-(sx + sz) / 32.0f, -0.6f, 0.6f);

        c = shade(c, 0.78f + 0.34f * t + 0.35f * lit);
    }
    return c;
}

float scale(const State& st)
{
    return st.zoom;
}

ImVec2 to_screen(const State& st, float x, float z)
{
    return ImVec2(st.rmin.x + st.rsize.x * 0.5f + (x - st.cx) * st.zoom, st.rmin.y + st.rsize.y * 0.5f + (z - st.cz) * st.zoom);
}

void to_world(const State& st, ImVec2 p, float& x, float& z)
{
    float k = st.zoom > 0 ? st.zoom : 1.0f;

    x = st.cx + (p.x - st.rmin.x - st.rsize.x * 0.5f) / k;
    z = st.cz + (p.y - st.rmin.y - st.rsize.y * 0.5f) / k;
}

void fit(State& st)
{
    st.zoom = 0;
}

void center_on(State& st, float x, float z)
{
    st.cx = x;
    st.cz = z;
}

Result draw(const char* id, State& st, const FkmStage* stage, const std::vector<Marker>& markers, ImVec2 size, const Options& o)
{
    Result r;
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    const ui::Palette& P = ui::pal();

    if (size.x <= 0) {
        size.x = std::max(avail.x, ui::px(120.0f));
    }
    if (size.y <= 0) {
        size.y = std::max(avail.y, ui::px(120.0f));
    }
    ImVec2 p0 = ImGui::GetCursorScreenPos();

    ImGui::InvisibleButton(id, size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();

    st.rmin = p0;
    st.rsize = size;
    if (st.zoom <= 0) {
        fit_to(st, size);
    }
    r.rect_min = p0;
    r.rect_max = ImVec2(p0.x + size.x, p0.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    r.dl = dl;

    /* ---- zoom and keys ---- */
    if (hovered) {
        float wx, wz;

        to_world(st, io.MousePos, wx, wz);
        float k = 1.0f;

        if (io.MouseWheel != 0 && !(o.ctrl_wheel_free && io.KeyCtrl)) { /* Ctrl + the wheel: the caller's (a brush's size) */
            k = std::pow(1.2f, io.MouseWheel);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) {
            k = 1.25f;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) {
            k = 0.8f;
        }
        if (k != 1.0f) {
            float minz = std::min(size.x, size.y) / (kMapSize * 1.6f), maxz = 24.0f * ui::scale();
            float nz = std::clamp(st.zoom * k, minz, maxz);

            /* keep the world point under the pointer in place */
            st.cx = wx - (io.MousePos.x - p0.x - size.x * 0.5f) / nz;
            st.cz = wz - (io.MousePos.y - p0.y - size.y * 0.5f) / nz;
            st.zoom = nz;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_0) || ImGui::IsKeyPressed(ImGuiKey_Keypad0)) {
            fit_to(st, size);
        }
    }

    /* ---- the picture ---- */
    dl->PushClipRect(p0, r.rect_max, true);
    dl->AddRectFilled(p0, r.rect_max, P.well);
    {
        float k = st.zoom;
        float wx0, wz0, wx1, wz1;

        to_world(st, p0, wx0, wz0);
        to_world(st, r.rect_max, wx1, wz1);
        int cx0 = std::clamp((int)std::floor((wx0 + FKM_HALF) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
        int cx1 = std::clamp((int)std::floor((wx1 + FKM_HALF) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
        int cz0 = std::clamp((int)std::floor((wz0 + FKM_HALF) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
        int cz1 = std::clamp((int)std::floor((wz1 + FKM_HALF) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
        float cs = FKM_CELL_SIZE * k;

        for (int cz = cz0; cz <= cz1; cz++) {
            for (int cx = cx0; cx <= cx1; cx++) {
                ImVec2 a = to_screen(st, -FKM_HALF + FKM_CELL_SIZE * cx, -FKM_HALF + FKM_CELL_SIZE * cz);
                ImVec2 b(a.x + cs + 0.5f, a.y + cs + 0.5f);

                dl->AddRectFilled(ImVec2(std::floor(a.x), std::floor(a.y)), ImVec2(std::floor(b.x), std::floor(b.y)), cell_color(stage, cx, cz, o.layers));
            }
        }
        if (o.layers.cell_lines && cs >= ui::px(9.0f)) {
            ImU32 lc = rgb(0, 0, 0, 38);

            for (int cx = cx0; cx <= cx1 + 1; cx++) {
                ImVec2 a = to_screen(st, -FKM_HALF + FKM_CELL_SIZE * cx, -FKM_HALF + FKM_CELL_SIZE * cz0);
                ImVec2 b = to_screen(st, -FKM_HALF + FKM_CELL_SIZE * cx, -FKM_HALF + FKM_CELL_SIZE * (cz1 + 1));

                dl->AddLine(ImVec2(std::floor(a.x), a.y), ImVec2(std::floor(b.x), b.y), lc);
            }
            for (int cz = cz0; cz <= cz1 + 1; cz++) {
                ImVec2 a = to_screen(st, -FKM_HALF + FKM_CELL_SIZE * cx0, -FKM_HALF + FKM_CELL_SIZE * cz);
                ImVec2 b = to_screen(st, -FKM_HALF + FKM_CELL_SIZE * (cx1 + 1), -FKM_HALF + FKM_CELL_SIZE * cz);

                dl->AddLine(ImVec2(a.x, std::floor(a.y)), ImVec2(b.x, std::floor(b.y)), lc);
            }
        }
        if (o.under) {
            o.under(dl);
        }
        if (o.layers.border) {
            ImVec2 a = to_screen(st, -FKM_HALF, -FKM_HALF), b = to_screen(st, FKM_HALF, FKM_HALF);

            dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), rgb(10, 10, 10, 230), 0, 0, 2.0f);
            a = to_screen(st, -FKM_UNIT_LIMIT, -FKM_UNIT_LIMIT);
            b = to_screen(st, FKM_UNIT_LIMIT, FKM_UNIT_LIMIT);
            dashed_rect(dl, a, b, rgb(255, 255, 255, 150), ui::px(5.0f));
        }
    }

    /* ---- bases ---- */
    std::vector<ImVec2> base_at(FKM_BASES, ImVec2(-1e9f, -1e9f));
    if (o.layers.bases && stage != nullptr && stage->has_bases) {
        for (int i = 0; i < FKM_BASES; i++) {
            const FkmBase& b = stage->base[i];

            if (b.type == 0xFF) {
                continue;
            }
            ImVec2 c = to_screen(st, b.x, b.z);
            float rr = std::max(ui::px(7.0f), b.radius * 10.0f * st.zoom);
            ImU32 fill = o.base_fill[i] != 0 ? o.base_fill[i] : side_color(3);

            base_at[i] = c;
            dl->AddCircleFilled(c, rr, ui::with_alpha(fill, 0.22f), 32);
            dl->AddCircle(c, rr, ui::with_alpha(fill, 0.9f), 32, 1.5f);
            float sq = ui::px(6.0f);
            dl->AddRectFilled(ImVec2(c.x - sq, c.y - sq), ImVec2(c.x + sq, c.y + sq), fill, ui::px(1.5f));
            dl->AddRect(ImVec2(c.x - sq, c.y - sq), ImVec2(c.x + sq, c.y + sq), rgb(10, 10, 10, 220), ui::px(1.5f), 0, 1.0f);
            if (o.selected_base == i) {
                dl->AddRect(ImVec2(c.x - sq - 3, c.y - sq - 3), ImVec2(c.x + sq + 3, c.y + sq + 3), rgb(255, 255, 255), ui::px(2.0f), 0, 2.0f);
            }
            if (o.layers.base_numbers) {
                char num[4];
                ImFont* f = ui::font(ui::Font::MonoCaption);
                std::snprintf(num, sizeof num, "%d", i);
                ImVec2 ts = f->CalcTextSizeA(f->FontSize, 1e9f, 0, num);

                dl->AddText(f, f->FontSize, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), rgb(15, 15, 15), num);
                if (!o.base_label[i].empty() && o.layers.labels) {
                    plate_text(dl, ImVec2(c.x + sq + ui::px(4.0f), c.y - ts.y * 0.5f), o.base_label[i].c_str(), rgb(240, 240, 240));
                }
            }
        }
    }

    /* ---- markers ---- */
    std::vector<ImVec2> mk_at(markers.size());
    for (size_t i = 0; i < markers.size(); i++) {
        const Marker& m = markers[i];
        ImVec2 c = to_screen(st, m.x, m.z);
        float rr = ui::px(m.size) * 0.5f + ui::px(2.0f);
        ImU32 fill = m.fill != 0 ? m.fill : side_color(0);
        ImU32 outline = m.outline != 0 ? m.outline : rgb(10, 10, 10, 230);

        mk_at[i] = c;
        if (m.dim) {
            fill = ui::with_alpha(fill, 0.35f);
            outline = ui::with_alpha(outline, 0.35f);
        }
        if (m.radius > 0 && m.radius * st.zoom > rr + 2) {
            dl->AddCircle(c, m.radius * st.zoom, ui::with_alpha(fill, 0.8f), 32, 1.0f);
        }
        if (m.selected) {
            dl->AddCircle(c, rr + ui::px(4.0f), rgb(255, 255, 255), 24, 2.0f);
        }
        draw_shape(dl, m.shape, c, rr, fill, outline, 1.0f);
        if (o.layers.labels && !m.label.empty() && (m.selected || st.zoom * kMapSize > ui::px(o.label_min_px))) {
            plate_text(dl, ImVec2(c.x + rr + ui::px(3.0f), c.y - ui::px(6.0f)), m.label.c_str(), rgb(245, 245, 245));
        }
    }
    dl->PopClipRect();
    dl->AddRect(p0, r.rect_max, P.line, ui::px(4.0f));

    /* ---- picking ---- */
    if (hovered || active) {
        float wx, wz;

        to_world(st, io.MousePos, wx, wz);
        r.mx = wx;
        r.mz = wz;
        if (std::fabs(wx) < FKM_HALF && std::fabs(wz) < FKM_HALF && stage != nullptr && stage->has_terrain) {
            r.cell_id = fkm_cell_at(stage, wx, wz, &r.cell_x, &r.cell_z, 0);
        }
        float best = 1e9f;

        for (size_t i = markers.size(); i-- > 0;) {
            float d = std::hypot(io.MousePos.x - mk_at[i].x, io.MousePos.y - mk_at[i].y);

            if (d <= pick_radius(markers[i]) && d < best - 0.5f) {
                best = d;
                r.hover_marker = markers[i].id;
            }
        }
        if (r.hover_marker < 0 && o.bases_pickable) {
            for (int i = 0; i < FKM_BASES; i++) {
                if (base_at[i].x > -1e8f && std::hypot(io.MousePos.x - base_at[i].x, io.MousePos.y - base_at[i].y) <= ui::px(9.0f)) {
                    r.hover_base = i;
                }
            }
        }
    }
    r.hovered = hovered;

    /* ---- mouse ---- */
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        st.press_pos = io.MousePos;
        st.moved = false;
        st.press_marker = r.hover_marker;
        st.press_base = r.hover_base;
        st.drag_id = -1;
        st.panning = false;
        st.tool_down = false;
        if (r.hover_marker >= 0) {
            for (const Marker& m : markers) {
                if (m.id == r.hover_marker && m.draggable) {
                    st.drag_id = m.id;
                    st.grab_dx = m.x - r.mx;
                    st.grab_dz = m.z - r.mz;
                }
            }
        } else if (r.hover_base < 0 && o.left == LeftGround::Tool) {
            st.tool_down = true;
            r.tool_pressed = true;
        } else if (r.hover_base < 0 && o.left == LeftGround::Pan) {
            st.panning = true;
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (r.hover_marker >= 0) {
                r.double_clicked_marker = r.hover_marker;
            } else if (r.hover_base < 0 && o.left == LeftGround::Pan) {
                fit_to(st, size);
            }
        }
    }
    if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (std::hypot(io.MousePos.x - st.press_pos.x, io.MousePos.y - st.press_pos.y) > ui::px(3.0f)) {
            if (!st.moved && st.drag_id >= 0) {
                r.drag_started = true;
            }
            st.moved = true;
        }
        if (st.drag_id >= 0 && st.moved) {
            float x = r.mx + st.grab_dx, z = r.mz + st.grab_dz, rad = 0;

            for (const Marker& m : markers) {
                if (m.id == st.drag_id) {
                    rad = m.radius;
                }
            }
            if (o.snap > 0) {
                x = std::round(x / o.snap) * o.snap;
                z = std::round(z / o.snap) * o.snap;
            }
            if (o.clamp_to_unit_limit) {
                float lim = std::max(0.0f, FKM_UNIT_LIMIT - rad);

                x = std::clamp(x, -lim, lim);
                z = std::clamp(z, -lim, lim);
            }
            r.dragging = st.drag_id;
            r.drag_x = x;
            r.drag_z = z;
        } else if (st.panning && st.zoom > 0) {
            st.cx -= io.MouseDelta.x / st.zoom;
            st.cz -= io.MouseDelta.y / st.zoom;
        } else if (st.tool_down) {
            r.tool_held = true;
        }
    }
    if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 1.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0f)) && st.zoom > 0) {
        st.cx -= io.MouseDelta.x / st.zoom;
        st.cz -= io.MouseDelta.y / st.zoom;
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && (st.drag_id >= 0 || st.press_marker >= 0 || st.press_base >= 0 || st.tool_down || st.panning)) {
        if (st.drag_id >= 0 && st.moved) {
            r.drag_ended = true;
            r.dragging = st.drag_id;
            /* the last position the view reported stands: report it again so the caller can commit it */
            for (const Marker& m : markers) {
                if (m.id == st.drag_id) {
                    r.drag_x = m.x;
                    r.drag_z = m.z;
                }
            }
        } else if (!st.moved && st.press_marker >= 0) {
            r.clicked_marker = st.press_marker;
        } else if (!st.moved && st.press_base >= 0) {
            r.clicked_base = st.press_base;
        } else if (!st.moved && hovered) {
            r.clicked_ground = true;
        }
        if (st.tool_down) {
            r.tool_released = true;
        }
        st.drag_id = -1;
        st.press_marker = st.press_base = -1;
        st.panning = st.tool_down = false;
    }

    /* ---- tooltip ---- */
    if (hovered && r.dragging < 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        for (const Marker& m : markers) {
            if (m.id == r.hover_marker && !m.tooltip.empty()) {
                ui::tooltip(m.tooltip.c_str());
            }
        }
    }
    return r;
}

std::string hover_text(const Result& r, const FkmStage* s)
{
    char buf[200];
    std::string out;

    if (!r.hovered) {
        return out;
    }
    std::snprintf(buf, sizeof buf, "x %.0f, z %.0f", r.mx, r.mz);
    out = buf;
    if (r.cell_id >= 0 && s != nullptr) {
        char d[96];

        fkm_cell_describe(r.cell_id, d, sizeof d);
        std::snprintf(buf, sizeof buf, " \xC2\xB7 cell %d, %d \xC2\xB7 %s \xC2\xB7 height %.1f", r.cell_x, r.cell_z, d, fkm_height_at(s, r.mx, r.mz));
        out += buf;
    } else if (std::fabs(r.mx) >= FKM_HALF || std::fabs(r.mz) >= FKM_HALF) {
        out += " \xC2\xB7 outside the map";
    }
    return out;
}

void legend(const FkmStage* s)
{
    bool used[FKM_KIND_COUNT] = {};

    if (s == nullptr || !s->has_terrain) {
        return;
    }
    for (int i = 0; i < FKM_CELLS * FKM_CELLS; i++) {
        used[fkm_kind_of(s->cell[i])] = true;
    }
    ui::FontScope fs(ui::Font::Caption);
    float sw = ui::px(10.0f);
    bool first = true;

    for (int k = 0; k < FKM_KIND_COUNT; k++) {
        if (!used[k]) {
            continue;
        }
        if (!first) {
            ImGui::SameLine(0, ui::px(12.0f));
        }
        first = false;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float th = ImGui::GetTextLineHeight();

        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + (th - sw) * 0.5f), ImVec2(p.x + sw, p.y + (th + sw) * 0.5f), kind_color((FkmKind)k), ui::px(2.0f));
        ImGui::GetWindowDrawList()->AddRect(ImVec2(p.x, p.y + (th - sw) * 0.5f), ImVec2(p.x + sw, p.y + (th + sw) * 0.5f), ui::pal().line, ui::px(2.0f));
        ImGui::Dummy(ImVec2(sw, th));
        ImGui::SameLine(0, ui::px(4.0f));
        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", fkm_kind_name((FkmKind)k));
    }
}

} // namespace tk::mapview

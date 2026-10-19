/*
 * The Falsebound Kingdom Toolkit: a model in the viewport (tk_modelpane.h). The camera, light, animation and view controls
 * moved here from the former fk_modelview panel (mv_main.cpp), unchanged in behaviour; drawn as property sheets of the design
 * system (tk_ui.h). And the layout pieces the three 3D tabs share.
 */
#include "tk_modelpane.h"
#include "tk_ui.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace tk {

ModelPane::ModelPane()
{
    view.fov_deg = 40.0f;
    view.lighting = 1;
    view.grid = 1;
    view.show_xlu = 1;
    view.light_ambient = 0.55f;
    view.light_diffuse = 0.75f;
    view.light_follows_camera = 1;
    view.light_yaw = -0.6f;
    view.light_pitch = 0.7f;
    view.bg[0] = 0.16f;
    view.bg[1] = 0.17f;
    view.bg[2] = 0.20f;
    view.dist = 300.0f;
    view.pitch = 0.18f;
    view.yaw = 0.55f;
}

ModelPane::~ModelPane()
{
    clear();
}

void ModelPane::clear()
{
    if (model != nullptr) {
        mv_model_free(model);
        model = nullptr;
    }
    anim_set = -1;
    frame = 0;
}

void ModelPane::set_model(MvModel* m)
{
    clear();
    model = m;
    if (m == nullptr) {
        return;
    }
    int lens[MV_MAX_SETS];

    mv_model_anim_lengths(m, lens);
    for (int i = 0; i < MV_MAX_SETS; i++) {
        if (lens[i] > 0) {
            anim_set = i;
            break;
        }
    }
    reset_camera();
}

void ModelPane::reset_camera()
{
    const MvModelInfo* in = model != nullptr ? mv_model_info(model) : nullptr;
    float c[3] = { 0, 0, 0 }, r = 100.0f;

    if (in != nullptr) {
        float dx = in->bmax[0] - in->bmin[0], dy = in->bmax[1] - in->bmin[1], dz = in->bmax[2] - in->bmin[2];

        for (int i = 0; i < 3; i++) {
            c[i] = (in->bmin[i] + in->bmax[i]) * 0.5f;
        }
        r = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
        if (r < 1.0f) {
            r = 100.0f;
        }
    }
    view.target[0] = c[0];
    view.target[1] = c[1];
    view.target[2] = c[2];
    view.dist = r * 2.6f;
    view.yaw = start_yaw;
    view.pitch = start_pitch;
}

namespace {

/* A slider that fills the value column of a property sheet. */
bool prop_slider(const char* label, const char* id, float* v, float lo, float hi, const char* fmt)
{
    ui::prop_label(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::SliderFloat(id, v, lo, hi, fmt);
}

/* An int flag of MvView as a ui::checkbox. */
bool int_check(const char* label, int* v, const char* tip = nullptr)
{
    bool b = *v != 0;
    if (ui::checkbox(label, &b, tip)) {
        *v = b ? 1 : 0;
        return true;
    }
    return false;
}

} // namespace

void ModelPane::info_ui()
{
    if (model == nullptr) {
        return;
    }
    const MvModelInfo* in = mv_model_info(model);
    const MvEntry* e = mv_model_entry(model);

    if (ui::begin_props("##modelinfo", 64)) {
        ui::prop_label("File");
        ui::rich(std::string("`") + e->path + "`" + (std::strstr(e->path, ".MRG") != nullptr ? " record " + std::to_string(e->id) : std::string()));
        ui::prop("Size", "%s", ui::human_size(in->raw_size).c_str());
        ui::prop("Parts", "%d joints, %d meshes, %d textures", in->joints, in->pobjs, in->textures);
        if (in->n_sets > 1 || in->envelope_pobjs || in->shape_pobjs) {
            std::string k = std::to_string(in->n_sets) + " model set" + (in->n_sets == 1 ? "" : "s");
            if (in->envelope_pobjs) {
                k += ", skinned";
            }
            if (in->shape_pobjs) {
                k += ", shape animated";
            }
            ui::prop("Kind", "%s", k.c_str());
        }
        ui::prop("Bounds", "%.0f x %.0f x %.0f", in->bmax[0] - in->bmin[0], in->bmax[1] - in->bmin[1], in->bmax[2] - in->bmin[2]);
        ui::end_props();
    }
}

void ModelPane::anim_ui()
{
    if (model == nullptr) {
        return;
    }
    int lens[MV_MAX_SETS];
    char preview[64];

    mv_model_anim_lengths(model, lens);
    if (anim_set < 0) {
        std::snprintf(preview, sizeof(preview), "Rest pose");
    } else {
        std::snprintf(preview, sizeof(preview), "Set %d, %d frames", anim_set, lens[anim_set]);
    }
    if (!ui::begin_props("##anim", 64)) {
        return;
    }
    ui::prop_label("Set");
    if (ui::begin_combo("##set", preview, ImGui::GetContentRegionAvail().x)) {
        if (ImGui::Selectable("Rest pose", anim_set < 0)) {
            anim_set = -1;
        }
        for (int i = 0; i < MV_MAX_SETS; i++) {
            if (lens[i] > 0) {
                char l[64];

                std::snprintf(l, sizeof(l), "Set %d, %d frames (%.2f s)", i, lens[i], lens[i] / 30.0f);
                if (ImGui::Selectable(l, anim_set == i)) {
                    anim_set = i;
                    frame = 0;
                }
            }
        }
        ImGui::EndCombo();
    }
    if (anim_set >= 0) {
        ui::prop_label("Speed");
        ui::checkbox("Play", &playing, "Play the set at 30 frames per second");
        ImGui::SameLine(0, ui::px(10));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderFloat("##speed", &speed, 0.1f, 2.0f, "%.1fx");
        ui::prop_label("Frame");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderFloat("##frame", &frame, 0.0f, (float)lens[anim_set], "%.1f");
    }
    ui::end_props();
}

void ModelPane::view_ui()
{
    int_check("Lit", &view.lighting);
    ImGui::SameLine(0, ui::px(12));
    int_check("Grid", &view.grid);
    ImGui::SameLine(0, ui::px(12));
    int_check("Translucent", &view.show_xlu, "Draw the translucent pass");
    if (ui::begin_props("##view", 84)) {
        if (view.lighting) {
            prop_slider("Ambient", "##amb", &view.light_ambient, 0.0f, 1.0f, "%.2f");
            prop_slider("Light", "##dif", &view.light_diffuse, 0.0f, 1.0f, "%.2f");
            ui::prop_label("");
            int_check("Light follows the camera", &view.light_follows_camera);
            prop_slider("Light yaw", "##ly", &view.light_yaw, -3.14f, 3.14f, "%.2f");
            prop_slider("Light pitch", "##lp", &view.light_pitch, -1.5f, 1.5f, "%.2f");
        }
        ui::prop_label("Background");
        ImGui::ColorEdit3("##bg", view.bg, ImGuiColorEditFlags_NoInputs);
        prop_slider("Field of view", "##fov", &view.fov_deg, 10.0f, 90.0f, "%.0f");
        ui::prop_label("");
        ui::checkbox("Follow the animation", &follow, "The camera keeps the moving model in the picture");
        ui::end_props();
    }
    if (ui::button("Reset camera")) {
        reset_camera();
    }
    ui::rich("Left drag: orbit. Right or middle drag: pan. Wheel: zoom.", 0, ui::Font::Caption, ui::pal().dim);
}

void ModelPane::camera_input(float x, float y, float w, float h, bool mouse)
{
    ImGuiIO& io = ImGui::GetIO();

    (void)x;
    (void)y;
    (void)w;
    (void)h;
    if (model == nullptr || !mouse) {
        return;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        view.yaw -= io.MouseDelta.x * 0.01f;
        view.pitch = std::max(-1.5f, std::min(1.5f, view.pitch + io.MouseDelta.y * 0.01f));
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        float k = view.dist * 0.0015f;
        float right[3] = { std::cos(view.yaw), 0.0f, -std::sin(view.yaw) };

        view.target[0] -= right[0] * io.MouseDelta.x * k;
        view.target[2] -= right[2] * io.MouseDelta.x * k;
        view.target[1] += io.MouseDelta.y * k;
    }
    if (io.MouseWheel != 0.0f) {
        view.dist = std::max(1.0f, view.dist * std::pow(0.9f, io.MouseWheel));
    }
}

void ModelPane::tick(float dt)
{
    if (model == nullptr) {
        return;
    }
    int lens[MV_MAX_SETS];

    mv_model_anim_lengths(model, lens);
    if (anim_set >= 0 && lens[anim_set] > 0) {
        if (playing) {
            frame += dt * 30.0f * speed;
            if (frame > (float)lens[anim_set]) {
                frame = std::fmod(frame, (float)lens[anim_set]);
            }
        }
        mv_model_pose(model, anim_set, frame);
    } else {
        mv_model_pose(model, -1, 0);
    }
    if (follow && anim_set >= 0) {
        float bmin[3], bmax[3];

        if (mv_model_pose_bounds(model, bmin, bmax)) {
            float dx = bmax[0] - bmin[0], dy = bmax[1] - bmin[1], dz = bmax[2] - bmin[2];
            float r = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
            const MvModelInfo* in = mv_model_info(model);
            float rest = 0.5f * std::sqrt((in->bmax[0] - in->bmin[0]) * (in->bmax[0] - in->bmin[0]) + (in->bmax[1] - in->bmin[1]) * (in->bmax[1] - in->bmin[1]) +
                                          (in->bmax[2] - in->bmin[2]) * (in->bmax[2] - in->bmin[2]));

            r = std::max(r, rest * 0.6f); /* the joints are a loose box: never closer than 60% of the rest pose's size */
            for (int k = 0; k < 3; k++) {
                view.target[k] = (bmin[k] + bmax[k]) * 0.5f;
            }
            view.dist = std::max(1.0f, r * 2.6f);
        }
    }
}

void ModelPane::render(int x, int y, int w, int h)
{
    view.vp_x = x;
    view.vp_y = y;
    view.vp_w = w;
    view.vp_h = h;
    mv_model_draw(model, &view);
}

/* ---- the 3D tabs' layout -------------------------------------------------------------------------------------------------------- */

void view_hole(Context& ctx, const char* id, ImVec2 size, ViewHole& vh)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = std::max(4.0f, std::round(size.x)), h = std::max(4.0f, std::round(size.y));
    float x0 = std::round(p.x), y0 = std::round(p.y);

    ImGui::SetCursorScreenPos(ImVec2(x0, y0));
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::PopItemFlag();
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    vh.hovered = ImGui::IsItemHovered();
    vh.active = ImGui::IsItemActive();
    /* the viewport inside a 1 px border in the line colour */
    vh.x = x0 + 1;
    vh.y = y0 + 1;
    vh.w = w - 2;
    vh.h = h - 2;
    ImGui::GetWindowDrawList()->AddRect(ImVec2(x0 + 0.5f, y0 + 0.5f), ImVec2(x0 + w - 0.5f, y0 + h - 0.5f), ui::pal().line, 0.0f, 0, 1.0f);
    ctx.place_viewport(vh.x, vh.y, vh.w, vh.h);
}

namespace {

/* "042 (0x2A)  Name" -> "0x2A", "Name"; "7  Name" -> "7", "Name"; anything else -> "", label. */
void split_label(const char* label, std::string& id, std::string& name)
{
    const char* dd = std::strstr(label, "  ");
    id.clear();
    name = label;
    if (dd == nullptr || !std::isdigit((unsigned char)label[0])) {
        return;
    }
    std::string head(label, (size_t)(dd - label));
    const char* hex = std::strstr(head.c_str(), "(0x");
    if (hex != nullptr) {
        id = std::string(hex + 1, std::strcspn(hex + 1, ")"));
    } else {
        id = head;
    }
    name = dd + 2;
}

bool passes(const MvEntry& e, int group, const std::string& f, int kind)
{
    if (e.group != group || (kind >= 0 && e.kind != kind)) {
        return false;
    }
    if (f.empty()) {
        return true;
    }
    std::string l = e.label;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return l.find(f) != std::string::npos;
}

} // namespace

int catalog_count(const MvCatalog* cat, int group, const std::string& f, int kind)
{
    int n = 0;
    for (int i = 0; cat != nullptr && i < cat->n; i++) {
        n += passes(cat->e[i], group, f, kind) ? 1 : 0;
    }
    return n;
}

int catalog_list(const char* id, const MvCatalog* cat, int group, const std::string& f, int selected, int scroll_to, ImVec2 size, bool double_click,
                 int kind)
{
    int clicked = -1;

    if (cat == nullptr) {
        return -1;
    }
    std::vector<int> rows;
    bool any_id = false;
    for (int i = 0; i < cat->n; i++) {
        if (passes(cat->e[i], group, f, kind)) {
            rows.push_back(i);
            any_id = any_id || std::isdigit((unsigned char)cat->e[i].label[0]);
        }
    }
    ImGui::PushID(id);
    if (ui::begin_well("##well", size)) {
        if (rows.empty()) {
            ui::empty_state("Nothing matches", "Clear the filter to see the whole list.");
        } else if (ui::begin_table("##t", any_id ? 2 : 1, ImGuiTableFlags_SizingStretchProp, ImVec2(0, -1))) {
            ImGui::TableSetupScrollFreeze(0, 0); /* no header row: nothing stays at the top */
            if (any_id) {
                ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, ui::px(48));
            }
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);
            const float row_h = ImGui::GetTextLineHeightWithSpacing();
            if (scroll_to >= 0) {
                for (size_t k = 0; k < rows.size(); k++) {
                    if (rows[k] == scroll_to) {
                        ImGui::SetScrollY(std::max(0.0f, (float)k * row_h - ImGui::GetWindowHeight() * 0.4f));
                    }
                }
            }
            ImGuiListClipper clip;
            clip.Begin((int)rows.size());
            while (clip.Step()) {
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) {
                    int i = rows[(size_t)k];
                    std::string sid, name;
                    split_label(cat->e[i].label, sid, name);
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::PushID(i);
                    bool hit = ImGui::Selectable("##row", i == selected,
                                                 ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap |
                                                     (double_click ? ImGuiSelectableFlags_AllowDoubleClick : 0));
                    if (hit && (!double_click || ImGui::IsMouseDoubleClicked(0))) {
                        clicked = i;
                    }
                    ImGui::SameLine(0, 0);
                    if (any_id) {
                        ImGui::PushFont(ui::font(ui::Font::Mono));
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ImGui::TextColored(ui::v4(ui::pal().dim), "%s", sid.c_str());
                        ImGui::PopFont();
                        ImGui::TableSetColumnIndex(1);
                    }
                    ImGui::TextUnformatted(name.empty() ? (sid.empty() ? cat->e[i].label : "(no name)") : name.c_str());
                    ImGui::PopID();
                }
            }
            ui::end_table();
        }
    }
    ui::end_well();
    ImGui::PopID();
    return clicked;
}

bool begin_fold(const char* title, bool* open, const char* sub)
{
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.header = [open]() {
        if (ui::icon_button("##fold", *open ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, *open ? "Hide" : "Show", true, ui::Button_Ghost | ui::Button_Small)) {
            *open = !*open;
        }
    };
    bool vis = ui::begin_frame(title, fo);
    return vis && *open;
}

void end_fold()
{
    ui::end_frame();
}

void MouseScript::step()
{
    if (!q.empty()) {
        q.front()();
        q.pop_front();
    }
}

void MouseScript::drag(ImVec2 from, ImVec2 to, int button, int steps)
{
    q.push_back([from]() { ImGui::GetIO().AddMousePosEvent(from.x, from.y); });
    q.push_back([button]() { ImGui::GetIO().AddMouseButtonEvent(button, true); });
    for (int k = 1; k <= steps; k++) {
        float t = (float)k / (float)steps;
        ImVec2 p(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
        q.push_back([p]() { ImGui::GetIO().AddMousePosEvent(p.x, p.y); });
    }
    q.push_back([button]() { ImGui::GetIO().AddMouseButtonEvent(button, false); });
    q.push_back([]() { ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); });
}

void MouseScript::click(ImVec2 at, int button)
{
    q.push_back([at]() { ImGui::GetIO().AddMousePosEvent(at.x, at.y); });
    q.push_back([]() {});
    q.push_back([button]() { ImGui::GetIO().AddMouseButtonEvent(button, true); });
    q.push_back([button]() { ImGui::GetIO().AddMouseButtonEvent(button, false); });
    q.push_back([]() {});
    q.push_back([]() { ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); });
}

void MouseScript::wheel(ImVec2 at, float amount)
{
    q.push_back([at]() { ImGui::GetIO().AddMousePosEvent(at.x, at.y); });
    q.push_back([]() {});
    q.push_back([amount]() { ImGui::GetIO().AddMouseWheelEvent(0.0f, amount); });
    q.push_back([]() {});
    q.push_back([]() { ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); });
}

} // namespace tk

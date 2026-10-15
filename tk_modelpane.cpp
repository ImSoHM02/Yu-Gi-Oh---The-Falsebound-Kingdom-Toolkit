/*
 * The Falsebound Kingdom Toolkit: a model in the viewport (tk_modelpane.h). The camera, light, animation and view controls
 * moved here from the former fk_modelview panel (mv_main.cpp), unchanged in behaviour.
 */
#include "tk_modelpane.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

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

void ModelPane::info_ui()
{
    if (model == nullptr) {
        return;
    }
    const MvModelInfo* in = mv_model_info(model);

    ImGui::Text("%s", mv_model_entry(model)->label);
    ImGui::TextDisabled("%u bytes, %d model set(s), %d joints, %d meshes, %d textures%s%s", in->raw_size, in->n_sets, in->joints, in->pobjs, in->textures,
                        in->envelope_pobjs ? ", skinned" : "", in->shape_pobjs ? ", shape animated" : "");
    ImGui::TextDisabled("bounds %.0f x %.0f x %.0f", in->bmax[0] - in->bmin[0], in->bmax[1] - in->bmin[1], in->bmax[2] - in->bmin[2]);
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
        std::snprintf(preview, sizeof(preview), "rest pose");
    } else {
        std::snprintf(preview, sizeof(preview), "set %d (%d frames)", anim_set, lens[anim_set]);
    }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##set", preview)) {
        if (ImGui::Selectable("rest pose", anim_set < 0)) {
            anim_set = -1;
        }
        for (int i = 0; i < MV_MAX_SETS; i++) {
            if (lens[i] > 0) {
                char l[64];

                std::snprintf(l, sizeof(l), "set %d (%d frames, %.2f s)", i, lens[i], lens[i] / 30.0f);
                if (ImGui::Selectable(l, anim_set == i)) {
                    anim_set = i;
                    frame = 0;
                }
            }
        }
        ImGui::EndCombo();
    }
    if (anim_set >= 0) {
        ImGui::Checkbox("Play", &playing);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        ImGui::SliderFloat("speed", &speed, 0.1f, 2.0f, "%.1fx");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##frame", &frame, 0.0f, (float)lens[anim_set], "frame %.1f");
    }
}

void ModelPane::view_ui()
{
    ImGui::Checkbox("Lit", (bool*)&view.lighting);
    ImGui::SameLine();
    ImGui::Checkbox("Grid", (bool*)&view.grid);
    ImGui::SameLine();
    ImGui::Checkbox("Translucent", (bool*)&view.show_xlu);
    if (view.lighting) {
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##amb", &view.light_ambient, 0.0f, 1.0f, "ambient %.2f");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##dif", &view.light_diffuse, 0.0f, 1.0f, "light %.2f");
        ImGui::Checkbox("Light follows the camera", (bool*)&view.light_follows_camera);
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##ly", &view.light_yaw, -3.14f, 3.14f, "light yaw %.2f");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##lp", &view.light_pitch, -1.5f, 1.5f, "light pitch %.2f");
    }
    ImGui::ColorEdit3("Background", view.bg, ImGuiColorEditFlags_NoInputs);
    ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##fov", &view.fov_deg, 10.0f, 90.0f, "field of view %.0f");
    ImGui::Checkbox("Follow the animation", &follow);
    if (ImGui::Button("Reset camera")) {
        reset_camera();
    }
    ImGui::TextDisabled("Left drag: orbit. Right or middle drag: pan. Wheel: zoom.");
}

void ModelPane::camera_input(float x, float y, float w, float h)
{
    ImGuiIO& io = ImGui::GetIO();

    if (model == nullptr || io.WantCaptureMouse || io.MousePos.x < x || io.MousePos.y < y || io.MousePos.x >= x + w || io.MousePos.y >= y + h) {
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

} // namespace tk

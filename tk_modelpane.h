/*
 * The Falsebound Kingdom Toolkit: a model shown in the viewport (the Model Viewer tab and the Import tab's preview). Owns one
 * MvModel, the orbit camera and light (MvView), the animation state, and the panel sections for them. Main thread only, and
 * never while Context::engine_busy() (it calls HSD).
 */
#ifndef TK_MODELPANE_H
#define TK_MODELPANE_H

#include "mv_core.h"

namespace tk {

struct ModelPane {
    MvModel* model = nullptr; /* owned */
    MvView view{};
    int anim_set = -1;
    float frame = 0;
    bool playing = true;
    float speed = 1.0f;
    bool follow = false;
    float start_yaw = 0.55f, start_pitch = 0.18f;

    ModelPane();
    ~ModelPane();
    ModelPane(const ModelPane&) = delete;
    ModelPane& operator=(const ModelPane&) = delete;

    /* Takes over `m` (frees the previous model), picks the first animation set and frames the camera. */
    void set_model(MvModel* m);
    void clear();
    void reset_camera();

    /* Panel sections. */
    void info_ui();
    void anim_ui();
    void view_ui();

    /* Mouse orbit/pan/zoom when the mouse is over the viewport rectangle (window pixels) and not over an ImGui window. */
    void camera_input(float x, float y, float w, float h);
    /* Advances the animation by dt seconds and poses the model (HSD). */
    void tick(float dt);
    /* Draws the model (or only the grid) into the viewport, framebuffer pixels. */
    void render(int x, int y, int w, int h);
};

} // namespace tk

#endif

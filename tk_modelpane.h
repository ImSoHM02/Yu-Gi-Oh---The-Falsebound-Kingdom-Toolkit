/*
 * The Falsebound Kingdom Toolkit: a model shown in the viewport (the Model Viewer tab and the Import tab's preview). Owns one
 * MvModel, the orbit camera and light (MvView), the animation state, and the property-sheet sections for them. Main thread only,
 * and never while Context::engine_busy() (it calls HSD).
 *
 * Also the layout pieces the three 3D tabs (Model Viewer, Scene, Import) share: the view's hole in a full_body() tab, a catalogue
 * list in a well, a titled frame that folds, and a mouse script for test hooks that drag in the view through ImGui's input queue.
 */
#ifndef TK_MODELPANE_H
#define TK_MODELPANE_H

#include "mv_core.h"
#include "tk_tab.h"

#include <imgui.h>

#include <deque>
#include <functional>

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

    /* Property-sheet content for the tabs' frames (call inside a ui::begin_frame). */
    void info_ui();
    void anim_ui();
    void view_ui();

    /* Mouse orbit/pan/zoom while `mouse` (the view's hole is hovered or held, ViewHole::mouse) and the pointer is over the viewport
     * rectangle (window pixels), or a drag that started there goes on. */
    void camera_input(float x, float y, float w, float h, bool mouse);
    /* Advances the animation by dt seconds and poses the model (HSD). */
    void tick(float dt);
    /* Draws the model (or only the grid) into the viewport, framebuffer pixels. */
    void render(int x, int y, int w, int h);
};

/* ---- the 3D tabs' layout -------------------------------------------------------------------------------------------------------- */

/* The view's hole in a full_body() tab: `size` at the cursor becomes the viewport (Context::place_viewport, inside a 1 px border).
 * The body window would own the mouse over it, so an invisible item takes it instead: `hovered` / `active` say whether the mouse is
 * the view's (the wheel then zooms instead of scrolling). */
struct ViewHole {
    float x = 0, y = 0, w = 0, h = 0; /* the viewport, window pixels */
    bool hovered = false, active = false;
    bool mouse() const { return hovered || active; }
};
void view_hole(Context& ctx, const char* id, ImVec2 size, ViewHole& vh);

/* The models of one catalogue group in a well that fills `size` (0: the rest): an id column (monospace) and the name. `lower_filter`
 * narrows by the label. Returns the entry index clicked (double-clicked when `double_click`), or -1. scroll_to: an entry to scroll
 * to this frame (-1 none). Entries of `kind` only (-1: any). */
int catalog_list(const char* id, const MvCatalog* cat, int group, const std::string& lower_filter, int selected, int scroll_to, ImVec2 size,
                 bool double_click = false, int kind = -1);
/* How many entries of the group pass the filter. */
int catalog_count(const MvCatalog* cat, int group, const std::string& lower_filter, int kind = -1);

/* A titled frame whose content folds away: a chevron on its border shows or hides it (`open` is the caller's). Returns true when the
 * content is to be drawn; call end_fold either way. */
bool begin_fold(const char* title, bool* open, const char* sub = nullptr);
void end_fold();

/* Test hooks: real mouse events through ImGui's input queue, one per frame (the tab calls step() from Tab::frame and is not idle()
 * while busy()). */
struct MouseScript {
    std::deque<std::function<void()>> q;
    bool busy() const { return !q.empty(); }
    void step();
    void drag(ImVec2 from, ImVec2 to, int button, int steps = 8);
    void click(ImVec2 at, int button = 0);
    void wheel(ImVec2 at, float amount);
};

} // namespace tk

#endif

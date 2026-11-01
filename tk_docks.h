/*
 * The Falsebound Kingdom Toolkit: the editor layout of the place tabs (New arenas, Stages): a view with three docks. Built only from
 * tk_ui.h components and ui::pal() colours; README.md "The 3D editor" shows where things sit.
 *
 *   +---------------------------------------------------------------------------------------------+
 *   | [<] view bar: the tab's own clusters ...................................  Checks summary [v] [>] |
 *   +-------------+-----------------------------------------------------------+-------------------+
 *   | Scene       | the view (3D or map)                                      | Inspector         |
 *   | (left dock) |                                                           | Tool|Selected|... |
 *   |             +-----------------------------------------------------------+                   |
 *   |             | [v] Assets   meters ...                                   |                   |
 *   |             | the tray's content (the asset browser)                    |                   |
 *   +-------------+-----------------------------------------------------------+-------------------+
 *
 * - The view bar runs across the top of all three (its fold buttons stand over their docks); the docks fill the height under it.
 * - Each dock has a splitter (sizes in CSS pixels, so a text size keeps the proportions) and folds to a thin rail (24 px; the tray to
 *   its one top line) with a ghost chevron; a click on the rail, its fold button at the end of the view bar or its key opens it again.
 * - Keys: `[` the left dock, `]` the right dock, `\` the tray, when no text field has the keyboard focus and no popup is open.
 * - Narrow windows: when the view would get narrower than 560 px or shorter than 360 px, the docks fold themselves (the left dock, then
 *   the tray, then the right dock). A dock the user opens stays open until the window size changes again.
 * - The view bar's right end holds the Checks summary ("No problems", "5 warnings", "2 errors" with their icons); a click opens the
 *   list of every problem with a "Go to" per row (Docks::on_goto). When the bar is narrow the tab's clusters drop their captions first
 *   (the editor's own rule), then the summary shortens to its icon and count; it is never dropped. The folded right rail shows the
 *   error (or warning) count in the badge look.
 * - The right dock is the Inspector: one segmented control at its top switches its pages (Tool, Selected, Arena or Stage);
 *   follow_picks switches to Selected when the user picks something in the view or the outliner.
 * - The tray's top line holds its meters in one line (dim, amber at a limit); it stays when the tray is folded.
 *
 * Use (every frame, in Tab::draw_panel):
 *     docks.begin(problems);
 *     if (docks.left_begin()) { ...the Scene frames... }  docks.left_end();
 *     docks.bar([&](float w) { ...the view's clusters... }, "No problems");
 *     ...draw the view at docks.view_pos(), docks.view_size()...
 *     if (docks.tray_begin(meters)) { ...the browser... }  docks.tray_end();
 *     if (docks.right_begin()) { ...the page docks.page... }  docks.right_end();
 *     docks.end();
 */
#ifndef TK_DOCKS_H
#define TK_DOCKS_H

#include "tk_ui.h"

#include <functional>
#include <string>
#include <vector>

namespace tk::ui {

/* A line of the Checks list. */
struct Problem {
    Status level = Status::Warn; /* Error or Warn */
    std::string text;
    bool can_go = false;         /* "Go to" is offered: the tab knows the problem's place */
};

/* A meter of the tray's top line. */
struct Meter {
    std::string text;            /* "Props 12 of 512" */
    float frac = 0;              /* 0..1 */
    bool limit = false;          /* at or past its limit: amber */
    std::string tip;
};

class Docks {
public:
    enum Part { Left = 0, Right = 1, Tray = 2, PartCount = 3 };

    /* id: the tab's ("arenas"), part of the panels' names (`##arenas_insp` scrolls the Inspector's page); titles of the three docks;
     * default sizes in CSS pixels */
    Docks(const char* id, const char* left_title, const char* right_title, const char* tray_title, float left_css = 300, float right_css = 340,
          float tray_css = 240, bool tray_open = true);

    /* ---- settings: the tab keeps the text under its own key (sizes and folded states), loads it once and saves it when take_dirty ---- */
    void load(const std::string& text);
    std::string save() const;
    bool take_dirty();

    /* ---- the frame ---- */
    void begin(const std::vector<Problem>& problems); /* takes the content region left in the window */
    bool left_begin();
    void left_end();
    /* the view bar: the left fold button, middle(width) in a child of that width, the Checks summary, the tray's and the right dock's
     * fold buttons; ok_text is the popup's line when there is no problem; middle_natural: the middle's width without its captions (the
     * summary shortens when the middle would get less) */
    void bar(const std::function<void(float)>& middle, const char* ok_text, float middle_natural = 0);
    ImVec2 view_pos() const { return view_pos_; }
    ImVec2 view_size() const { return view_size_; }
    bool tray_begin(const std::vector<Meter>& meters);
    void tray_end();
    bool right_begin();
    void right_end();
    void end();

    /* ---- the Inspector ---- */
    const char* const* page_labels = nullptr; /* Tool, Selected, Arena (or Stage) */
    int page_count = 0;
    int page = 0;
    enum { PageTool = 0, PageSelected = 1, PagePlace = 2 };
    /* a counter the editor bumps on every pick in the view or the outliner: a change switches to Selected */
    void follow_picks(unsigned counter);

    /* "Go to" of the Checks popup (and the test hook goto:<n>): the index into the problems given to begin */
    std::function<void(int)> on_goto;

    /* ---- state ---- */
    bool open(Part p) const { return open_[p]; }
    void set_open(Part p, bool v); /* as the user's click: remembered */
    bool popup_open() const { return popup_open_; }
    bool busy() const { return key_stage_ != 0; }
    const std::vector<Problem>& problems() const { return problems_; }
    int errors() const;
    int warnings() const;

    /* Test hooks (the tab passes them without its prefix): dock:<left|right|tray|all>=1|0, dockkey:<[|]|\|left|right|tray> (the key
     * through ImGui's input queue), docksize:<left|right|tray>=<css px>, page:<tool|selected|arena|stage|0-2>, checks:1|0 (the popup),
     * goto:<n>, gototext:<text> (the first problem holding it), docklog, and the checks expectdock:<part>=1|0, expectpage:<name>, expectchecks:<errors>,<warnings>,
     * expectproblem:<n>=<text>, expectgo:<n>=1|0, expectpopup:1|0.
     * Returns 0 for another verb, 1 done, -1 failed (msg says why), 2 done with msg to log. */
    int test_action(const std::string& verb, const std::string& arg, std::string& msg);

private:
    std::string id_;
    const char* title_[PartCount];
    float css_[PartCount];
    float def_css_[PartCount];
    bool want_[PartCount] = { true, true, true }; /* the user's choice (saved) */
    bool open_[PartCount] = { true, true, true }; /* shown now (the choice, minus what a small window folded) */
    bool dirty_ = false;
    ImVec2 last_size_{ -1, -1 };
    /* this frame's geometry */
    ImVec2 o_{ 0, 0 }, s_{ 0, 0 };
    float lw_ = 0, rw_ = 0, th_ = 0, mid_x0_ = 0, mid_w_ = 0, view_h_ = 0, bar_h_ = 0;
    float by_ = 0, bh_ = 0; /* the docks' top (under the view bar) and height */
    ImVec2 view_pos_{ 0, 0 }, view_size_{ 0, 0 };
    std::vector<Problem> problems_;
    bool popup_open_ = false, popup_req_ = false, popup_close_ = false;
    unsigned picks_ = 0;
    bool picks_init_ = false;
    int key_stage_ = 0;
    int key_ = 0; /* ImGuiKey */

    void layout(bool fold_now);
    float px_size(Part p) const;
    void toggle(Part p);
    void rail(Part p);
    void fold_button(Part p);
    void summary(bool compact);
    void checks_popup(const char* ok_text);
    void meters_line(const std::vector<Meter>& meters, float x0, float x1, float y, float h);
    std::string summary_text(bool compact) const;
    std::string key_name(Part p) const;
};

} // namespace tk::ui

#endif

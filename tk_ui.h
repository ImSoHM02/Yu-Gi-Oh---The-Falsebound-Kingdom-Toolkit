/*
 * The Falsebound Kingdom Toolkit: the design system ("Property Sheet"). Every tab draws with these tokens and components so the
 * whole program reads as one tool. tk_ui.cpp holds the implementation; README.md "Look and layout" shows the screens.
 *
 * ---- Tokens ------------------------------------------------------------------------------------------------------------------
 * Two themes (View > Theme, setting `ui_theme` = dark | light), read through ui::pal():
 *   bg        window ground: menu bar, tab strip, status bar          dark #1F1E1C   light #E4E5E8
 *   panel     the body of a tab, frame and tab backgrounds            dark #272624   light #F2F3F5
 *   well      recessed lists, tables, editors, inputs, buttons        dark #171615   light #FFFFFF
 *   line      frame, well, button and input borders                   dark #45423D   light #B4BAC2
 *   line2     hairlines: row separators, the menu bar's lower edge    dark #34322F   light #DFE2E6
 *   text      body text                                               dark #E9E7E3   light #1B1D21
 *   dim       captions, hints, labels of property sheets              dark #A8A49D   light #515862
 *   link      links, labels and jump targets in editors               dark #7DADFF   light #1F5BC2
 *   accent    the one primary button per tab, selection marks, focus  dark #2F67D0   light #2563C9   (text on it: on_accent)
 *   warn      warnings only (amber)                                   dark #EBB04F   light #855508
 *   err       errors and scope-wide destructive buttons (outline)     dark #F27D73   light #AD2828
 *   ok        success                                                 dark #6CC892   light #1D6E40
 *   sel       selected rows, the "on" segment                         dark #2C3D5C   light #D3E2FA
 *   change    "changed / edited" only (teal)                          dark #5CC2BD   light #0F7A75
 *   warn_ground, err_ground   banner grounds; change_tint: an edited table cell
 *   ref, str, comment, cur_line   ids and references (the Bytes view), strings, comments, the caret's line in the code editors
 *   cmd, flow, directive, key, num, named   the code editors' syntax colours (script/code_edit.h sted::Cls; one class, one colour):
 *             commands                                                 dark #B4A7E8   light #5B4BA8   (violet)
 *             flow control (conditions, jumps, calls, ends, waits)     dark #E39CC8   light #9C2F78   (rose, bold)
 *             directives (.header, .script)                            the text colour, bold
 *             argument keys (`key=`), quieter than their values        dark #8E9BB3   light #5F5A55   (slate / warm grey)
 *             numbers (decimal and hex)                                dark #DBAC98   light #8C5A50   (clay)
 *             named values (enum words, next/return, quoted names)     dark #86C3E6   light #0E6A8C   (sky)
 *           labels take link, strings str, comments comment. Muted hues away from the meaning colours: a syntax colour never reads
 *           as a warning, an error, a change, success or the accent; problems stay squiggles and changes gutter bars.
 *   hover, press, accent_hover, accent_press   interaction states derived from the above
 * Colour rules: amber = warnings only; teal = changed only; the accent only on the one primary action, selection and focus; a red
 * outline only on scope-wide destructive actions (Revert file, Revert all, Clear list); every status carries an icon as well as colour.
 *
 * ---- Type ------------------------------------------------------------------------------------------------------------------
 * UI face Segoe UI (Windows fonts folder; the embedded Noto Sans when it is missing), code face Cascadia Mono (bundled next to the
 * program in fonts/, with its OFL licence). Sizes are CSS pixels as on the design boards, times the UI scale (View > Text size,
 * setting `ui_text_size`, percent). ui::Font roles:
 *   Body 13 regular, BodyBold 13 semibold, Caption 12 (captions and hints), CaptionBold 12 semibold, FrameTitle 12.5 semibold,
 *   Title 18 semibold (the start screen), Mono 12.5, MonoBold 12.5 bold (editor directives), MonoCaption 12.
 * Monospace only for file names, ids, hex values, offsets, bytes and code. ui::FontScope pushes a role for a block.
 *
 * ---- Components ------------------------------------------------------------------------------------------------------------
 *   begin_frame / end_frame    titled frame: flat 1px rounded border, the title cut into the top border, a dim data-only subtitle,
 *                              optional controls on the border at the right (FrameOpts::header). Sizes: auto height (0), fixed
 *                              (> 0) or "fill the rest minus N" (< 0).
 *   begin_well / end_well      recessed area (well colour and a 1px border) for lists, tables and editors.
 *   begin_table / table_headers / selectable_row / end_table   well tables: header row in the panel colour, hairline rows.
 *   begin_props / prop / prop_rich / prop_label / prop_heading / end_props   property sheet: right-aligned dim labels, values.
 *   toolbar_cluster / toolbar_right / primary_slot   the tab toolbar row (the app opens and closes it around Tab::toolbar).
 *   button / icon_button / split_button / checkbox / segmented / link   controls with hover, active, focus and disabled states.
 *   status(Status, text)       icon plus coloured semibold text, no pill.
 *   icon / draw_icon           the stroke icons (check, warning, info, error, superseded, chevrons in four directions, undo, redo,
 *                              search, close).
 *   rich(markup)               wrapped text with **bold**, `mono` and ~~dim~~ runs (status bar, report lines, values).
 *   edited_bar / edited_cell / was   the edited markers: a teal gutter bar, a teal-tinted table cell with a corner mark, "was N".
 *   banner                     a warning (or error) line in a frame: icon, bold title, then the sentence. Text only.
 *   empty_state                a block that teaches what to do when a list is empty.
 *   splitter / splitter_h      a draggable divider between a side list and the main area (or above a bottom panel).
 *   badge                      a count in the Patch badge's look (the folded Inspector's problem count).
 *   text_fit / fit             text cut with an ellipsis to its cell, the full text in a tooltip (every list and table cell that
 *                              can overflow uses it; fit(.., words) cuts sentences at a word).
 *   slider_float / slider_int  a thin track with a round grab and the value in a field beside it (never under the grab).
 *   drag_float / drag_floatn   drag fields (Scene's positions and turns).
 * Keyboard: Tab / Shift+Tab and the arrow keys move a visible focus ring (the accent) over every control; Space or Enter presses.
 */
#ifndef TK_UI_H
#define TK_UI_H

#include <imgui.h>

#include <functional>
#include <string>

/* The ellipsis of labels that open a dialog or a menu ("Open disc image…"), as UTF-8. */
#define TK_ELLIPSIS "\xE2\x80\xA6"

namespace tk::ui {

/* ---- tokens ---------------------------------------------------------------------------------------------------------------- */

enum class Theme { Dark, Light };

struct Palette {
    ImU32 bg, panel, well, line, line2, text, dim, link, accent, on_accent, on_accent_dim, warn, err, ok, sel, change;
    ImU32 warn_ground, err_ground, change_tint;
    ImU32 ref, str, comment, cur_line;
    ImU32 cmd, flow, directive, key, num, named; /* code syntax colours */
    ImU32 hover, press, accent_hover, accent_press, row_hover;
};

const Palette& pal();
Theme theme();
void set_theme(Theme t); /* applies the ImGuiStyle colours at once */
ImVec4 v4(ImU32 c);
ImU32 mix(ImU32 a, ImU32 b, float t); /* a..b */
ImU32 with_alpha(ImU32 c, float a);

/* ---- scale and fonts ------------------------------------------------------------------------------------------------------- */

/* CSS pixels of the boards -> ImGui pixels at the current UI scale. */
float px(float css);
float scale();       /* the UI scale (View > Text size), 1 = 100 % */
void set_scale(float s); /* fonts are rebuilt before the next frame */

enum class Font { Body, BodyBold, Caption, CaptionBold, FrameTitle, Title, Mono, MonoBold, MonoCaption, Count };
ImFont* font(Font f);

struct FontScope {
    explicit FontScope(Font f) { ImGui::PushFont(font(f)); }
    ~FontScope() { ImGui::PopFont(); }
    FontScope(const FontScope&) = delete;
    FontScope& operator=(const FontScope&) = delete;
};

/* Called by the app: init once after the ImGui context exists (exe_dir: where fonts/ is), before_frame before every NewFrame
 * (rebuilds the fonts when the scale or the display density changed). */
void init(const std::string& exe_dir);
void before_frame();
const char* ui_face_name();   /* "Segoe UI" or "Noto Sans (embedded)" */
const char* mono_face_name(); /* "Cascadia Mono" or what stood in */

/* ---- icons ----------------------------------------------------------------------------------------------------------------- */

enum class Icon { Check, Warning, Info, Error, Superseded, ChevronDown, ChevronRight, Undo, Redo, Search, Close, ChevronLeft, ChevronUp };
/* Draws into `dl` with its top-left corner at `pos`, `size` pixels square, one stroke weight. */
void draw_icon(ImDrawList* dl, Icon ic, ImVec2 pos, float size, ImU32 col);
/* As an item on the current text line (size 0 = the 13 px icon size). */
void icon(Icon ic, ImU32 col, float size = 0);

/* ---- text ------------------------------------------------------------------------------------------------------------------- */

void text_dim(const char* fmt, ...);
void text_mono(const char* fmt, ...);
void text_colored(ImU32 col, const char* fmt, ...);
/* Wrapped text with runs: **bold**, `mono`, ~~dim~~ (nothing nests). wrap_w: 0 = to the right edge, < 0 = no wrapping.
 * base: the font of plain runs (Body or Caption). Returns the size it took. */
ImVec2 rich(const std::string& markup, float wrap_w = 0, Font base = Font::Body, ImU32 col = 0);
/* A text link (link colour, underline on hover, focusable). */
bool link(const char* label, const char* tooltip = nullptr);

enum class Status { Ok, Warn, Error, Info, Superseded, Changed };
/* Icon plus coloured semibold text (Info and Superseded: regular dim). */
void status(Status s, const char* text);
ImU32 status_color(Status s);

/* ---- controls --------------------------------------------------------------------------------------------------------------- */

enum ButtonFlags_ {
    Button_None = 0,
    Button_Primary = 1 << 0, /* accent fill: the one primary action of a tab */
    Button_Danger = 1 << 1,  /* red outline: scope-wide destructive actions only */
    Button_Ghost = 1 << 2,   /* no fill until hovered (small icon buttons: close, fold) */
    Button_Large = 1 << 3,   /* the start screen's buttons */
    Button_Small = 1 << 4,   /* inside rows and lists */
};
using ButtonFlags = int;

/* `shortcut` is shown dim inside the button ("Ctrl+F"); `tooltip` on hover (also when disabled). */
bool button(const char* label, ButtonFlags flags = 0, const char* shortcut = nullptr, const char* tooltip = nullptr, bool enabled = true);
float button_width(const char* label, ButtonFlags flags = 0, const char* shortcut = nullptr);
/* The next ui::button is at least this wide, its label left-aligned (rows of button and consequence). */
void set_next_button_width(float w);
/* A drop-down (ImGui::BeginCombo) with the system's chevron; end with ImGui::EndCombo when it returns true. */
bool begin_combo(const char* id, const char* preview, float width);
/* Icon-only button; the tooltip is required (it is the button's name). */
bool icon_button(const char* id, Icon ic, const char* tooltip, bool enabled = true, ButtonFlags flags = 0);
/* "Apply a .fkp patch..." plus a chevron that opens a menu of `n` items. Returns -1 (nothing), 0 (the main part) or 1..n (an item).
 * disabled_items: optional array of n flags; item_hints: optional array of n tooltips. */
int split_button(const char* label, const char* const* items, int n, const char* chevron_tooltip = nullptr, bool enabled = true,
                 const bool* disabled_items = nullptr, const char* const* item_hints = nullptr);
bool checkbox(const char* label, bool* v, const char* tooltip = nullptr, bool enabled = true);
/* Text | Bytes | Both. Returns true when *current changed. width > 0: the segments share that width (at least their natural one). */
bool segmented(const char* id, int* current, const char* const* labels, int n, float width = 0);
/* Natural widths (rows that pick a level by what fits): a segmented control, a checkbox with its label. */
float segmented_width(const char* const* labels, int n);
/* A segmented control when it fits the width left on the line, else the same choices as a drop-down (narrow docks, large text). */
bool segmented_fit(const char* id, int* current, const char* const* labels, int n);
float checkbox_width(const char* label);
/* An input with a dim hint inside and an optional search icon (filters). Width < 0: to the right edge minus -w. */
bool input_filter(const char* id, const char* hint, char* buf, size_t buf_size, float width = -1.0f, bool search_icon = true);

/* ---- the toolbar row --------------------------------------------------------------------------------------------------------- */

/* The app calls toolbar_begin before Tab::toolbar and toolbar_end after it; a tab only calls the functions below. Inside the row the
 * item spacing is the cluster spacing (4 px): write `ImGui::SameLine();` between items as usual. */
void toolbar_begin();
void toolbar_end();
/* Starts a cluster: a 1 px divider before it (not before the first), then its small dim caption ("Script", "Edit", "Find"). */
void toolbar_cluster(const char* caption);
/* A wider gap inside a cluster (before Delete line). */
void toolbar_gap();
/* Everything after this goes to the right end of the row (secondary actions, then the primary). */
void toolbar_right();
/* A narrow window (or a large text size) degrades the row in steps so the right end, and the primary, always stay whole: level 1
 * drops the cluster captions and the shortcuts inside buttons (they stay in the tooltips), level 2 also moves the trailing items of
 * the left part into a "More" menu. ui::button, icon_button, split_button and checkbox take part on their own (a pick in the menu
 * reaches the item on the next frame, as a click would). Other widgets in the left part: toolbar_natural(w) counts their natural
 * width, toolbar_room() is the width left before the More button at level 2 (FLT_MAX otherwise; 0 once the row overflowed). */
int toolbar_level();
float toolbar_room();
void toolbar_natural(float w);

/* The primary slot's three states (tk_tab.h Context::patch_state gives them for a disc file). */
enum class PatchSlot { Add, Update, InPatch };
/* "Add to patch" / "Update patch" (accent buttons, true when clicked) / "In the patch" (an ok status and a disabled button). */
bool primary_slot(PatchSlot s, const char* tooltip = nullptr, bool enabled = true, const char* add_label = "Add to patch",
                  const char* update_label = "Update patch", const char* in_label = "In the patch");

/* ---- frames, wells, tables, property sheets ---------------------------------------------------------------------------------- */

struct FrameOpts {
    const char* sub = nullptr;          /* dim subtitle after the title: data only ("56", "187 rows", "read only, never changed") */
    ImU32 sub_color = 0;                /* 0 = dim */
    float width = 0;                    /* 0 = the available width */
    float height = 0;                   /* 0 = fit the content, > 0 fixed, < 0 = fill the rest of the column minus -height */
    std::function<void()> header;       /* controls drawn on the border at the right (segmented control, checkboxes) */
    bool scroll = false;                /* the frame scrolls its content (fixed or fill heights) */
};
/* Returns true when the content is visible (call end_frame either way). The title doubles as the id ("Title##id" works). */
bool begin_frame(const char* title, const FrameOpts& o = FrameOpts());
void end_frame();

/* A recessed well. size: 0 = the available width / height, < 0 = to the edge minus -size. */
bool begin_well(const char* id, ImVec2 size = ImVec2(0, 0), ImGuiWindowFlags flags = 0);
void end_well();

/* A table styled for a well (hairline rows, no outer border; the well draws it). Adds ScrollY when height != 0. */
bool begin_table(const char* id, int columns, ImGuiTableFlags extra = 0, ImVec2 size = ImVec2(0, 0));
void end_table();
/* The header row: dim 12 px semibold labels; `right` marks right-aligned (numeric) columns, `tips` optional tooltips per column. */
void table_headers(const char* const* names, int n, const bool* right = nullptr, const char* const* tips = nullptr);
/* A row-wide selectable for the current row; true when clicked. Call in the row's first column. */
bool selectable_row(const char* id, bool selected, float height = 0);
/* Text right-aligned in the current cell. */
void cell_right(const char* text, Font f = Font::Body, ImU32 col = 0);

enum class PropsLook { Dim, Strong }; /* labels dim 12 px (tabs) or semibold 13 px (the start screen) */
bool begin_props(const char* id, float label_w = 96, PropsLook look = PropsLook::Dim);
void end_props();
/* Label in the left column; the caller then draws the value (any widgets) and the row ends at the next prop_* call or end_props. */
void prop_label(const char* label, Font label_font = Font::Count);
void prop(const char* label, const char* fmt, ...);
void prop_rich(const char* label, const std::string& markup);
/* A plain semibold sub-heading with a hairline under it, across both columns. */
void prop_heading(const char* title);

/* ---- edited markers, banner, empty state, splitter ---------------------------------------------------------------------------- */

void edited_bar(ImDrawList* dl, float x, float y0, float y1); /* the editor's teal gutter bar */
void edited_cell();                                            /* in a table cell: teal tint and a corner mark */
void was(const char* fmt, ...);                                /* " was N" after a value, on the same line */

void banner(Status kind, const char* title, const std::string& markup);
void empty_state(const char* title, const std::string& markup);

/* A vertical divider between a side list and the main area: drag changes *size (clamped). Draw it where the divider goes, between
 * the two children (it takes `thickness` px of width and the full available height). Returns true while it changed this frame. */
bool splitter(const char* id, float* size, float min_size, float max_size, float height = 0);
/* The same divider lying across, above a bottom panel: dragging it up makes *size (the panel's height) bigger. It takes 8 px of
 * height and `width` px (0: the available width). */
bool splitter_h(const char* id, float* size, float min_size, float max_size, float width = 0);
/* A count in the Patch badge's look (a small well rectangle, 1 px line, 3 px corners, semibold caption text) as an item on the line. */
void badge(const char* text);
float badge_width(const char* text);

/* Every component in one window, in the current theme (the test action `uigallery:1`; a reference for new layouts). */
void gallery(bool* open);

/* ---- small helpers ----------------------------------------------------------------------------------------------------------- */

/* A tooltip for the last item (also when it is disabled). */
void tooltip(const char* text);
/* Draws the keyboard focus ring for the last item when it has the visible focus. */
void focus_ring_last();
/* Thousands separators: 16688 -> "16,688". */
std::string thousands(unsigned long long n);
/* "16.7 KB", "1.46 GB", "1,236 B". */
std::string human_size(unsigned long long n);

/* ---- text that fits, sliders and drags ----------------------------------------------------------------------------------------- */

/* `text` cut to `width` pixels in font `f` (Font::Count = the current font) with an ellipsis when it is wider; only its first line.
 * words = true cuts at a word boundary (sentences: the status bar's message). */
std::string fit(const std::string& text, float width, Font f = Font::Count, bool words = false);
/* The one way to put text that can overflow into a list or table cell: the text on the current line, cut with an ellipsis to `width`
 * (0 = the width left in the cell or window), the full text in a tooltip when it was cut (tip = false: none, when the row's own tooltip
 * already shows it). col 0 = the text colour. Draws in the current font. Returns true when it was cut. */
bool text_fit(const std::string& text, float width = 0, ImU32 col = 0, bool tip = true);

/* A slider whose value never sits under its grab: a thin track with a round grab, then the value in a small field beside it. Drag or
 * click the track; click the value (or Ctrl+click anywhere) to type one; with the keyboard focus, Space then the arrow keys move it and
 * Enter types it. Typed values are kept within lo..hi. width: > 0 that wide, <= 0 the width left on the line plus `width`. */
bool slider_float(const char* id, float* v, float lo, float hi, const char* fmt = "%.2f", float width = 0);
bool slider_int(const char* id, int* v, int lo, int hi, const char* fmt = "%d", float width = 0);
/* Drag fields (the value in a well, dragged sideways; Ctrl+click or double click types it). n = 1..4 components. */
bool drag_float(const char* id, float* v, float speed, float lo, float hi, const char* fmt = "%.2f", float width = 0);
bool drag_floatn(const char* id, float* v, int n, float speed, float lo, float hi, const char* fmt = "%.2f", float width = 0);

} // namespace tk::ui

#endif

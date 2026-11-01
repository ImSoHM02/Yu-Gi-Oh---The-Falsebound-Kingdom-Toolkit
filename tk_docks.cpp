/* The Falsebound Kingdom Toolkit: the editor layout of the place tabs (tk_docks.h). */
#include "tk_docks.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tk::ui {

namespace {

const float k_rail_css = 24.0f;    /* a folded dock's rail */
const float k_min_view_w = 560.0f; /* narrower than this, docks fold themselves */
const float k_min_view_h = 360.0f;

const char* const k_part_name[3] = { "left", "right", "tray" };

int part_of(const std::string& s)
{
    for (int p = 0; p < 3; p++) {
        if (s == k_part_name[p]) {
            return p;
        }
    }
    return -1;
}

} // namespace

Docks::Docks(const char* id, const char* left_title, const char* right_title, const char* tray_title, float left_css, float right_css, float tray_css,
             bool tray_open)
    : id_(id)
{
    want_[Tray] = open_[Tray] = tray_open;
    title_[Left] = left_title, title_[Right] = right_title, title_[Tray] = tray_title;
    def_css_[Left] = css_[Left] = left_css;
    def_css_[Right] = css_[Right] = right_css;
    def_css_[Tray] = css_[Tray] = tray_css;
}

void Docks::load(const std::string& text)
{
    float w[3];
    int o[3];
    if (std::sscanf(text.c_str(), "%f,%f,%f,%d,%d,%d", &w[0], &w[1], &w[2], &o[0], &o[1], &o[2]) == 6) {
        for (int p = 0; p < 3; p++) {
            css_[p] = w[p] > 40.0f && w[p] < 4000.0f ? w[p] : def_css_[p];
            want_[p] = open_[p] = o[p] != 0;
        }
    }
    last_size_ = ImVec2(-1, -1); /* the narrow-window rule runs again */
}

std::string Docks::save() const
{
    char b[96];
    std::snprintf(b, sizeof b, "%d,%d,%d,%d,%d,%d", (int)std::lround(css_[0]), (int)std::lround(css_[1]), (int)std::lround(css_[2]), want_[0] ? 1 : 0,
                  want_[1] ? 1 : 0, want_[2] ? 1 : 0);
    return b;
}

bool Docks::take_dirty()
{
    bool d = dirty_;
    dirty_ = false;
    return d;
}

void Docks::set_open(Part p, bool v)
{
    if (open_[p] != v || want_[p] != v) {
        dirty_ = true;
    }
    want_[p] = open_[p] = v;
}

void Docks::toggle(Part p)
{
    set_open(p, !open_[p]);
}

int Docks::errors() const
{
    int n = 0;
    for (const Problem& q : problems_) {
        n += q.level == Status::Error ? 1 : 0;
    }
    return n;
}

int Docks::warnings() const
{
    int n = 0;
    for (const Problem& q : problems_) {
        n += q.level == Status::Warn ? 1 : 0;
    }
    return n;
}

void Docks::follow_picks(unsigned counter)
{
    if (picks_init_ && counter != picks_) {
        page = PageSelected;
    }
    picks_ = counter;
    picks_init_ = true;
}

/* a dock's size in pixels, clamped to the region */
float Docks::px_size(Part p) const
{
    float v = std::round(px(css_[p]));
    if (p == Tray) {
        return std::clamp(v, std::round(px(120)), std::max(std::round(px(120)), std::round(bh_ * 0.6f)));
    }
    float lo = std::round(px(p == Left ? 200.0f : 260.0f));
    return std::clamp(v, lo, std::max(lo, std::round(s_.x * 0.42f)));
}

void Docks::layout(bool fold_now)
{
    float rail = std::round(px(k_rail_css));
    float sp = std::round(px(8)), gap = std::round(px(4));
    float line = std::round(ImGui::GetFrameHeight() + px(4));
    bar_h_ = std::round(ImGui::GetFrameHeight() + px(2));
    by_ = std::round(o_.y + bar_h_ + px(4));
    bh_ = std::max(1.0f, o_.y + s_.y - by_);
    for (int pass = 0; pass < 4; pass++) {
        lw_ = open_[Left] ? px_size(Left) : rail;
        rw_ = open_[Right] ? px_size(Right) : rail;
        float gl = open_[Left] ? sp : gap, gr = open_[Right] ? sp : gap;
        mid_x0_ = std::round(o_.x + lw_ + gl);
        mid_w_ = std::max(1.0f, std::round(o_.x + s_.x - rw_ - gr) - mid_x0_);
        th_ = open_[Tray] ? px_size(Tray) : line;
        float gt = open_[Tray] ? sp : gap;
        view_h_ = std::max(1.0f, std::round(bh_ - th_ - gt));
        if (!fold_now) {
            break;
        }
        /* the narrow-window rule: the left dock, then the tray, then the right dock, each only for the side it helps */
        bool narrow = mid_w_ < px(k_min_view_w), short_ = view_h_ < px(k_min_view_h);
        if (narrow && open_[Left]) {
            open_[Left] = false;
        } else if (short_ && open_[Tray]) {
            open_[Tray] = false;
        } else if (narrow && open_[Right]) {
            open_[Right] = false;
        } else {
            break;
        }
    }
    view_pos_ = ImVec2(mid_x0_, by_);
    view_size_ = ImVec2(mid_w_, view_h_);
}

void Docks::begin(const std::vector<Problem>& problems)
{
    problems_ = problems;
    o_ = ImGui::GetCursorScreenPos();
    s_ = ImGui::GetContentRegionAvail();
    ImGuiIO& io = ImGui::GetIO();
    /* the test hook's key: down this frame, up the next (ImGui reads the queue at the next NewFrame) */
    if (key_stage_ == 1) {
        io.AddKeyEvent((ImGuiKey)key_, true);
        key_stage_ = 2;
    } else if (key_stage_ == 2) {
        io.AddKeyEvent((ImGuiKey)key_, false);
        key_stage_ = 3;
    } else if (key_stage_ == 3) {
        key_stage_ = 0;
    }
    /* the keys: not while a text field has the focus, a popup is open or a modifier is held (Ctrl+D/Z/Y belong to the editor) */
    if (!io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false)) {
            toggle(Left);
        } else if (ImGui::IsKeyPressed(ImGuiKey_RightBracket, false)) {
            toggle(Right);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Backslash, false)) {
            toggle(Tray);
        }
    }
    bool sized = s_.x != last_size_.x || s_.y != last_size_.y;
    if (sized) {
        last_size_ = s_;
        for (int p = 0; p < 3; p++) {
            open_[p] = want_[p];
        }
    }
    layout(sized);
}

std::string Docks::key_name(Part p) const
{
    return p == Left ? "[" : p == Right ? "]" : "\\";
}

void Docks::fold_button(Part p)
{
    Icon ic = p == Left ? (open_[p] ? Icon::ChevronLeft : Icon::ChevronRight)
            : p == Right ? (open_[p] ? Icon::ChevronRight : Icon::ChevronLeft)
                         : (open_[p] ? Icon::ChevronDown : Icon::ChevronUp);
    std::string tip = std::string(open_[p] ? "Fold " : "Show ") + title_[p] + " (" + key_name(p) + ")";
    std::string id = std::string("##fold_") + k_part_name[p];
    if (icon_button(id.c_str(), ic, tip.c_str(), true, Button_Ghost | Button_Small)) {
        toggle(p);
    }
}

void Docks::rail(Part p)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    /* the hairline on the side that faces the view */
    float x = p == Left ? std::floor(a.x + sz.x) - 0.5f : std::floor(a.x) + 0.5f;
    dl->AddLine(ImVec2(x, a.y), ImVec2(x, a.y + sz.y), pal().line2, 1.0f);
    float bw = std::round(ImGui::GetFrameHeight());
    ImGui::SetCursorScreenPos(ImVec2(std::round(a.x + (sz.x - bw) * 0.5f), a.y));
    fold_button(p);
    if (p == Right) {
        int e = errors(), w = warnings();
        if (e + w > 0) {
            ImGui::Dummy(ImVec2(1, px(4)));
            float is = std::round(px(13));
            ImGui::SetCursorScreenPos(ImVec2(std::round(a.x + (sz.x - is) * 0.5f), ImGui::GetCursorScreenPos().y));
            icon(e > 0 ? Icon::Error : Icon::Warning, status_color(e > 0 ? Status::Error : Status::Warn), is);
            std::string n = std::to_string(e > 0 ? e : w);
            ImGui::SetCursorScreenPos(ImVec2(std::round(a.x + (sz.x - badge_width(n.c_str())) * 0.5f), ImGui::GetCursorScreenPos().y + px(2)));
            badge(n.c_str());
            if (ImGui::IsItemHovered()) {
                tooltip(summary_text(false).c_str());
            }
        }
    }
    /* the rest of the rail opens the dock too */
    ImVec2 c = ImGui::GetCursorScreenPos();
    float rest = a.y + sz.y - c.y;
    if (rest > 4) {
        ImGui::SetCursorScreenPos(ImVec2(a.x, c.y));
        if (ImGui::InvisibleButton("##railopen", ImVec2(sz.x, rest))) {
            toggle(p);
        }
        if (ImGui::IsItemHovered()) {
            tooltip((std::string("Show ") + title_[p] + " (" + key_name(p) + ")").c_str());
        }
    }
}

bool Docks::left_begin()
{
    ImGui::SetCursorScreenPos(ImVec2(o_.x, by_));
    std::string id = "##" + id_ + (open_[Left] ? "_scene" : "_lrail");
    ImGui::BeginChild(id.c_str(), ImVec2(lw_, bh_), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!open_[Left]) {
        rail(Left);
        return false;
    }
    return true;
}

void Docks::left_end()
{
    ImGui::EndChild();
    if (!open_[Left]) {
        return;
    }
    ImGui::SetCursorScreenPos(ImVec2(o_.x + lw_, by_));
    float w = std::round(px(css_[Left]));
    float lo = std::round(px(200)), hi = std::max(lo, std::round(s_.x * 0.42f));
    w = std::clamp(w, lo, hi);
    if (splitter(("##" + id_ + "_lsplit").c_str(), &w, lo, hi, bh_)) {
        css_[Left] = w / scale();
    }
    if (ImGui::IsItemDeactivated()) {
        dirty_ = true;
    }
}

bool Docks::right_begin()
{
    float x = o_.x + s_.x - rw_;
    if (open_[Right]) {
        /* the splitter on the dock's left edge: dragging left makes it wider */
        float sp = std::round(px(8));
        ImGui::SetCursorScreenPos(ImVec2(x - sp, by_));
        float lo = std::round(px(260)), hi = std::max(lo, std::round(s_.x * 0.42f));
        float w = std::clamp(std::round(px(css_[Right])), lo, hi);
        float t = -w;
        if (splitter(("##" + id_ + "_rsplit").c_str(), &t, -hi, -lo, bh_)) {
            css_[Right] = -t / scale();
        }
        if (ImGui::IsItemDeactivated()) {
            dirty_ = true;
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(x, by_));
    std::string id = "##" + id_ + (open_[Right] ? "_inspector" : "_rrail");
    ImGui::BeginChild(id.c_str(), ImVec2(rw_, bh_), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!open_[Right]) {
        rail(Right);
        return false;
    }
    if (page_labels != nullptr && page_count > 0) {
        segmented(("##" + id_ + "_pages").c_str(), &page, page_labels, page_count, ImGui::GetContentRegionAvail().x);
        if (ImGui::IsItemHovered()) {
            tooltip("The Inspector's pages: the active tool's options, the selection's properties, the place's own settings");
        }
        ImGui::Dummy(ImVec2(1, px(2)));
    }
    ImGui::BeginChild(("##" + id_ + "_insp").c_str(), ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
    return true;
}

void Docks::right_end()
{
    if (open_[Right]) {
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

std::string Docks::summary_text(bool compact) const
{
    int e = errors(), w = warnings();
    if (e + w == 0) {
        return compact ? std::string() : std::string("No problems");
    }
    if (compact) {
        return std::to_string(e > 0 ? e : w);
    }
    std::string s;
    if (e > 0) {
        s = std::to_string(e) + (e == 1 ? " error" : " errors");
    }
    if (w > 0) {
        s += (s.empty() ? "" : ", ") + std::to_string(w) + (w == 1 ? " warning" : " warnings");
    }
    return s;
}

/* The Checks summary: an icon and its status text, a chevron for the popup; a soft fill on hover. */
void Docks::summary(bool compact)
{
    int e = errors(), w = warnings();
    Status st = e > 0 ? Status::Error : w > 0 ? Status::Warn : Status::Ok;
    Icon ic = e > 0 ? Icon::Error : w > 0 ? Icon::Warning : Icon::Check;
    std::string t = summary_text(compact);
    ImFont* f = font(Font::BodyBold);
    float is = std::round(px(13)), cs = std::round(px(12)), pad = std::round(px(7));
    float tw = t.empty() ? 0.0f : std::round(f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, t.c_str()).x);
    float h = ImGui::GetFrameHeight();
    float wd = pad + is + (t.empty() ? 0.0f : px(5) + tw) + px(5) + cs + pad;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##checks", ImVec2(wd, h));
    bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hov || popup_open_) {
        dl->AddRectFilled(p, ImVec2(p.x + wd, p.y + h), popup_open_ ? pal().press : pal().hover, ImGui::GetStyle().FrameRounding);
    }
    float x = p.x + pad;
    draw_icon(dl, ic, ImVec2(x, std::round(p.y + (h - is) * 0.5f)), is, status_color(st));
    x += is + px(5);
    if (!t.empty()) {
        dl->AddText(f, f->FontSize, ImVec2(x, std::round(p.y + (h - f->FontSize) * 0.5f)), status_color(st), t.c_str());
        x += tw + px(5);
    }
    draw_icon(dl, Icon::ChevronDown, ImVec2(x, std::round(p.y + (h - cs) * 0.5f)), cs, pal().dim);
    ImGui::RenderNavCursor(ImRect(p, ImVec2(p.x + wd, p.y + h)), ImGui::GetItemID());
    if (hov) {
        tooltip((summary_text(false) + ": click for the list (Go to shows each place)").c_str());
    }
    if (clicked) {
        popup_req_ = true;
    }
}

void Docks::checks_popup(const char* ok_text)
{
    std::string pid = "##" + id_ + "_checks";
    if (popup_req_) {
        ImGui::OpenPopup(pid.c_str());
        popup_req_ = false;
    }
    ImVec2 anchor(o_.x + s_.x, o_.y + bar_h_ + px(2));
    float w = std::min(std::round(px(560)), std::max(std::round(px(320)), s_.x - px(40)));
    ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    popup_open_ = ImGui::BeginPopup(pid.c_str());
    if (!popup_open_) {
        popup_close_ = false;
        return;
    }
    if (popup_close_) {
        ImGui::CloseCurrentPopup();
        popup_close_ = false;
    }
    int e = errors(), wn = warnings();
    {
        FontScope fs(Font::FrameTitle);
        ImGui::TextUnformatted("Checks");
    }
    ImGui::SameLine();
    text_dim("%s", summary_text(false).c_str());
    if (problems_.empty()) {
        status(Status::Ok, ok_text);
    } else {
        float row = ImGui::GetTextLineHeightWithSpacing();
        float hh = std::min(std::round(px(380)), row * 1.6f * (float)problems_.size() + row);
        if (begin_well("##chkwell", ImVec2(0, hh))) {
            if (begin_table("##chk", 3, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##i", ImGuiTableColumnFlags_WidthFixed, std::round(px(18)));
                ImGui::TableSetupColumn("##t", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("##g", ImGuiTableColumnFlags_WidthFixed, std::round(button_width("Go to", Button_Small) + px(4)));
                for (int i = 0; i < (int)problems_.size(); i++) {
                    const Problem& q = problems_[(size_t)i];
                    ImGui::PushID(i);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    icon(q.level == Status::Error ? Icon::Error : q.level == Status::Warn ? Icon::Warning : Icon::Info, status_color(q.level));
                    ImGui::TableNextColumn();
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextWrapped("%s", q.text.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::TableNextColumn();
                    if (q.can_go && button("Go to", Button_Small, nullptr, "Select and frame its place in the view")) {
                        if (on_goto) {
                            on_goto(i);
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::PopID();
                }
                end_table();
            }
        }
        end_well();
    }
    (void)e;
    (void)wn;
    ImGui::EndPopup();
}

void Docks::bar(const std::function<void(float)>& middle, const char* ok_text, float middle_natural)
{
    ImGui::SetCursorScreenPos(o_);
    ImGui::BeginChild(("##" + id_ + "_bar").c_str(), ImVec2(s_.x, bar_h_), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    float bw = std::round(ImGui::GetFrameHeight());
    float sp = std::round(px(4));
    float x1 = o_.x + s_.x;
    fold_button(Left);
    ImGui::SameLine(0, std::round(px(9)));
    /* the right end: the summary (full or short) and two fold buttons */
    ImFont* f = font(Font::BodyBold);
    auto sum_w = [&](bool compact) {
        std::string t = summary_text(compact);
        float tw = t.empty() ? 0.0f : std::round(f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, t.c_str()).x) + px(5);
        return std::round(px(7) + px(13) + tw + px(5) + px(12) + px(7));
    };
    float right_full = sum_w(false) + sp + bw * 2;
    float x0 = ImGui::GetCursorScreenPos().x;
    float room = x1 - x0 - right_full - px(9);
    bool compact = room < (middle_natural > 0 ? middle_natural : px(520));
    float right_w = (compact ? sum_w(true) : sum_w(false)) + sp + bw * 2;
    room = std::max(1.0f, std::round(x1 - x0 - right_w - px(9)));
    ImGui::BeginChild(("##" + id_ + "_barmid").c_str(), ImVec2(room, bar_h_), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (middle) {
        middle(room);
    }
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(std::round(x1 - right_w), ImGui::GetCursorScreenPos().y));
    summary(compact);
    ImGui::SameLine(0, sp);
    fold_button(Tray);
    ImGui::SameLine(0, 0);
    fold_button(Right);
    checks_popup(ok_text);
    ImGui::EndChild();
}

void Docks::meters_line(const std::vector<Meter>& meters, float x0, float x1, float y, float h)
{
    if (meters.empty() || x1 - x0 < px(40)) {
        return;
    }
    int n = (int)meters.size();
    float gap = std::round(px(12));
    float cw = std::floor((x1 - x0 - gap * (float)(n - 1)) / (float)n);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float bh = std::round(px(2));
    float ty = std::round(y + (h - ImGui::GetTextLineHeight()) * 0.5f - bh);
    for (int i = 0; i < n; i++) {
        const Meter& m = meters[(size_t)i];
        float x = x0 + (float)i * (cw + gap);
        ImU32 col = m.limit ? status_color(Status::Warn) : pal().dim;
        ImGui::SetCursorScreenPos(ImVec2(x, ty));
        {
            FontScope fs(Font::Caption);
            text_fit(m.text, cw, col, false);
        }
        if (ImGui::IsItemHovered() && !m.tip.empty()) {
            tooltip((m.text + ". " + m.tip).c_str());
        }
        float by = std::round(ty + ImGui::GetTextLineHeight() + px(1));
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + cw, by + bh), pal().line2);
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + std::round(cw * std::clamp(m.frac, 0.0f, 1.0f)), by + bh), col);
    }
}

bool Docks::tray_begin(const std::vector<Meter>& meters)
{
    float y = by_ + view_h_;
    float sp = std::round(px(8)), gap = std::round(px(4));
    if (open_[Tray]) {
        ImGui::SetCursorScreenPos(ImVec2(mid_x0_, y));
        float lo = std::round(px(120)), hi = std::max(lo, std::round(bh_ * 0.6f));
        float h = std::clamp(std::round(px(css_[Tray])), lo, hi);
        if (splitter_h(("##" + id_ + "_tsplit").c_str(), &h, lo, hi, mid_w_)) {
            css_[Tray] = h / scale();
        }
        if (ImGui::IsItemDeactivated()) {
            dirty_ = true;
        }
        y += sp;
    } else {
        y += gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(mid_x0_, y));
    std::string id = "##" + id_ + (open_[Tray] ? "_assets" : "_trayline");
    ImGui::BeginChild(id.c_str(), ImVec2(mid_w_, th_), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    /* the top line: the fold button, the title, the meters */
    ImVec2 a = ImGui::GetWindowPos();
    float line = std::round(ImGui::GetFrameHeight() + px(4));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!open_[Tray]) {
        dl->AddLine(ImVec2(a.x, std::floor(a.y) + 0.5f), ImVec2(a.x + mid_w_, std::floor(a.y) + 0.5f), pal().line2, 1.0f);
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x, std::round(a.y + (line - ImGui::GetFrameHeight()) * 0.5f)));
    fold_button(Tray);
    ImGui::SameLine(0, std::round(px(6)));
    ImGui::AlignTextToFramePadding();
    {
        FontScope fs(Font::FrameTitle);
        ImGui::TextUnformatted(title_[Tray]);
    }
    if (!open_[Tray] && ImGui::IsItemClicked()) {
        toggle(Tray);
    }
    ImGui::SameLine(0, std::round(px(16)));
    float mx = ImGui::GetCursorScreenPos().x;
    meters_line(meters, mx, a.x + mid_w_ - px(2), a.y, line);
    if (!open_[Tray]) {
        return false;
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + line + px(2)));
    ImGui::BeginChild(("##" + id_ + "_trayc").c_str(), ImVec2(mid_w_, std::max(1.0f, th_ - line - px(2))), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    return true;
}

void Docks::tray_end()
{
    if (open_[Tray]) {
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void Docks::end()
{
    ImGui::SetCursorScreenPos(o_);
    ImGui::Dummy(s_);
}

int Docks::test_action(const std::string& verb, const std::string& arg, std::string& msg)
{
    size_t eq = arg.find('=');
    std::string a = arg.substr(0, eq), b = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
    static const char* const pages[3] = { "tool", "selected", "place" };
    auto page_of = [&](const std::string& s) {
        if (s == "arena" || s == "stage" || s == "place") {
            return 2;
        }
        for (int i = 0; i < 3; i++) {
            if (s == pages[i]) {
                return i;
            }
        }
        return s.size() == 1 && s[0] >= '0' && s[0] <= '2' ? s[0] - '0' : -1;
    };
    if (verb == "dock") { /* dock:<left|right|tray|all>=1|0 */
        for (int p = 0; p < 3; p++) {
            if (a == "all" || a == k_part_name[p]) {
                set_open((Part)p, b != "0");
            }
        }
        if (a != "all" && part_of(a) < 0) {
            msg = "dock:<left|right|tray|all>=1|0";
            return -1;
        }
        return 1;
    }
    if (verb == "dockkey") { /* the key through ImGui's input queue */
        int p = arg == "[" ? 0 : arg == "]" ? 1 : arg == "\\" ? 2 : part_of(arg);
        if (p < 0) {
            msg = "dockkey:<[|]|\\|left|right|tray>";
            return -1;
        }
        key_ = p == 0 ? ImGuiKey_LeftBracket : p == 1 ? ImGuiKey_RightBracket : ImGuiKey_Backslash;
        key_stage_ = 1;
        return 1;
    }
    if (verb == "docksize") { /* docksize:<part>=<css px> */
        int p = part_of(a);
        if (p < 0 || b.empty()) {
            msg = "docksize:<left|right|tray>=<css px>";
            return -1;
        }
        css_[p] = (float)std::atof(b.c_str());
        dirty_ = true;
        return 1;
    }
    if (verb == "page") {
        int p = page_of(arg);
        if (p < 0 || p >= std::max(1, page_count)) {
            msg = "page:<tool|selected|arena|stage>";
            return -1;
        }
        page = p;
        return 1;
    }
    if (verb == "checks") {
        if (arg == "0") {
            popup_close_ = true;
        } else {
            popup_req_ = true;
        }
        return 1;
    }
    if (verb == "goto") {
        int n = std::atoi(arg.c_str());
        if (n < 0 || n >= (int)problems_.size() || !problems_[(size_t)n].can_go) {
            msg = "no place to go to for problem " + arg + " of " + std::to_string(problems_.size());
            return -1;
        }
        if (on_goto) {
            on_goto(n);
        }
        popup_close_ = true;
        return 1;
    }
    if (verb == "gototext") { /* Go to of the first problem holding the text */
        for (int n = 0; n < (int)problems_.size(); n++) {
            if (problems_[(size_t)n].text.find(arg) != std::string::npos) {
                if (!problems_[(size_t)n].can_go) {
                    msg = "problem " + std::to_string(n) + " has no place: " + problems_[(size_t)n].text;
                    return -1;
                }
                if (on_goto) {
                    on_goto(n);
                }
                popup_close_ = true;
                return 1;
            }
        }
        msg = "no problem holds \"" + arg + "\" (" + std::to_string(problems_.size()) + " problems)";
        return -1;
    }
    if (verb == "docklog") {
        char b2[256];
        std::snprintf(b2, sizeof b2, "docks %s: left %s %d, right %s %d, tray %s %d, view %dx%d, page %s, %d errors, %d warnings", id_.c_str(),
                      open_[0] ? "open" : "folded", (int)std::lround(lw_), open_[1] ? "open" : "folded", (int)std::lround(rw_),
                      open_[2] ? "open" : "folded", (int)std::lround(th_), (int)std::lround(view_size_.x), (int)std::lround(view_size_.y),
                      page >= 0 && page < 3 ? pages[page] : "?", errors(), warnings());
        msg = b2;
        return 2;
    }
    if (verb == "expectdock") {
        int p = part_of(a);
        if (p < 0) {
            msg = "expectdock:<left|right|tray>=1|0";
            return -1;
        }
        if (open_[p] != (b != "0")) {
            msg = std::string(k_part_name[p]) + (open_[p] ? " is open" : " is folded");
            return -1;
        }
        return 1;
    }
    if (verb == "expectpage") {
        if (page != page_of(arg)) {
            msg = std::string("the page is ") + (page >= 0 && page < 3 ? pages[page] : "?");
            return -1;
        }
        return 1;
    }
    if (verb == "expectchecks") {
        int e = -1, w = -1;
        std::sscanf(arg.c_str(), "%d,%d", &e, &w);
        if (e != errors() || w != warnings()) {
            msg = std::to_string(errors()) + "," + std::to_string(warnings());
            return -1;
        }
        return 1;
    }
    if (verb == "expectproblem") {
        int n = std::atoi(a.c_str());
        if (n < 0 || n >= (int)problems_.size() || problems_[(size_t)n].text.find(b) == std::string::npos) {
            msg = n >= 0 && n < (int)problems_.size() ? problems_[(size_t)n].text : "no problem " + a;
            return -1;
        }
        return 1;
    }
    if (verb == "expectgo") {
        int n = std::atoi(a.c_str());
        if (n < 0 || n >= (int)problems_.size() || problems_[(size_t)n].can_go != (b != "0")) {
            msg = "no";
            return -1;
        }
        return 1;
    }
    if (verb == "expectpopup") {
        if (popup_open_ != (arg != "0")) {
            msg = popup_open_ ? "open" : "closed";
            return -1;
        }
        return 1;
    }
    return 0;
}

} // namespace tk::ui

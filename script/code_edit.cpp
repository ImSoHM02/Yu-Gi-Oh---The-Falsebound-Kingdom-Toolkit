/*
 * The Falsebound Kingdom Toolkit: the Scripts tab's code editor (code_edit.h). Editing operations on the bound lines, the caret and
 * the selection, keyboard and mouse input in the manner of ImGui's InputText, and the drawing of the text, gutter, selection, marks,
 * squiggles, caret, the completion popup and the signature hint.
 */
#include "code_edit.h"
#include "tk_ui.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tk {
namespace sted {

/* ---- the syntax colours ---------------------------------------------------------------------------------------------------- */

namespace {
const char* const k_cls_names[(int)Cls::Count] = { "plain", "command", "flow", "directive", "key", "number", "name", "string", "label", "comment" };
}

ClsStyle cls_style(Cls c)
{
    const tk::ui::Palette& p = tk::ui::pal();

    switch (c) {
    case Cls::Command: return { p.cmd, false };
    case Cls::Flow: return { p.flow, true };
    case Cls::Directive: return { p.directive, true };
    case Cls::Key: return { p.key, false };
    case Cls::Number: return { p.num, false };
    case Cls::Name: return { p.named, false };
    case Cls::String: return { p.str, false };
    case Cls::Label: return { p.link, false };
    case Cls::Comment: return { p.comment, false };
    default: return { p.text, false };
    }
}

const char* cls_name(Cls c)
{
    return (int)c >= 0 && c < Cls::Count ? k_cls_names[(int)c] : "?";
}

bool cls_by_name(const std::string& name, Cls& out)
{
    for (int i = 0; i < (int)Cls::Count; i++) {
        if (name == k_cls_names[i]) {
            out = (Cls)i;
            return true;
        }
    }
    return false;
}

std::string check_class(const Line& l, const std::string& text, const std::string& cls, std::string* found)
{
    Cls want = Cls::Plain;

    if (!cls_by_name(cls, want)) {
        return "no class named \"" + cls + "\"";
    }
    for (const Seg& g : l.segs) {
        if (g.text != text) {
            continue;
        }
        const ClsStyle st = cls_style(want);
        char b[96];

        std::snprintf(b, sizeof(b), "%s #%02X%02X%02X%s", cls_name(g.cls), (unsigned)(g.col >> IM_COL32_R_SHIFT) & 0xFF,
                      (unsigned)(g.col >> IM_COL32_G_SHIFT) & 0xFF, (unsigned)(g.col >> IM_COL32_B_SHIFT) & 0xFF, g.bold ? " bold" : "");
        if (found != nullptr) {
            *found = b;
        }
        if (g.cls != want || g.col != st.col || g.bold != st.bold) {
            return "\"" + text + "\" is " + b;
        }
        return std::string();
    }
    std::string runs;

    for (const Seg& g : l.segs) {
        runs += (runs.empty() ? "" : "|") + g.text;
    }
    return "no run \"" + text + "\" on the line (runs: " + runs + ")";
}

/* ---- helpers ------------------------------------------------------------------------------------------------------------- */

size_t comment_start(const std::string& s)
{
    bool q = false;

    for (size_t k = 0; k < s.size(); k++) {
        if (s[k] == '"') {
            q = !q;
        } else if (s[k] == ';' && !q) {
            return k;
        }
    }
    return std::string::npos;
}

int indent_of(const std::string& s)
{
    int i = 0;

    while (i < (int)s.size() && (s[(size_t)i] == ' ' || s[(size_t)i] == '\t')) {
        i++;
    }
    return i;
}

bool word_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

namespace {

int char_class(char c)
{
    if (c == ' ' || c == '\t') {
        return 0;
    }
    return word_char(c) ? 1 : 2;
}

std::string trim_right(const std::string& s)
{
    size_t e = s.size();

    while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) {
        e--;
    }
    return s.substr(0, e);
}

/* "...  ;~ 4c6b0000 ..." in a pasted line: the bytes go to the line's raw words (as when a text file is opened) */
void extract_raw(Line& l)
{
    if (!l.raw.empty()) {
        return;
    }
    bool q = false;

    for (size_t k = 0; k + 1 < l.body.size(); k++) {
        if (l.body[k] == '"') {
            q = !q;
        } else if (!q && l.body[k] == ';' && l.body[k + 1] == '~') {
            std::string r = l.body.substr(k + 2);
            size_t a = r.find_first_not_of(" \t");

            l.raw = a == std::string::npos ? std::string() : trim_right(r.substr(a));
            l.body = trim_right(l.body.substr(0, k));
            return;
        }
    }
}

std::vector<std::string> split_lines(const std::string& t)
{
    std::vector<std::string> out(1);

    for (char c : t) {
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            out.emplace_back();
        } else {
            out.back().push_back(c);
        }
    }
    return out;
}

/* A Find match: a blend of the selection and the accent colour; the current one gets an accent outline. */
ImU32 hit_fill(bool current)
{
    const tk::ui::Palette& p = tk::ui::pal();
    return current ? tk::ui::mix(p.sel, p.accent, 0.35f) : tk::ui::mix(p.sel, p.accent, 0.12f);
}

} // namespace

/* ---- binding and positions ------------------------------------------------------------------------------------------------ */

void CodeEdit::bind(std::vector<Line>* l, EdState* s)
{
    if (l != lines) {
        comp_open = false;
        dragging = false;
    }
    lines = l;
    st = s;
    if (lines != nullptr && lines->empty()) {
        lines->emplace_back();
    }
    if (st != nullptr && lines != nullptr) {
        st->caret = clamp(st->caret);
        st->anchor = clamp(st->anchor);
    }
}

Pos CodeEdit::clamp(Pos p) const
{
    if (nlines() == 0) {
        return Pos{};
    }
    p.line = std::max(0, std::min(p.line, nlines() - 1));
    const std::string& b = L(p.line).body;

    p.col = std::max(0, std::min(p.col, (int)b.size()));
    while (p.col > 0 && p.col < (int)b.size() && ((unsigned char)b[(size_t)p.col] & 0xC0) == 0x80) {
        p.col--;
    }
    return p;
}

ImFont* CodeEdit::code_font()
{
    return tk::ui::font(tk::ui::Font::Mono);
}

float CodeEdit::line_h() const
{
    return std::floor(code_font()->FontSize + 4.0f);
}

float CodeEdit::x_of(int line, int col) const
{
    if (line < 0 || line >= nlines() || col <= 0) {
        return 0.0f;
    }
    const std::string& b = L(line).body;

    col = std::min(col, (int)b.size());
    return code_font()->CalcTextSizeA(code_font()->FontSize, FLT_MAX, 0.0f, b.data(), b.data() + col).x;
}

int CodeEdit::col_at(int line, float x) const
{
    if (line < 0 || line >= nlines()) {
        return 0;
    }
    const std::string& b = L(line).body;
    ImFont* f = code_font();
    const float fs = code_font()->FontSize;
    float cur = 0;
    int i = 0;

    while (i < (int)b.size()) {
        int n = next_col(line, i) - i;
        float w = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, b.data() + i, b.data() + i + n).x;

        if (x < cur + w * 0.5f) {
            return i;
        }
        cur += w;
        i += n;
    }
    return (int)b.size();
}

Pos CodeEdit::pos_at(ImVec2 m) const
{
    Pos p;

    p.line = (int)std::floor((m.y - text_origin.y) / last_lh);
    if (p.line < 0) {
        return Pos{ 0, 0 };
    }
    if (p.line >= nlines()) {
        p.line = nlines() - 1;
        p.col = (int)L(p.line).body.size();
        return p;
    }
    p.col = col_at(p.line, m.x - text_origin.x);
    return p;
}

ImVec2 CodeEdit::screen_pos(Pos p) const
{
    return ImVec2(text_origin.x + x_of(p.line, p.col), text_origin.y + (float)p.line * last_lh);
}

bool CodeEdit::line_visible(int line) const
{
    float y = text_origin.y + (float)line * last_lh;

    return y >= view_min.y - 0.5f && y + last_lh <= view_max.y + 0.5f;
}

int CodeEdit::next_col(int line, int col) const
{
    const std::string& b = L(line).body;

    if (col >= (int)b.size()) {
        return (int)b.size();
    }
    col++;
    while (col < (int)b.size() && ((unsigned char)b[(size_t)col] & 0xC0) == 0x80) {
        col++;
    }
    return col;
}

int CodeEdit::prev_col(int line, int col) const
{
    const std::string& b = L(line).body;

    if (col <= 0) {
        return 0;
    }
    col--;
    while (col > 0 && ((unsigned char)b[(size_t)col] & 0xC0) == 0x80) {
        col--;
    }
    return col;
}

/* Ctrl+Left: over spaces, then over one run of word characters (or of punctuation); at the start of a line to the end of the previous. */
Pos CodeEdit::word_left(Pos p) const
{
    if (p.col == 0) {
        return p.line > 0 ? Pos{ p.line - 1, (int)L(p.line - 1).body.size() } : p;
    }
    const std::string& b = L(p.line).body;
    int c = p.col;

    while (c > 0 && char_class(b[(size_t)c - 1]) == 0) {
        c--;
    }
    if (c > 0) {
        int k = char_class(b[(size_t)c - 1]);

        while (c > 0 && char_class(b[(size_t)c - 1]) == k) {
            c--;
        }
    }
    return Pos{ p.line, c };
}

Pos CodeEdit::word_right(Pos p) const
{
    const std::string& b = L(p.line).body;

    if (p.col >= (int)b.size()) {
        return p.line + 1 < nlines() ? Pos{ p.line + 1, 0 } : p;
    }
    int c = p.col;

    while (c < (int)b.size() && char_class(b[(size_t)c]) == 0) {
        c++;
    }
    if (c < (int)b.size()) {
        int k = char_class(b[(size_t)c]);

        while (c < (int)b.size() && char_class(b[(size_t)c]) == k) {
            c++;
        }
    }
    return Pos{ p.line, c };
}

std::string CodeEdit::text_range(Pos a, Pos b) const
{
    if (!bound()) {
        return std::string();
    }
    a = clamp(a);
    b = clamp(b);
    if (b < a) {
        std::swap(a, b);
    }
    if (a.line == b.line) {
        return L(a.line).body.substr((size_t)a.col, (size_t)(b.col - a.col));
    }
    std::string out = L(a.line).body.substr((size_t)a.col);

    for (int i = a.line + 1; i < b.line; i++) {
        out += '\n';
        out += L(i).body;
    }
    out += '\n';
    out += L(b.line).body.substr(0, (size_t)b.col);
    return out;
}

std::string CodeEdit::selected_text() const
{
    return has_selection() ? text_range(sel_min(), sel_max()) : std::string();
}

std::string CodeEdit::all_text() const
{
    std::string out;

    for (int i = 0; i < nlines(); i++) {
        if (i > 0) {
            out += '\n';
        }
        out += L(i).body;
    }
    return out;
}

void CodeEdit::set_caret(Pos p, bool keep_anchor)
{
    if (!bound()) {
        return;
    }
    st->caret = clamp(p);
    if (!keep_anchor) {
        st->anchor = st->caret;
    }
    st->want_x = -1;
    want_visible = true;
    blink_t0 = (float)ImGui::GetTime();
}

void CodeEdit::select(Pos a, Pos b)
{
    if (!bound()) {
        return;
    }
    st->anchor = clamp(a);
    st->caret = clamp(b);
    st->want_x = -1;
    want_visible = true;
}

void CodeEdit::unfocus()
{
    if (is_active && ImGui::GetActiveID() == edit_id) {
        ImGui::ClearActiveID();
    }
    is_active = false;
    comp_open = false;
}

/* ---- raw edits (no undo; callers bracket them with edit_begin/edit_end) --------------------------------------------------- */

void CodeEdit::touched(int line)
{
    if (line >= 0 && line < nlines()) {
        L(line).seg_version = -1;
        L(line).width = -1;
    }
}

void CodeEdit::edit_begin(EditKind k)
{
    if (host != nullptr) {
        host->ed_before_edit(k);
    }
}

void CodeEdit::edit_end()
{
    st->want_x = -1;
    want_visible = true;
    blink_t0 = (float)ImGui::GetTime();
    if (host != nullptr) {
        host->ed_after_edit();
    }
}

/* Removes [a, b). A line keeps its ';~' bytes while its command keeps its place: when two lines join, the bytes of the line whose
 * command head survives stay. */
Pos CodeEdit::erase(Pos a, Pos b)
{
    a = clamp(a);
    b = clamp(b);
    if (b < a) {
        std::swap(a, b);
    }
    if (a == b) {
        return a;
    }
    if (a.line == b.line) {
        L(a.line).body.erase((size_t)a.col, (size_t)(b.col - a.col));
        touched(a.line);
        return a;
    }
    Line& la = L(a.line);
    const Line& lb = L(b.line);
    size_t fa = la.body.find_first_not_of(" \t"), fb = lb.body.find_first_not_of(" \t");
    bool a_keeps = fa != std::string::npos && (int)fa < a.col;
    bool b_keeps = fb != std::string::npos && (int)fb >= b.col;
    std::string raw = a_keeps ? la.raw : b_keeps ? lb.raw : std::string();

    la.body = la.body.substr(0, (size_t)a.col) + lb.body.substr((size_t)b.col);
    la.raw = raw;
    lines->erase(lines->begin() + a.line + 1, lines->begin() + b.line + 1);
    touched(a.line);
    return a;
}

Pos CodeEdit::insert_at(Pos p, const std::string& t, bool paste)
{
    p = clamp(p);
    std::vector<std::string> parts = split_lines(t);

    if (parts.size() == 1) {
        L(p.line).body.insert((size_t)p.col, parts[0]);
        if (paste) {
            extract_raw(L(p.line));
        }
        touched(p.line);
        return clamp(Pos{ p.line, p.col + (int)parts[0].size() });
    }
    Line& l = L(p.line);
    std::string before = l.body.substr(0, (size_t)p.col), after = l.body.substr((size_t)p.col);
    size_t fh = l.body.find_first_not_of(" \t");
    bool head_after = fh == std::string::npos || (int)fh >= p.col; /* the line's code is behind the caret: its bytes go down with it */
    std::string raw = l.raw;
    std::vector<Line> add(parts.size() - 1);

    l.body = before + parts[0];
    l.raw = head_after ? std::string() : raw;
    for (size_t k = 1; k < parts.size(); k++) {
        add[k - 1].body = parts[k];
    }
    add.back().body += after;
    add.back().raw = head_after ? raw : std::string();
    if (paste) {
        extract_raw(l);
        for (Line& a : add) {
            extract_raw(a);
        }
    }
    touched(p.line);
    int end_col = (int)parts.back().size();

    lines->insert(lines->begin() + p.line + 1, add.begin(), add.end());
    return clamp(Pos{ p.line + (int)parts.size() - 1, end_col });
}

/* ---- editing commands ----------------------------------------------------------------------------------------------------- */

void CodeEdit::replace_range(Pos a, Pos b, const std::string& t, EditKind kind, bool select_it)
{
    if (!bound()) {
        return;
    }
    a = clamp(a);
    b = clamp(b);
    if (b < a) {
        std::swap(a, b);
    }
    edit_begin(kind);
    Pos p = erase(a, b);
    Pos e = insert_at(p, t, false);

    st->caret = e;
    st->anchor = select_it ? p : e;
    edit_end();
}

void CodeEdit::type_text(const std::string& t)
{
    if (!bound() || t.empty()) {
        return;
    }
    const std::string& b = L(st->caret.line).body;

    if (t == "\"" && auto_close_quotes && view_autocomplete && !has_selection()) {
        int quotes = 0;

        for (int k = 0; k < st->caret.col; k++) {
            quotes += b[(size_t)k] == '"' ? 1 : 0;
        }
        if (st->caret.col < (int)b.size() && b[(size_t)st->caret.col] == '"' && (quotes & 1) == 1) {
            set_caret(Pos{ st->caret.line, st->caret.col + 1 }); /* step over the closing quote */
            return;
        }
        if ((quotes & 1) == 0 && (st->caret.col >= (int)b.size() || !word_char(b[(size_t)st->caret.col]))) {
            Pos p = st->caret;

            replace_range(p, p, "\"\"", EditKind::Type);
            st->caret = st->anchor = Pos{ p.line, p.col + 1 };
            return;
        }
    }
    replace_range(sel_min(), sel_max(), t, EditKind::Type);
}

void CodeEdit::insert_text(const std::string& t)
{
    if (!bound()) {
        return;
    }
    Pos a = sel_min(), b = sel_max();

    edit_begin(EditKind::Other);
    Pos p = erase(a, b);
    Pos e = insert_at(p, t, true);

    st->caret = st->anchor = clamp(e);
    edit_end();
}

void CodeEdit::backspace(bool word)
{
    if (!bound()) {
        return;
    }
    if (has_selection()) {
        replace_range(sel_min(), sel_max(), std::string(), EditKind::Delete);
        return;
    }
    Pos c = st->caret;
    Pos t = word ? word_left(c) : c.col > 0 ? Pos{ c.line, prev_col(c.line, c.col) } : c.line > 0 ? Pos{ c.line - 1, (int)L(c.line - 1).body.size() } : c;

    if (t != c) {
        replace_range(t, c, std::string(), EditKind::Delete);
    }
}

void CodeEdit::del(bool word)
{
    if (!bound()) {
        return;
    }
    if (has_selection()) {
        replace_range(sel_min(), sel_max(), std::string(), EditKind::Delete);
        return;
    }
    Pos c = st->caret;
    const int len = (int)L(c.line).body.size();
    Pos t = word ? word_right(c) : c.col < len ? Pos{ c.line, next_col(c.line, c.col) } : c.line + 1 < nlines() ? Pos{ c.line + 1, 0 } : c;

    if (t != c) {
        replace_range(c, t, std::string(), EditKind::DeleteForward);
    }
}

void CodeEdit::newline(bool keep_indent)
{
    if (!bound()) {
        return;
    }
    Pos a = sel_min();
    const std::string& b = L(a.line).body;
    std::string ind;

    if (keep_indent) {
        int n = std::min(indent_of(b), a.col);

        ind = b.substr(0, (size_t)n);
        /* after a label alone on its line, the commands are indented */
        std::string code = b.substr(0, std::min(comment_start(b), (size_t)a.col));
        std::string c = trim_right(code.substr((size_t)std::min<int>(indent_of(code), (int)code.size())));

        if (!c.empty() && c.back() == ':' && c.find(' ') == std::string::npos && ind.empty()) {
            ind = "    ";
        }
    }
    replace_range(a, sel_max(), "\n" + ind, EditKind::Other);
}

void CodeEdit::insert_line_below(bool above)
{
    if (!bound()) {
        return;
    }
    int ln = st->caret.line;
    std::string ind = L(ln).body.substr(0, (size_t)indent_of(L(ln).body));

    edit_begin(EditKind::Other);
    Line nl;

    nl.body = ind;
    int at = above ? ln : ln + 1;

    lines->insert(lines->begin() + at, nl);
    st->caret = st->anchor = Pos{ at, (int)ind.size() };
    edit_end();
}

/* The lines a command works on: the selection's lines (a selection ending at column 0 leaves that line out), or the caret's. */
static void line_span(const CodeEdit& e, int& a, int& b)
{
    Pos lo = e.sel_min(), hi = e.sel_max();

    a = lo.line;
    b = hi.line;
    if (b > a && hi.col == 0) {
        b--;
    }
}

void CodeEdit::indent(bool outdent)
{
    if (!bound()) {
        return;
    }
    int a, b;

    line_span(*this, a, b);
    if (!outdent && (!has_selection() || sel_min().line == sel_max().line) &&
        !(has_selection() && sel_min().col == 0 && sel_max().col == (int)L(sel_max().line).body.size())) {
        /* plain Tab: spaces to the next stop of 4 */
        int col = sel_min().col;
        int n = 4 - (int)(x_of(sel_min().line, col) / std::max(1.0f, code_font()->CalcTextSizeA(code_font()->FontSize, FLT_MAX, 0.0f, " ").x) + 0.5f) % 4;

        replace_range(sel_min(), sel_max(), std::string((size_t)std::max(1, n), ' '), EditKind::Type);
        return;
    }
    edit_begin(EditKind::Other);
    for (int i = a; i <= b; i++) {
        std::string& t = L(i).body;
        int delta = 0;

        if (outdent) {
            int n = 0;

            if (!t.empty() && t[0] == '\t') {
                n = 1;
            } else {
                while (n < 4 && n < (int)t.size() && t[(size_t)n] == ' ') {
                    n++;
                }
            }
            t.erase(0, (size_t)n);
            delta = -n;
        } else if (!t.empty()) {
            t.insert(0, "    ");
            delta = 4;
        }
        touched(i);
        for (Pos* p : { &st->caret, &st->anchor }) {
            if (p->line == i && !(delta > 0 && p->col == 0)) { /* a selection from a line's start keeps the whole line */
                p->col = std::max(0, p->col + delta);
            }
        }
    }
    st->caret = clamp(st->caret);
    st->anchor = clamp(st->anchor);
    edit_end();
}

void CodeEdit::toggle_comment()
{
    if (!bound()) {
        return;
    }
    int a, b;

    line_span(*this, a, b);
    bool all = true;
    int col = 1 << 30;

    for (int i = a; i <= b; i++) {
        const std::string& t = L(i).body;
        size_t f = t.find_first_not_of(" \t");

        if (f == std::string::npos) {
            continue;
        }
        col = std::min(col, (int)f);
        all = all && t[f] == ';';
    }
    if (col == 1 << 30) {
        return; /* only blank lines */
    }
    edit_begin(EditKind::Other);
    for (int i = a; i <= b; i++) {
        std::string& t = L(i).body;
        size_t f = t.find_first_not_of(" \t");
        int at = 0, delta = 0;

        if (f == std::string::npos) {
            continue;
        }
        if (all) {
            int n = (f + 1 < t.size() && t[f + 1] == ' ') ? 2 : 1;

            t.erase(f, (size_t)n);
            at = (int)f;
            delta = -n;
        } else {
            t.insert((size_t)col, "; ");
            at = col;
            delta = 2;
        }
        touched(i);
        for (Pos* p : { &st->caret, &st->anchor }) {
            if (p->line == i && p->col >= at) {
                p->col = std::max(at, p->col + delta);
            }
        }
    }
    st->caret = clamp(st->caret);
    st->anchor = clamp(st->anchor);
    edit_end();
}

void CodeEdit::move_lines(int dir)
{
    if (!bound()) {
        return;
    }
    int a, b;

    line_span(*this, a, b);
    if ((dir < 0 && a == 0) || (dir > 0 && b + 1 >= nlines())) {
        return;
    }
    edit_begin(EditKind::Other);
    if (dir < 0) {
        std::rotate(lines->begin() + a - 1, lines->begin() + a, lines->begin() + b + 1);
    } else {
        std::rotate(lines->begin() + a, lines->begin() + b + 1, lines->begin() + b + 2);
    }
    st->caret.line += dir;
    st->anchor.line += dir;
    edit_end();
}

void CodeEdit::duplicate_lines()
{
    if (!bound()) {
        return;
    }
    int a, b;

    line_span(*this, a, b);
    edit_begin(EditKind::Other);
    std::vector<Line> add;

    for (int i = a; i <= b; i++) {
        Line l;

        l.body = L(i).body; /* a copy has no original bytes */
        add.push_back(std::move(l));
    }
    lines->insert(lines->begin() + b + 1, add.begin(), add.end());
    st->caret.line += b - a + 1;
    st->anchor.line += b - a + 1;
    edit_end();
}

void CodeEdit::delete_lines()
{
    if (!bound()) {
        return;
    }
    int a, b;

    line_span(*this, a, b);
    edit_begin(EditKind::Other);
    int col = st->caret.col;

    lines->erase(lines->begin() + a, lines->begin() + b + 1);
    if (lines->empty()) {
        lines->emplace_back();
    }
    st->caret = st->anchor = clamp(Pos{ a, col });
    edit_end();
}

static std::string line_clip; /* what the last copy without a selection took (a whole line, pasted above the caret's line) */

void CodeEdit::copy()
{
    if (!bound() || host == nullptr) {
        return;
    }
    if (has_selection()) {
        host->ed_set_clipboard(selected_text());
        line_clip.clear();
    } else {
        line_clip = L(st->caret.line).body + "\n";
        host->ed_set_clipboard(line_clip);
    }
}

void CodeEdit::cut()
{
    if (!bound() || host == nullptr) {
        return;
    }
    copy();
    if (has_selection()) {
        replace_range(sel_min(), sel_max(), std::string(), EditKind::Other);
    } else {
        delete_lines();
    }
}

void CodeEdit::paste()
{
    if (!bound() || host == nullptr) {
        return;
    }
    std::string t = host->ed_clipboard();

    if (t.empty()) {
        return;
    }
    if (!has_selection() && !line_clip.empty() && t == line_clip) {
        /* a whole line copied without a selection goes in above the caret's line */
        Pos c = st->caret;

        edit_begin(EditKind::Other);
        insert_at(Pos{ c.line, 0 }, t, true);
        st->caret = st->anchor = clamp(Pos{ c.line + 1, c.col });
        edit_end();
        return;
    }
    insert_text(t);
}

void CodeEdit::select_all()
{
    if (!bound()) {
        return;
    }
    st->anchor = Pos{ 0, 0 };
    st->caret = Pos{ nlines() - 1, (int)L(nlines() - 1).body.size() };
}

void CodeEdit::select_word_at(Pos p)
{
    p = clamp(p);
    const std::string& b = L(p.line).body;
    int s = p.col, e = p.col;
    int k = s < (int)b.size() ? char_class(b[(size_t)s]) : s > 0 ? char_class(b[(size_t)s - 1]) : 0;

    while (s > 0 && char_class(b[(size_t)s - 1]) == k) {
        s--;
    }
    while (e < (int)b.size() && char_class(b[(size_t)e]) == k) {
        e++;
    }
    select(Pos{ p.line, s }, Pos{ p.line, e });
}

void CodeEdit::select_line_at(int line, bool extend)
{
    line = std::max(0, std::min(line, nlines() - 1));
    Pos end = line + 1 < nlines() ? Pos{ line + 1, 0 } : Pos{ line, (int)L(line).body.size() };

    if (extend) {
        if (Pos{ line, 0 } < st->anchor) {
            st->caret = Pos{ line, 0 };
        } else {
            st->caret = end;
        }
        want_visible = true;
    } else {
        select(Pos{ line, 0 }, end);
    }
}

/* ---- movement ------------------------------------------------------------------------------------------------------------ */

void CodeEdit::move_h(int dir, bool word, bool shift)
{
    if (!bound()) {
        return;
    }
    if (!shift && has_selection() && !word) {
        set_caret(dir < 0 ? sel_min() : sel_max());
        return;
    }
    Pos c = st->caret, p = c;

    if (word) {
        p = dir < 0 ? word_left(c) : word_right(c);
    } else if (dir < 0) {
        p = c.col > 0 ? Pos{ c.line, prev_col(c.line, c.col) } : c.line > 0 ? Pos{ c.line - 1, (int)L(c.line - 1).body.size() } : c;
    } else {
        p = c.col < (int)L(c.line).body.size() ? Pos{ c.line, next_col(c.line, c.col) } : c.line + 1 < nlines() ? Pos{ c.line + 1, 0 } : c;
    }
    set_caret(p, shift);
}

void CodeEdit::move_v(int n, bool shift)
{
    if (!bound()) {
        return;
    }
    Pos c = st->caret;
    float x = st->want_x >= 0 ? st->want_x : x_of(c.line, c.col);
    int line = c.line + n;
    Pos p;

    if (line < 0) {
        p = Pos{ 0, 0 };
    } else if (line >= nlines()) {
        p = Pos{ nlines() - 1, (int)L(nlines() - 1).body.size() };
    } else {
        p = Pos{ line, col_at(line, x) };
    }
    set_caret(p, shift);
    if (line >= 0 && line < nlines()) {
        st->want_x = x;
    }
}

void CodeEdit::home(bool shift, bool doc)
{
    if (!bound()) {
        return;
    }
    if (doc) {
        set_caret(Pos{ 0, 0 }, shift);
        return;
    }
    Pos c = st->caret;
    int first = indent_of(L(c.line).body);

    set_caret(Pos{ c.line, c.col == first ? 0 : first }, shift);
}

void CodeEdit::end(bool shift, bool doc)
{
    if (!bound()) {
        return;
    }
    int line = doc ? nlines() - 1 : st->caret.line;

    set_caret(Pos{ line, (int)L(line).body.size() }, shift);
}

/* ---- completion ---------------------------------------------------------------------------------------------------------- */

void CodeEdit::open_completion(bool explicit_request)
{
    if (!bound() || host == nullptr || !view_autocomplete) {
        comp_open = false;
        return;
    }
    comp_explicit = explicit_request;
    comp_line = st->caret.line;
    comp_sel = 0;
    comp_open = true;
    refresh_completion();
}

void CodeEdit::refresh_completion()
{
    if (!comp_open) {
        return;
    }
    if (has_selection() || st->caret.line != comp_line || host == nullptr) {
        comp_open = false;
        return;
    }
    std::vector<CompItem> items;
    int start = 0;
    std::string keep = comp_sel >= 0 && comp_sel < (int)comp_items.size() ? comp_items[(size_t)comp_sel].label : std::string();

    if (!host->ed_complete(*lines, st->caret, comp_explicit, start, items) || items.empty()) {
        comp_open = false;
        return;
    }
    if (start != comp_start) {
        keep.clear();
    }
    comp_items = std::move(items);
    comp_start = start;
    comp_sel = 0;
    for (size_t i = 0; i < comp_items.size() && !keep.empty(); i++) {
        if (comp_items[i].label == keep) {
            comp_sel = (int)i;
        }
    }
}

void CodeEdit::completion_move(int d)
{
    if (comp_items.empty()) {
        return;
    }
    int n = (int)comp_items.size();

    comp_sel = std::max(0, std::min(n - 1, comp_sel + d));
}

bool CodeEdit::accept_completion()
{
    if (!comp_open || comp_items.empty() || !bound()) {
        return false;
    }
    CompItem it = comp_items[(size_t)std::max(0, std::min(comp_sel, (int)comp_items.size() - 1))];
    Pos c = st->caret;
    Pos a{ c.line, std::min(comp_start, c.col) }, b = c;
    const std::string& body = L(c.line).body;

    /* the rest of the word under the caret is replaced too, and an auto-closed quote after a quoted name */
    while (b.col < (int)body.size() && (word_char(body[(size_t)b.col]) || body[(size_t)b.col] == '.')) {
        b.col++;
    }
    if (!it.insert.empty() && it.insert.back() == '"' && b.col < (int)body.size() && body[(size_t)b.col] == '"') {
        b.col++;
    }
    comp_open = false;
    replace_range(a, b, it.insert, EditKind::Other);
    if (it.kind == 1) {
        open_completion(false); /* an argument name: its values next */
    }
    return true;
}

/* ---- input --------------------------------------------------------------------------------------------------------------- */

void CodeEdit::begin_child(const char* id, ImVec2 size)
{
    /* the editor is a well (tk_ui.h) */
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 2.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tk::ui::pal().well);
    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void CodeEdit::handle_keys(const EdView& v)
{
    ImGuiIO& io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift, alt = io.KeyAlt;
    auto pressed = [&](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, edit_id); };
    auto chord = [&](ImGuiKey k, bool c, bool s, bool a) { return ctrl == c && shift == s && alt == a && pressed(k); };
    bool any = false;
    const int page = std::max(1, (int)((view_max.y - view_min.y) / last_lh) - 1);
    const bool ro = v.readonly;

    if (comp_open) {
        if (pressed(ImGuiKey_DownArrow)) {
            completion_move(1);
            return;
        }
        if (pressed(ImGuiKey_UpArrow)) {
            completion_move(-1);
            return;
        }
        if (pressed(ImGuiKey_PageDown)) {
            completion_move(8);
            return;
        }
        if (pressed(ImGuiKey_PageUp)) {
            completion_move(-8);
            return;
        }
        if (pressed(ImGuiKey_Escape)) {
            comp_open = false;
            return;
        }
        if (!ctrl && !alt && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || pressed(ImGuiKey_Tab))) {
            /* the typed word already is the chosen item: the key does its own job (never swallow a newline) */
            const CompItem& it = comp_items[(size_t)std::max(0, std::min(comp_sel, (int)comp_items.size() - 1))];
            const std::string& b = L(st->caret.line).body;
            std::string typed = b.substr((size_t)std::min(comp_start, st->caret.col), (size_t)std::max(0, st->caret.col - comp_start));

            if (typed != it.insert) {
                accept_completion();
                return;
            }
            comp_open = false;
        }
    }
    if (ctrl && !alt && pressed(ImGuiKey_Space) && !ro) {
        open_completion(true);
        return;
    }
    /* movement */
    if (!alt && pressed(ImGuiKey_LeftArrow)) {
        move_h(-1, ctrl, shift);
        any = true;
    } else if (!alt && pressed(ImGuiKey_RightArrow)) {
        move_h(1, ctrl, shift);
        any = true;
    } else if (alt && !ctrl && pressed(ImGuiKey_UpArrow) && !ro) {
        if (shift) {
            duplicate_lines();
            int n = sel_max().line - sel_min().line + 1;
            st->caret.line -= n;
            st->anchor.line -= n;
        } else {
            move_lines(-1);
        }
        any = true;
    } else if (alt && !ctrl && pressed(ImGuiKey_DownArrow) && !ro) {
        if (shift) {
            duplicate_lines();
        } else {
            move_lines(1);
        }
        any = true;
    } else if (!alt && ctrl && pressed(ImGuiKey_UpArrow)) {
        ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - last_lh));
    } else if (!alt && ctrl && pressed(ImGuiKey_DownArrow)) {
        ImGui::SetScrollY(ImGui::GetScrollY() + last_lh);
    } else if (!alt && pressed(ImGuiKey_UpArrow)) {
        move_v(-1, shift);
        any = true;
    } else if (!alt && pressed(ImGuiKey_DownArrow)) {
        move_v(1, shift);
        any = true;
    } else if (pressed(ImGuiKey_PageUp)) {
        move_v(-page, shift);
        any = true;
    } else if (pressed(ImGuiKey_PageDown)) {
        move_v(page, shift);
        any = true;
    } else if (pressed(ImGuiKey_Home)) {
        home(shift, ctrl);
        any = true;
    } else if (pressed(ImGuiKey_End)) {
        end(shift, ctrl);
        any = true;
    }
    /* editing keys */
    else if (!ro && !alt && pressed(ImGuiKey_Backspace)) {
        backspace(ctrl);
        any = true;
    } else if (!ro && !alt && shift && !ctrl && pressed(ImGuiKey_Delete)) {
        cut();
        any = true;
    } else if (!ro && !alt && pressed(ImGuiKey_Delete)) {
        del(ctrl);
        any = true;
    } else if (!ro && !alt && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter))) {
        if (ctrl) {
            insert_line_below(shift);
        } else {
            newline();
        }
        any = true;
    } else if (!ro && !ctrl && !alt && pressed(ImGuiKey_Tab)) {
        indent(shift);
        any = true;
    } else if (pressed(ImGuiKey_Escape)) {
        if (has_selection()) {
            set_caret(st->caret);
        }
    } else if (chord(ImGuiKey_A, true, false, false)) {
        select_all();
    } else if (chord(ImGuiKey_C, true, false, false) || chord(ImGuiKey_Insert, true, false, false)) {
        copy();
    } else if (!ro && chord(ImGuiKey_X, true, false, false)) {
        cut();
        any = true;
    } else if (!ro && (chord(ImGuiKey_V, true, false, false) || chord(ImGuiKey_Insert, false, true, false))) {
        paste();
        any = true;
    } else if (!ro && chord(ImGuiKey_Z, true, false, false)) {
        host->ed_undo(false);
        any = true;
    } else if (!ro && (chord(ImGuiKey_Y, true, false, false) || chord(ImGuiKey_Z, true, true, false))) {
        host->ed_undo(true);
        any = true;
    } else if (!ro && (chord(ImGuiKey_Slash, true, false, false) || chord(ImGuiKey_KeypadDivide, true, false, false))) {
        toggle_comment();
        any = true;
    } else if (!ro && chord(ImGuiKey_D, true, false, false)) {
        duplicate_lines();
        any = true;
    } else if (!ro && chord(ImGuiKey_K, true, true, false)) {
        delete_lines();
        any = true;
    } else if (chord(ImGuiKey_L, true, false, false)) {
        /* select the line; again: one more line */
        if (!has_selection()) {
            select_line_at(st->caret.line, false);
        } else {
            Pos lo = sel_min(), hi = sel_max();
            int next = hi.line + 1;

            st->anchor = lo;
            st->caret = next < nlines() ? Pos{ next, 0 } : Pos{ nlines() - 1, (int)L(nlines() - 1).body.size() };
            want_visible = true;
        }
    } else if (!ro && chord(ImGuiKey_RightBracket, true, false, false)) {
        indent(false);
        any = true;
    } else if (!ro && chord(ImGuiKey_LeftBracket, true, false, false)) {
        indent(true);
        any = true;
    }
    if (any) {
        refresh_completion();
    }
    /* typed characters (Ctrl alone is a shortcut; Ctrl+Alt is AltGr on Windows keyboards and types) */
    if (!ro && !(ctrl && !alt) && !io.InputQueueCharacters.empty()) {
        char last = 0;
        bool typed = false;

        for (ImWchar c : io.InputQueueCharacters) {
            if (c < 0x20 || c == 0x7F) {
                continue;
            }
            char u[8] = {};

            ImTextCharToUtf8(u, c);
            type_text(u);
            last = c < 0x80 ? (char)c : 'a';
            typed = true;
        }
        if (typed) {
            if (v.autocomplete && (word_char(last) || last == '.' || last == '=' || last == '"' || last == ',')) {
                if (comp_open) {
                    refresh_completion();
                    if (!comp_open && (last == '=' || last == ',' || last == '"')) {
                        open_completion(false);
                    }
                } else {
                    open_completion(false);
                }
            } else {
                comp_open = false;
            }
        }
    }
}

void CodeEdit::handle_mouse(bool text_hov, bool gutter_hov, const ImRect& text_rect)
{
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& g = *GImGui;
    ImGuiWindow* win = g.CurrentWindow;
    const ImVec2 m = io.MousePos;

    if ((text_hov || gutter_hov) && io.MouseClicked[0]) {
        if (!is_active) {
            ImGui::SetActiveID(edit_id, win);
            ImGui::SetFocusID(edit_id, win);
            ImGui::FocusWindow(win);
            is_active = true;
        }
        comp_open = false;
        blink_t0 = (float)ImGui::GetTime();
        Pos p = pos_at(m);

        if (gutter_hov) {
            select_line_at(p.line, io.KeyShift);
            drag_mode = 3;
            drag_origin_a = st->anchor;
            drag_origin_b = st->caret;
            dragging = true;
            return;
        }
        int clicks = io.MouseClickedCount[0];

        if (io.KeyCtrl && clicks == 1) {
            /* Ctrl+click on a label reference: jump */
            Line& l = L(p.line);
            float x = text_origin.x;

            for (const Seg& sg : l.segs) {
                float w = code_font()->CalcTextSizeA(code_font()->FontSize, FLT_MAX, 0.0f, sg.text.c_str()).x;

                if (!sg.label.empty() && m.x >= x && m.x < x + w && host != nullptr) {
                    set_caret(p);
                    host->ed_jump_label(sg.label);
                    return;
                }
                x += w;
            }
        }
        if (clicks >= 3) {
            select_line_at(p.line, false);
            drag_mode = 3;
        } else if (clicks == 2) {
            select_word_at(p);
            drag_mode = 2;
        } else {
            set_caret(p, io.KeyShift);
            drag_mode = 1;
        }
        drag_origin_a = sel_min();
        drag_origin_b = sel_max();
        dragging = true;
        want_visible = false;
        return;
    }
    if ((text_hov || gutter_hov) && io.MouseClicked[1]) {
        if (!is_active) {
            ImGui::SetActiveID(edit_id, win);
            ImGui::SetFocusID(edit_id, win);
            ImGui::FocusWindow(win);
            is_active = true;
        }
        comp_open = false;
        Pos p = pos_at(m);

        if (!has_selection() || p < sel_min() || sel_max() < p) {
            set_caret(p);
        }
        ImGui::OpenPopup("##edctx");
    }
    if (dragging) {
        {
            /* also on the frame of the release: the selection ends where the button went up */
            Pos p = pos_at(m);

            if (drag_mode == 2) {
                Pos s = p, e = p;
                const std::string& b = L(p.line).body;
                int k = p.col < (int)b.size() ? char_class(b[(size_t)p.col]) : -1;

                while (k >= 0 && s.col > 0 && char_class(b[(size_t)s.col - 1]) == k) {
                    s.col--;
                }
                while (k >= 0 && e.col < (int)b.size() && char_class(b[(size_t)e.col]) == k) {
                    e.col++;
                }
                if (p < drag_origin_a) {
                    st->anchor = drag_origin_b;
                    st->caret = s;
                } else {
                    st->anchor = drag_origin_a;
                    st->caret = std::max(e, drag_origin_b < e ? e : drag_origin_b);
                }
            } else if (drag_mode == 3) {
                if (p.line < drag_origin_a.line) {
                    st->anchor = drag_origin_b;
                    st->caret = Pos{ p.line, 0 };
                } else {
                    st->anchor = drag_origin_a;
                    st->caret = p.line + 1 < nlines() ? Pos{ p.line + 1, 0 } : Pos{ p.line, (int)L(p.line).body.size() };
                }
            } else {
                st->caret = p;
            }
            st->want_x = -1;
            /* drag past the edges: scroll */
            if (!io.MouseDown[0]) {
                dragging = false;
            } else if (m.y < text_rect.Min.y) {
                ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - last_lh));
            } else if (m.y > text_rect.Max.y) {
                ImGui::SetScrollY(ImGui::GetScrollY() + last_lh);
            }
            if (dragging && m.x < text_rect.Min.x) {
                ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - 20.0f));
            } else if (dragging && m.x > text_rect.Max.x) {
                ImGui::SetScrollX(ImGui::GetScrollX() + 20.0f);
            }
        }
    }
}

void CodeEdit::ensure_visible()
{
    if (want_reveal && bound()) {
        Pos p = clamp(reveal_pos);
        Pos keep = st->caret;

        want_reveal = false;
        st->caret = p; /* measure the position as if it were the caret, then put the caret back */
        want_visible = true;
        ensure_visible();
        st->caret = keep;
        return;
    }
    if (!want_visible || !bound()) {
        return;
    }
    want_visible = false;
    /* a click in the editor holds the mouse button: the view stays where it is until the button goes up (dragging past an edge
     * scrolls by itself in handle_mouse), so the release lands on the line that was pressed */
    if (dragging && ImGui::GetIO().MouseDown[0]) {
        return;
    }
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    float sy = win->ScrollTarget.y < FLT_MAX ? win->ScrollTarget.y : win->Scroll.y;
    float sx = win->ScrollTarget.x < FLT_MAX ? win->ScrollTarget.x : win->Scroll.x;
    /* the horizontal scroll bar can cover the last row: keep the caret's line clear of it */
    const float vh = view_max.y - view_min.y - (win->ScrollbarX ? ImGui::GetStyle().ScrollbarSize : 0.0f), vw = view_max.x - view_min.x;
    const float y = (float)st->caret.line * last_lh;
    const float x = x_of(st->caret.line, st->caret.col);

    if (y < sy) {
        ImGui::SetScrollY(y);
    } else if (y + last_lh > sy + vh) {
        ImGui::SetScrollY(y + last_lh - vh);
    }
    if (x < sx) {
        ImGui::SetScrollX(std::max(0.0f, x - 40.0f));
    } else if (x > sx + vw - 24.0f) {
        ImGui::SetScrollX(x - vw + 80.0f);
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------------------------- */

bool CodeEdit::body(const EdView& v)
{
    ImGuiContext& g = *GImGui;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    ImGuiIO& io = ImGui::GetIO();

    view_autocomplete = v.autocomplete;
    if (!v.autocomplete) {
        comp_open = false;
    }
    edit_id = win->GetID("##code");
    if (!bound() || host == nullptr) {
        ImGui::EndChild();
        return false;
    }
    if (lines->empty()) {
        lines->emplace_back();
    }
    st->caret = clamp(st->caret);
    st->anchor = clamp(st->anchor);
    const float lh = line_h();
    const float fs = code_font()->FontSize;
    ImFont* font = code_font();
    const float digit = code_font()->CalcTextSizeA(code_font()->FontSize, FLT_MAX, 0.0f, "0").x;
    const float gutter_w = digit * 10.0f + 16.0f;
    float maxw = 0;

    last_lh = lh;
    for (Line& l : *lines) {
        host->ed_colorize(l);
        if (l.width < 0) {
            l.width = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, l.body.c_str()).x + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, l.ghost.c_str()).x;
        }
        maxw = std::max(maxw, l.width);
    }
    const ImRect inner = win->InnerRect;
    const float vis_h = inner.GetHeight();
    ImVec2 start = ImGui::GetCursorScreenPos();
    ImVec2 content(gutter_w + 6.0f + maxw + 80.0f, (float)nlines() * lh + std::max(0.0f, vis_h * 0.5f));

    text_origin = ImVec2(start.x + gutter_w + 6.0f, start.y);
    ImGui::ItemSize(content);
    ImGui::ItemAdd(ImRect(start, ImVec2(start.x + content.x, start.y + content.y)), edit_id, nullptr, ImGuiItemFlags_NoNav);
    const ImRect text_rect(ImVec2(inner.Min.x + gutter_w, inner.Min.y), inner.Max);
    const ImRect gutter_rect(inner.Min, ImVec2(inner.Min.x + gutter_w, inner.Max.y));

    view_min = text_rect.Min;
    view_max = text_rect.Max;
    top_line = std::max(0, (int)std::floor((inner.Min.y - text_origin.y) / lh + 0.5f));

    if (want_focus) {
        ImGui::SetActiveID(edit_id, win);
        ImGui::SetFocusID(edit_id, win);
        ImGui::FocusWindow(win);
        want_focus = false;
        blink_t0 = (float)ImGui::GetTime();
    }
    is_active = g.ActiveId == edit_id;
    const bool win_hov = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !comp_hovered;
    const bool text_hov = win_hov && text_rect.Contains(io.MousePos);
    const bool gutter_hov = win_hov && gutter_rect.Contains(io.MousePos);

    if (text_hov) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    handle_mouse(text_hov, gutter_hov, text_rect);
    if (is_active && io.MouseClicked[0] && !text_hov && !gutter_hov && !comp_hovered && !dragging) {
        ImGui::ClearActiveID();
        is_active = false;
        comp_open = false;
    }
    if (is_active) {
        static const ImGuiKey owned[] = { ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_PageUp,
                                          ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Enter, ImGuiKey_KeypadEnter,
                                          ImGuiKey_Backspace, ImGuiKey_Delete, ImGuiKey_Tab, ImGuiKey_Escape };

        for (ImGuiKey k : owned) {
            ImGui::SetKeyOwner(k, edit_id);
        }
        g.ActiveIdUsingNavDirMask = 0xF;
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            Pos before = st->caret;

            handle_keys(v);
            if (st->caret != before) {
                blink_t0 = (float)ImGui::GetTime();
            }
        }
        g.WantTextInputNextFrame = 1;
    }
    if (comp_open && st->caret.line != comp_line) {
        comp_open = false;
    }
    ensure_visible();

    /* ---- the text ---- */
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int first = std::max(0, (int)std::floor((inner.Min.y - text_origin.y) / lh));
    const int last = std::min(nlines() - 1, (int)std::floor((inner.Max.y - text_origin.y) / lh));
    const Pos smin = sel_min(), smax = sel_max();
    const bool blink_on = is_active && (!io.ConfigInputTextCursorBlink || std::fmod((float)ImGui::GetTime() - blink_t0, 1.2f) < 0.8f);
    const float space_w = code_font()->CalcTextSizeA(code_font()->FontSize, FLT_MAX, 0.0f, " ").x;
    /* the bold code face (Font::MonoBold) for commands of flow control and directives; the text keeps the regular face's columns */
    ImFont* bold = tk::ui::font(tk::ui::Font::MonoBold);
    const bool bold_same_advance =
        bold != nullptr && std::fabs(bold->CalcTextSizeA(fs, FLT_MAX, 0.0f, "MW_0").x - font->CalcTextSizeA(fs, FLT_MAX, 0.0f, "MW_0").x) < 0.01f;
    std::vector<std::pair<int, int>> hits;
    const std::string* hot_label = nullptr;
    int hover_line = -1;

    dl->PushClipRect(text_rect.Min, text_rect.Max, true);
    for (int i = first; i <= last; i++) {
        Line& l = L(i);
        const float y = text_origin.y + (float)i * lh;
        const float ty = y + std::floor((lh - fs) * 0.5f);

        if (is_active && i == st->caret.line && !has_selection()) {
            dl->AddRectFilled(ImVec2(text_rect.Min.x, y), ImVec2(text_rect.Max.x, y + lh), tk::ui::pal().cur_line);
        }
        if (has_selection() && i >= smin.line && i <= smax.line) {
            int c0 = i == smin.line ? smin.col : 0, c1 = i == smax.line ? smax.col : (int)l.body.size();
            float x0 = text_origin.x + x_of(i, c0), x1 = text_origin.x + x_of(i, c1) + (i < smax.line ? space_w : 0.0f);

            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + lh), is_active ? ImGui::GetColorU32(ImGuiCol_TextSelectedBg) : tk::ui::mix(tk::ui::pal().well, tk::ui::pal().sel, 0.6f));
        }
        int cur_hit = -1;

        hits.clear();
        host->ed_line_hits(i, hits, cur_hit);
        for (size_t k = 0; k < hits.size(); k++) {
            const char* t = l.disp.c_str();
            int c0 = hits[k].first, c1 = hits[k].first + hits[k].second;

            if (c1 > (int)l.disp.size()) {
                continue;
            }
            float x0 = text_origin.x + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t, t + c0).x, x1 = text_origin.x + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t, t + c1).x;

            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + lh), hit_fill((int)k == cur_hit));
            if ((int)k == cur_hit) {
                dl->AddRect(ImVec2(std::floor(x0) + 0.5f, y + 0.5f), ImVec2(std::floor(x1) - 0.5f, y + lh - 0.5f), tk::ui::pal().accent);
            }
        }
        float x = text_origin.x;

        for (const Seg& sg : l.segs) {
            float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, sg.text.c_str()).x;

            if (sg.bold && bold != nullptr) {
                if (bold_same_advance) {
                    dl->AddText(bold, fs, ImVec2(x, ty), sg.col, sg.text.c_str());
                } else {
                    /* a bold face whose advances differ (a synthesised bold): each character at the regular face's place */
                    const char* t = sg.text.c_str();
                    const char* e = t + sg.text.size();
                    float cx = x;

                    while (t < e) {
                        const char* n = t + 1;

                        while (n < e && ((unsigned char)*n & 0xC0) == 0x80) {
                            n++;
                        }
                        dl->AddText(bold, fs, ImVec2(cx, ty), sg.col, t, n);
                        cx += font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t, n).x;
                        t = n;
                    }
                }
            } else {
                dl->AddText(ImVec2(x, ty), sg.col, sg.text.c_str());
            }
            if (!sg.label.empty()) {
                bool hot = text_hov && io.MousePos.y >= y && io.MousePos.y < y + lh && io.MousePos.x >= x && io.MousePos.x < x + w;

                if (hot) { /* a label reference is underlined only under the pointer */
                    dl->AddLine(ImVec2(x, ty + fs), ImVec2(x + w, ty + fs), sg.col, io.KeyCtrl ? 2.0f : 1.0f);
                    hot_label = &sg.label;
                }
            }
            x += w;
        }
        if (!l.ghost.empty()) {
            dl->AddText(ImVec2(x, ty), ghost_col != 0 ? ghost_col : tk::ui::pal().comment, l.ghost.c_str());
        }
        if (l.diag != 0) {
            /* a squiggle under the code (not under the comment) */
            size_t cs = comment_start(l.body);
            std::string code = trim_right(cs == std::string::npos ? l.body : l.body.substr(0, cs));
            int c0 = indent_of(code);

            if (c0 < (int)code.size()) {
                float x0 = text_origin.x + x_of(i, c0), x1 = text_origin.x + x_of(i, (int)code.size());
                ImU32 col = l.diag >= 2 ? tk::ui::pal().err : tk::ui::pal().warn;
                float yb = y + lh - 2.0f;
                bool up = true;

                for (float sx = x0; sx < x1; sx += 3.0f) {
                    float ex = std::min(x1, sx + 3.0f);

                    dl->AddLine(ImVec2(sx, yb + (up ? 0.0f : -2.0f)), ImVec2(ex, yb + (up ? -2.0f : 0.0f)), col, 1.0f);
                    up = !up;
                }
                if (text_hov && io.MousePos.y >= y && io.MousePos.y < y + lh && io.MousePos.x >= x0 && io.MousePos.x <= x1) {
                    hover_line = i;
                }
            }
        }
        if (blink_on && i == st->caret.line) {
            float cx = std::floor(text_origin.x + x_of(i, st->caret.col));

            dl->AddRectFilled(ImVec2(cx, y + 1.0f), ImVec2(cx + 2.0f, y + lh - 1.0f), ImGui::GetColorU32(ImGuiCol_Text));
        }
    }
    dl->PopClipRect();
    if (is_active) {
        ImVec2 cp = screen_pos(st->caret);

        g.PlatformImeData.WantVisible = true;
        g.PlatformImeData.InputPos = ImVec2(cp.x - 1.0f, cp.y);
        g.PlatformImeData.InputLineHeight = lh;
        g.PlatformImeViewport = win->Viewport->ID;
    }

    /* ---- the gutter: line number, command slot, a bar for problems (red errors, yellow warnings) or changes (green) ---- */
    dl->PushClipRect(gutter_rect.Min, gutter_rect.Max, true);
    dl->AddRectFilled(gutter_rect.Min, gutter_rect.Max, tk::ui::pal().well);
    for (int i = first; i <= last; i++) {
        const Line& l = L(i);
        const float y = text_origin.y + (float)i * lh;
        const float ty = y + std::floor((lh - fs) * 0.5f);
        char gb[24];

        if (l.slot >= 0) {
            std::snprintf(gb, sizeof(gb), slot_hex ? "%5d %04X" : "%5d %4d", i + 1, l.slot);
        } else {
            std::snprintf(gb, sizeof(gb), "%5d", i + 1);
        }
        bool caret_line = i >= smin.line && i <= smax.line;

        dl->AddText(ImVec2(gutter_rect.Min.x + 8.0f, ty), caret_line ? tk::ui::pal().text : tk::ui::pal().comment, gb);
        if (l.diag != 0) {
            dl->AddRectFilled(ImVec2(gutter_rect.Min.x, y), ImVec2(gutter_rect.Min.x + 4.0f, y + lh - 1.0f),
                              l.diag >= 2 ? tk::ui::pal().err : tk::ui::pal().warn);
            if (gutter_hov && io.MousePos.y >= y && io.MousePos.y < y + lh) {
                hover_line = i;
            }
        } else if (v.show_diff && l.diff) {
            tk::ui::edited_bar(dl, gutter_rect.Min.x + 3.0f, y, y + lh); /* the teal "changed" bar */
        }
    }
    dl->AddLine(ImVec2(gutter_rect.Max.x - 1.0f, gutter_rect.Min.y), ImVec2(gutter_rect.Max.x - 1.0f, gutter_rect.Max.y), tk::ui::pal().line2);
    dl->PopClipRect();

    if (hot_label != nullptr) {
        if (io.KeyCtrl) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        ImGui::SetTooltip("%s: Ctrl+click to jump there (Back returns)", hot_label->c_str());
    } else if (hover_line >= 0 && !dragging) {
        std::string p = host->ed_line_problems(hover_line);

        if (!p.empty()) {
            ImGui::SetTooltip("%s", p.c_str());
        }
    }
    /* the right-click menu */
    if (ImGui::BeginPopup("##edctx")) {
        if (ImGui::MenuItem("Cut", "Ctrl+X", false, !v.readonly)) {
            cut();
        }
        if (ImGui::MenuItem("Copy", "Ctrl+C")) {
            copy();
        }
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, !v.readonly)) {
            paste();
        }
        if (ImGui::MenuItem("Select all", "Ctrl+A")) {
            select_all();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Toggle comment", "Ctrl+/", false, !v.readonly)) {
            toggle_comment();
        }
        if (ImGui::MenuItem("Duplicate line", "Ctrl+D", false, !v.readonly)) {
            duplicate_lines();
        }
        if (ImGui::MenuItem("Delete line", "Ctrl+Shift+K", false, !v.readonly)) {
            delete_lines();
        }
        if (ImGui::MenuItem("Insert line below", "Ctrl+Enter", false, !v.readonly)) {
            insert_line_below(false);
        }
        host->ed_context_menu();
        ImGui::EndPopup();
        ctx_open = true;
    } else if (ctx_open) {
        ctx_open = false;
        want_focus = true; /* the menu closed: the editor keeps the keyboard */
    }
    ImGui::EndChild();
    comp_was_hovered = comp_hovered;
    comp_hovered = false;
    if (comp_open && (is_active || comp_was_hovered)) {
        draw_completion();
    } else if (is_active && v.autocomplete) {
        draw_signature(v);
    }
    return is_active;
}

void CodeEdit::draw_completion()
{
    ImGuiIO& io = ImGui::GetIO();
    const float lh = last_lh;
    ImVec2 p = screen_pos(Pos{ st->caret.line, std::min(comp_start, st->caret.col) });
    const int rows = std::min<int>(10, (int)comp_items.size());
    const float row_h = ImGui::GetTextLineHeightWithSpacing();
    float w = 160.0f;

    for (const CompItem& it : comp_items) {
        w = std::max(w, ImGui::CalcTextSize(it.label.c_str()).x + std::min(260.0f, ImGui::CalcTextSize(it.detail.c_str()).x) + 40.0f);
    }
    w = std::min(w, 620.0f);
    const float h = row_h * (float)rows + 6.0f;

    if (p.y + lh + h > io.DisplaySize.y) {
        p.y -= h; /* no room below the line: above it */
    } else {
        p.y += lh;
    }
    ImGui::SetNextWindowPos(ImVec2(p.x - 4.0f, p.y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 3.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetColorU32(ImGuiCol_PopupBg));
    if (ImGui::Begin("##sted_complete", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        comp_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGuiListClipper clip;

        clip.Begin((int)comp_items.size(), row_h);
        clip.IncludeItemByIndex(comp_sel);
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                const CompItem& it = comp_items[(size_t)i];
                const tk::ui::Palette& pl = tk::ui::pal();
                /* command, argument, value, label, name, directive: the editor's own colours */
                /* (an argument is what is picked here, so it stays in the text colour rather than the quiet key colour) */
                const ImU32 kind_col[] = { pl.cmd, pl.text, pl.named, pl.link, pl.named, pl.directive };

                ImGui::PushID(i);
                ImVec2 c = ImGui::GetCursorScreenPos();

                if (ImGui::Selectable("##it", i == comp_sel, ImGuiSelectableFlags_None, ImVec2(0, 0))) {
                    comp_sel = i;
                    accept_completion();
                    want_focus = true;
                    ImGui::PopID();
                    break;
                }
                if (i == comp_sel && ImGui::GetScrollMaxY() > 0) {
                    ImGui::SetScrollHereY(-1.0f);
                }
                ImDrawList* dl = ImGui::GetWindowDrawList();
                /* the typed text inside the item: marked like a Find match */
                {
                    std::string typed = st->caret.line < nlines() && comp_start <= st->caret.col
                                            ? L(st->caret.line).body.substr((size_t)comp_start, (size_t)(st->caret.col - comp_start))
                                            : std::string();
                    std::string lab = it.label, low = typed;

                    for (char& ch : lab) {
                        ch = (char)std::tolower((unsigned char)ch);
                    }
                    for (char& ch : low) {
                        ch = (char)std::tolower((unsigned char)ch);
                    }
                    if (!low.empty() && low[0] == '"' && (lab.empty() || lab[0] != '"')) {
                        low.erase(0, 1);
                    }
                    size_t at = low.empty() ? std::string::npos : lab.find(low);

                    if (at != std::string::npos) {
                        float x0 = ImGui::CalcTextSize(it.label.c_str(), it.label.c_str() + at).x;
                        float x1 = ImGui::CalcTextSize(it.label.c_str(), it.label.c_str() + at + low.size()).x;

                        dl->AddRectFilled(ImVec2(c.x + x0, c.y), ImVec2(c.x + x1, c.y + ImGui::GetTextLineHeight()), hit_fill(i == comp_sel));
                    }
                }
                dl->AddText(c, kind_col[std::max(0, std::min(it.kind, 5))], it.label.c_str());
                if (!it.detail.empty()) {
                    float lw = ImGui::CalcTextSize(it.label.c_str()).x;

                    dl->PushClipRect(ImVec2(c.x + lw + 16.0f, c.y), ImVec2(c.x + ImGui::GetContentRegionAvail().x, c.y + row_h), true);
                    dl->AddText(ImVec2(c.x + lw + 16.0f, c.y), pl.dim, it.detail.c_str());
                    dl->PopClipRect();
                }
                ImGui::PopID();
            }
            if (!comp_open) {
                break;
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void CodeEdit::draw_signature(const EdView&)
{
    std::string text, doc;

    if (!host->ed_signature(*lines, st->caret, text, doc) || text.empty()) {
        return;
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 p = screen_pos(Pos{ st->caret.line, indent_of(L(st->caret.line).body) });
    const float pad = 4.0f;
    ImVec2 ts = ImGui::CalcTextSize(text.c_str());
    ImVec2 ds = doc.empty() ? ImVec2(0, 0) : ImGui::CalcTextSize(doc.c_str());
    float w = std::max(ts.x, ds.x) + pad * 2.0f, h = ts.y + (doc.empty() ? 0.0f : ds.y + 2.0f) + pad * 2.0f;

    p.y -= h + 2.0f;
    if (p.y < view_min.y) {
        p.y = view_min.y + (float)(st->caret.line - top_line + 1) * last_lh + 2.0f; /* below the line near the top */
    }
    p.x = std::max(p.x, view_min.x);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(ImGuiCol_PopupBg), 3.0f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), tk::ui::pal().line, 3.0f);
    dl->AddText(ImVec2(p.x + pad, p.y + pad), tk::ui::pal().text, text.c_str());
    if (!doc.empty()) {
        dl->AddText(ImVec2(p.x + pad, p.y + pad + ts.y + 2.0f), tk::ui::pal().dim, doc.c_str());
    }
}

} // namespace sted
} // namespace tk

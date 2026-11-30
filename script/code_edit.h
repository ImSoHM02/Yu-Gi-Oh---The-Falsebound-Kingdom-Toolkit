/*
 * The Falsebound Kingdom Toolkit: the Scripts tab's code editor. One multi-line document (a list of lines) with a free caret, a
 * selection, the usual code-editor keys (MANUAL.md "Scripts tab", "Editor keys"), a gutter (line number, command slot, problem and
 * change bars), syntax colours, Find marks, squiggles under lines with problems, label links (Ctrl+click) and an optional completion
 * popup. Written for the toolkit (no third-party editor widget): it draws with ImGui's draw list and reads ImGui's keyboard and mouse
 * state the way ImGui's own InputText does (it takes the active id and owns the editing keys while it has the focus).
 *
 * The editor does not own the text: it edits the lines of the script the tab binds to it (bind()), and asks its host for everything
 * that belongs to the script language or the tab (colours, undo snapshots, diagnostics, Find marks, completion lists, label jumps).
 * Columns are byte offsets into a line's text (the scripts are ASCII; UTF-8 sequences are stepped over as a whole).
 */
#ifndef TK_CODE_EDIT_H
#define TK_CODE_EDIT_H

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <string>
#include <vector>

namespace tk {
namespace sted {

/* The classes of the syntax colours, shared by both editors so that one class has one colour (tk_ui.h: the cmd, flow, directive,
 * key, num, named, link, str and comment tokens). Each tab decides the classes from its own language's tables. */
enum class Cls : uint8_t {
    Plain,     /* spaces, and words the language does not know (the check marks them) */
    Command,   /* a command */
    Flow,      /* a command that changes where the script goes or lets time pass: conditions, jumps, calls, returns, ends, waits */
    Directive, /* .header, .script, ... */
    Key,       /* an argument's `key=`, and the commas between list items */
    Number,    /* decimal or hex */
    Name,      /* a named value: a name from the argument's table, next / return, a quoted monster, marshal or card name */
    String,    /* text in quotes that is not a name (the message beside a talk line) */
    Label,     /* a label, where it is defined and where it is used */
    Comment,
    Count
};
struct ClsStyle {
    ImU32 col;
    bool bold;
};
ClsStyle cls_style(Cls c);           /* the colour and weight in the current theme */
const char* cls_name(Cls c);         /* "command", "flow", ... (test hooks, MANUAL.md) */
bool cls_by_name(const std::string& name, Cls& out);

/* A coloured run of a line (the segments of a line joined are exactly its text). */
struct Seg {
    std::string text;
    ImU32 col = 0;
    std::string label; /* a reference to this label (Ctrl+click jumps) */
    Cls cls = Cls::Plain;
    bool bold = false; /* drawn in the bold code face, at the regular face's advances (the columns stay where they are) */
};

struct Line {
    std::string body;  /* the text of the line as edited (without the ';~' bytes) */
    std::string raw;   /* hex words of the line's ';~' comment ("" when none): kept with the line, not edited as text */
    std::vector<Seg> segs;
    std::string ghost; /* drawn after the text, not part of it (the ';~' bytes when they are shown) */
    int seg_version = -1;
    float width = -1;  /* width of body + ghost as drawn (with segs) */
    int slot = -1;
    uint8_t diag = 0;  /* 0 none, 1 warning, 2 error */
    uint8_t diff = 0;  /* 1 = not in the original */
    std::string disp;  /* body + ghost: what Find searches */
};

struct Pos {
    int line = 0, col = 0;
};
inline bool operator==(Pos a, Pos b) { return a.line == b.line && a.col == b.col; }
inline bool operator!=(Pos a, Pos b) { return !(a == b); }
inline bool operator<(Pos a, Pos b) { return a.line != b.line ? a.line < b.line : a.col < b.col; }
inline bool operator<=(Pos a, Pos b) { return !(b < a); }

/* Caret and selection of one script (kept per script by the tab). */
struct EdState {
    Pos caret, anchor;  /* the selection is [min, max) of the two; none when equal */
    float want_x = -1;  /* the column Up/Down keep (pixels), -1 = the caret's own */
};

/* How an edit groups in the undo history: a run of typed characters (or of Backspaces, or of Deletes) is one step. */
enum class EditKind { Type, Delete, DeleteForward, Other };

/* A completion item: `label` is shown, `insert` replaces the typed prefix, `detail` is shown greyed beside it. */
struct CompItem {
    std::string label, insert, detail;
    int kind = 0; /* 0 command, 1 argument, 2 value, 3 label, 4 name, 5 directive */
};

class CodeEditHost {
public:
    virtual ~CodeEditHost() = default;
    /* Before an edit of `kind`; the host keeps an undo snapshot (or merges with the last one when it continues a run). */
    virtual void ed_before_edit(EditKind kind) = 0;
    /* After an edit (lines changed). */
    virtual void ed_after_edit() = 0;
    /* Fills segs/disp/ghost of the line when they are out of date. */
    virtual void ed_colorize(Line& l) = 0;
    /* Find marks on a line: (col, len) and the index into `out` of the current match (-1 none). */
    virtual void ed_line_hits(int line, std::vector<std::pair<int, int>>& out, int& current) = 0;
    /* The problems of a line, one per text line ("" when none). */
    virtual std::string ed_line_problems(int line) = 0;
    /* Ctrl+click on a label reference. */
    virtual void ed_jump_label(const std::string& label) = 0;
    /* Completion at the caret: the items and the column where the replaced prefix starts (false = nothing to offer). */
    virtual bool ed_complete(const std::vector<Line>& lines, Pos caret, bool explicit_request, int& start_col, std::vector<CompItem>& out) = 0;
    /* A one-line hint for the command on the caret's line (the signature), and the argument the caret is in ("" none). */
    virtual bool ed_signature(const std::vector<Line>& lines, Pos caret, std::string& text, std::string& doc) = 0;
    /* Extra items of the right-click menu (the caret is already at the click). */
    virtual void ed_context_menu() = 0;
    /* Undo / Redo of the script (Ctrl+Z, Ctrl+Y, Ctrl+Shift+Z). */
    virtual void ed_undo(bool redo) = 0;
    /* Clipboard (test runs keep their own). */
    virtual std::string ed_clipboard() = 0;
    virtual void ed_set_clipboard(const std::string& text) = 0;
};

/* Drawing options of one frame. */
struct EdView {
    bool show_diff = true;     /* green change bars */
    bool autocomplete = true;  /* the completion popup, the signature hint and the closing quote */
    bool readonly = false;
};

class CodeEdit {
public:
    /* The lines and the caret of the current script (both owned by the host; valid until the next bind). */
    void bind(std::vector<Line>* lines, EdState* st);
    void set_host(CodeEditHost* h) { host = h; }

    /* Draws the editor in a child window of `size` and handles its input. `inside` runs right after the child begins (the host's
     * scroll requests). Returns true while the editor has the keyboard. */
    template <typename F>
    bool draw(const char* id, ImVec2 size, const EdView& v, F&& inside)
    {
        ImGui::PushFont(code_font()); /* the code face (tk_ui.h Font::Mono) for the text, the gutter and the popups */
        begin_child(id, size);
        inside(line_h());
        bool r = body(v);
        ImGui::PopFont();
        return r;
    }
    /* The editor's face: the toolkit's monospace code face (every measure and hit test uses it, also outside draw). */
    static ImFont* code_font();

    /* ---- state ---- */
    Pos caret() const { return st != nullptr ? st->caret : Pos{}; }
    Pos anchor() const { return st != nullptr ? st->anchor : Pos{}; }
    bool has_selection() const { return st != nullptr && st->caret != st->anchor; }
    Pos sel_min() const { return st == nullptr ? Pos{} : st->caret < st->anchor ? st->caret : st->anchor; }
    Pos sel_max() const { return st == nullptr ? Pos{} : st->caret < st->anchor ? st->anchor : st->caret; }
    std::string selected_text() const;
    std::string text_range(Pos a, Pos b) const;
    std::string all_text() const; /* bodies joined with '\n' */
    Pos clamp(Pos p) const;
    void set_caret(Pos p, bool keep_anchor = false); /* scrolls it into view */
    void select(Pos a, Pos b);                       /* anchor a, caret b */
    bool active() const { return is_active; }
    void focus() { want_focus = true; }
    void unfocus();
    float line_h() const;
    /* Where a text position is on the screen (last frame's layout; test hooks). */
    ImVec2 screen_pos(Pos p) const;
    ImVec2 gutter_pos(int line) const { return ImVec2(view_min.x - 24.0f, text_origin.y + ((float)line + 0.5f) * last_lh); }
    bool line_visible(int line) const;
    void scroll_into_view() { want_visible = true; }
    /* Scrolls so that a text position is visible (both ways) without moving the caret: the test hooks' clicks and drags. */
    void reveal(Pos p) { reveal_pos = p; want_reveal = true; }
    int first_visible_line() const { return top_line; }

    /* ---- editing (each one is an undo step through the host) ---- */
    void type_text(const std::string& t);    /* as typed (replaces the selection; closing quote when enabled) */
    void insert_text(const std::string& t);  /* as pasted (replaces the selection; ';~' parts become the line's bytes) */
    void replace_range(Pos a, Pos b, const std::string& t, EditKind kind = EditKind::Other, bool select_it = false);
    void backspace(bool word);
    void del(bool word);
    void newline(bool keep_indent = true);
    void indent(bool outdent);
    void toggle_comment();
    void move_lines(int dir);
    void duplicate_lines();
    void delete_lines();
    void insert_line_below(bool above);
    void cut();
    void copy();
    void paste();
    void select_all();
    void select_word_at(Pos p);
    void select_line_at(int line, bool extend);

    /* ---- caret movement ---- */
    void move_h(int dir, bool word, bool shift);
    void move_v(int lines, bool shift);
    void home(bool shift, bool doc);
    void end(bool shift, bool doc);

    /* ---- completion ---- */
    bool popup_open() const { return comp_open; }
    void open_completion(bool explicit_request);
    void close_completion() { comp_open = false; }
    bool accept_completion();
    const std::vector<CompItem>& completion_items() const { return comp_items; }
    int completion_index() const { return comp_sel; }
    void completion_move(int d);

    /* Ownership check for edits from outside (the tab's buttons): true when bound. */
    bool bound() const { return lines != nullptr && st != nullptr; }
    bool auto_close_quotes = true;
    bool slot_hex = false; /* the gutter shows Line::slot as four hex digits (a byte offset) instead of a decimal slot */
    ImU32 ghost_col = 0;   /* colour of Line::ghost (0 = the comment colour) */

private:
    Pos reveal_pos;
    bool want_reveal = false;
    CodeEditHost* host = nullptr;
    std::vector<Line>* lines = nullptr;
    EdState* st = nullptr;

    bool is_active = false, want_focus = false, want_visible = false;
    bool dragging = false;
    int drag_mode = 0; /* 1 chars, 2 words, 3 lines */
    Pos drag_origin_a, drag_origin_b;
    float blink_t0 = 0;
    int top_line = 0;
    /* last frame's layout */
    ImVec2 text_origin{ 0, 0 };    /* screen position of line 0, column 0 (scroll included) */
    ImVec2 view_min{ 0, 0 }, view_max{ 0, 0 }; /* the visible text area */
    float last_lh = 16.0f;
    ImGuiID edit_id = 0;
    bool view_autocomplete = true;

    /* completion */
    bool comp_open = false;
    int comp_start = 0, comp_line = -1, comp_sel = 0;
    std::vector<CompItem> comp_items;
    bool comp_explicit = false;
    bool comp_hovered = false, comp_was_hovered = false;
    bool ctx_open = false;

    void begin_child(const char* id, ImVec2 size);
    bool body(const EdView& v);
    void handle_keys(const EdView& v);
    void handle_mouse(bool text_hov, bool gutter_hov, const ImRect& text_rect);
    void draw_completion();
    void draw_signature(const EdView& v);
    void ensure_visible();
    void refresh_completion();

    /* text helpers */
    Line& L(int i) { return (*lines)[(size_t)i]; }
    const Line& L(int i) const { return (*lines)[(size_t)i]; }
    int nlines() const { return lines == nullptr ? 0 : (int)lines->size(); }
    float x_of(int line, int col) const;
    int col_at(int line, float x) const;
    Pos pos_at(ImVec2 mouse) const;
    int next_col(int line, int col) const;
    int prev_col(int line, int col) const;
    Pos word_left(Pos p) const;
    Pos word_right(Pos p) const;
    Pos erase(Pos a, Pos b);
    Pos insert_at(Pos p, const std::string& t, bool paste);
    void touched(int line);
    void edit_begin(EditKind k);
    void edit_end();
    void caret_moved();
};

/* Test hooks (`expectclass`): checks that the run of `l` whose text is `text` has class `cls` (a cls_name) and that class's colour and
 * weight in the current theme. Returns "" when it does, else what it found. `found` gets a short description either way. */
std::string check_class(const Line& l, const std::string& text, const std::string& cls, std::string* found = nullptr);

/* Helpers the tab shares. */
size_t comment_start(const std::string& s); /* the first ';' outside quotes, or npos */
int indent_of(const std::string& s);        /* leading spaces and tabs */
bool word_char(char c);

} // namespace sted
} // namespace tk

#endif

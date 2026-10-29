/*
 * The Falsebound Kingdom Toolkit: the Cut-scenes tab (event script editor). The game's cut-scenes are one block of byte code in main.dol
 * (EVENTS.md): the tab shows the 52 scripts in a list, one at a time in the code editor of the Scripts tab (code_edit.h), checks the
 * whole block live (fke_core: the assembler and the checker), shows the message of every `talk` line beside it, and builds the block back
 * into main.dol, which goes to the Patch tab's pending list (written in place: main.dol never grows).
 *
 * The block is assembled as one text: the scripts' texts are joined in list order (that is the order of their bytes), so labels are
 * shared by all scripts and a script may grow as long as the whole block fits its room.
 */
#include "tk_tab.h"
#include "tk_ui.h"
#include "code_edit.h"

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: Find's query set from outside the field */

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "fke.h"
#include "fke_patch.h"
}

namespace tk {
namespace {

using sted::Line;
using sted::Pos;
using sted::Seg;
using sted::comment_start;

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");

    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

/* Code of a line without comment, whitespace collapsed (the change bars). */
std::string normalized(const std::string& body)
{
    size_t c = comment_start(body);
    std::string code = c == std::string::npos ? body : body.substr(0, c), out;
    bool sp = false;

    for (char ch : code) {
        if (ch == ' ' || ch == '\t') {
            sp = !out.empty();
        } else {
            if (sp) {
                out.push_back(' ');
                sp = false;
            }
            out.push_back(ch);
        }
    }
    return out;
}

bool is_number(const std::string& v)
{
    size_t i = (!v.empty() && (v[0] == '-' || v[0] == '+')) ? 1 : 0;

    if (i >= v.size()) {
        return false;
    }
    if (v.size() > i + 2 && v[i] == '0' && (v[i + 1] == 'x' || v[i + 1] == 'X')) {
        return std::all_of(v.begin() + (long)i + 2, v.end(), [](char c) { return std::isxdigit((unsigned char)c) != 0; });
    }
    return std::all_of(v.begin() + (long)i, v.end(), [](char c) { return std::isdigit((unsigned char)c) != 0; });
}

/* The first word of a line's code (after a label), and where it ends. */
std::string head_of(const std::string& body, size_t* end = nullptr)
{
    size_t c = comment_start(body);
    std::string code = c == std::string::npos ? body : body.substr(0, c);
    size_t i = code.find_first_not_of(" \t");

    if (i == std::string::npos) {
        return std::string();
    }
    size_t j = i;

    while (j < code.size() && code[j] != ' ' && code[j] != '\t') {
        j++;
    }
    if (j > i && code[j - 1] == ':') { /* a label: the command follows it */
        i = code.find_first_not_of(" \t", j);
        if (i == std::string::npos) {
            return std::string();
        }
        j = i;
        while (j < code.size() && code[j] != ' ' && code[j] != '\t') {
            j++;
        }
    }
    if (end != nullptr) {
        *end = j;
    }
    return code.substr(i, j - i);
}

/* The value of `key=` on a line's code ("" when there is none). */
std::string arg_of(const std::string& body, const char* key)
{
    size_t c = comment_start(body);
    std::string code = " " + (c == std::string::npos ? body : body.substr(0, c));
    std::string k = std::string(" ") + key + "=";
    size_t p = code.find(k);

    if (p == std::string::npos) {
        return std::string();
    }
    p += k.size();
    size_t e = code.find_first_of(" \t", p);

    return code.substr(p, e == std::string::npos ? std::string::npos : e - p);
}

long parse_long(const std::string& v, bool* ok)
{
    char* e = nullptr;
    long r = std::strtol(v.c_str(), &e, 0);

    *ok = !v.empty() && e != nullptr && *e == '\0';
    return r;
}

struct Snapshot {
    std::vector<std::string> lines;
    sted::EdState ed;
};

/* One script of the block: its lines in the editor (the `.script` line first). */
struct Sect {
    int number = -2; /* -1..50, more with the code patch "More cut-scene numbers" */
    std::vector<Line> lines;
    std::vector<std::string> orig_norm;
    std::vector<std::string> orig_lines; /* the disc's lines of this script (Revert line) */
    std::vector<Snapshot> undo, redo;
    sted::EdState ed;
    int changed = 0;
    std::vector<std::string> removed;
    bool modified = false;
    int first_line = 0; /* 0-based line of the joined text */
    int scroll_line = -1;
};

struct Hit {
    int sect, line, col, len;
};

class EventsTab : public Tab, public sted::CodeEditHost {
public:
    EventsTab() { editor.set_host(this); editor.slot_hex = true; }
    ~EventsTab() override { free_all(); }

    const char* id() const override { return "events"; }
    const char* title() const override { return "Cut-scenes"; }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void draw_panel(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void edit_menu(Context& ctx) override;
    void tools_menu(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void frame(Context& ctx) override;
    bool idle() const override { return inject.empty(); }
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    bool navigate(Context& ctx, const std::string& target) override;
    void link_values(Context& ctx, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override;
    /* patch freshness (tk_tab.h): main.dol's cut-scene block follows every edit */
    bool patch_version(Context&, const std::string& disc_path, int record, uint64_t& version) override
    {
        if (record >= 0 || disc_display_name(disc_path, -1).rfind("Game code", 0) != 0) {
            return false;
        }
        version = (uint64_t)edit_version + 1;
        return true;
    }
    bool patch_rebuild(Context& ctx, const std::string&, int) override { return add_to_patch(ctx); }
    std::string patch_stale_note(Context&, const std::string&, int) override { return "Cut-scenes has newer changes"; }

    /* code editor host */
    void ed_before_edit(sted::EditKind kind) override;
    void ed_after_edit() override;
    void ed_colorize(Line& l) override;
    void ed_line_hits(int line, std::vector<std::pair<int, int>>& out, int& current) override;
    std::string ed_line_problems(int line) override;
    void ed_jump_label(const std::string& label) override { pending_jump = label; }
    bool ed_complete(const std::vector<Line>& lines, Pos caret, bool explicit_request, int& start_col, std::vector<sted::CompItem>& out) override;
    bool ed_signature(const std::vector<Line>& lines, Pos caret, std::string& text, std::string& doc) override;
    void ed_context_menu() override;
    void ed_undo(bool redo) override
    {
        if (ctxp != nullptr) {
            do_undo(*ctxp, redo);
        }
    }
    std::string ed_clipboard() override
    {
        if (ctxp != nullptr && ctxp->testing()) {
            return test_clip;
        }
        const char* t = ImGui::GetClipboardText();
        return t != nullptr ? std::string(t) : std::string();
    }
    void ed_set_clipboard(const std::string& text) override
    {
        if (ctxp != nullptr && ctxp->testing()) {
            test_clip = text;
            return;
        }
        ImGui::SetClipboardText(text.c_str());
    }

private:
    Context* ctxp = nullptr;
    sted::CodeEdit editor;
    bool loaded = false;
    std::string load_error;
    FksNames* names = nullptr;
    FkeBlock orig{}, built{};
    std::vector<std::string> preamble;
    std::vector<Sect> sects;
    int cur = -1;
    FkeSummary sum[FKE_MAX_ENTRIES]{};
    std::string refs[FKE_MAX_SCRIPTS];
    /* "More cut-scene numbers": builds may use the code patch (on when the disc's main.dol has it) */
    bool extend_opt = false;
    char new_group[16] = "9100", new_number[16] = "0";
    std::string new_error;
    std::vector<std::string> msgs; /* message texts, lazily */
    std::vector<uint8_t> dol_hdr;  /* main.dol's header (section table: offsets in the status line) */
    size_t dol_size = 0;

    /* the check */
    FksDiag diag{};
    bool asm_ok = false, built_ok = false, dirty = false;
    double dirty_t = 0;
    int label_version = 0, edit_version = 0;
    std::map<std::string, std::pair<int, int>> labels; /* label -> sect, line */
    std::vector<int> line_off, line_script;
    uint32_t mark_bytes = 0;
    int bytes_changed = 0;
    std::string summary;
    bool show_err = true, show_warn = true;

    /* editing */
    sted::EditKind last_kind = sted::EditKind::Other;
    Pos last_caret{ -1, -1 };
    double last_edit_t = -100;
    bool undo_merge_ok = false;
    bool autocomplete = true, autocomplete_loaded = false;
    std::string pending_jump;
    std::vector<std::pair<int, int>> back_stack;
    int scroll_to = -1;
    bool want_focus = false;
    std::string test_clip;
    char list_filter[64] = {};

    /* find */
    bool find_open = false, find_focus = false, find_case = false, find_all = false, replace_open = false;
    bool goto_focus = false, goto_bad = false, find_active = false, goto_active = false;
    char find_q[160] = {}, replace_q[160] = {}, goto_q[40] = {};
    std::string goto_note;
    ImGuiID find_input_id = 0, goto_input_id = 0;
    std::vector<Hit> hits;
    int hit_cur = -1;
    std::string hits_key;
    /* popups */
    bool open_lookup = false, open_changes = false, open_room = false, open_new = false;
    char lookup_q[96] = {};
    int lookup_tab = 0;
    std::string last_note;

    /* test input */
    struct Inject {
        int type = 0; /* 0 key, 1 characters */
        ImGuiKey key = ImGuiKey_None;
        int mods = 0;
        std::string text;
        int phase = 0;
    };
    std::deque<Inject> inject;

    Sect* current() { return cur >= 0 && cur < (int)sects.size() ? &sects[(size_t)cur] : nullptr; }
    void free_all();
    void load(Context& ctx);
    void set_from_text(const std::string& text, bool as_original);
    std::string joined(bool tab_lines_only = false) const;
    void refresh(Context& ctx);
    void diff_sect(Sect& s);
    void recolor(Line& l);
    const std::string& msg(int id);
    void select(Context& ctx, int index);
    void jump(int sect, int line, bool remember);
    int sect_of_number(int number) const;
    void push_undo(Sect& s);
    void do_undo(Context& ctx, bool redo);
    void edit_lines(Context& ctx, Sect& s, const std::function<void(std::vector<Line>&)>& f);
    void insert_text_below(Context& ctx, const std::string& text);
    std::string template_of(const FkeOp* op) const;
    int remove_marks(Context& ctx);
    void revert(Context& ctx, bool all);
    bool add_to_patch(Context& ctx);
    void build(Context& ctx);
    bool save_text(Context& ctx, const std::string& path);
    bool open_text(Context& ctx, const std::string& path);
    bool save_block(Context& ctx, const std::string& path);
    void use_message(Context& ctx, int id);
    void flush(Context& ctx)
    {
        if (dirty) {
            dirty = false;
            refresh(ctx);
        }
    }
    void load_autocomplete(Context& ctx);

    /* find */
    void update_hits();
    void find_step(Context& ctx, int dir);
    int replace_all(Context& ctx);
    void replace_one(Context& ctx);

    /* drawing */
    void draw_list(Context& ctx);
    void keys(Context& ctx);
    void draw_find(Context& ctx);
    void draw_editor_frame(Context& ctx, float h);
    void draw_editor(Context& ctx, float h);
    void draw_diag(Context& ctx, float column_h);
    void draw_block(Context& ctx);
    void draw_selected(Context& ctx);
    void draw_changes_frame(Context& ctx);
    void draw_names(Context& ctx);
    void draw_insert_items(Context& ctx);
    void go_back();
    bool goto_line(Context& ctx, const std::string& text);
    void open_find_bar(bool go_to);
    void revert_line(Context& ctx, int line);
    std::string label_of_line(const Sect& s, int line, bool& is_label) const;
    int bytes_of_line(const Sect& s, int line, uint32_t& base) const;
    void open_text_dialog(Context& ctx);
    void save_text_dialog(Context& ctx);
    void save_block_dialog(Context& ctx);
    /* layout */
    float list_css = 400.0f; /* the list's width (CSS px, setting events_list_w) */
    bool list_auto = true;   /* no width dragged yet (the setting is unset): the width follows the window */
    bool block_compact = false; /* the right column does not fit: the Block frame shows its numbers on one line */
    float right_full_h = 0;     /* the right column's height with the full Block frame (last measured) */
    float block_h[2] = { 0, 0 }; /* the Block frame's height: [0] whole, [1] one line of numbers */
    bool list_loaded = false, list_dragging = false;
    float check_h = 0, check_rows_h = 0;
    int theme_seen = -1;
    bool names_in_data = false;
    void draw_lookup(Context& ctx);
    void draw_changes(Context& ctx);
    void draw_room(Context& ctx);
    void draw_new(Context& ctx);
    /* "More cut-scene numbers" */
    void set_extend(Context& ctx, bool on);
    bool new_script(Context& ctx, uint32_t group, uint32_t number, std::string& why);
    bool remove_new_script(Context& ctx);
    int undo_patch(Context& ctx);
    int last_number() const;
};

/* ---- loading ---------------------------------------------------------------------------------------------------------------- */

void EventsTab::free_all()
{
    fks_names_free(names);
    names = nullptr;
    fks_diag_free(&diag);
    diag = FksDiag{};
}

void EventsTab::on_disc_opened(Context& ctx)
{
    free_all();
    editor.bind(nullptr, nullptr);
    sects.clear();
    preamble.clear();
    msgs.clear();
    cur = -1;
    loaded = false;
    load_error.clear();
    if (ctx.disc().iso == nullptr) {
        load_error = "The cut-scenes need a plain disc image (.iso or .gcm); this image is compressed.";
        return;
    }
    load(ctx);
}

void EventsTab::on_disc_closing(Context& ctx)
{
    int edited = 0;

    for (const Sect& s : sects) {
        edited += s.modified ? 1 : 0;
    }
    if (edited > 0) {
        ctx.log(Level::Warn, "Cut-scenes: %d edited %s lost when the disc closed. To keep edits, use Save text%s before closing.",
                edited, edited == 1 ? "cut-scene was" : "cut-scenes were", TK_ELLIPSIS);
    }
    editor.bind(nullptr, nullptr);
    editor.unfocus();
    sects.clear();
    cur = -1;
    loaded = false;
    inject.clear();
    free_all();
}

void EventsTab::load(Context& ctx)
{
    FkDisc* d = ctx.disc().iso;
    std::vector<uint8_t> dol(d->dol_size);
    char err[300];

    if (!fk_disc_read(d, d->dol_off, dol.data(), dol.size()) || !fke_block_from_dol(dol.data(), dol.size(), &orig, err, sizeof(err))) {
        load_error = std::string("Cut-scenes: ") + (dol.empty() ? "main.dol was not found" : err);
        ctx.log(Level::Error, "%s", load_error.c_str());
        return;
    }
    names = fks_names_from_dol(dol.data(), dol.size());
    dol_hdr.assign(dol.begin(), dol.begin() + 0x100);
    dol_size = dol.size();
    built = orig;
    fke_summaries(&orig, names, sum);
    /* the mission scripts that play each id (opcode 12 `event`) */
    const FksOp* ev = fks_op_by_code(12);

    for (std::string& r : refs) {
        r.clear();
    }
    for (int i = 0; i < d->n_files && ev != nullptr; i++) {
        const FkDiscFile& f = d->files[i];
        std::string p = lower(f.path);

        if (p.size() != 7 || p.find('/') != std::string::npos || p.substr(3) != ".lsc" || f.size != FKS_LSC_SIZE) {
            continue;
        }
        size_t n = 0;
        uint8_t* b = fk_disc_original(d, f.path, -1, &n);

        if (b != nullptr && n == FKS_LSC_SIZE) {
            for (unsigned slot = 0; slot < FKS_CMD_COUNT; slot++) {
                const uint8_t* rec = b + FKS_CMD_BASE + slot * FKS_REC;

                if (rec[0] != 0 || rec[1] != 12) {
                    continue;
                }
                uint32_t id = (uint32_t)fks_field_get(&ev->f[0], rec) * 10000u + (uint32_t)fks_field_get(&ev->f[1], rec);

                for (int k = 0; k < orig.n; k++) {
                    if (orig.id[k] == id && refs[k].find(p) == std::string::npos) {
                        refs[k] += (refs[k].empty() ? "" : ", ") + p;
                    }
                }
            }
        }
        std::free(b);
    }
    FksBuf t{};

    extend_opt = orig.patched;
    fke_disassemble(&orig, names, FKE_DIS_NO_MSG, &t);
    set_from_text(t.p != nullptr ? std::string(t.p, t.n) : std::string(), true);
    fks_buf_free(&t);
    loaded = true;
    if (orig.patched) {
        ctx.log(Level::Info, "Cut-scenes: this main.dol has the code patch \"More cut-scene numbers\": extended: %d scripts", orig.n);
    }
    int want = 0;
    std::string last = ctx.setting("events_last");

    if (!last.empty()) {
        int n = std::atoi(last.c_str());
        int k = sect_of_number(n);

        if (k >= 0) {
            want = k;
        }
    }
    select(ctx, want);
}

int EventsTab::sect_of_number(int number) const
{
    for (size_t i = 0; i < sects.size(); i++) {
        if (sects[i].number == number) {
            return (int)i;
        }
    }
    return -1;
}

/* Splits a whole-block text into the preamble and one section per `.script`. */
void EventsTab::set_from_text(const std::string& text, bool as_original)
{
    std::vector<Sect> out;
    std::vector<std::string> pre;
    std::istringstream in(text);
    std::string ln;

    while (std::getline(in, ln)) {
        if (!ln.empty() && ln.back() == '\r') {
            ln.pop_back();
        }
        std::string t = trim(ln);

        if (t == ".extend" || t.rfind(".extend ", 0) == 0 || t.rfind(".extend;", 0) == 0 || t.rfind(".extend\t", 0) == 0) {
            extend_opt = true; /* the option of the tab stands for the directive */
            continue;
        }
        if (t.rfind(".script", 0) == 0 && (t.size() == 7 || t[7] == ' ' || t[7] == '\t')) {
            Sect s;
            bool ok = false;

            s.number = (int)parse_long(trim(t.substr(7)).substr(0, trim(t.substr(7)).find_first_of(" \t;")), &ok);
            if (!ok) {
                s.number = -2;
            }
            out.push_back(std::move(s));
        }
        if (out.empty()) {
            pre.push_back(ln);
            continue;
        }
        Line l;

        l.body = ln;
        out.back().lines.push_back(std::move(l));
    }
    for (Sect& s : out) {
        while (!s.lines.empty() && trim(s.lines.back().body).empty()) {
            s.lines.pop_back();
        }
    }
    if (as_original) {
        for (Sect& s : out) {
            for (const Line& l : s.lines) {
                std::string n = normalized(l.body);

                if (!n.empty()) {
                    s.orig_norm.push_back(n);
                }
                s.orig_lines.push_back(l.body);
            }
        }
        sects = std::move(out);
    } else {
        /* a text opened from a file: keep each script's original for the change bars and its undo history */
        for (Sect& s : out) {
            int k = sect_of_number(s.number);

            if (k >= 0) {
                Sect& o = sects[(size_t)k];

                push_undo(o);
                s.orig_norm = o.orig_norm;
                s.orig_lines = o.orig_lines;
                s.undo = std::move(o.undo);
            }
        }
        sects = std::move(out);
    }
    while (!pre.empty() && trim(pre.back()).empty()) {
        pre.pop_back();
    }
    preamble = std::move(pre);
}

/* The text the assembler gets: the preamble, then the scripts in list order with a blank line between them. Sets first_line. */
std::string EventsTab::joined(bool) const
{
    std::string t;
    int line = 0;

    for (const std::string& p : preamble) {
        t += p + "\n";
        line++;
    }
    if (extend_opt) {
        t += ".extend\n";
        line++;
    }
    for (const Sect& s : sects) {
        t += "\n";
        line++;
        const_cast<Sect&>(s).first_line = line;
        for (const Line& l : s.lines) {
            t += l.body + "\n";
            line++;
        }
    }
    return t;
}

const std::string& EventsTab::msg(int id)
{
    static const std::string none;

    if (names == nullptr || id < 0 || id >= FKS_TEXT_MESSAGES) {
        return none;
    }
    if (msgs.empty()) {
        msgs.resize(FKS_TEXT_MESSAGES);
        for (int i = 0; i < FKS_TEXT_MESSAGES; i++) {
            char t[1200];

            if (fks_msg_text(names, i, t, sizeof(t))) {
                std::string s = t;
                size_t p;

                while ((p = s.find("[100]")) != std::string::npos) {
                    s.replace(p, 5, " / ");
                }
                msgs[(size_t)i] = s;
            }
        }
    }
    return msgs[(size_t)id];
}

void EventsTab::select(Context& ctx, int index)
{
    if (index < 0 || index >= (int)sects.size()) {
        return;
    }
    flush(ctx);
    cur = index;
    Sect& s = sects[(size_t)index];

    ctx.set_setting("events_last", std::to_string(s.number));
    editor.bind(&s.lines, &s.ed);
    editor.close_completion();
    back_stack.clear();
    scroll_to = s.ed.caret.line;
    undo_merge_ok = false;
    refresh(ctx);
}

/* ---- the check ------------------------------------------------------------------------------------------------------------- */

void EventsTab::refresh(Context& ctx)
{
    (void)ctx;
    std::string text = joined();
    int n_lines = 1 + (int)std::count(text.begin(), text.end(), '\n');
    FkeAsmInfo info{};

    fks_diag_free(&diag);
    diag = FksDiag{};
    line_off.assign((size_t)n_lines + 1, -1);
    line_script.assign((size_t)n_lines + 1, -2);
    info.line_off = line_off.data();
    info.line_script = line_script.data();
    info.lines = n_lines + 1;
    built = orig;
    built.extend = extend_opt;
    asm_ok = fke_assemble(text.data(), text.size(), names, &built, &info, &diag) != 0;
    mark_bytes = info.mark_bytes;
    if (asm_ok) {
        fke_check(&built, names, line_off.data(), info.n_lines, &diag);
    }
    built_ok = asm_ok && diag.errors == 0;
    if (asm_ok) {
        fke_summaries(&built, names, sum); /* sizes, offsets and first lines of the list as built */
    }
    /* bytes that differ from the disc */
    bytes_changed = 0;
    if (asm_ok) {
        int ne = std::max(built.n, orig.n);

        for (uint32_t i = 0; i < FKE_CMD_MAX; i++) {
            bytes_changed += built.cmd[i] != orig.cmd[i];
        }
        for (int i = 0; i <= ne; i++) {
            bytes_changed += (built.entry[i] >> 8 != orig.entry[i] >> 8) + ((built.entry[i] & 0xFF) != (orig.entry[i] & 0xFF));
        }
        for (int i = 0; i < ne; i++) {
            for (int k = 0; k < 4; k++) {
                bytes_changed += ((built.id[i] >> (k * 8)) & 0xFF) != ((orig.id[i] >> (k * 8)) & 0xFF);
            }
        }
    }
    /* labels, offsets, problem marks */
    labels.clear();
    for (size_t k = 0; k < sects.size(); k++) {
        Sect& s = sects[k];

        for (size_t i = 0; i < s.lines.size(); i++) {
            Line& l = s.lines[i];
            const std::string& b = l.body;
            size_t c = b.find_first_not_of(" \t");

            l.diag = 0;
            int g = s.first_line + (int)i;

            l.slot = g < (int)line_off.size() && !head_of(b).empty() && head_of(b)[0] != '.' ? line_off[(size_t)g] : -1;
            if (c == std::string::npos) {
                continue;
            }
            size_t e = c;

            while (e < b.size() && (std::isalnum((unsigned char)b[e]) || b[e] == '_' || b[e] == '.')) {
                e++;
            }
            if (e > c && e < b.size() && b[e] == ':' && b[c] != '.') {
                labels[b.substr(c, e - c)] = { (int)k, (int)i };
            }
        }
    }
    for (int k = 0; k < diag.n; k++) {
        const FksMsg& m = diag.v[k];

        if (m.line <= 0 || m.level < 1) {
            continue;
        }
        for (Sect& s : sects) {
            int local = m.line - 1 - s.first_line;

            if (local >= 0 && local < (int)s.lines.size()) {
                s.lines[(size_t)local].diag = std::max<uint8_t>(s.lines[(size_t)local].diag, m.level >= 2 ? 2 : 1);
                break;
            }
        }
    }
    label_version++;
    if (Sect* s = current()) {
        diff_sect(*s);
    }
    char b[240];

    uint32_t room = fke_block_room(&built);

    std::snprintf(b, sizeof(b), "%u of %u bytes used, %d free; %d error(s), %d warning(s)%s", built.used, room, (int)room - (int)built.used,
                  diag.errors, diag.warnings, asm_ok && fke_needs_patch(&built) ? "; extended (code patch)" : "");
    summary = b;
}

/* Change bars: the longest common subsequence of the code lines against the disc's text. */
void EventsTab::diff_sect(Sect& s)
{
    std::vector<std::string> now;
    std::vector<int> row;

    s.removed.clear();
    s.changed = 0;
    for (size_t k = 0; k < s.lines.size(); k++) {
        std::string n = normalized(s.lines[k].body);

        s.lines[k].diff = 0;
        if (!n.empty()) {
            now.push_back(n);
            row.push_back((int)k);
        }
    }
    const std::vector<std::string>& o = s.orig_norm;
    size_t n = o.size(), m = now.size();

    if (n * m > 6000000) {
        s.modified = true;
        return;
    }
    std::vector<uint16_t> t((n + 1) * (m + 1), 0);

    for (size_t a = n; a-- > 0;) {
        for (size_t c = m; c-- > 0;) {
            t[a * (m + 1) + c] = o[a] == now[c] ? (uint16_t)(t[(a + 1) * (m + 1) + c + 1] + 1) : std::max(t[(a + 1) * (m + 1) + c], t[a * (m + 1) + c + 1]);
        }
    }
    size_t a = 0, c = 0;

    while (a < n && c < m) {
        if (o[a] == now[c]) {
            a++;
            c++;
        } else if (t[(a + 1) * (m + 1) + c] >= t[a * (m + 1) + c + 1]) {
            s.removed.push_back(o[a++]);
        } else {
            s.lines[(size_t)row[c++]].diff = 1;
            s.changed++;
        }
    }
    for (; a < n; a++) {
        s.removed.push_back(o[a]);
    }
    for (; c < m; c++) {
        s.lines[(size_t)row[c]].diff = 1;
        s.changed++;
    }
    s.modified = s.changed > 0 || !s.removed.empty();
}

/* The text format's directives (EVENTS.md "The text format"). */
const char* const k_directives[] = { ".script", ".bytes", ".extend" };

/* ---- colours and the message beside a talk line ------------------------------------------------------------------------------ */

/* The segments of a line: runs of one syntax class each (sted::Cls, the same classes and colours as the Scripts tab), decided from the
 * language's own tables: the command table (a command, or flow control by its flow and pause columns; each argument's names), the
 * directives and the block's labels. */
void EventsTab::recolor(Line& l)
{
    using sted::Cls;
    l.segs.clear();
    l.seg_version = label_version;
    l.width = -1;
    const std::string& s = l.body;
    size_t cpos = comment_start(s);
    const size_t n = cpos == std::string::npos ? s.size() : cpos;
    bool head_done = false, label_done = false;
    std::string head; /* the command or directive, lower case */
    const FkeOp* op = nullptr;
    int positional = 0; /* plain values so far: they take the command's arguments in the reference's order */
    auto add = [&](size_t a, size_t b, Cls c, const std::string& lab = std::string()) {
        if (b > a) {
            const sted::ClsStyle st = sted::cls_style(c);
            Seg g;

            g.text = s.substr(a, b - a);
            g.col = st.col;
            g.bold = st.bold;
            g.cls = c;
            g.label = lab;
            l.segs.push_back(std::move(g));
        }
    };
    size_t i = 0;

    while (i < n) {
        if (s[i] == ' ' || s[i] == '\t') {
            size_t j = i;

            while (j < n && (s[j] == ' ' || s[j] == '\t')) {
                j++;
            }
            add(i, j, Cls::Plain);
            i = j;
            continue;
        }
        size_t j = i;

        while (j < n && s[j] != ' ' && s[j] != '\t') {
            j++;
        }
        std::string tok = s.substr(i, j - i);

        if (!head_done && !label_done && tok.size() > 1 && tok.back() == ':' && tok[0] != '.') {
            add(i, j, Cls::Label);
            label_done = true;
            i = j;
            continue;
        }
        if (!head_done) {
            Cls c = Cls::Plain; /* an unknown command or directive: the check's squiggle */

            head = lower(tok);
            op = fke_op_by_name(tok.c_str());
            if (op != nullptr) {
                c = fke_op_is_flow(op) ? Cls::Flow : Cls::Command;
            } else if (std::find(std::begin(k_directives), std::end(k_directives), head) != std::end(k_directives)) {
                c = Cls::Directive;
            }
            add(i, j, c);
            head_done = true;
            i = j;
            continue;
        }
        size_t eq = tok.find('=');
        size_t a = i;
        const FkeField* f = nullptr;

        if (eq != std::string::npos) {
            add(i, i + eq + 1, Cls::Key);
            a = i + eq + 1;
            f = op != nullptr ? fke_field_by_name(op, lower(tok.substr(0, eq)).c_str()) : nullptr;
        } else if (op != nullptr && positional < op->nf) {
            f = &op->f[positional++];
        }
        std::string v = s.substr(a, j - a);
        int sym = 0;

        if (v.empty()) {
            i = j;
            continue;
        }
        if (is_number(v) || (head == ".bytes" && v.size() == 2 && std::isxdigit((unsigned char)v[0]) && std::isxdigit((unsigned char)v[1]))) {
            add(a, j, Cls::Number);
        } else if (labels.count(v) != 0) {
            add(a, j, Cls::Label, v);
        } else if (f != nullptr && fks_sym_find(f->syms, v.c_str(), &sym)) {
            add(a, j, Cls::Name);
        } else {
            add(a, j, Cls::Plain); /* not a value of this argument: the check says why */
        }
        i = j;
    }
    if (cpos != std::string::npos) {
        add(cpos, s.size(), Cls::Comment);
    }
    l.ghost.clear();
    if (op != nullptr && op->op == 8) {
        std::string v = arg_of(s, "msg");
        bool ok = false;
        long id = parse_long(v, &ok);

        if (ok && id >= 0 && id < FKS_TEXT_MESSAGES) {
            const std::string& t = msg((int)id);

            if (!t.empty()) {
                l.ghost = "   \"" + t + "\"";
            }
        } else if (ok && id >= FKS_TEXT_MESSAGES && id != 0xFFFF) {
            l.ghost = "   (no such message)";
        }
    }
    l.disp = l.body + l.ghost;
}

void EventsTab::ed_colorize(Line& l)
{
    if (l.seg_version != label_version) {
        recolor(l);
    }
}

/* ---- undo and edits ------------------------------------------------------------------------------------------------------------- */

void EventsTab::push_undo(Sect& s)
{
    Snapshot sn;

    for (const Line& l : s.lines) {
        sn.lines.push_back(l.body);
    }
    sn.ed = s.ed;
    s.undo.push_back(std::move(sn));
    if (s.undo.size() > 300) {
        s.undo.erase(s.undo.begin());
    }
    s.redo.clear();
    undo_merge_ok = false;
}

void EventsTab::do_undo(Context& ctx, bool redo)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    std::vector<Snapshot>& from = redo ? s->redo : s->undo;
    std::vector<Snapshot>& to = redo ? s->undo : s->redo;

    if (from.empty()) {
        return;
    }
    Snapshot now;

    for (const Line& l : s->lines) {
        now.lines.push_back(l.body);
    }
    now.ed = s->ed;
    to.push_back(std::move(now));
    Snapshot sn = std::move(from.back());

    from.pop_back();
    s->lines.clear();
    for (const std::string& b : sn.lines) {
        Line l;

        l.body = b;
        s->lines.push_back(std::move(l));
    }
    s->ed = sn.ed;
    undo_merge_ok = false;
    last_kind = sted::EditKind::Other;
    edit_version++;
    dirty = false;
    editor.bind(&s->lines, &s->ed);
    refresh(ctx);
    editor.scroll_into_view();
}

void EventsTab::ed_before_edit(sted::EditKind kind)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    const double now = ImGui::GetTime();
    const bool merge = undo_merge_ok && kind != sted::EditKind::Other && kind == last_kind && s->ed.caret == last_caret && s->ed.caret == s->ed.anchor &&
                       now - last_edit_t < 3.0 && !s->undo.empty();

    if (!merge) {
        push_undo(*s);
    }
    last_kind = kind;
}

void EventsTab::ed_after_edit()
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    last_caret = s->ed.caret;
    last_edit_t = ImGui::GetTime();
    undo_merge_ok = true;
    dirty = true;
    dirty_t = last_edit_t;
    edit_version++;
    s->modified = true;
}

/* An edit from a button: one undo step, then the check. */
void EventsTab::edit_lines(Context& ctx, Sect& s, const std::function<void(std::vector<Line>&)>& f)
{
    push_undo(s);
    f(s.lines);
    for (Line& l : s.lines) {
        l.seg_version = -1;
    }
    edit_version++;
    s.ed.caret = editor.clamp(s.ed.caret);
    s.ed.anchor = s.ed.caret;
    refresh(ctx);
    if (Sect* c = current(); c != &s) {
        diff_sect(s);
    }
}

void EventsTab::insert_text_below(Context& ctx, const std::string& text)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    int at = std::min((int)s->lines.size(), s->ed.caret.line + 1);

    edit_lines(ctx, *s, [&](std::vector<Line>& ls) {
        Line l;

        l.body = text;
        ls.insert(ls.begin() + at, std::move(l));
    });
    s->ed.caret = s->ed.anchor = Pos{ at, (int)text.size() };
    editor.scroll_into_view();
    want_focus = true;
}

std::string EventsTab::template_of(const FkeOp* op) const
{
    std::string t = "    " + std::string(op->name);

    for (int i = 0; i < op->nf; i++) {
        const FkeField& f = op->f[i];
        std::string v = "0";

        if (f.sem == SEM_TARGET) {
            v = labels.empty() ? std::string("0") : labels.begin()->first;
        } else if (op->op == 8 && std::strcmp(f.name, "face") == 0) {
            v = "none";
        } else if (op->op == 8 && std::strcmp(f.name, "msg") == 0) {
            v = "none";
        } else if (f.syms != nullptr && f.syms[0].name != nullptr && f.syms[0].value == 0) {
            v = f.syms[0].name;
        }
        t += " " + std::string(f.name) + "=" + v;
    }
    return t;
}

int EventsTab::remove_marks(Context& ctx)
{
    int removed = 0;

    for (Sect& s : sects) {
        bool any = std::any_of(s.lines.begin(), s.lines.end(), [](const Line& l) { return head_of(l.body) == "mark"; });

        if (!any) {
            continue;
        }
        push_undo(s);
        std::vector<Line> keep;

        for (Line& l : s.lines) {
            if (head_of(l.body) == "mark") {
                size_t c = l.body.find_first_not_of(" \t");

                removed++;
                if (c != std::string::npos && l.body.find(':') != std::string::npos && l.body.find(':') < l.body.find("mark")) {
                    Line lab; /* a label in front of the mark stays */

                    lab.body = l.body.substr(0, l.body.find(':') + 1);
                    keep.push_back(std::move(lab));
                }
                continue;
            }
            keep.push_back(std::move(l));
        }
        s.lines = std::move(keep);
        s.ed = sted::EdState{};
    }
    edit_version++;
    refresh(ctx);
    for (Sect& s : sects) {
        diff_sect(s);
    }
    if (Sect* s = current()) {
        editor.bind(&s->lines, &s->ed);
    }
    ctx.log(Level::Info, "Cut-scenes: %d mark command(s) removed (%d bytes freed; nothing in the game reads them)", removed, removed * 3);
    return removed;
}

void EventsTab::revert(Context& ctx, bool all)
{
    FksBuf t{};

    fke_disassemble(&orig, names, FKE_DIS_NO_MSG, &t);
    std::string text = t.p != nullptr ? std::string(t.p, t.n) : std::string();

    fks_buf_free(&t);
    if (all) {
        int keep = current() != nullptr ? current()->number : 0;

        for (Sect& s : sects) {
            push_undo(s);
        }
        std::vector<Sect> old = std::move(sects);

        set_from_text(text, true);
        for (Sect& s : sects) {
            for (Sect& o : old) {
                if (o.number == s.number) {
                    s.undo = std::move(o.undo);
                }
            }
        }
        cur = std::max(0, sect_of_number(keep));
        ctx.log(Level::Info, "Cut-scenes: every script reverted to the disc's version (Undo brings each one back)");
    } else {
        Sect* s = current();

        if (s == nullptr) {
            return;
        }
        std::vector<Sect> save = std::move(sects);
        std::vector<std::string> pre = preamble;

        set_from_text(text, true);
        int k = sect_of_number(save[(size_t)cur].number);
        Sect fresh = k >= 0 ? sects[(size_t)k] : Sect{};

        sects = std::move(save);
        preamble = pre;
        if (k >= 0) {
            Sect& c = sects[(size_t)cur];

            push_undo(c);
            c.lines = fresh.lines;
            c.ed = sted::EdState{};
        }
        ctx.log(Level::Info, "Cut-scenes: script %d reverted to the disc's version (Undo brings your edits back)", sects[(size_t)cur].number);
    }
    edit_version++;
    if (Sect* s = current()) {
        editor.bind(&s->lines, &s->ed);
    }
    refresh(ctx);
}

/* ---- build, patch, files -------------------------------------------------------------------------------------------------------- */

void EventsTab::build(Context& ctx)
{
    flush(ctx);
    refresh(ctx);
    if (built_ok) {
        ctx.log(Level::Info, "Cut-scenes: built: %s; %d byte(s) differ from the disc", summary.c_str(), bytes_changed);
    } else {
        ctx.log(Level::Error, "Cut-scenes: not built: %s", summary.c_str());
    }
}

bool EventsTab::add_to_patch(Context& ctx)
{
    build(ctx);
    if (!built_ok) {
        ctx.log(Level::Error, "Cut-scenes: not added to the patch: fix the errors first");
        return false;
    }
    FkDisc* d = ctx.disc().iso;
    const FkDiscFile* df = fk_disc_find(d, FK_DOL_PATH);
    std::vector<uint8_t> dol;
    std::string source = "Cut-scenes tab";

    /* another tab's main.dol in the pending list is the base: the cut-scene tables go into it */
    for (int i = 0; i < ctx.pending().n; i++) {
        const FkRepl& r = ctx.pending().r[i];

        if (df != nullptr && r.record < 0 && std::strcmp(r.path, df->path) == 0) {
            dol.assign(r.data, r.data + r.size);
            if (std::strstr(r.source, "Cut-scenes") == nullptr) {
                source = std::string(r.source) + " + Cut-scenes tab";
            }
        }
    }
    if (dol.empty()) {
        dol.resize(d->dol_size);
        if (!fk_disc_read(d, d->dol_off, dol.data(), dol.size())) {
            ctx.log(Level::Error, "Cut-scenes: main.dol cannot be read");
            return false;
        }
    }
    char err[200];

    if (!fke_block_to_dol(&built, dol.data(), dol.size(), err, sizeof(err))) {
        ctx.log(Level::Error, "Cut-scenes: %s", err);
        return false;
    }
    int edited = 0;

    for (const Sect& s : sects) {
        edited += s.modified ? 1 : 0;
    }
    if (!ctx.add_pending(FK_DOL_PATH, -1, dol.data(), dol.size(), source + ": " + std::to_string(edited) + " edited cut-scene(s)")) {
        return false;
    }
    ctx.log(Level::Info, "Cut-scenes: main.dol with the cut-scene block added to the patch (%d byte(s) differ; Patch tab: write the patched "
                         "image or an .fkp file)", bytes_changed);
    if (fke_needs_patch(&built)) {
        ctx.log(Level::Info, "Cut-scenes: with the code patch \"More cut-scene numbers\": %d scripts (15 instructions of the cut-scene player "
                             "changed; the text bank is stored with identical messages once)", built.n);
    } else if (orig.patched) {
        ctx.log(Level::Info, "Cut-scenes: the code patch \"More cut-scene numbers\" is undone: the game's own code and tables");
    }
    return true;
}

bool EventsTab::save_text(Context& ctx, const std::string& path)
{
    flush(ctx);
    std::string t = joined();
    std::ofstream o(path, std::ios::binary);

    if (!o || !o.write(t.data(), (std::streamsize)t.size())) {
        ctx.log(Level::Error, "Cut-scenes: cannot write %s", path.c_str());
        return false;
    }
    ctx.log(Level::Info, "Cut-scenes: the text of all %zu scripts saved to %s", sects.size(), path.c_str());
    return true;
}

bool EventsTab::open_text(Context& ctx, const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;

    if (!in) {
        ctx.log(Level::Error, "Cut-scenes: cannot read %s", path.c_str());
        return false;
    }
    ss << in.rdbuf();
    std::string t = ss.str();

    if (t.find(".script") == std::string::npos) {
        ctx.log(Level::Error, "Cut-scenes: %s has no .script lines (save a text from this tab or `fk_event dump` to start from)", path.c_str());
        return false;
    }
    int keep = current() != nullptr ? current()->number : 0;

    set_from_text(t, false);
    for (Sect& s : sects) {
        diff_sect(s);
    }
    cur = std::max(0, sect_of_number(keep));
    edit_version++;
    if (Sect* s = current()) {
        editor.bind(&s->lines, &s->ed);
    }
    refresh(ctx);
    for (Sect& s : sects) {
        diff_sect(s);
    }
    ctx.log(Level::Info, "Cut-scenes: %s opened (%zu scripts): %s", path.c_str(), sects.size(), summary.c_str());
    return true;
}

bool EventsTab::save_block(Context& ctx, const std::string& path)
{
    build(ctx);
    if (!built_ok) {
        return false;
    }
    std::vector<uint8_t> b(FKE_BLOCK_FILE_MAX);
    size_t n = fke_block_file(&built, b.data(), b.size());
    std::ofstream o(path, std::ios::binary);

    if (!o || !o.write((const char*)b.data(), (std::streamsize)n)) {
        ctx.log(Level::Error, "Cut-scenes: cannot write %s", path.c_str());
        return false;
    }
    ctx.log(Level::Info, "Cut-scenes: the block (offset table and commands, %zu bytes) saved to %s", n, path.c_str());
    return true;
}

void EventsTab::use_message(Context& ctx, int id)
{
    Sect* s = current();
    char v[16];

    if (s == nullptr) {
        return;
    }
    std::snprintf(v, sizeof(v), "0x%04X", id);
    int ln = s->ed.caret.line;

    if (ln >= 0 && ln < (int)s->lines.size() && head_of(s->lines[(size_t)ln].body) == "talk") {
        std::string b = s->lines[(size_t)ln].body;
        std::string old = arg_of(b, "msg");
        size_t p = (" " + b).find(" msg=");

        if (p != std::string::npos) {
            edit_lines(ctx, *s, [&](std::vector<Line>& ls) { ls[(size_t)ln].body = b.substr(0, p + 3) + "=" + v + b.substr(p + 4 + old.size()); });
            last_note = "message set on line " + std::to_string(ln + 1);
            return;
        }
    }
    insert_text_below(ctx, std::string("    talk win=0 face=none msg=") + v);
    last_note = "talk line inserted";
}

/* ---- completion and the signature hint -------------------------------------------------------------------------------------- */

bool EventsTab::ed_complete(const std::vector<Line>& lines, Pos caret, bool explicit_request, int& start_col, std::vector<sted::CompItem>& out)
{
    if (!autocomplete && !explicit_request) {
        return false;
    }
    if (caret.line < 0 || caret.line >= (int)lines.size()) {
        return false;
    }
    const std::string& b = lines[(size_t)caret.line].body;
    std::string pre = b.substr(0, (size_t)std::min<int>(caret.col, (int)b.size()));

    if (comment_start(pre) != std::string::npos) {
        return false;
    }
    size_t ws = pre.find_last_of(" \t");
    std::string word = ws == std::string::npos ? pre : pre.substr(ws + 1);
    std::string before = ws == std::string::npos ? std::string() : pre.substr(0, ws);
    bool first = trim(before).empty() || (trim(before).back() == ':' && trim(before).find(' ') == std::string::npos);

    start_col = (int)(pre.size() - word.size());
    if (first) {
        if (word.empty() && !explicit_request) {
            return false;
        }
        for (int i = 0; i < FKE_OP_COUNT; i++) {
            const FkeOp* op = fke_op_by_code(i);

            if (lower(op->name).rfind(lower(word), 0) == 0) {
                sted::CompItem it;
                std::string sig;

                for (int f = 0; f < op->nf; f++) {
                    sig += std::string(f ? " " : "") + op->f[f].name;
                }
                it.label = op->name;
                it.insert = op->name;
                it.detail = sig;
                it.kind = 0;
                out.push_back(it);
            }
        }
        for (const char* d : { ".script", ".bytes" }) {
            if (std::string(d).rfind(word, 0) == 0 && !word.empty()) {
                out.push_back(sted::CompItem{ d, d, "directive", 5 });
            }
        }
        return !out.empty();
    }
    const FkeOp* op = fke_op_by_name(head_of(b).c_str());

    if (op == nullptr) {
        return false;
    }
    size_t eq = word.find('=');

    if (eq == std::string::npos) {
        for (int f = 0; f < op->nf; f++) {
            std::string k = op->f[f].name;

            if (k.rfind(word, 0) == 0 && arg_of(b, k.c_str()).empty()) {
                out.push_back(sted::CompItem{ k + "=", k + "=", op->f[f].doc, 1 });
            }
        }
        return !out.empty();
    }
    const FkeField* fd = fke_field_by_name(op, word.substr(0, eq).c_str());
    std::string val = word.substr(eq + 1);

    if (fd == nullptr) {
        return false;
    }
    start_col += (int)eq + 1;
    if (fd->sem == SEM_TARGET) {
        for (auto& kv : labels) {
            if (kv.first.rfind(val, 0) == 0) {
                out.push_back(sted::CompItem{ kv.first, kv.first, "label", 3 });
            }
        }
    }
    for (const FksSym* sy = fd->syms; sy != nullptr && sy->name != nullptr; sy++) {
        if (std::string(sy->name).rfind(val, 0) == 0) {
            out.push_back(sted::CompItem{ sy->name, sy->name, std::to_string(sy->value), 2 });
        }
    }
    return !out.empty();
}

bool EventsTab::ed_signature(const std::vector<Line>& lines, Pos caret, std::string& text, std::string& doc)
{
    if (!autocomplete || caret.line < 0 || caret.line >= (int)lines.size()) {
        return false;
    }
    const std::string& b = lines[(size_t)caret.line].body;
    size_t he = 0;
    const FkeOp* op = fke_op_by_name(head_of(b, &he).c_str());

    if (op == nullptr || caret.col < (int)he) {
        return false;
    }
    text = op->name;
    for (int f = 0; f < op->nf; f++) {
        text += std::string(" ") + op->f[f].name + "=";
    }
    std::string pre = b.substr(0, (size_t)std::min<int>(caret.col, (int)b.size()));
    size_t ws = pre.find_last_of(" \t");
    std::string word = ws == std::string::npos ? pre : pre.substr(ws + 1);
    size_t eq = word.find('=');
    const FkeField* fd = eq != std::string::npos ? fke_field_by_name(op, word.substr(0, eq).c_str()) : nullptr;

    doc = fd != nullptr ? std::string(fd->name) + ": " + fd->doc : std::string(op->doc).substr(0, 160);
    return true;
}

void EventsTab::draw_insert_items(Context& ctx)
{
    for (int i = 0; i < FKE_OP_COUNT; i++) {
        const FkeOp* op = fke_op_by_code(i);

        if (ImGui::MenuItem(op->name)) {
            insert_text_below(ctx, template_of(op));
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", op->doc);
        }
    }
}

void EventsTab::ed_context_menu()
{
    ImGui::Separator();
    if (ctxp != nullptr && ImGui::BeginMenu("Insert command")) {
        draw_insert_items(*ctxp);
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Look up a name" TK_ELLIPSIS)) {
        open_lookup = true;
    }
    if (ImGui::MenuItem("Back", "Alt+Left", false, !back_stack.empty())) {
        go_back();
    }
}

/* ---- find ----------------------------------------------------------------------------------------------------------------- */

void EventsTab::update_hits()
{
    std::string key = std::string(find_q) + (find_case ? "1" : "0") + (find_all ? "1" : "0") + std::to_string(edit_version) + "/" + std::to_string(cur);

    if (key == hits_key) {
        return;
    }
    hits_key = key;
    hits.clear();
    std::string q = find_case ? std::string(find_q) : lower(find_q);

    if (q.empty()) {
        hit_cur = -1;
        return;
    }
    for (size_t k = 0; k < sects.size(); k++) {
        if (!find_all && (int)k != cur) {
            continue;
        }
        for (size_t i = 0; i < sects[k].lines.size(); i++) {
            const Line& l = sects[k].lines[i];
            std::string h = l.body + l.ghost;

            if (!find_case) {
                h = lower(h);
            }
            for (size_t p = h.find(q); p != std::string::npos; p = h.find(q, p + 1)) {
                hits.push_back(Hit{ (int)k, (int)i, (int)p, (int)q.size() });
            }
        }
    }
    if (hit_cur >= (int)hits.size()) {
        hit_cur = hits.empty() ? -1 : 0;
    }
}

void EventsTab::ed_line_hits(int line, std::vector<std::pair<int, int>>& out, int& current_hit)
{
    current_hit = -1;
    if (!find_open) {
        return;
    }
    update_hits();
    for (size_t i = 0; i < hits.size(); i++) {
        if (hits[i].sect == cur && hits[i].line == line) {
            if ((int)i == hit_cur) {
                current_hit = (int)out.size();
            }
            out.emplace_back(hits[i].col, hits[i].len);
        }
    }
}

std::string EventsTab::ed_line_problems(int line)
{
    std::string out;
    Sect* s = current();

    if (dirty) {
        return "(checking...)";
    }
    if (s == nullptr) {
        return out;
    }
    for (int k = 0; k < diag.n; k++) {
        if (diag.v[k].level >= 1 && diag.v[k].line - 1 - s->first_line == line) {
            out += (out.empty() ? "" : "\n") + std::string(diag.v[k].level >= 2 ? "error: " : "warning: ") + diag.v[k].text;
        }
    }
    return out;
}

void EventsTab::find_step(Context& ctx, int dir)
{
    update_hits();
    if (hits.empty()) {
        return;
    }
    Sect* s = current();
    Pos c = s != nullptr ? s->ed.caret : Pos{};
    int best = -1;

    if (dir > 0) {
        for (size_t i = 0; i < hits.size(); i++) {
            const Hit& h = hits[i];

            if (h.sect > cur || (h.sect == cur && (h.line > c.line || (h.line == c.line && h.col >= c.col)))) {
                best = (int)i;
                break;
            }
        }
        if (best < 0) {
            best = 0;
        }
    } else {
        for (size_t i = hits.size(); i-- > 0;) {
            const Hit& h = hits[i];

            if (h.sect < cur || (h.sect == cur && (h.line < c.line || (h.line == c.line && h.col + h.len < c.col)))) {
                best = (int)i;
                break;
            }
        }
        if (best < 0) {
            best = (int)hits.size() - 1;
        }
    }
    hit_cur = best;
    const Hit& h = hits[(size_t)best];

    if (h.sect != cur) {
        select(ctx, h.sect);
    }
    Sect& t = sects[(size_t)h.sect];
    int len = std::min<int>(h.len, std::max(0, (int)t.lines[(size_t)h.line].body.size() - h.col));

    t.ed.anchor = Pos{ h.line, h.col };
    t.ed.caret = Pos{ h.line, h.col + std::max(0, len) };
    editor.bind(&t.lines, &t.ed);
    editor.scroll_into_view();
}

void EventsTab::replace_one(Context& ctx)
{
    Sect* s = current();

    if (s == nullptr || find_q[0] == '\0') {
        return;
    }
    std::string sel = editor.selected_text();
    std::string q = find_q;

    if (!sel.empty() && (find_case ? sel == q : lower(sel) == lower(q))) {
        editor.replace_range(editor.sel_min(), editor.sel_max(), replace_q);
        flush(ctx);
    }
    find_step(ctx, 1);
}

int EventsTab::replace_all(Context& ctx)
{
    int n = 0;
    std::string q = find_q;

    if (q.empty()) {
        return 0;
    }
    for (size_t k = 0; k < sects.size(); k++) {
        if (!find_all && (int)k != cur) {
            continue;
        }
        Sect& s = sects[k];
        bool any = false;
        std::vector<Line> ls = s.lines;

        for (Line& l : ls) {
            std::string b = l.body, lb = find_case ? b : lower(b), lq = find_case ? q : lower(q);
            size_t p = 0;

            while ((p = lb.find(lq, p)) != std::string::npos) {
                b.replace(p, q.size(), replace_q);
                lb.replace(p, q.size(), find_case ? std::string(replace_q) : lower(replace_q));
                p += std::strlen(replace_q);
                n++;
                any = true;
            }
            l.body = b;
        }
        if (any) {
            edit_lines(ctx, s, [&](std::vector<Line>& out) { out = ls; });
            diff_sect(s);
        }
    }
    last_note = std::to_string(n) + " replaced";
    return n;
}

/* ---- navigation ----------------------------------------------------------------------------------------------------------------- */

void EventsTab::jump(int sect, int line, bool remember)
{
    if (sect < 0 || sect >= (int)sects.size()) {
        return;
    }
    if (remember && current() != nullptr) {
        back_stack.emplace_back(cur, current()->ed.caret.line);
    }
    if (sect != cur && ctxp != nullptr) {
        select(*ctxp, sect);
    }
    Sect& s = sects[(size_t)sect];

    line = std::max(0, std::min(line, (int)s.lines.size() - 1));
    s.ed.caret = s.ed.anchor = Pos{ line, sted::indent_of(s.lines.empty() ? std::string() : s.lines[(size_t)line].body) };
    editor.bind(&s.lines, &s.ed);
    scroll_to = line;
    editor.scroll_into_view();
}

bool EventsTab::navigate(Context& ctx, const std::string& target)
{
    /* "event:<group>/<number>" or "script:<n>" */
    ctxp = &ctx;
    if (!loaded) {
        return false;
    }
    if (target.rfind("event:", 0) == 0) {
        std::string v = target.substr(6);
        size_t sl = v.find('/');

        if (sl == std::string::npos) {
            return false;
        }
        uint32_t id = (uint32_t)std::strtoul(v.c_str(), nullptr, 10) * 10000u + (uint32_t)std::strtoul(v.c_str() + sl + 1, nullptr, 10);

        for (int k = 0; k < built.n; k++) {
            if (built.id[k] == id) {
                select(ctx, sect_of_number(k));
                ctx.log(Level::Info, "Cut-scenes: script %d (id %s) opened", k, v.c_str());
                return true;
            }
        }
        ctx.log(Level::Warn, "Cut-scenes: no cut-scene has the id %s (the game plays nothing for it)", v.c_str());
        return false;
    }
    if (target.rfind("script:", 0) == 0) {
        int k = sect_of_number(std::atoi(target.c_str() + 7));

        if (k >= 0) {
            select(ctx, k);
            return true;
        }
    }
    return false;
}

/* ---- drawing ---------------------------------------------------------------------------------------------------------------- */

#define MIDDOT "\xC2\xB7"

std::string plural(int n, const char* one, const char* many)
{
    return ui::thousands((unsigned long long)std::max(0, n)) + " " + (n == 1 ? one : many);
}

/* `text` cut with an ellipsis to fit `w` pixels in the current font. */
std::string fit_text(const std::string& text, float w)
{
    if (ImGui::CalcTextSize(text.c_str()).x <= w) {
        return text;
    }
    const float ew = ImGui::CalcTextSize(TK_ELLIPSIS).x;
    size_t n = text.size();

    while (n > 0 && ImGui::CalcTextSize(text.c_str(), text.c_str() + n).x + ew > w) {
        n--;
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) {
            n--;
        }
    }
    std::string t = text.substr(0, n);

    while (!t.empty() && t.back() == ' ') {
        t.pop_back();
    }
    return t + TK_ELLIPSIS;
}

/* A frame's subtitle is one dim run; this draws a part of it again in another colour (see the Scripts tab). */
void overdraw_subtitle(ImVec2 p0, float head_h, const std::string& title, const std::string& before, const std::string& part, ImU32 col)
{
    ImFont* tf = ui::font(ui::Font::FrameTitle);
    ImFont* sf = ui::font(ui::Font::Caption);
    float border_y = std::round(p0.y + std::round(head_h) * 0.5f);
    float tx = p0.x + ui::px(9) + ui::px(6);
    float ty = std::round(border_y - tf->FontSize * 0.5f);
    float tw = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, title.c_str()).x;
    float sx = tx + tw + ui::px(8) + sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, before.c_str()).x;
    float sy = ty + std::round(tf->Ascent - sf->Ascent);
    float pw = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, part.c_str()).x;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(ImVec2(sx, sy), ImVec2(sx + pw + 1.0f, sy + sf->FontSize), ui::pal().panel);
    dl->AddText(sf, sf->FontSize, ImVec2(sx, sy), col, part.c_str());
}

/* The "Fix: ..." line of a check message: only where the message itself states the remedy (ui::rich markup). */
std::string fix_of(const std::string& m)
{
    if (m.find("levels deep") != std::string::npos) {
        return "call at most 4 levels deep.";
    }
    if (m.find("need the code patch \"More cut-scene numbers\"") != std::string::npos) {
        return "turn on More cut-scene numbers (Room" TK_ELLIPSIS ").";
    }
    if (m.find("the commands take ") != std::string::npos && m.find("; the room is ") != std::string::npos) {
        return "shorten a script, or remove the `mark` commands (Room" TK_ELLIPSIS "), which nothing reads.";
    }
    size_t at = m.find("does not exist (");

    if (at != std::string::npos) {
        size_t a = at + 16, e = m.find(')', a), dd = m.find("..", a);

        if (e != std::string::npos && dd != std::string::npos && dd < e) {
            std::string lo = m.substr(a, dd - a), hi = m.substr(dd + 2, e - dd - 2);

            if (!lo.empty() && !hi.empty() && lo.find(' ') == std::string::npos && hi.find(' ') == std::string::npos) {
                return "use a value from `" + lo + "` to `" + hi + "`.";
            }
        }
    }
    return std::string();
}

void EventsTab::load_autocomplete(Context& ctx)
{
    /* the same setting as the Scripts tab's: one tick box for both editors (read every frame, so a change there shows here) */
    autocomplete_loaded = true;
    autocomplete = ctx.setting("scripts_autocomplete", "1") != "0";
}

/* The list's "Started by" cell: the mission scripts that play it, or only who starts it ("the map"); the whole sentence
 * ("the map, by number: a facility of kind 1 attacks a unit") is in the row's tooltip. */
static std::string list_who(const std::string& who, bool files, int number)
{
    if (files) {
        return who;
    }
    if (number >= FKE_SCRIPTS) {
        return "mission scripts (new)";
    }
    std::string s = who.substr(0, who.find(':'));
    const size_t bn = s.find(", by number");
    return bn == std::string::npos ? s : s.substr(0, bn); /* all three such rows start by number: the tooltip says so */
}

void EventsTab::draw_list(Context& ctx)
{
    ui::FrameOpts fo;
    char sub[16];

    std::snprintf(sub, sizeof(sub), "%zu", sects.size());
    fo.sub = sub;
    fo.height = -1;
    if (ui::begin_frame("Cut-scene scripts", fo)) {
        ui::input_filter("##evfilter", "Filter cut-scenes", list_filter, sizeof(list_filter), -1.0f, false);
        ui::tooltip("A number, id, mission script or a word of the dialogue");
        std::string f = lower(list_filter);
        int shown = 0;

        if (ui::begin_well("##evlistwell", ImVec2(0, 0))) {
            /* Started by as wide as its longest entry (at most 55 % of the list), First line the rest; when that leaves First line too
             * little the Id column goes first (the row's tooltip names it) */
            float by_w = 0;
            {
                ImFont* mf = ui::font(ui::Font::Mono);
                ImFont* bf = ui::font(ui::Font::Body);
                ImFont* hf = ui::font(ui::Font::CaptionBold);
                by_w = hf->CalcTextSizeA(hf->FontSize, FLT_MAX, 0, "Started by").x;
                for (const Sect& s : sects) {
                    const bool files = s.number >= 0 && s.number < FKE_MAX_SCRIPTS && !refs[s.number].empty();
                    const std::string who = files ? refs[s.number] : s.number >= FKE_SCRIPTS ? std::string("new: mission scripts (event command)") : std::string(fke_started_by(s.number));
                    const std::string shown_who = list_who(who, files, s.number);
                    ImFont* f = files ? mf : bf;
                    by_w = std::max(by_w, f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, shown_who.c_str()).x);
                }
            }
            const float list_w = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
            const float pad = std::round(ui::px(8)) * 2.0f; /* begin_table's cell padding */
            by_w = std::round(std::min(by_w + pad + 2.0f, list_w * 0.55f));
            const bool show_id = list_w - std::round(ui::px(36)) - std::round(ui::px(62)) - 2.0f * pad - by_w >= ui::px(140);
            /* very narrow (a large text size): First line goes too, Started by takes the rest */
            const bool show_first = show_id || list_w - std::round(ui::px(36)) - 2.0f * pad - by_w >= ui::px(90);
            const int ncol = show_id ? 4 : show_first ? 3 : 2;
            if (ui::begin_table(show_id ? "##evtbl" : show_first ? "##evtbl3" : "##evtbl2", ncol, ImGuiTableFlags_SizingStretchProp, ImVec2(0, -1))) {
                static const char* const heads4[] = { "No.", "Id", "Started by", "First line" };
                static const bool right4[] = { true, false, false, false };
                static const char* const tips4[] = { "The script's number (the game's own: -1 to 50; more with More cut-scene numbers)",
                                                     "The id a mission script's event command names it by: group/number", "The mission scripts that play it, or what starts it",
                                                     "Its first line of dialogue" };
                static const char* const heads3[] = { "No.", "Started by", "First line" };
                static const bool right3[] = { true, false, false };
                static const char* const tips3[] = { tips4[0], tips4[2], tips4[3] };
                const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);

                ImGui::TableSetupColumn("No.", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(36)));
                if (show_id) {
                    ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(62)));
                }
                if (show_first) {
                    ImGui::TableSetupColumn("Started by", ImGuiTableColumnFlags_WidthFixed, by_w - pad);
                    ImGui::TableSetupColumn("First line", ImGuiTableColumnFlags_WidthStretch);
                } else {
                    ImGui::TableSetupColumn("Started by", ImGuiTableColumnFlags_WidthStretch);
                }
                ui::table_headers(show_id ? heads4 : heads3, ncol, show_id ? right4 : right3, show_id ? tips4 : tips3);
                for (size_t k = 0; k < sects.size(); k++) {
                    const Sect& s = sects[k];
                    int e = s.number + 1;

                    if (e < 0 || e >= FKE_MAX_ENTRIES) {
                        continue;
                    }
                    const FkeSummary& m = sum[e];
                    std::string idt = s.number < 0 ? std::string("none")
                                                   : std::to_string(fke_id_group(built.id[s.number])) + "/" + std::to_string(fke_id_number(built.id[s.number]));
                    const bool by_files = s.number >= 0 && !refs[s.number].empty();
                    std::string who = by_files ? refs[s.number] : s.number >= FKE_SCRIPTS ? std::string("new: mission scripts (event command)") : std::string(fke_started_by(s.number));

                    if (!f.empty()) {
                        std::string hay = lower(std::to_string(s.number) + " " + idt + " " + who + " " + m.first_text);

                        if (hay.find(f) == std::string::npos) {
                            continue;
                        }
                    }
                    shown++;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID((int)k);
                    if (s.modified) {
                        ui::edited_cell();
                    }
                    if (ui::selectable_row("##row", (int)k == cur)) {
                        select(ctx, (int)k);
                    }
                    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
                        ImGui::Text("Script %d, id %s\nStarted by: %s\n%u bytes at 0x%04X, %d commands, %d lines of dialogue\nFirst line: %s", s.number, idt.c_str(),
                                    who.c_str(), m.size, m.start, m.commands, m.talks, m.first_text[0] ? m.first_text : "(none)");
                        ImGui::EndTooltip();
                    }
                    ui::cell_right(std::to_string(s.number).c_str(), ui::Font::Mono);
                    if (show_id) {
                        ImGui::TableNextColumn();
                        ImGui::PushFont(ui::font(ui::Font::Mono));
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ui::text_fit(idt, 0, s.number < 0 ? ui::pal().dim : 0, false);
                        ImGui::PopFont();
                    }
                    /* the row's tooltip (above) already shows the whole of both texts */
                    ImGui::TableNextColumn();
                    if (by_files) {
                        ImGui::PushFont(ui::font(ui::Font::Mono));
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ui::text_fit(who, 0, 0, false);
                        ImGui::PopFont();
                    } else {
                        ui::text_fit(list_who(who, by_files, s.number), 0, ui::pal().dim, false);
                    }
                    if (show_first) {
                        ImGui::TableNextColumn();
                        ui::text_fit(m.first_text, 0, 0, false);
                    }
                    ImGui::PopID();
                }
                ui::end_table();
            }
            if (shown == 0) {
                ui::empty_state("No cut-scene matches.", "Clear the filter to see all the scripts.");
            }
        }
        ui::end_well();
    }
    ui::end_frame();
}

void EventsTab::go_back()
{
    if (!back_stack.empty()) {
        auto b = back_stack.back();

        back_stack.pop_back();
        jump(b.first, b.second, false);
        want_focus = true;
    }
}

void EventsTab::open_find_bar(bool go_to)
{
    find_open = true;
    if (go_to) {
        goto_focus = true;
        std::snprintf(goto_q, sizeof(goto_q), ":");
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(goto_input_id)) {
            st->ReloadUserBufAndMoveToEnd();
        }
        return;
    }
    find_focus = true;
    std::string sel = editor.bound() ? editor.selected_text() : std::string();

    if (!sel.empty() && sel.size() <= 60 && sel.find('\n') == std::string::npos) {
        std::snprintf(find_q, sizeof(find_q), "%s", sel.c_str());
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(find_input_id)) {
            st->ReloadUserBufAndMoveToEnd();
        }
    }
}

/* Go to a line of this script: ":12", "line 12" or "12" (1-based). */
bool EventsTab::goto_line(Context& ctx, const std::string& text)
{
    Sect* s = current();
    std::string t = text;

    while (!t.empty() && (t[0] == ' ' || t[0] == ':')) {
        t.erase(0, 1);
    }
    if (lower(t).rfind("line", 0) == 0) {
        t = t.substr(4);
    }
    while (!t.empty() && t[0] == ' ') {
        t.erase(0, 1);
    }
    goto_bad = true;
    if (s == nullptr) {
        goto_note = "No script open";
        return false;
    }
    if (t.empty() || t.find_first_not_of("0123456789") != std::string::npos) {
        goto_note = "Go to: \"" + text + "\" is not a line number (\":12\" or \"line 12\")";
        return false;
    }
    int n = std::atoi(t.c_str());

    if (n < 1 || n > (int)s->lines.size()) {
        goto_note = "Go to: line " + t + " is outside the script (1-" + std::to_string(s->lines.size()) + ")";
        return false;
    }
    goto_bad = false;
    jump(cur, n - 1, true);
    goto_note = "Went to line " + std::to_string(n);
    want_focus = true;
    ctx.log(Level::Info, "Cut-scenes: %s", goto_note.c_str());
    return true;
}

void EventsTab::open_text_dialog(Context& ctx)
{
    ctx.open_file_dialog("events_open_txt", "Open a cut-scene text", { { "Text", "txt" } }, ctx.setting("events_dir"),
                         [this](Context& c, const std::string& p) { open_text(c, p); });
}

void EventsTab::save_text_dialog(Context& ctx)
{
    ctx.save_file_dialog("events_save_txt", "Save the cut-scene text", { { "Text", "txt" } }, ctx.setting("events_dir"),
                         [this](Context& c, const std::string& p) { save_text(c, p); });
}

void EventsTab::save_block_dialog(Context& ctx)
{
    ctx.save_file_dialog("events_save_block", "Save the block (offset table and commands)", { { "Block", "bin" } }, ctx.setting("events_dir"),
                         [this](Context& c, const std::string& p) { save_block(c, p); });
}

void EventsTab::toolbar(Context& ctx)
{
    ctxp = &ctx;
    Sect* s = current();
    const bool on = loaded && s != nullptr;
    const bool wide = ImGui::GetIO().DisplaySize.x >= 1440.0f;

    if (on) {
        editor.bind(&s->lines, &s->ed);
    }
    ui::toolbar_cluster("Cut-scenes");
    if (ui::button("Open text" TK_ELLIPSIS, 0, nullptr, "Open a text of all the cut-scenes (saved from this tab or by fk_event dump); Undo brings each script back", loaded)) {
        open_text_dialog(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save text" TK_ELLIPSIS, 0, nullptr, "Save the text of all the cut-scene scripts", loaded)) {
        save_text_dialog(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save block" TK_ELLIPSIS, 0, nullptr, "Build, and save the block (offset table and commands) as a file", loaded)) {
        save_block_dialog(ctx);
    }
    ui::toolbar_cluster("Edit");
    if (ui::icon_button("##evundo", ui::Icon::Undo, "Undo (Ctrl+Z)", on && !s->undo.empty())) {
        do_undo(ctx, false);
        want_focus = true;
    }
    ImGui::SameLine();
    if (ui::icon_button("##evredo", ui::Icon::Redo, "Redo (Ctrl+Y)", on && !s->redo.empty())) {
        do_undo(ctx, true);
        want_focus = true;
    }
    ImGui::SameLine();
    if (ui::button("Duplicate", 0, nullptr, "Duplicate the caret's line or the selected lines (Ctrl+D)", on)) {
        editor.duplicate_lines();
        want_focus = true;
    }
    ImGui::SameLine();
    if (ui::button("Insert command" TK_ELLIPSIS, 0, nullptr, "A command's template below the caret's line", on)) {
        ImGui::OpenPopup("##evinsert");
    }
    if (ImGui::BeginPopup("##evinsert")) {
        draw_insert_items(ctx);
        ImGui::EndPopup();
    }
    ui::toolbar_gap();
    if (ui::button("Delete line", ui::Button_None, nullptr, "Delete the caret's line or the selected lines (Ctrl+Shift+K)", on)) {
        editor.delete_lines();
        want_focus = true;
    }
    ui::toolbar_cluster("Find");
    if (ui::button("Find", 0, wide ? "Ctrl+F" : nullptr, "Search this script, or all of them (Ctrl+F); Ctrl+H replaces", on)) {
        open_find_bar(false);
    }
    ImGui::SameLine();
    if (ui::button("Go to line", 0, wide ? "Ctrl+G" : nullptr, "Go to a line of this script (Ctrl+G)", on)) {
        open_find_bar(true);
    }
    ImGui::SameLine();
    {
        std::string b = "Back to line###evback";

        if (!back_stack.empty()) {
            const auto& t = back_stack.back();

            b = t.first == cur ? "Back to line " + std::to_string(t.second + 1) + "###evback"
                               : "Back to script " + std::to_string(t.first >= 0 && t.first < (int)sects.size() ? sects[(size_t)t.first].number : 0) + "###evback";
        }
        if (ui::button(b.c_str(), 0, nullptr, back_stack.empty() ? "Back to where a jump came from: no jump yet" : "Back to where the last jump came from",
                       on && !back_stack.empty())) {
            go_back();
        }
    }
    ui::toolbar_right();
    if (ui::button("Build", 0, nullptr, "Build the block and run the full check", loaded)) {
        build(ctx);
    }
    ImGui::SameLine();
    {
        PatchState ps = loaded ? ctx.patch_state(this, FK_DOL_PATH, -1) : PatchState::NotIn;
        ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
        const char* tip = !built_ok || dirty ? "Fix the errors first: the block does not build"
                          : slot == ui::PatchSlot::Update
                              ? "Build, and replace the older game code (main.dol) in the patch"
                              : "Game code (main.dol) with the cut-scene block goes to the Patch tab's list (written in place; with the Text & Data tab's game code "
                                "when that one is already in the list)";

        if (ui::primary_slot(slot, tip, loaded && built_ok && !dirty)) {
            add_to_patch(ctx);
        }
    }
}

void EventsTab::edit_menu(Context& ctx)
{
    ctxp = &ctx;
    Sect* s = current();

    if (!loaded || s == nullptr) {
        return;
    }
    editor.bind(&s->lines, &s->ed);
    const int ln = s->ed.caret.line;

    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !s->undo.empty())) {
        do_undo(ctx, false);
        want_focus = true;
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !s->redo.empty())) {
        do_undo(ctx, true);
        want_focus = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Find", "Ctrl+F")) {
        open_find_bar(false);
    }
    if (ImGui::MenuItem("Replace", "Ctrl+H")) {
        open_find_bar(false);
        replace_open = true;
    }
    if (ImGui::MenuItem("Go to line", "Ctrl+G")) {
        open_find_bar(true);
    }
    if (ImGui::MenuItem("Back", "Alt+Left", false, !back_stack.empty())) {
        go_back();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
        editor.duplicate_lines();
        want_focus = true;
    }
    if (ImGui::MenuItem("Delete line", "Ctrl+Shift+K")) {
        editor.delete_lines();
        want_focus = true;
    }
    if (ImGui::MenuItem("Line below", "Ctrl+Enter")) {
        editor.insert_line_below(false);
        want_focus = true;
    }
    if (ImGui::MenuItem("Toggle comment", "Ctrl+/")) {
        editor.toggle_comment();
        want_focus = true;
    }
    if (ImGui::BeginMenu("Insert command")) {
        draw_insert_items(ctx);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Revert line", nullptr, false, ln >= 0 && ln < (int)s->lines.size() && s->lines[(size_t)ln].diff)) {
        revert_line(ctx, ln);
    }
    if (ImGui::MenuItem("Revert script", nullptr, false, s->modified)) {
        revert(ctx, false);
    }
    bool any = std::any_of(sects.begin(), sects.end(), [](const Sect& x) { return x.modified; });

    if (ImGui::MenuItem("Revert all", nullptr, false, any)) {
        revert(ctx, true);
    }
}

void EventsTab::tools_menu(Context& ctx)
{
    ctxp = &ctx;
    if (!loaded) {
        return;
    }
    if (ImGui::MenuItem("New cut-scene" TK_ELLIPSIS)) {
        open_new = true;
        new_error.clear();
    }
    if (ImGui::MenuItem("Cut-scene room" TK_ELLIPSIS)) {
        open_room = true;
    }
    if (ImGui::MenuItem("Remove every mark command", nullptr, false, mark_bytes > 0)) {
        remove_marks(ctx);
    }
    ui::tooltip("Nothing in the game reads the mark commands: removing them frees 3 bytes each (Room" TK_ELLIPSIS ")");
    ImGui::Separator();
}

/* The bytes of a line's command: their offset in the block (or -1), and the address the block is built at. */
int EventsTab::bytes_of_line(const Sect& s, int line, uint32_t& base) const
{
    base = FKE_BLOCK_ADDR;
    if (!asm_ok || line < 0 || line >= (int)s.lines.size()) {
        return -1;
    }
    int off = s.lines[(size_t)line].slot;

    if (off < 0 || off >= (int)FKE_CMD_MAX) {
        return -1;
    }
    if (fke_needs_patch(&built)) {
        FkePatch plan;

        fke_patch_plan((uint32_t)built.n, (built.used + 3u) & ~3u, &plan);
        base = plan.cmd; /* where the build puts the commands */
    }
    return off;
}

std::string EventsTab::label_of_line(const Sect& s, int line, bool& is_label) const
{
    is_label = false;
    for (int k = std::min(line, (int)s.lines.size() - 1); k >= 0; k--) {
        const std::string& b = s.lines[(size_t)k].body;
        size_t c = b.find_first_not_of(" \t");

        if (c == std::string::npos) {
            continue;
        }
        if (b[c] == '.') {
            return std::string();
        }
        size_t e = c;

        while (e < b.size() && (std::isalnum((unsigned char)b[e]) || b[e] == '_')) {
            e++;
        }
        if (e > c && e < b.size() && b[e] == ':') {
            is_label = k == line;
            return b.substr(c, e - c);
        }
    }
    return std::string();
}

void EventsTab::status(Context&, std::vector<std::string>& parts)
{
    Sect* s = current();

    if (!loaded || s == nullptr || s->lines.empty()) {
        return;
    }
    const Pos c = s->ed.caret;
    bool is_label = false;
    std::string lab = label_of_line(*s, c.line, is_label);
    std::string p = "**Line " + std::to_string(c.line + 1) + "**";

    if (!lab.empty()) {
        p += is_label ? " " + lab : " in " + lab;
    }
    p += " of script " + std::to_string(s->number);
    parts.push_back(p);
    std::string q = "Col " + std::to_string(c.col + 1);
    uint32_t base = 0;
    int off = bytes_of_line(*s, c.line, base);

    if (off >= 0) {
        char b[48];

        std::snprintf(b, sizeof(b), " " MIDDOT " block `+0x%04X`", off);
        q += b;
    }
    if (editor.bound()) {
        std::string sel = editor.selected_text();

        if (!sel.empty()) {
            q += " " MIDDOT " " + ui::thousands(sel.size()) + " selected";
        }
    }
    parts.push_back(q);
    parts.push_back(ui::thousands(built.used) + " of " + ui::thousands(fke_block_room(&built)) + " bytes");
}

void EventsTab::keys(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ctx.dialog_open() || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        open_find_bar(false);
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_H, false)) {
        open_find_bar(false);
        replace_open = true;
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        open_find_bar(true);
    }
    if (io.KeyAlt && !io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && !back_stack.empty()) {
        go_back();
    }
    if (find_open && (find_active || goto_active) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
        want_focus = true;
    }
}

void EventsTab::draw_find(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (!find_open) {
        find_active = goto_active = false;
        goto_note.clear();
        return;
    }
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    auto place = [&](float w) {
        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };
    auto check_w = [](const char* label) { return ImGui::CalcTextSize(label).x + ui::px(22); };
    const float input_w = std::round(ui::px(240));

    update_hits();
    place(input_w);
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    ui::input_filter("##evfind", "Find in the cut-scenes", find_q, sizeof(find_q), input_w, true);
    find_active = ImGui::IsItemActive();
    find_input_id = ImGui::GetItemID();
    if (ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        find_step(ctx, io.KeyShift ? -1 : 1);
        find_focus = true;
    }
    ui::tooltip("Enter: next, Shift+Enter: previous, Esc: close");
    place(ui::button_width("Previous", ui::Button_Small) + ui::button_width("Next", ui::Button_Small) + ui::px(4));
    if (ui::button("Previous", ui::Button_Small, nullptr, "Previous match (Shift+Enter)")) {
        find_step(ctx, -1);
    }
    ImGui::SameLine(0, ui::px(4));
    if (ui::button("Next", ui::Button_Small, nullptr, "Next match (Enter)")) {
        find_step(ctx, 1);
    }
    std::string counter = find_q[0] == '\0' ? std::string() : hits.empty() ? std::string("No matches") : std::to_string(hit_cur + 1) + " of " + std::to_string(hits.size());

    place(std::max(ui::px(70), ImGui::CalcTextSize(counter.c_str()).x));
    ImGui::AlignTextToFramePadding();
    if (counter.empty()) {
        ImGui::Dummy(ImVec2(ui::px(70), 1));
    } else {
        ui::text_dim("%s", counter.c_str());
    }
    place(check_w("Match case"));
    ui::checkbox("Match case", &find_case);
    place(check_w("Replace"));
    ui::checkbox("Replace", &replace_open, "Replace matches (Ctrl+H)");
    place(check_w("All scripts"));
    ui::checkbox("All scripts", &find_all, "Search every cut-scene script, not only this one");
    place(ImGui::CalcTextSize("Go to").x + ui::px(6) + ui::px(110) + ImGui::GetFrameHeight() + ui::px(8));
    {
        ui::FontScope cap(ui::Font::Caption);

        ImGui::AlignTextToFramePadding();
        ui::text_dim("Go to");
    }
    ImGui::SameLine(0, ui::px(6));
    ImGui::SetNextItemWidth(std::round(ui::px(110)));
    if (goto_focus) {
        ImGui::SetKeyboardFocusHere();
        goto_focus = false;
    }
    if (ImGui::InputTextWithHint("##evgoto", ":line", goto_q, sizeof(goto_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
        goto_line(ctx, goto_q);
        goto_focus = goto_bad;
    }
    goto_active = ImGui::IsItemActive();
    goto_input_id = ImGui::GetItemID();
    ui::tooltip("Go to a line of this script (Ctrl+G): \":12\" or \"line 12\"");
    ImGui::SameLine(0, ui::px(8));
    if (ui::icon_button("##evfindclose", ui::Icon::Close, "Close (Esc)")) {
        find_open = false;
    }
    if (replace_open) {
        ImGui::SetNextItemWidth(input_w);
        ImGui::InputTextWithHint("##evrepl", "Replace with", replace_q, sizeof(replace_q));
        ImGui::SameLine();
        if (ui::button("Replace", ui::Button_Small, nullptr, "Replace the selected match and go to the next one")) {
            replace_one(ctx);
        }
        ImGui::SameLine(0, ui::px(4));
        if (ui::button("Replace all", ui::Button_Small, nullptr, find_all ? "Replace every match in every script" : "Replace every match in this script")) {
            replace_all(ctx);
        }
        if (!last_note.empty()) {
            ImGui::SameLine(0, ui::px(10));
            ImGui::AlignTextToFramePadding();
            ui::text_dim("%s", last_note.c_str());
        }
    }
    if (!goto_note.empty()) {
        ui::status(goto_bad ? ui::Status::Error : ui::Status::Info, goto_note.c_str());
    }
    ImGui::Dummy(ImVec2(1, ui::px(2)));
}

void EventsTab::draw_editor_frame(Context& ctx, float h)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    const int e = s->number + 1;
    std::string sub;

    if (s->number < 0) {
        sub = "no id";
    } else {
        sub = "id " + std::to_string(fke_id_group(built.id[s->number])) + "/" + std::to_string(fke_id_number(built.id[s->number]));
        sub += " " MIDDOT " " + (refs[s->number].empty() ? std::string(fke_started_by(s->number)) : refs[s->number]);
    }
    {
        char b[64];
        uint32_t size = e >= 0 && e < FKE_MAX_ENTRIES ? sum[e].size : 0;

        std::snprintf(b, sizeof(b), " bytes at 0x%04X", built.entry[std::max(0, std::min(e, FKE_MAX_ENTRIES - 1))]);
        sub += " " MIDDOT " " + ui::thousands(size) + b;
    }
    std::string changed;

    if (s->changed > 0) {
        changed = plural(s->changed, "line changed", "lines changed");
    } else if (!s->removed.empty()) {
        changed = plural((int)s->removed.size(), "line removed", "lines removed");
    }
    std::string sub_all = changed.empty() ? sub : sub + " " MIDDOT " " + changed;
    ui::FrameOpts fo;

    fo.sub = sub_all.c_str();
    fo.height = h;
    fo.header = [&]() {
        bool ac = autocomplete;

        if (ui::checkbox("Autocomplete", &ac, "Suggest command names, argument names, labels and values while typing (Ctrl+Space asks); the same setting as the Scripts tab's")) {
            autocomplete = ac;
            ctx.set_setting("scripts_autocomplete", ac ? "1" : "0");
        }
    };
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const std::string title = "Script " + std::to_string(s->number);

    if (ui::begin_frame((title + "###evframe").c_str(), fo)) {
        draw_find(ctx);
        draw_editor(ctx, std::max(ui::px(80), ImGui::GetContentRegionAvail().y));
    }
    ui::end_frame();
    if (!changed.empty()) {
        overdraw_subtitle(p0, std::max(ui::font(ui::Font::FrameTitle)->FontSize, ImGui::GetFrameHeight()), title, sub + " " MIDDOT " ", changed, ui::pal().change);
    }
}

void EventsTab::draw_editor(Context& ctx, float h)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    editor.bind(&s->lines, &s->ed);
    editor.ghost_col = ui::pal().str; /* the message of a talk line */
    if (want_focus) {
        editor.focus();
        want_focus = false;
    }
    sted::EdView v;

    v.show_diff = true;
    v.autocomplete = autocomplete;
    editor.draw("##evedit", ImVec2(0, std::max(80.0f, h)), v, [&](float rh) {
        if (scroll_to >= 0) {
            float y = (float)scroll_to * rh, top = ImGui::GetScrollY(), vh = ImGui::GetWindowHeight();

            if (y < top || y + rh > top + vh - rh) {
                ImGui::SetScrollY(std::max(0.0f, y - h * 0.35f));
            }
            scroll_to = -1;
        }
    });
    if (!pending_jump.empty()) {
        std::string lab = pending_jump;

        pending_jump.clear();
        flush(ctx);
        auto it = labels.find(lab);

        if (it != labels.end()) {
            jump(it->second.first, it->second.second, true);
        }
    }
}

void EventsTab::draw_diag(Context& ctx, float column_h)
{
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    int n_err = 0, n_warn = 0;

    for (int k = 0; k < diag.n; k++) {
        if (diag.v[k].level >= 2) {
            n_err++;
        } else if (diag.v[k].level == 1) {
            n_warn++;
        }
    }
    if (ui::begin_frame("Check")) {
        char l[48];

        std::snprintf(l, sizeof(l), "Errors %d###evchk_err", n_err);
        ui::checkbox(l, &show_err, "Show the errors (the block does not build while it has any)");
        ImGui::SameLine(0, ui::px(16));
        std::snprintf(l, sizeof(l), "Warnings %d###evchk_warn", n_warn);
        ui::checkbox(l, &show_warn, "Show the warnings (the block builds, but the game may not do what the text says)");
        {
            std::string used = ui::thousands(built.used) + " of " + ui::thousands(fke_block_room(&built)) + " bytes used";
            ui::FontScope cap(ui::Font::Caption);
            float tw = ImGui::CalcTextSize(used.c_str()).x;

            ImGui::SameLine();
            /* a narrow frame: nothing (the Block frame and the status bar have the count) */
            if (tw <= ImGui::GetWindowContentRegionMax().x - ImGui::GetCursorPosX() - ui::px(10)) {
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + ui::px(10), ImGui::GetWindowContentRegionMax().x - tw));
                ImGui::AlignTextToFramePadding();
                ui::text_dim("%s", used.c_str());
            } else {
                ImGui::NewLine();
            }
        }
        struct Row {
            int k, sect, local;
        };
        std::vector<Row> rows;

        for (int k = 0; k < diag.n; k++) {
            const FksMsg& m = diag.v[k];

            if ((m.level >= 2 && !show_err) || (m.level == 1 && !show_warn) || m.level == 0) {
                continue;
            }
            Row r{ k, -1, -1 };

            for (size_t i = 0; m.line > 0 && i < sects.size(); i++) {
                int ll = m.line - 1 - sects[i].first_line;

                if (ll >= 0 && ll < (int)sects[i].lines.size()) {
                    r.sect = (int)i;
                    r.local = ll;
                }
            }
            rows.push_back(r);
        }
        const float row_pad = ui::px(5);
        const float min_h = ui::px(34);
        const float max_h = std::max(min_h, std::round(column_h * 0.32f));
        float well_h = std::min(max_h, std::max(min_h, check_rows_h + ImGui::GetStyle().ItemSpacing.y + 3.0f));

        ImGui::Dummy(ImVec2(1, ui::px(2)));
        if (ui::begin_well("##evchkwell", ImVec2(0, std::round(well_h)))) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 o = ImGui::GetCursorScreenPos();
            const float inner_w = ImGui::GetContentRegionAvail().x;
            const float x_status = o.x + ui::px(8), x_line = o.x + ui::px(118), x_msg = o.x + ui::px(252);
            float y = o.y;

            if (rows.empty()) {
                ImGui::SetCursorScreenPos(ImVec2(x_status, y + row_pad + 1.0f));
                if (n_err + n_warn == 0) {
                    ImGui::TextUnformatted("No errors or warnings.");
                } else {
                    ui::text_dim("Nothing to show with these filters.");
                }
                y = ImGui::GetCursorScreenPos().y + row_pad;
            }
            for (size_t i = 0; i < rows.size(); i++) {
                const FksMsg& m = diag.v[rows[i].k];
                const std::string text = m.text;
                const std::string fix = fix_of(text);
                const bool here = rows[i].sect == cur;
                const char* go_line = "Go to line";
                float lw = ImGui::CalcTextSize(go_line).x;
                float x_links = o.x + inner_w - ui::px(10) - lw;
                float msg_w = std::max(ui::px(80), x_links - ui::px(16) - x_msg);
                float y0 = y + row_pad;

                ImGui::PushID((int)i);
                ImGui::SetCursorScreenPos(ImVec2(x_status, y0));
                ui::status(m.level >= 2 ? ui::Status::Error : ui::Status::Warn, m.level >= 2 ? "Error" : "Warning");
                float y_end = ImGui::GetItemRectMax().y;

                if (rows[i].sect >= 0) {
                    ImGui::SetCursorScreenPos(ImVec2(x_line, y0));
                    if (here) {
                        ImGui::Text("Line %d", rows[i].local + 1);
                    } else {
                        ImGui::Text("Script %d, line %d", sects[(size_t)rows[i].sect].number, rows[i].local + 1);
                    }
                }
                ImGui::SetCursorScreenPos(ImVec2(x_msg, y0));
                ImGui::PushTextWrapPos(x_msg + msg_w - ImGui::GetWindowPos().x);
                ImGui::TextUnformatted(text.c_str());
                ImGui::PopTextWrapPos();
                y_end = std::max(y_end, ImGui::GetItemRectMax().y);
                if (!fix.empty()) {
                    ImGui::SetCursorScreenPos(ImVec2(x_msg, y_end + ui::px(2)));
                    ui::rich("Fix: " + fix, msg_w, ui::Font::Caption, ui::pal().dim);
                    y_end = std::max(y_end, ImGui::GetItemRectMax().y);
                }
                if (rows[i].sect >= 0) {
                    ImGui::SetCursorScreenPos(ImVec2(x_links, y0));
                    if (ui::link(go_line, here ? "That line of this script" : "That line of the other script")) {
                        jump(rows[i].sect, rows[i].local, true);
                        want_focus = true;
                    }
                }
                y = y_end + row_pad;
                if (i + 1 < rows.size()) {
                    float hy = std::floor(y) + 0.5f;

                    dl->AddLine(ImVec2(o.x, hy), ImVec2(o.x + inner_w, hy), ui::pal().line2, 1.0f);
                }
                ImGui::PopID();
            }
            check_rows_h = y - o.y;
            ImGui::SetCursorScreenPos(ImVec2(o.x, y - 1.0f));
            ImGui::Dummy(ImVec2(1, 1));
        }
        ui::end_well();
    }
    ui::end_frame();
    check_h = ImGui::GetItemRectMax().y - p0.y;
    (void)ctx;
}

void EventsTab::draw_block(Context& ctx)
{
    (void)ctx;
    if (!ui::begin_frame("Block")) {
        ui::end_frame();
        return;
    }
    const uint32_t room = fke_block_room(&built);
    const uint32_t used = built.used, marks = std::min(mark_bytes, used);
    const ui::Palette& P = ui::pal();
    const ImU32 mark_col = ui::mix(P.accent, P.well, 0.45f);
    /* the meter: the scripts, the mark commands (removable) and the free room */
    {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = std::round(ui::px(6));
        float total = (float)std::max(room, used);
        float x1 = p.x + std::round(w * (float)(used - marks) / std::max(total, 1.0f));
        float x2 = p.x + std::round(w * (float)used / std::max(total, 1.0f));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImU32 over = used > room ? P.err : P.accent;

        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well, ui::px(2));
        dl->AddRectFilled(p, ImVec2(x1, p.y + h), over, ui::px(2));
        dl->AddRectFilled(ImVec2(x1, p.y), ImVec2(x2, p.y + h), mark_col);
        dl->AddRect(ImVec2(std::floor(p.x) + 0.5f, std::floor(p.y) + 0.5f), ImVec2(std::floor(p.x + w) - 0.5f, std::floor(p.y + h) - 0.5f), P.line, ui::px(2));
        ImGui::Dummy(ImVec2(w, h));
        {
            char b[200];

            std::snprintf(b, sizeof(b), "%s of %s bytes: the scripts, of which %s are mark commands (removable), and %s free", ui::thousands(used).c_str(),
                          ui::thousands(room).c_str(), ui::thousands(marks).c_str(), ui::thousands(room > used ? room - used : 0).c_str());
            ui::tooltip(b);
        }
        if (block_compact) {
            /* a short column: the numbers on one line (the legend and the counts in the meter's tooltip) */
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            if (used <= room) {
                ui::text_dim("%s of %s bytes, %s free", ui::thousands(used).c_str(), ui::thousands(room).c_str(), ui::thousands(room - used).c_str());
            } else {
                ui::text_colored(P.err, "%s of %s bytes", ui::thousands(used).c_str(), ui::thousands(room).c_str());
            }
            char b[200];
            std::snprintf(b, sizeof(b), "%d scripts; %s bytes are mark commands (removable): %s free without them", built.n + 1, ui::thousands(marks).c_str(),
                          ui::thousands(room > used ? room - used + marks : marks).c_str());
            ui::tooltip(b);
        }
    }
    if (!block_compact) {
        /* the legend */
        ui::FontScope cap(ui::Font::Caption);
        auto chip = [&](ImU32 c, const char* name) {
            ImVec2 q = ImGui::GetCursorScreenPos();
            float s = std::round(ui::px(8)), lh = ImGui::GetTextLineHeight();

            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x, std::round(q.y + (lh - s) * 0.5f)), ImVec2(q.x + s, std::round(q.y + (lh - s) * 0.5f) + s), c, 1.0f);
            ImGui::Dummy(ImVec2(s, lh));
            ImGui::SameLine(0, ui::px(5));
            ui::text_dim("%s", name);
        };
        chip(P.accent, "Scripts");
        ImGui::SameLine(0, ui::px(12));
        chip(mark_col, "Mark commands");
    }
    if (!block_compact && ui::begin_props("##blockprops", 64)) {
        ui::prop("Used", "%s of %s bytes", ui::thousands(used).c_str(), ui::thousands(room).c_str());
        if (room >= used) {
            ui::prop("Free", "%s, or %s without the marks", plural((int)(room - used), "byte", "bytes").c_str(), ui::thousands(room - used + marks).c_str());
        } else {
            ui::prop_label("Free");
            ui::text_colored(P.err, "%s over", plural((int)(used - room), "byte", "bytes").c_str());
        }
        ui::prop("Scripts", "%d", built.n + 1);
        ui::end_props();
    }
    if (!asm_ok || (!built_ok && used <= room)) {
        ui::status(ui::Status::Error, "Does not build");
    } else if (used > room) {
        std::string t = "Does not fit: " + ui::thousands(used - room) + " bytes over";

        ui::status(ui::Status::Error, t.c_str());
    } else if (fke_needs_patch(&built)) {
        ui::status(ui::Status::Info, "Uses the code patch");
        ui::tooltip("The block needs \"More cut-scene numbers\": 15 instructions of the game's cut-scene player change (Room" TK_ELLIPSIS ")");
    } else if (extend_opt) {
        ui::status(ui::Status::Info, "More cut-scene numbers: on");
        ui::tooltip("Builds may use the code patch; it is written only while the block needs it (more than 51 scripts or more bytes than the game's own block)");
    } else {
        ui::status(ui::Status::Ok, "Fits the game's own block");
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Room" TK_ELLIPSIS, 0, nullptr, "The block's room, the mark commands and the code patch More cut-scene numbers")) {
        open_room = true;
    }
    ImGui::SameLine();
    if (ui::button("New cut-scene" TK_ELLIPSIS, 0, nullptr, "A cut-scene with a new number and id (needs More cut-scene numbers, a change to the game's code)")) {
        open_new = true;
        new_error.clear();
    }
    ui::end_frame();
}

void EventsTab::draw_selected(Context& ctx)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Selected line")) {
        const int ln = std::max(0, std::min(s->ed.caret.line, (int)s->lines.size() - 1));
        bool is_label = false;
        const std::string lab = label_of_line(*s, ln, is_label);
        uint32_t base = 0;
        const int off = bytes_of_line(*s, ln, base);

        if (ui::begin_props("##evselprops", 64)) {
            ui::prop_rich("Line", std::to_string(ln + 1) + (lab.empty() ? std::string() : is_label ? ", label `" + lab + "`" : ", in `" + lab + "`"));
            if (is_label) {
                /* the lines (of any script) that jump to this label */
                std::vector<std::pair<int, int>> from;

                for (size_t k = 0; k < sects.size(); k++) {
                    for (size_t i = 0; i < sects[k].lines.size(); i++) {
                        const std::string& b = sects[k].lines[i].body;
                        size_t cs = comment_start(b);
                        std::string code = " " + (cs == std::string::npos ? b : b.substr(0, cs)) + " ";

                        if (code.find("=" + lab + " ") != std::string::npos) {
                            from.emplace_back((int)k, (int)i);
                        }
                    }
                }
                ui::prop_label("Reached from");
                if (from.empty()) {
                    ui::text_dim("no jump names it");
                }
                for (size_t i = 0; i < from.size() && i < 4; i++) {
                    if (i > 0) {
                        ImGui::SameLine(0, 0);
                        ui::text_dim(", ");
                        ImGui::SameLine(0, 0);
                    }
                    std::string t = (from[i].first == cur ? "line " + std::to_string(from[i].second + 1)
                                                          : "script " + std::to_string(sects[(size_t)from[i].first].number) + ", line " + std::to_string(from[i].second + 1)) +
                                    "##rf" + std::to_string(i);

                    if (ui::link(t.c_str(), "Go to that line")) {
                        jump(from[i].first, from[i].second, true);
                        want_focus = true;
                    }
                }
            }
            if (off >= 0) {
                char b[48];
                long dol_at = dol_hdr.empty() ? -1 : fke_dol_offset(dol_hdr.data(), dol_size, base + (uint32_t)off);

                std::snprintf(b, sizeof(b), "+0x%04X", off);
                ui::prop_label("Offset");
                ui::text_mono("%s", b);
                ui::tooltip("In the cut-scene block");
                std::snprintf(b, sizeof(b), "0x%08X", base + (unsigned)off);
                ui::prop_label("Address");
                ui::text_mono("%s", b);
                if (dol_at >= 0) {
                    std::snprintf(b, sizeof(b), "+0x%lX", dol_at);
                    ui::prop_label("main.dol");
                    ui::text_mono("%s", b);
                    ui::tooltip("The offset in the game code file (main.dol)");
                }
            }
            ui::prop_label("Bytes");
            {
                const float wrap = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;

                ImGui::PushTextWrapPos(wrap);
                if (!asm_ok) {
                    ui::text_dim("No build: the text has errors.");
                } else if (off >= 0) {
                    const FkeOp* op = fke_op_by_code(built.cmd[off]);
                    std::string bytes;
                    char h[8];

                    for (int k = 0; op != nullptr && k < 1 + op->len && off + k < (int)FKE_CMD_MAX; k++) {
                        std::snprintf(h, sizeof(h), "%02X", built.cmd[off + k]);
                        bytes += (k == 0 ? "" : k % 6 == 0 ? "\n" : " ") + std::string(h);
                    }
                    ui::text_mono("%s", bytes.c_str());
                } else {
                    ui::text_dim("This line makes no bytes.");
                }
                ImGui::PopTextWrapPos();
            }
            ui::end_props();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        const bool rv = ln < (int)s->lines.size() && s->lines[(size_t)ln].diff;

        if (ui::button("Revert line", 0, nullptr, rv ? "Back to the disc's version of this line (a new line goes away); Undo brings it back" : "This line is the disc's own",
                       rv)) {
            revert_line(ctx, ln);
        }
    }
    ui::end_frame();
}

void EventsTab::draw_changes_frame(Context& ctx)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Changes")) {
        int edited = 0;

        for (const Sect& x : sects) {
            edited += x.modified ? 1 : 0;
        }
        if (ui::begin_props("##evchgprops", 84)) {
            if (!s->modified) {
                ui::prop("This script", "no change");
            } else {
                std::string t = plural(s->changed, "line added or changed", "lines added or changed");

                if (!s->removed.empty()) {
                    t += ", " + std::to_string(s->removed.size()) + " removed";
                }
                ui::prop("This script", "%s", t.c_str());
            }
            {
                std::string all = edited == 0 ? std::string("no change") : plural(edited, "script", "scripts");

                if (edited > 0 && asm_ok) {
                    all += ", " + plural(bytes_changed, "byte differs", "bytes differ");
                }
                ui::prop("All", "%s", all.c_str());
                ui::tooltip("Every script that differs from the disc, and the bytes of the block, its offset table and the id table that differ");
            }
            ui::prop_label("In the patch");
            {
                PatchState ps = ctx.patch_state(this, FK_DOL_PATH, -1);

                if (ps == PatchState::NotIn) {
                    ui::status(ui::Status::Info, "Not added");
                } else if (ps == PatchState::InPatch) {
                    ui::status(ui::Status::Ok, "Current");
                } else {
                    ui::status(ui::Status::Warn, "Out of date");
                }
            }
            ui::end_props();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        if (ui::button("List changes" TK_ELLIPSIS, 0, nullptr, "Every script that differs from the disc: its new and changed lines and the lines gone")) {
            open_changes = true;
        }
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        std::string tip = "Back to the disc's version of script " + std::to_string(s->number) + " (Undo brings the edits back)";

        if (ui::button("Revert script", ui::Button_Danger, nullptr, tip.c_str(), s->modified)) {
            revert(ctx, false);
        }
        ImGui::SameLine();
        if (ui::button("Revert all", ui::Button_Danger, nullptr, "Every script back to the disc's version (Undo brings each one back)", edited > 0)) {
            revert(ctx, true);
        }
    }
    ui::end_frame();
}

void EventsTab::draw_names(Context& ctx)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Names on this line")) {
        const int ln = std::max(0, std::min(s->ed.caret.line, (int)s->lines.size() - 1));
        const std::string& b = s->lines[(size_t)ln].body;
        bool ok = false;
        long id = head_of(b) == "talk" ? parse_long(arg_of(b, "msg"), &ok) : -1;

        if (ok && id >= 0 && id < FKS_TEXT_MESSAGES) {
            char t[16];

            std::snprintf(t, sizeof(t), "0x%04lX", id);
            if (ui::begin_props("##evnames", 56)) {
                ui::prop_label(t, ui::Font::MonoCaption);
                const std::string& m = msg((int)id);
                std::string q = m.empty() ? std::string("(no text)") : "\"" + m + "\"";

                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(q.c_str());
                ImGui::PopTextWrapPos();
                if (ImGui::IsItemHovered()) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                }
                ui::tooltip("Look up this message");
                if (ImGui::IsItemClicked(0)) {
                    Tab* d = ctx.find_tab("data");

                    if (d != nullptr && d->navigate(ctx, std::string("message:") + t)) {
                        ctx.select_tab("data");
                        names_in_data = true;
                    } else {
                        lookup_tab = 0;
                        std::snprintf(lookup_q, sizeof(lookup_q), "%s", t);
                        open_lookup = true;
                    }
                }
                ui::end_props();
            }
        } else {
            ImGui::PushTextWrapPos(0.0f);
            ui::text_dim("No message on this line.");
            ImGui::PopTextWrapPos();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        if (ui::button("Look up a name" TK_ELLIPSIS, 0, nullptr, "Messages, the pictures this script loads, scene models, monsters and marshals")) {
            open_lookup = true;
        }
        if (names_in_data) {
            ImGui::SameLine(0, ui::px(8));
            ImGui::PushTextWrapPos(0.0f);
            ui::rich("Names open in Text & Data.", 0, ui::Font::Caption, ui::pal().dim);
            ImGui::PopTextWrapPos();
        }
    }
    ui::end_frame();
}

void EventsTab::revert_line(Context& ctx, int line)
{
    Sect* s = current();

    if (s == nullptr || line < 0 || line >= (int)s->lines.size() || !s->lines[(size_t)line].diff) {
        return;
    }
    flush(ctx);
    const std::vector<std::string>& o = s->orig_lines;
    std::vector<std::string> on(o.size()), cn(s->lines.size());

    for (size_t k = 0; k < o.size(); k++) {
        on[k] = normalized(o[k]);
    }
    for (size_t k = 0; k < s->lines.size(); k++) {
        cn[k] = normalized(s->lines[k].body);
    }
    const size_t n = on.size(), m = cn.size();

    if (n * m > 6000000) {
        return;
    }
    std::vector<uint16_t> t((n + 1) * (m + 1), 0);

    for (size_t a = n; a-- > 0;) {
        for (size_t c = m; c-- > 0;) {
            t[a * (m + 1) + c] = on[a] == cn[c] ? (uint16_t)(t[(a + 1) * (m + 1) + c + 1] + 1) : std::max(t[(a + 1) * (m + 1) + c], t[a * (m + 1) + c + 1]);
        }
    }
    std::vector<int> match(m, -1);
    size_t a = 0, c = 0;

    while (a < n && c < m) {
        if (on[a] == cn[c]) {
            match[c++] = (int)a++;
        } else if (t[(a + 1) * (m + 1) + c] >= t[a * (m + 1) + c + 1]) {
            a++;
        } else {
            c++;
        }
    }
    int b0 = line, b1 = line;

    while (b0 > 0 && match[(size_t)b0 - 1] < 0) {
        b0--;
    }
    while (b1 + 1 < (int)m && match[(size_t)b1 + 1] < 0) {
        b1++;
    }
    int a0 = b0 > 0 ? match[(size_t)b0 - 1] + 1 : 0;
    int a1 = b1 + 1 < (int)m ? match[(size_t)b1 + 1] : (int)n;
    std::vector<int> cur_rows, orig_rows;

    for (int k = b0; k <= b1; k++) {
        if (s->lines[(size_t)k].diff) {
            cur_rows.push_back(k);
        }
    }
    for (int k = a0; k < a1; k++) {
        if (!on[(size_t)k].empty()) {
            orig_rows.push_back(k);
        }
    }
    size_t at = (size_t)(std::find(cur_rows.begin(), cur_rows.end(), line) - cur_rows.begin());
    const bool replace = at < orig_rows.size();
    const std::string body = replace ? o[(size_t)orig_rows[at]] : std::string();

    edit_lines(ctx, *s, [&](std::vector<Line>& ls) {
        if (replace) {
            ls[(size_t)line].body = body;
        } else {
            ls.erase(ls.begin() + line);
            if (ls.empty()) {
                ls.emplace_back();
            }
        }
    });
    if (replace) {
        ctx.log(Level::Info, "Cut-scenes: line %d is the disc's line again (Undo brings your version back)", line + 1);
    } else {
        ctx.log(Level::Info, "Cut-scenes: the new line %d was removed (Undo brings it back)", line + 1);
    }
    int r = std::min(line, (int)s->lines.size() - 1);

    s->ed.caret = s->ed.anchor = Pos{ r, sted::indent_of(s->lines[(size_t)r].body) };
    diff_sect(*s);
}

void EventsTab::draw_lookup(Context& ctx)
{
    if (open_lookup) {
        ImGui::OpenPopup("Look up##ev");
        open_lookup = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(760), ui::px(520)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Look up##ev", nullptr)) {
        return;
    }
    static const char* const tabs[] = { "Messages", "Pictures in this script", "Scene models", "Monsters", "Marshals" };

    ui::segmented("##evltabs", &lookup_tab, tabs, 5);
    ui::input_filter("##evlq", "Text or id", lookup_q, sizeof(lookup_q), -1.0f, true);
    std::string q = lower(lookup_q);
    const float foot = ImGui::GetFrameHeightWithSpacing() + ui::font(ui::Font::Caption)->FontSize * 2.0f + ui::px(26);

    ImGui::Dummy(ImVec2(1, ui::px(2)));
    std::string note;

    if (ui::begin_well("##evlres", ImVec2(0, -foot))) {
        ImGui::Indent(ui::px(8));
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        int shown = 0;

        if (lookup_tab == 0) {
            for (int i = 0; i < FKS_TEXT_MESSAGES && shown < 400; i++) {
                const std::string& t = msg(i);
                char id[16];

                std::snprintf(id, sizeof(id), "0x%04X", i);
                if (!q.empty() && lower(t).find(q) == std::string::npos && lower(id).find(q) == std::string::npos) {
                    continue;
                }
                shown++;
                ImGui::PushID(i);
                bool pick = ImGui::Selectable("##m", false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap);

                ImGui::SameLine(0, 0);
                ui::text_mono("%s", id);
                ImGui::SameLine(0, ui::px(10));
                ui::text_fit(t, ImGui::GetContentRegionAvail().x - ui::px(8));
                if (pick && ImGui::IsMouseDoubleClicked(0)) {
                    use_message(ctx, i);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            note = "Double-click: the caret's `talk` line gets this message (or a new `talk` line is inserted).";
        } else if (lookup_tab == 1) {
            /* what the current script loads: a portrait's face number is an image group of the window's kind */
            Sect* s = current();

            if (s != nullptr) {
                for (size_t i = 0; i < s->lines.size(); i++) {
                    const std::string& b = s->lines[i].body;

                    if (head_of(b) == "load" || head_of(b) == "picture") {
                        std::string t = trim(b);

                        if (!q.empty() && lower(t).find(q) == std::string::npos) {
                            continue;
                        }
                        ui::text_dim("line %4zu", i + 1);
                        ImGui::SameLine(0, ui::px(10));
                        ui::text_mono("%s", t.c_str());
                        shown++;
                    }
                }
            }
            note = "A `talk` line's `face=N` is image group N of the window's kind (`kind=general` unless a window command changed it): the `load "
                   "kind=general slot=N id=...` line above says which portrait that is.";
        } else if (lookup_tab == 2) {
            for (int i = 0; i < 24; i++) {
                ui::text_mono("scene model %2d  (id=0x%04X)  %7u bytes", i, i, built.scene_size[i]);
            }
            for (int i = 0; i < 9; i++) {
                static const int ids[9] = { 0x17, 0x19, 0x65, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0x190 };

                ui::text_mono("event textures %d (load kind=event id=0x%X)  %7u bytes", i, ids[i], built.event_size[i]);
            }
            char b[200];

            std::snprintf(b, sizeof(b), "`load kind=model slot=0x14..0x27 id=N` reads scene model N into the scene arena (%u bytes for one script).", FKE_ARENA_ROOM);
            note = b;
        } else {
            int n = lookup_tab == 3 ? FKS_MONSTER_TABLE : FKS_MARSHAL_COUNT;

            for (int i = 0; i < n; i++) {
                const char* nm = lookup_tab == 3 ? fks_monster_name(names, i) : fks_marshal_name(names, i);
                char id[16];

                std::snprintf(id, sizeof(id), "0x%02X", i);
                if (nm == nullptr || (!q.empty() && lower(nm).find(q) == std::string::npos && lower(id).find(q) == std::string::npos)) {
                    continue;
                }
                ui::text_mono("%s  %3d", id, i);
                ImGui::SameLine(0, ui::px(10));
                ImGui::TextUnformatted(nm);
            }
            note = "Names for reference: the cut-scene commands name models, pictures and effect modules by number.";
        }
        ImGui::Unindent(ui::px(8));
    }
    ui::end_well();
    ImGui::Dummy(ImVec2(1, ui::px(2)));
    ui::rich(note, 0, ui::Font::Caption, ui::pal().dim);
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Close") || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EventsTab::draw_changes(Context& ctx)
{
    if (open_changes) {
        ImGui::OpenPopup("Changes##ev");
        open_changes = false;
        for (Sect& s : sects) {
            diff_sect(s);
        }
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(720), ui::px(480)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes##ev", nullptr)) {
        return;
    }
    ImGui::TextUnformatted((plural(bytes_changed, "byte", "bytes") + " of the block, its offset table and the id table " + (bytes_changed == 1 ? "differs" : "differ") +
                            " from the disc.")
                               .c_str());
    ImGui::Dummy(ImVec2(1, ui::px(2)));
    if (ui::begin_well("##evchg", ImVec2(0, -(ImGui::GetFrameHeightWithSpacing() + ui::px(6))), ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::Indent(ui::px(8));
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        int any = 0;

        for (size_t k = 0; k < sects.size(); k++) {
            const Sect& s = sects[k];

            if (!s.modified) {
                continue;
            }
            any++;
            ImGui::PushID((int)k);
            std::string head = "Script " + std::to_string(s.number) + ": " + plural(s.changed, "line new or changed", "lines new or changed") + ", " +
                               std::to_string(s.removed.size()) + " removed";

            if (ImGui::Selectable(head.c_str())) {
                select(ctx, (int)k);
            }
            ui::tooltip("Open this script");
            ui::FontScope mono(ui::Font::Mono);

            for (size_t i = 0; i < s.lines.size(); i++) {
                if (s.lines[i].diff) {
                    ui::text_colored(ui::pal().change, "  +  %4zu  %s", i + 1, trim(s.lines[i].body).c_str());
                }
            }
            for (const std::string& r : s.removed) {
                ui::text_colored(ui::pal().err, "  -        %s", r.c_str());
            }
            ImGui::PopID();
        }
        if (any == 0) {
            ui::text_dim("No script differs from the disc.");
        }
        ImGui::Unindent(ui::px(8));
    }
    ui::end_well();
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EventsTab::draw_room(Context& ctx)
{
    if (open_room) {
        ImGui::OpenPopup("Room##ev");
        open_room = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(640), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Room##ev", nullptr)) {
        return;
    }
    uint32_t room = fke_block_room(&built);
    char b[600];

    ImGui::PushTextWrapPos(0.0f);
    std::snprintf(b, sizeof(b),
                  "The cut-scenes share one block of %s bytes in main.dol; the id table follows it at once, so the block cannot grow. The scripts take %s "
                  "bytes now (%s free of %s). Any script may grow as long as the whole block fits: the offsets are worked out again on every build.",
                  ui::thousands(FKE_BLOCK_SIZE).c_str(), ui::thousands(built.used).c_str(), ui::thousands(room > built.used ? room - built.used : 0).c_str(),
                  ui::thousands(room).c_str());
    ImGui::TextUnformatted(b);
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    std::snprintf(b, sizeof(b), "Every script has a `mark` command (the place a skip would go to). Nothing in the game reads it, so removing them frees 3 bytes each: %s bytes now.",
                  ui::thousands(mark_bytes).c_str());
    ui::rich(b);
    if (ui::button("Remove every mark command", 0, nullptr, "Nothing in the game reads them; one Undo step per script", mark_bytes > 0)) {
        remove_marks(ctx);
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    ImGui::TextUnformatted("The 52 scripts are all in use (51 ids and the one the game starts by number), so without a change to the game's code a new cut-scene "
                           "takes the place of an existing one: rewrite a script, and give it another id on its .script line if a mission should start it under "
                           "a new number. EVENTS.md \"Room\" says more.");
    ImGui::Dummy(ImVec2(1, ui::px(6)));
    ui::banner(ui::Status::Warn, "More cut-scene numbers", "This option changes the game's code.");
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    std::snprintf(b, sizeof(b),
                  "With this option the block may have new scripts (numbers 51 to 254, each with its own id) and more commands: the three tables move to the "
                  "end of the text bank's region in main.dol, and 15 instructions of the cut-scene player are changed to read them there. The text bank is "
                  "then stored with identical messages once, which leaves %s bytes for the cut-scenes (the retail block has %s). The patch is written only "
                  "while the block needs it; remove the new scripts (Undo the patch) and the game's own code and tables come back.",
                  ui::thousands(built.ext_room).c_str(), ui::thousands(FKE_BLOCK_SIZE).c_str());
    ImGui::TextUnformatted(b);
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(1, ui::px(2)));
    {
        bool on = extend_opt;

        if (ui::checkbox("Allow new cut-scene numbers (patches main.dol code)", &on)) {
            set_extend(ctx, on);
        }
    }
    const bool can_undo = !(last_number() < FKE_SCRIPTS && !(orig.patched || fke_needs_patch(&built)));

    if (ui::button("Undo the patch (remove the new cut-scenes)", 0, nullptr, can_undo ? nullptr : "Nothing to undo: no new cut-scene and no code patch", can_undo)) {
        undo_patch(ctx);
    }
    if (fke_needs_patch(&built) || orig.patched) {
        FksBuf t{};

        fke_patch_listing(&built, &t);
        ui::text_dim("The instructions (address, the game's word, the patched word):");
        ui::FontScope mono(ui::Font::Mono);
        ImGui::InputTextMultiline("##evpatchlist", t.p != nullptr ? t.p : (char*)"", t.n + 1, ImVec2(-1, ui::px(230)), ImGuiInputTextFlags_ReadOnly);
        fks_buf_free(&t);
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EventsTab::draw_panel(Context& ctx)
{
    ctxp = &ctx;
    load_autocomplete(ctx);
    if ((int)ui::theme() != theme_seen) { /* the colours of the lines are rebuilt for the new theme */
        theme_seen = (int)ui::theme();
        label_version++;
    }
    if (dirty && ImGui::GetTime() - dirty_t > 0.3) {
        flush(ctx);
    }
    if (!loaded) {
        if (load_error.find("compressed") != std::string::npos) {
            ui::empty_state("No cut-scenes", "The cut-scenes need a plain disc image. This image is compressed: open the `.iso` or `.gcm` image.");
        } else {
            ui::empty_state("No cut-scenes", load_error.empty() ? std::string("The cut-scenes are read from the disc's game code (main.dol).") : load_error);
        }
        return;
    }
    keys(ctx);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = std::round(ui::px(12));
    const float split_w = std::round(ui::px(8));
    const float right_w = std::round(std::max(ui::px(232), std::min(ui::px(300), avail.x * 0.17f)));
    const float k = ui::px(100.0f) / 100.0f;
    if (!list_loaded) {
        /* a little wider than the Scripts list (Started by and First line need the room), until the divider is dragged: 30 % of the
         * window between 380 and 470 px, so a 1280 px window keeps the right column whole and a wide one shows the Id column */
        float w = (float)std::atof(ctx.setting("events_list_w", "0").c_str());

        list_auto = !(w >= 200.0f && w <= 1200.0f);
        list_css = list_auto ? 400.0f : w;
        list_loaded = true;
    }
    if (list_auto) {
        list_css = std::round(std::clamp(avail.x / k * 0.30f, 380.0f, 470.0f));
    }
    const float max_list = std::max(ui::px(220), avail.x - right_w - gap - split_w - ui::px(480));
    float lw = std::round(std::max(ui::px(220), std::min(max_list, list_css * k)));

    ImGui::BeginChild("##evl", ImVec2(lw, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_list(ctx);
    ImGui::EndChild();
    ImGui::SameLine(0, 1.0f);
    {
        float w = lw;

        if (ui::splitter("##evsplit", &w, ui::px(220), max_list, avail.y)) {
            list_css = w / k;
            list_auto = false;
        }
        if (ImGui::IsItemActive()) {
            list_dragging = true;
        } else if (list_dragging) {
            list_dragging = false;
            ctx.set_setting("events_list_w", std::to_string((int)std::lround(list_css)));
        }
    }
    ImGui::SameLine(0, ui::px(4));
    const float mid_w = std::max(ui::px(200), avail.x - lw - 1.0f - split_w - ui::px(4) - gap - right_w);
    Sect* s = current();

    ImGui::BeginChild("##evm", ImVec2(mid_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (s != nullptr) {
        const float h = ImGui::GetContentRegionAvail().y;
        const float ch = check_h > 0 ? check_h : ui::px(110);
        const float eh = std::max(ui::px(160), h - ch - gap);
        const float y0 = ImGui::GetCursorPosY();

        draw_editor_frame(ctx, eh);
        ImGui::SetCursorPosY(y0 + eh + gap);
        draw_diag(ctx, h);
    } else {
        ui::empty_state("No cut-scene selected", "Pick a cut-scene script in the list on the left.");
    }
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##evr", ImVec2(right_w, avail.y), ImGuiChildFlags_NavFlattened);
    /* the Block frame shortens to one line of numbers while the column would not fit with it whole (a small window or a large
     * text size); it comes back when the whole column fits again */
    block_compact = right_full_h > 0 && right_full_h > avail.y - 1.0f;
    const float block_y0 = ImGui::GetCursorPosY();
    draw_block(ctx);
    block_h[block_compact ? 1 : 0] = ImGui::GetCursorPosY() - block_y0;
    if (s != nullptr) {
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        draw_selected(ctx);
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        draw_changes_frame(ctx);
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        draw_names(ctx);
    }
    {
        /* the column's height as it would be with the whole Block frame */
        const float h = std::ceil(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
        right_full_h = !block_compact ? h : h - block_h[1] + (block_h[0] > 0 ? block_h[0] : block_h[1] + ui::px(100));
    }
    ImGui::EndChild();
    draw_lookup(ctx);
    draw_changes(ctx);
    draw_room(ctx);
    draw_new(ctx);
}

/* ---- "More cut-scene numbers" ------------------------------------------------------------------------------------------------ */

int EventsTab::last_number() const
{
    int n = -1;

    for (const Sect& s : sects) {
        n = std::max(n, s.number);
    }
    return n;
}

void EventsTab::set_extend(Context& ctx, bool on)
{
    if (on == extend_opt) {
        return;
    }
    if (!on && last_number() >= FKE_SCRIPTS) {
        ctx.log(Level::Warn, "Cut-scenes: remove the new cut-scenes (51 and up) first, or use Undo the patch");
        return;
    }
    extend_opt = on;
    ctx.log(Level::Info, on ? "Cut-scenes: \"More cut-scene numbers\" on: builds may change the game's code (only while the block needs it)"
                            : "Cut-scenes: \"More cut-scene numbers\" off: the game's own code and tables");
    refresh(ctx);
}

bool EventsTab::new_script(Context& ctx, uint32_t group, uint32_t number, std::string& why)
{
    int n = last_number() + 1;
    uint32_t id = group * 10000u + number;

    if (!extend_opt) {
        why = "turn on \"More cut-scene numbers\" first (Room...): a new cut-scene number needs that change to the game's code";
        return false;
    }
    if (n >= FKE_MAX_SCRIPTS) {
        why = "the game can run 255 scripts at most (its script number is one byte)";
        return false;
    }
    if (group > 0xFFFFu || number > 9999u) {
        why = "group is 0..65535 and number 0..9999 (a mission's event command names the id as group * 10000 + number)";
        return false;
    }
    for (int k = 0; k < built.n; k++) {
        if (built.id[k] == id && k != 0 && k != 1) {
            why = "script " + std::to_string(k) + " already has the id " + std::to_string(group) + "/" + std::to_string(number);
            return false;
        }
    }
    flush(ctx);
    Sect s;
    char head[120];
    static const char* const body[] = {
        "    ; a new cut-scene: a mission script plays it with `event group=G number=M` (the ids of this .script line)",
        "    curtain        n=0 alpha=0x00 goal=0x80",
        "    wait           mode=curtain arg=all",
        "    no_shadow      on=1",
        "    load           kind=general slot=0x00 id=0x0000",
        "    wait           mode=load arg=all",
        "    curtain        n=0 alpha=0x80 goal=0x00",
        "    wait           mode=curtain arg=all",
        "    talk           win=0 face=0 msg=0x0DAF",
        "    wait           mode=window arg=all",
        "    wait           mode=button arg=0",
        "    talk           win=0 face=0 msg=none",
        "    talk           win=all face=none msg=none",
        "    curtain        n=1 alpha=0x00 goal=0x80",
        "    wait           mode=curtain arg=all",
        "    curtain        n=0 alpha=0x00 goal=0x00",
        "    ; back to the map (as the game's own mission cut-scenes end)",
        "    load           kind=map slot=0xFF id=0xFFFF",
        "    wait           mode=load arg=all",
        "    no_shadow      on=0",
        "    curtain        n=1 alpha=0x80 goal=0x00",
        "    wait           mode=curtain arg=all",
        "    end",
    };

    std::snprintf(head, sizeof(head), ".script %d group=%u number=%u", n, group, number);
    s.number = n;
    {
        Line l;

        l.body = head;
        s.lines.push_back(std::move(l));
    }
    for (const char* b : body) {
        Line l;

        l.body = b;
        s.lines.push_back(std::move(l));
    }
    s.modified = true;
    sects.push_back(std::move(s));
    edit_version++;
    refresh(ctx);
    for (Sect& x : sects) {
        diff_sect(x);
    }
    select(ctx, (int)sects.size() - 1);
    ctx.log(Level::Info, "Cut-scenes: new cut-scene %d with the id %u/%u (a mission script plays it with `event group=%u number=%u`)", n, group, number,
            group, number);
    return true;
}

bool EventsTab::remove_new_script(Context& ctx)
{
    Sect* s = current();

    if (s == nullptr || s->number < FKE_SCRIPTS || s->number != last_number()) {
        return false;
    }
    int k = cur;

    sects.erase(sects.begin() + k);
    cur = std::max(0, k - 1);
    edit_version++;
    if (Sect* c = current()) {
        editor.bind(&c->lines, &c->ed);
    }
    refresh(ctx);
    ctx.log(Level::Info, "Cut-scenes: the new cut-scene was removed");
    return true;
}

int EventsTab::undo_patch(Context& ctx)
{
    int removed = 0;

    flush(ctx);
    for (size_t k = sects.size(); k-- > 0;) {
        if (sects[k].number >= FKE_SCRIPTS) {
            sects.erase(sects.begin() + (long)k);
            removed++;
        }
    }
    extend_opt = false;
    cur = std::min(cur, (int)sects.size() - 1);
    edit_version++;
    if (Sect* c = current()) {
        editor.bind(&c->lines, &c->ed);
    }
    refresh(ctx);
    if (!built_ok && built.used > FKE_BLOCK_SIZE) {
        ctx.log(Level::Warn, "Cut-scenes: %d new cut-scene(s) removed; the other scripts still take %u bytes, more than the game's own %u: shorten them "
                             "for the patch to go", removed, built.used, FKE_BLOCK_SIZE);
    } else {
        ctx.log(Level::Info, "Cut-scenes: %d new cut-scene(s) removed; the game's own code and tables are built (Add to patch to use them)", removed);
    }
    return removed;
}

void EventsTab::draw_new(Context& ctx)
{
    if (open_new) {
        ImGui::OpenPopup("New cut-scene##ev");
        open_new = false;
        /* a free id: groups from 9100 up, number 0 */
        for (uint32_t g = 9100; g < 9999; g++) {
            bool used = false;

            for (int k = 0; k < built.n; k++) {
                used = used || built.id[k] == g * 10000u;
            }
            if (!used) {
                std::snprintf(new_group, sizeof(new_group), "%u", g);
                std::snprintf(new_number, sizeof(new_number), "0");
                break;
            }
        }
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(560), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New cut-scene##ev", nullptr)) {
        return;
    }
    char b[400];

    std::snprintf(b, sizeof(b),
                  "A new cut-scene gets the next number (%d) and an id: a mission script plays it with `event group=G number=M`. New numbers need More "
                  "cut-scene numbers, which changes 15 instructions of the game's code (Room" TK_ELLIPSIS " says more).",
                  last_number() + 1);
    ui::rich(b);
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (!extend_opt) {
        ui::banner(ui::Status::Warn, "More cut-scene numbers", "This option changes the game's code.");
        ImGui::Dummy(ImVec2(1, ui::px(2)));
    }
    {
        bool on = extend_opt;

        if (ui::checkbox("Allow new cut-scene numbers (patches main.dol code)", &on)) {
            set_extend(ctx, on);
        }
    }
    ImGui::Dummy(ImVec2(1, ui::px(2)));
    if (ui::begin_props("##newprops", 64)) {
        ui::prop_label("Group");
        ImGui::SetNextItemWidth(std::round(ui::px(120)));
        ImGui::InputText("##group", new_group, sizeof(new_group), ImGuiInputTextFlags_CharsDecimal);
        ui::prop_label("Number");
        ImGui::SetNextItemWidth(std::round(ui::px(120)));
        ImGui::InputText("##number", new_number, sizeof(new_number), ImGuiInputTextFlags_CharsDecimal);
        ui::end_props();
    }
    if (!new_error.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ui::status(ui::Status::Error, new_error.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Make it", ui::Button_Primary, nullptr, extend_opt ? "Add the cut-scene with this id" : "Allow new cut-scene numbers first", extend_opt)) {
        std::string why;

        if (new_script(ctx, (uint32_t)std::strtoul(new_group, nullptr, 10), (uint32_t)std::strtoul(new_number, nullptr, 10), why)) {
            ImGui::CloseCurrentPopup();
        } else {
            new_error = why;
        }
    }
    ImGui::SameLine();
    {
        Sect* s = current();
        bool can = s != nullptr && s->number >= FKE_SCRIPTS && s->number == last_number();

        if (ui::button("Remove the selected new cut-scene", 0, nullptr, can ? "The newest new cut-scene goes away" : "Select the newest new cut-scene (51 or up) first", can)) {
            remove_new_script(ctx);
        }
    }
    ImGui::SameLine();
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EventsTab::link_values(Context& ctx, const std::string& what, std::vector<std::pair<std::string, std::string>>& out)
{
    (void)ctx;
    if (what != "event_ids" || !loaded) {
        return;
    }
    for (int k = 0; k < built.n; k++) {
        if (built.id[k] == 0xFFFFFFFFu || k == 0 || k == 1) {
            continue;
        }
        std::string d = "cut-scene " + std::to_string(k);
        const FkeSummary& m = sum[k + 1];

        if (m.first_text[0] != '\0') {
            d += ": " + std::string(m.first_text).substr(0, 48);
        }
        out.emplace_back(std::to_string(fke_id_group(built.id[k])) + "/" + std::to_string(fke_id_number(built.id[k])), d);
    }
}

/* ---- test hooks --------------------------------------------------------------------------------------------------------------- */

ImGuiKey key_named(const std::string& n)
{
    static const std::map<std::string, ImGuiKey> keys = {
        { "left", ImGuiKey_LeftArrow }, { "right", ImGuiKey_RightArrow }, { "up", ImGuiKey_UpArrow }, { "down", ImGuiKey_DownArrow },
        { "home", ImGuiKey_Home }, { "end", ImGuiKey_End }, { "backspace", ImGuiKey_Backspace }, { "delete", ImGuiKey_Delete },
        { "enter", ImGuiKey_Enter }, { "tab", ImGuiKey_Tab }, { "esc", ImGuiKey_Escape }, { "space", ImGuiKey_Space },
    };
    auto it = keys.find(n);

    if (it != keys.end()) {
        return it->second;
    }
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') {
        return (ImGuiKey)(ImGuiKey_A + (n[0] - 'a'));
    }
    return ImGuiKey_None;
}

void EventsTab::frame(Context& ctx)
{
    ctxp = &ctx;
    if (inject.empty()) {
        return;
    }
    ImGuiIO& io = ImGui::GetIO();
    Inject& e = inject.front();
    auto mods = [&](int m, bool down) {
        if (m & 1) {
            io.AddKeyEvent(ImGuiMod_Ctrl, down);
        }
        if (m & 2) {
            io.AddKeyEvent(ImGuiMod_Shift, down);
        }
    };
    if (e.type == 1) {
        io.AddInputCharactersUTF8(e.text.c_str());
        inject.pop_front();
    } else if (e.phase == 0) {
        mods(e.mods, true);
        io.AddKeyEvent(e.key, true);
        e.phase = 1;
    } else {
        io.AddKeyEvent(e.key, false);
        mods(e.mods, false);
        inject.pop_front();
    }
}

bool EventsTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    ctxp = &ctx;
    if (!loaded) {
        ctx.test_fail("events." + verb + ": no cut-scenes loaded");
        return true;
    }
    if (verb == "select") {
        int k = sect_of_number(std::atoi(arg.c_str()));

        if (k < 0) {
            ctx.test_fail("events.select: no script " + arg);
        } else {
            select(ctx, k);
            ctx.log(Level::Info, "Cut-scenes test: script %s selected (%zu lines)", arg.c_str(), sects[(size_t)k].lines.size());
        }
        return true;
    }
    if (verb == "navigate") {
        if (!navigate(ctx, arg)) {
            ctx.test_fail("events.navigate: " + arg + " not found");
        }
        return true;
    }
    Sect* s = current();

    if (s == nullptr) {
        ctx.test_fail("events." + verb + ": no script selected");
        return true;
    }
    flush(ctx);
    auto line_arg = [&](const std::string& a, std::string& rest) {
        size_t c = a.find(':');

        rest = c == std::string::npos ? std::string() : a.substr(c + 1);
        return std::atoi(a.c_str()) - 1;
    };
    std::string rest;

    if (verb == "expectselected") {
        if (s->number != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expectselected:" + arg + " but script " + std::to_string(s->number) + " is selected");
        }
        return true;
    }
    if (verb == "build") {
        build(ctx);
        return true;
    }
    if (verb == "addpatch") {
        if (!add_to_patch(ctx)) {
            ctx.test_fail("events.addpatch: refused");
        }
        return true;
    }
    if (verb == "expectaddrefused") {
        int before = ctx.pending().n;

        if (add_to_patch(ctx) || ctx.pending().n != before) {
            ctx.test_fail("events.expectaddrefused: the block was added");
        }
        return true;
    }
    if (verb == "expectok") {
        refresh(ctx);
        if ((arg != "0") != built_ok) {
            ctx.test_fail("events.expectok:" + arg + " but: " + summary);
        }
        return true;
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        refresh(ctx);
        int have = verb == "expecterrors" ? diag.errors : diag.warnings;

        if (have != std::atoi(arg.c_str())) {
            ctx.test_fail("events." + verb + ":" + arg + " but there are " + std::to_string(have));
        }
        return true;
    }
    if (verb == "expectdiag") {
        for (int k = 0; k < diag.n; k++) {
            if (std::string(diag.v[k].text).find(arg) != std::string::npos) {
                return true;
            }
        }
        ctx.test_fail("events.expectdiag: no message contains \"" + arg + "\"");
        return true;
    }
    if (verb == "expectidentical") {
        refresh(ctx);
        if (!asm_ok || built.n != orig.n || std::memcmp(built.cmd, orig.cmd, FKE_CMD_MAX) != 0 || std::memcmp(built.entry, orig.entry, sizeof(orig.entry)) != 0 ||
            std::memcmp(built.id, orig.id, sizeof(orig.id)) != 0) {
            ctx.test_fail("events.expectidentical: the block does not rebuild to the disc's bytes (" + summary + ")");
        }
        return true;
    }
    if (verb == "expectused") {
        refresh(ctx);
        if ((int)built.used != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expectused:" + arg + " but " + std::to_string(built.used) + " bytes are used");
        }
        return true;
    }
    if (verb == "expectchanged") { /* bytes that differ from the disc */
        refresh(ctx);
        if (bytes_changed != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expectchanged:" + arg + " but " + std::to_string(bytes_changed) + " bytes differ");
        }
        return true;
    }
    if (verb == "expecttext" || verb == "expectnotext") {
        bool found = std::any_of(s->lines.begin(), s->lines.end(), [&](const Line& l) { return l.body.find(arg) != std::string::npos; });

        if (found != (verb == "expecttext")) {
            ctx.test_fail("events." + verb + ": \"" + arg + "\" " + (found ? "is" : "is not") + " in script " + std::to_string(s->number));
        }
        return true;
    }
    if (verb == "expectline") { /* expectline:<n>:<text> */
        int ln = line_arg(arg, rest);

        if (ln < 0 || ln >= (int)s->lines.size() || trim(s->lines[(size_t)ln].body) != trim(rest)) {
            ctx.test_fail("events.expectline:" + arg + " but the line is \"" + (ln >= 0 && ln < (int)s->lines.size() ? s->lines[(size_t)ln].body : std::string("?")) + "\"");
        }
        return true;
    }
    if (verb == "expectclass") { /* expectclass:<n>:<text of a run>:<class>: the run's syntax class, colour and weight (sted::Cls) */
        int ln = line_arg(arg, rest);
        size_t c2 = rest.rfind(':');

        if (ln < 0 || ln >= (int)s->lines.size() || c2 == std::string::npos) {
            ctx.test_fail("events.expectclass: bad argument " + arg);
            return true;
        }
        Line& l = s->lines[(size_t)ln];
        std::string found;

        recolor(l);
        std::string err = sted::check_class(l, rest.substr(0, c2), rest.substr(c2 + 1), &found);

        if (!err.empty()) {
            ctx.test_fail("events.expectclass:" + arg + " but " + err);
        } else {
            ctx.log(Level::Info, "Cut-scenes test: line %d \"%s\" is %s", ln + 1, rest.substr(0, c2).c_str(), found.c_str());
        }
        return true;
    }
    if (verb == "expectghost") { /* expectghost:<n>:<part of the message shown beside the line> */
        int ln = line_arg(arg, rest);

        if (ln >= 0 && ln < (int)s->lines.size()) {
            recolor(s->lines[(size_t)ln]);
        }
        if (ln < 0 || ln >= (int)s->lines.size() || s->lines[(size_t)ln].ghost.find(rest) == std::string::npos) {
            ctx.test_fail("events.expectghost:" + arg + " but the line shows \"" + (ln >= 0 && ln < (int)s->lines.size() ? s->lines[(size_t)ln].ghost : std::string()) + "\"");
        }
        return true;
    }
    if (verb == "expectoffset") { /* expectoffset:<line>:<hex offset> */
        int ln = line_arg(arg, rest);

        if (ln < 0 || ln >= (int)s->lines.size() || s->lines[(size_t)ln].slot != (int)std::strtol(rest.c_str(), nullptr, 16)) {
            ctx.test_fail("events.expectoffset:" + arg + " but the line is at " + std::to_string(ln >= 0 && ln < (int)s->lines.size() ? s->lines[(size_t)ln].slot : -9));
        }
        return true;
    }
    if (verb == "edit") { /* edit:<line>:<text> */
        int ln = line_arg(arg, rest);

        if (ln < 0 || ln >= (int)s->lines.size()) {
            ctx.test_fail("events.edit: bad line " + arg);
            return true;
        }
        edit_lines(ctx, *s, [&](std::vector<Line>& ls) { ls[(size_t)ln].body = rest; });
        return true;
    }
    if (verb == "insert") { /* insert:<after line>:<text> */
        int ln = line_arg(arg, rest);

        edit_lines(ctx, *s, [&](std::vector<Line>& ls) {
            Line l;

            l.body = rest;
            ls.insert(ls.begin() + std::max(0, std::min((int)ls.size(), ln + 1)), std::move(l));
        });
        return true;
    }
    if (verb == "delete") {
        int ln = std::atoi(arg.c_str()) - 1;

        if (ln >= 0 && ln < (int)s->lines.size()) {
            edit_lines(ctx, *s, [&](std::vector<Line>& ls) { ls.erase(ls.begin() + ln); });
        }
        return true;
    }
    if (verb == "find") { /* the caret goes to the first line that contains the text */
        for (size_t i = 0; i < s->lines.size(); i++) {
            if (s->lines[i].body.find(arg) != std::string::npos) {
                jump(cur, (int)i, true);
                return true;
            }
        }
        ctx.test_fail("events.find: \"" + arg + "\" is not in script " + std::to_string(s->number));
        return true;
    }
    if (verb == "expectcaretline") {
        if (s->ed.caret.line + 1 != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expectcaretline:" + arg + " but the caret is on line " + std::to_string(s->ed.caret.line + 1));
        }
        return true;
    }
    if (verb == "setcaret") { /* <line>:<col> */
        int ln = line_arg(arg, rest);

        s->ed.caret = s->ed.anchor = editor.clamp(Pos{ ln, std::max(0, std::atoi(rest.c_str()) - 1) });
        scroll_to = s->ed.caret.line;
        return true;
    }
    if (verb == "focus") {
        want_focus = true;
        return true;
    }
    if (verb == "key") { /* key:ctrl+f, key:enter */
        std::string k = lower(arg);
        int mods = 0;

        for (size_t p; (p = k.find('+')) != std::string::npos && p + 1 < k.size();) {
            std::string m = k.substr(0, p);

            mods |= m == "ctrl" ? 1 : m == "shift" ? 2 : 0;
            k = k.substr(p + 1);
        }
        Inject e;

        e.key = key_named(k);
        e.mods = mods;
        if (e.key == ImGuiKey_None) {
            ctx.test_fail("events.key: unknown key " + arg);
        } else {
            inject.push_back(e);
        }
        return true;
    }
    if (verb == "type") {
        Inject e;

        e.type = 1;
        e.text = arg;
        inject.push_back(e);
        return true;
    }
    if (verb == "jumplabel") {
        auto it = labels.find(arg);

        if (it == labels.end()) {
            ctx.test_fail("events.jumplabel: no label " + arg);
        } else {
            jump(it->second.first, it->second.second, true);
        }
        return true;
    }
    if (verb == "back") {
        if (back_stack.empty()) {
            ctx.test_fail("events.back: nothing to go back to");
        } else {
            auto b = back_stack.back();

            back_stack.pop_back();
            jump(b.first, b.second, false);
        }
        return true;
    }
    if (verb == "undo" || verb == "redo") {
        do_undo(ctx, verb == "redo");
        return true;
    }
    if (verb == "revert") {
        revert(ctx, arg == "all");
        return true;
    }
    if (verb == "removemarks") {
        remove_marks(ctx);
        return true;
    }
    if (verb == "insertcmd") {
        const FkeOp* op = fke_op_by_name(arg.c_str());

        if (op == nullptr) {
            ctx.test_fail("events.insertcmd: unknown command " + arg);
        } else {
            insert_text_below(ctx, template_of(op));
        }
        return true;
    }
    if (verb == "usemessage") {
        use_message(ctx, (int)std::strtol(arg.c_str(), nullptr, 0));
        return true;
    }
    if (verb == "findquery") {
        find_open = true;
        std::snprintf(find_q, sizeof(find_q), "%s", arg.c_str());
        hits_key.clear();
        return true;
    }
    if (verb == "findall") {
        find_all = arg != "0";
        hits_key.clear();
        return true;
    }
    if (verb == "findnext" || verb == "findprev") {
        find_step(ctx, verb == "findnext" ? 1 : -1);
        return true;
    }
    if (verb == "expecthits") {
        update_hits();
        if ((int)hits.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expecthits:" + arg + " but there are " + std::to_string(hits.size()));
        }
        return true;
    }
    if (verb == "replacequery") {
        replace_open = true;
        std::snprintf(replace_q, sizeof(replace_q), "%s", arg.c_str());
        return true;
    }
    if (verb == "replaceone") {
        replace_one(ctx);
        return true;
    }
    if (verb == "replaceall") {
        int n = replace_all(ctx);

        ctx.log(Level::Info, "Cut-scenes test: %d replaced", n);
        return true;
    }
    if (verb == "savetext" || verb == "opentext" || verb == "saveblock") {
        if (verb == "savetext") {
            ctx.save_file_dialog("events_save_txt", "Save", { { "Text", "txt" } }, std::string(), [this](Context& c, const std::string& p) { save_text(c, p); });
        } else if (verb == "opentext") {
            ctx.open_file_dialog("events_open_txt", "Open", { { "Text", "txt" } }, std::string(), [this](Context& c, const std::string& p) { open_text(c, p); });
        } else {
            ctx.save_file_dialog("events_save_block", "Save", { { "Block", "bin" } }, std::string(), [this](Context& c, const std::string& p) { save_block(c, p); });
        }
        return true;
    }
    if (verb == "popup") { /* lookup | changes | room | close */
        open_lookup = arg == "lookup";
        open_changes = arg == "changes";
        open_room = arg == "room";
        if (arg == "close") {
            ImGui::ClosePopupToLevel(0, true);
        }
        return true;
    }
    if (verb == "extend") { /* extend:1|0, the option "More cut-scene numbers" */
        set_extend(ctx, arg != "0");
        return true;
    }
    if (verb == "newscript") { /* newscript:<group>/<number> */
        size_t sl = arg.find('/');
        std::string why;

        if (sl == std::string::npos || !new_script(ctx, (uint32_t)std::strtoul(arg.c_str(), nullptr, 0),
                                                   (uint32_t)std::strtoul(arg.c_str() + sl + 1, nullptr, 0), why)) {
            ctx.test_fail("events.newscript:" + arg + ": " + (why.empty() ? std::string("give group/number") : why));
        }
        return true;
    }
    if (verb == "expectnewrefused") { /* expectnewrefused:<group>/<number> */
        size_t sl = arg.find('/');
        std::string why;

        if (sl != std::string::npos && new_script(ctx, (uint32_t)std::strtoul(arg.c_str(), nullptr, 0),
                                                  (uint32_t)std::strtoul(arg.c_str() + sl + 1, nullptr, 0), why)) {
            ctx.test_fail("events.expectnewrefused:" + arg + ": a new cut-scene was made");
        }
        return true;
    }
    if (verb == "removescript") {
        if (!remove_new_script(ctx)) {
            ctx.test_fail("events.removescript: the selected script is not the last new one");
        }
        return true;
    }
    if (verb == "undopatch") {
        undo_patch(ctx);
        return true;
    }
    if (verb == "expectscripts") { /* scripts with an id */
        refresh(ctx);
        if (built.n != std::atoi(arg.c_str())) {
            ctx.test_fail("events.expectscripts:" + arg + " but the block has " + std::to_string(built.n));
        }
        return true;
    }
    if (verb == "expectextended") { /* expectextended:1 the build needs the code patch, 0 it does not */
        refresh(ctx);
        if ((fke_needs_patch(&built) != 0) != (arg != "0")) {
            ctx.test_fail("events.expectextended:" + arg + " (" + summary + ")");
        }
        return true;
    }
    if (verb == "expectdiscpatched") {
        if ((orig.patched != 0) != (arg != "0")) {
            ctx.test_fail("events.expectdiscpatched:" + arg + ": the disc's main.dol " + (orig.patched ? "has" : "does not have") + " the code patch");
        }
        return true;
    }
    if (verb == "expectmodified") {
        diff_sect(*s);
        if (s->modified != (arg != "0")) {
            ctx.test_fail("events.expectmodified:" + arg + " but modified = " + (s->modified ? "1" : "0"));
        }
        return true;
    }
    return false;
}

TK_REGISTER_TAB(EventsTab, 45);

} // namespace
} // namespace tk

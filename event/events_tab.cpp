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
#include "code_edit.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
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

const ImU32 COL_COMMENT = IM_COL32(110, 165, 110, 255);
const ImU32 COL_DIRECTIVE = IM_COL32(205, 150, 255, 255);
const ImU32 COL_LABELDEF = IM_COL32(255, 220, 120, 255);
const ImU32 COL_FLOW = IM_COL32(110, 220, 230, 255);
const ImU32 COL_TALK = IM_COL32(255, 170, 90, 255);
const ImU32 COL_OP = IM_COL32(235, 235, 235, 255);
const ImU32 COL_KEY = IM_COL32(150, 170, 205, 255);
const ImU32 COL_EQ = IM_COL32(120, 120, 135, 255);
const ImU32 COL_NUM = IM_COL32(140, 200, 255, 255);
const ImU32 COL_SYM = IM_COL32(200, 180, 255, 255);
const ImU32 COL_LABELREF = IM_COL32(120, 235, 140, 255);
const ImU32 COL_BAD = IM_COL32(240, 110, 110, 255);

struct Snapshot {
    std::vector<std::string> lines;
    sted::EdState ed;
};

/* One script of the block: its lines in the editor (the `.script` line first). */
struct Sect {
    int number = -2; /* -1..50, more with the code patch "More cut-scene numbers" */
    std::vector<Line> lines;
    std::vector<std::string> orig_norm;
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
    char find_q[160] = {}, replace_q[160] = {};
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
    void draw_list(Context& ctx, float w);
    void draw_toolbar(Context& ctx);
    void draw_find(Context& ctx);
    void draw_editor(Context& ctx, float h);
    void draw_diag(Context& ctx);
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
    void draw_insert_menu(Context& ctx);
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
        ctx.log(Level::Warn, "Cut-scenes: %d edited script(s) were dropped with the disc (save the text first next time)", edited);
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

/* ---- colours and the message beside a talk line ------------------------------------------------------------------------------ */

void EventsTab::recolor(Line& l)
{
    l.segs.clear();
    l.seg_version = label_version;
    l.width = -1;
    const std::string& s = l.body;
    size_t cpos = comment_start(s);
    const size_t n = cpos == std::string::npos ? s.size() : cpos;
    bool head_done = false, label_done = false;
    const FkeOp* op = nullptr;
    auto add = [&](size_t a, size_t b, ImU32 c, const std::string& lab = std::string()) {
        if (b > a) {
            Seg g;

            g.text = s.substr(a, b - a);
            g.col = c;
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
            add(i, j, COL_OP);
            i = j;
            continue;
        }
        size_t j = i;

        while (j < n && s[j] != ' ' && s[j] != '\t') {
            j++;
        }
        std::string tok = s.substr(i, j - i);

        if (!head_done && !label_done && tok.size() > 1 && tok.back() == ':' && tok[0] != '.') {
            add(i, j, COL_LABELDEF);
            label_done = true;
            i = j;
            continue;
        }
        if (!head_done) {
            ImU32 col = COL_OP;

            op = fke_op_by_name(tok.c_str());
            if (tok[0] == '.') {
                col = COL_DIRECTIVE;
            } else if (op == nullptr) {
                col = COL_BAD;
            } else if (op->flow != FKE_NEXT) {
                col = COL_FLOW;
            } else if (op->op == 8 || op->op == 9) {
                col = COL_TALK;
            }
            add(i, j, col);
            head_done = true;
            i = j;
            continue;
        }
        size_t eq = tok.find('=');
        size_t a = i;

        if (eq != std::string::npos) {
            add(i, i + eq, COL_KEY);
            add(i + eq, i + eq + 1, COL_EQ);
            a = i + eq + 1;
        }
        std::string v = s.substr(a, j - a);

        if (is_number(v)) {
            add(a, j, COL_NUM);
        } else if (labels.count(v) != 0) {
            add(a, j, COL_LABELREF, v);
        } else {
            add(a, j, COL_SYM);
        }
        i = j;
    }
    if (cpos != std::string::npos) {
        add(cpos, s.size(), COL_COMMENT);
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

void EventsTab::draw_insert_menu(Context& ctx)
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
    if (ImGui::BeginMenu("Insert command") && ctxp != nullptr) {
        draw_insert_menu(*ctxp);
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Look up a message...")) {
        open_lookup = true;
    }
    if (ImGui::MenuItem("Back", nullptr, false, !back_stack.empty())) {
        auto b = back_stack.back();

        back_stack.pop_back();
        jump(b.first, b.second, false);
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

void EventsTab::load_autocomplete(Context& ctx)
{
    /* the same setting as the Scripts tab's: one tick box for both editors (read every frame, so a change there shows here) */
    autocomplete_loaded = true;
    autocomplete = ctx.setting("scripts_autocomplete", "1") != "0";
}

void EventsTab::draw_list(Context& ctx, float w)
{
    ImGui::BeginChild("##evlist", ImVec2(w, 0), ImGuiChildFlags_Borders);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##evfilter", "Filter (number, id, text, mission)", list_filter, sizeof(list_filter));
    std::string f = lower(list_filter);

    for (size_t k = 0; k < sects.size(); k++) {
        const Sect& s = sects[k];
        int e = s.number + 1;

        if (e < 0 || e >= FKE_MAX_ENTRIES) {
            continue;
        }
        const FkeSummary& m = sum[e];
        std::string idt = s.number < 0 ? std::string("no id") : std::to_string(fke_id_group(built.id[s.number])) + "/" + std::to_string(fke_id_number(built.id[s.number]));
        std::string who = s.number >= 0 && !refs[s.number].empty() ? refs[s.number]
                          : s.number >= FKE_SCRIPTS ? std::string("new: mission scripts (event command)") : std::string(fke_started_by(s.number));
        char head[160];

        std::snprintf(head, sizeof(head), "%s%3d  %-10s %s", s.modified ? "*" : " ", s.number, idt.c_str(), who.c_str());
        if (!f.empty()) {
            std::string hay = lower(std::string(head) + " " + m.first_text);

            if (hay.find(f) == std::string::npos) {
                continue;
            }
        }
        ImGui::PushID((int)k);
        if (ImGui::Selectable(head, (int)k == cur)) {
            select(ctx, (int)k);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Script %d, id %s\nStarted by: %s\n%u bytes at 0x%04X, %d commands, %d lines of dialogue\nFirst line: %s", s.number, idt.c_str(),
                              who.c_str(), m.size, m.start, m.commands, m.talks, m.first_text[0] ? m.first_text : "(none)");
        }
        if (m.first_text[0] != '\0') {
            ImGui::TextDisabled("      %.60s", m.first_text);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void EventsTab::draw_toolbar(Context& ctx)
{
    Sect* s = current();

    if (ImGui::Button("Build")) {
        build(ctx);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!built_ok || dirty);
    if (ImGui::Button("Add to patch")) {
        add_to_patch(ctx);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("main.dol with the cut-scene block goes to the Patch tab's list (written in place; with the Text & Data tab's main.dol when "
                          "that one is already in the list)");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(s == nullptr || s->undo.empty());
    if (ImGui::Button("Undo")) {
        do_undo(ctx, false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(s == nullptr || s->redo.empty());
    if (ImGui::Button("Redo")) {
        do_undo(ctx, true);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Insert command")) {
        ImGui::OpenPopup("##evinsert");
    }
    if (ImGui::BeginPopup("##evinsert")) {
        draw_insert_menu(ctx);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Look up...")) {
        open_lookup = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Changes...")) {
        open_changes = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Room...")) {
        open_room = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("New cut-scene...")) {
        open_new = true;
        new_error.clear();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A cut-scene with a new number and id (needs \"More cut-scene numbers\", a change to the game's code: Room...)");
    }
    ImGui::SameLine();
    if (ImGui::Button("Revert")) {
        ImGui::OpenPopup("##evrevert");
    }
    if (ImGui::BeginPopup("##evrevert")) {
        if (ImGui::MenuItem("This script")) {
            revert(ctx, false);
        }
        if (ImGui::MenuItem("Every script")) {
            revert(ctx, true);
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("File")) {
        ImGui::OpenPopup("##evfile");
    }
    if (ImGui::BeginPopup("##evfile")) {
        if (ImGui::MenuItem("Save text...")) {
            ctx.save_file_dialog("events_save_txt", "Save the cut-scene text", { { "Text", "txt" } }, ctx.setting("events_dir"),
                                 [this](Context& c, const std::string& p) { save_text(c, p); });
        }
        if (ImGui::MenuItem("Open text...")) {
            ctx.open_file_dialog("events_open_txt", "Open a cut-scene text", { { "Text", "txt" } }, ctx.setting("events_dir"),
                                 [this](Context& c, const std::string& p) { open_text(c, p); });
        }
        if (ImGui::MenuItem("Save block file...")) {
            ctx.save_file_dialog("events_save_block", "Save the block (offset table and commands)", { { "Block", "bin" } }, ctx.setting("events_dir"),
                                 [this](Context& c, const std::string& p) { save_block(c, p); });
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Autocomplete", &autocomplete)) {
        ctx.set_setting("scripts_autocomplete", autocomplete ? "1" : "0");
    }
    /* the room */
    uint32_t room = fke_block_room(&built);
    float frac = (float)std::min<uint32_t>(built.used, room) / (float)std::max<uint32_t>(room, 1);
    char ov[120];

    std::snprintf(ov, sizeof(ov), "%u / %u bytes (%d free)", built.used, room, (int)room - (int)built.used);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, built.used > room ? IM_COL32(200, 60, 60, 255) : IM_COL32(70, 140, 210, 255));
    ImGui::ProgressBar(frac, ImVec2(300, 0), ov);
    ImGui::PopStyleColor();
    if (extend_opt) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1), fke_needs_patch(&built) ? "extended: %d scripts" : "More cut-scene numbers: on (%d scripts)",
                           built.n);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The code patch \"More cut-scene numbers\" changes 15 instructions of the game's cut-scene player (Room...).\n"
                              "It is used only while the block needs it (more than 51 scripts or more than %u bytes).", FKE_BLOCK_SIZE);
        }
    }
    ImGui::SameLine();
    ImGui::TextColored(built_ok ? ImVec4(0.5f, 0.9f, 0.55f, 1) : ImVec4(0.95f, 0.45f, 0.45f, 1), "%s", dirty ? "checking..." : built_ok ? "OK" : "has errors");
    ImGui::SameLine();
    ImGui::TextDisabled("%d byte(s) differ from the disc%s%s", bytes_changed, last_note.empty() ? "" : "; ", last_note.c_str());
}

void EventsTab::draw_find(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        find_open = true;
        find_focus = true;
        std::string sel = editor.selected_text();

        if (!sel.empty() && sel.find('\n') == std::string::npos) {
            std::snprintf(find_q, sizeof(find_q), "%s", sel.c_str());
        }
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_H, false) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        find_open = replace_open = true;
        find_focus = true;
    }
    if (!find_open) {
        return;
    }
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    ImGui::SetNextItemWidth(260);
    if (ImGui::InputTextWithHint("##evfind", "Find", find_q, sizeof(find_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
        find_step(ctx, io.KeyShift ? -1 : 1);
        find_focus = true;
    }
    if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("<")) {
        find_step(ctx, -1);
    }
    ImGui::SameLine();
    if (ImGui::Button(">")) {
        find_step(ctx, 1);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Aa", &find_case);
    ImGui::SameLine();
    ImGui::Checkbox("All scripts", &find_all);
    ImGui::SameLine();
    update_hits();
    ImGui::TextDisabled("%s", find_q[0] == '\0' ? "" : hits.empty() ? "no match" : (std::to_string(hit_cur + 1) + " of " + std::to_string(hits.size())).c_str());
    ImGui::SameLine();
    ImGui::Checkbox("Replace", &replace_open);
    ImGui::SameLine();
    if (ImGui::SmallButton("x")) {
        find_open = false;
    }
    if (replace_open) {
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##evrepl", "Replace with", replace_q, sizeof(replace_q));
        ImGui::SameLine();
        if (ImGui::Button("Replace")) {
            replace_one(ctx);
        }
        ImGui::SameLine();
        if (ImGui::Button("Replace all")) {
            replace_all(ctx);
        }
    }
}

void EventsTab::draw_editor(Context& ctx, float h)
{
    Sect* s = current();

    if (s == nullptr) {
        return;
    }
    editor.bind(&s->lines, &s->ed);
    if (want_focus) {
        editor.focus();
        want_focus = false;
    }
    sted::EdView v;

    v.show_diff = true;
    v.autocomplete = autocomplete;
    const float status_h = ImGui::GetTextLineHeightWithSpacing();

    editor.draw("##evedit", ImVec2(0, std::max(80.0f, h - status_h)), v, [&](float rh) {
        if (scroll_to >= 0) {
            float y = (float)scroll_to * rh, top = ImGui::GetScrollY(), vh = ImGui::GetWindowHeight();

            if (y < top || y + rh > top + vh - rh) {
                ImGui::SetScrollY(std::max(0.0f, y - h * 0.35f));
            }
            scroll_to = -1;
        }
    });
    /* the status line: caret and the bytes of the caret's command */
    Pos c = s->ed.caret;
    std::string bytes;

    if (c.line >= 0 && c.line < (int)s->lines.size() && asm_ok) {
        int off = s->lines[(size_t)c.line].slot;

        if (off >= 0 && off < (int)FKE_CMD_MAX) {
            const FkeOp* op = fke_op_by_code(built.cmd[off]);
            char b[16];
            uint32_t base = FKE_BLOCK_ADDR;

            if (fke_needs_patch(&built)) {
                FkePatch plan;

                fke_patch_plan((uint32_t)built.n, (built.used + 3u) & ~3u, &plan);
                base = plan.cmd; /* where the build puts the commands */
            }
            for (int k = 0; op != nullptr && k < 1 + op->len && off + k < (int)FKE_CMD_MAX; k++) {
                std::snprintf(b, sizeof(b), "%02X ", built.cmd[off + k]);
                bytes += b;
            }
            char loc[120];
            long dol_at = dol_hdr.empty() ? -1 : fke_dol_offset(dol_hdr.data(), dol_size, base + (uint32_t)off);

            if (dol_at >= 0) {
                std::snprintf(loc, sizeof(loc), "block +0x%04X, address 0x%08X, main.dol +0x%lX", off, base + (unsigned)off, dol_at);
            } else {
                std::snprintf(loc, sizeof(loc), "block +0x%04X, address 0x%08X", off, base + (unsigned)off);
            }
            bytes = std::string(loc) + ":  " + bytes;
        }
    }
    ImGui::TextDisabled("Ln %d, Col %d    %s", c.line + 1, c.col + 1, bytes.c_str());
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

void EventsTab::draw_diag(Context& ctx)
{
    ImGui::BeginChild("##evdiag", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::Text("Check: %s", summary.c_str());
    ImGui::SameLine();
    ImGui::Checkbox("errors", &show_err);
    ImGui::SameLine();
    ImGui::Checkbox("warnings", &show_warn);
    if (ImGui::BeginTable("##evdtbl", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 52.0f);
        ImGui::TableSetupColumn("Where", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("Message");
        for (int k = 0; k < diag.n; k++) {
            const FksMsg& m = diag.v[k];

            if ((m.level >= 2 && !show_err) || (m.level == 1 && !show_warn) || m.level == 0) {
                continue;
            }
            int sect = -1, local = -1;

            for (size_t i = 0; m.line > 0 && i < sects.size(); i++) {
                int l = m.line - 1 - sects[i].first_line;

                if (l >= 0 && l < (int)sects[i].lines.size()) {
                    sect = (int)i;
                    local = l;
                }
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(k);
            ImGui::PushStyleColor(ImGuiCol_Text, m.level >= 2 ? IM_COL32(240, 100, 100, 255) : IM_COL32(235, 205, 80, 255));
            bool pick = ImGui::Selectable(m.level >= 2 ? "error" : "warning", false, ImGuiSelectableFlags_SpanAllColumns);

            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            if (sect >= 0) {
                ImGui::Text("script %d, line %d", sects[(size_t)sect].number, local + 1);
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(m.text);
            if (pick && sect >= 0) {
                jump(sect, local, true);
                want_focus = true;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    (void)ctx;
}

void EventsTab::draw_lookup(Context& ctx)
{
    if (open_lookup) {
        ImGui::OpenPopup("Look up##ev");
        open_lookup = false;
    }
    ImGui::SetNextWindowSize(ImVec2(760, 520), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Look up##ev", nullptr)) {
        return;
    }
    const char* tabs[] = { "Messages", "Pictures in this script", "Scene models", "Monsters", "Marshals" };

    for (int i = 0; i < 5; i++) {
        if (i) {
            ImGui::SameLine();
        }
        if (ImGui::RadioButton(tabs[i], lookup_tab == i)) {
            lookup_tab = i;
        }
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##evlq", "Search (text or id)", lookup_q, sizeof(lookup_q));
    std::string q = lower(lookup_q);
    ImGui::BeginChild("##evlres", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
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
            if (ImGui::Selectable((std::string(id) + "  " + t).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(0)) {
                use_message(ctx, i);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::TextDisabled("Double-click: the caret's talk line gets this message (or a new talk line is inserted).");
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
                    ImGui::Text("line %4zu  %s", i + 1, t.c_str());
                    shown++;
                }
            }
        }
        ImGui::TextDisabled("A talk line's face=N is image group N of the window's kind (kind=general unless a window command changed it):\n"
                            "the `load kind=general slot=N id=...` line above says which portrait that is.");
    } else if (lookup_tab == 2) {
        for (int i = 0; i < 24; i++) {
            ImGui::Text("scene model %2d  (id=0x%04X)  %7u bytes", i, i, built.scene_size[i]);
        }
        ImGui::TextDisabled("load kind=model slot=0x14..0x27 id=N reads scene model N into the scene arena (%u bytes for one script).", FKE_ARENA_ROOM);
        for (int i = 0; i < 9; i++) {
            static const int ids[9] = { 0x17, 0x19, 0x65, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0x190 };

            ImGui::Text("event textures %d (load kind=event id=0x%X)  %7u bytes", i, ids[i], built.event_size[i]);
        }
    } else {
        int n = lookup_tab == 3 ? FKS_MONSTER_TABLE : FKS_MARSHAL_COUNT;

        for (int i = 0; i < n; i++) {
            const char* nm = lookup_tab == 3 ? fks_monster_name(names, i) : fks_marshal_name(names, i);
            char id[16];

            std::snprintf(id, sizeof(id), "0x%02X", i);
            if (nm == nullptr || (!q.empty() && lower(nm).find(q) == std::string::npos && lower(id).find(q) == std::string::npos)) {
                continue;
            }
            ImGui::Text("%s  %3d  %s", id, i, nm);
        }
        ImGui::TextDisabled("Names for reference: the cut-scene commands name models, pictures and effect modules by number.");
    }
    ImGui::EndChild();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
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
    ImGui::SetNextWindowSize(ImVec2(720, 480), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes##ev", nullptr)) {
        return;
    }
    ImGui::Text("%d byte(s) of the block, its offset table and the id table differ from the disc.", bytes_changed);
    ImGui::BeginChild("##evchg", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
    int any = 0;

    for (size_t k = 0; k < sects.size(); k++) {
        const Sect& s = sects[k];

        if (!s.modified) {
            continue;
        }
        any++;
        ImGui::PushID((int)k);
        if (ImGui::Selectable(("script " + std::to_string(s.number) + ": " + std::to_string(s.changed) + " line(s) new or changed, " +
                               std::to_string(s.removed.size()) + " removed").c_str())) {
            select(ctx, (int)k);
        }
        for (size_t i = 0; i < s.lines.size(); i++) {
            if (s.lines[i].diff) {
                ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.55f, 1), "  + %4zu  %s", i + 1, trim(s.lines[i].body).c_str());
            }
        }
        for (const std::string& r : s.removed) {
            ImGui::TextColored(ImVec4(0.95f, 0.5f, 0.5f, 1), "  -       %s", r.c_str());
        }
        ImGui::PopID();
    }
    if (any == 0) {
        ImGui::TextDisabled("No script differs from the disc.");
    }
    ImGui::EndChild();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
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
    ImGui::SetNextWindowSize(ImVec2(640, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Room##ev", nullptr)) {
        return;
    }
    uint32_t room = fke_block_room(&built);

    ImGui::TextWrapped("The cut-scenes share one block of %u bytes in main.dol; the id table follows it at once, so the block cannot grow. "
                       "The scripts take %u bytes now (%d free of %u). Any script may grow as long as the whole block fits: the offsets "
                       "are worked out again on every build.",
                       FKE_BLOCK_SIZE, built.used, (int)room - (int)built.used, room);
    ImGui::Spacing();
    ImGui::TextWrapped("Every script has a `mark` command (the place a skip would go to). Nothing in the game reads it, so removing them frees "
                       "3 bytes each: %u bytes now.", mark_bytes);
    ImGui::BeginDisabled(mark_bytes == 0);
    if (ImGui::Button("Remove every mark command")) {
        remove_marks(ctx);
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::TextWrapped("The 52 scripts are all in use (51 ids and the one the game starts by number), so without a change to the game's "
                       "code a new cut-scene takes the place of an existing one: rewrite a script, and give it another id on its .script "
                       "line if a mission should start it under a new number. EVENTS.md \"Room\" says more.");
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1), "More cut-scene numbers (changes the game's code)");
    ImGui::TextWrapped("With this option the block may have new scripts (numbers 51 to 254, each with its own id) and more commands: the "
                       "three tables move to the end of the text bank's region in main.dol, and 15 instructions of the cut-scene player "
                       "are changed to read them there. The text bank is then stored with identical messages once, which leaves %u bytes "
                       "for the cut-scenes (the retail block has %u). The patch is written only while the block needs it; remove the new "
                       "scripts (Undo the patch) and the game's own code and tables come back.", built.ext_room, FKE_BLOCK_SIZE);
    {
        bool on = extend_opt;

        if (ImGui::Checkbox("Allow new cut-scene numbers (patches main.dol code)", &on)) {
            set_extend(ctx, on);
        }
    }
    ImGui::BeginDisabled(last_number() < FKE_SCRIPTS && !(orig.patched || fke_needs_patch(&built)));
    if (ImGui::Button("Undo the patch (remove the new cut-scenes)")) {
        undo_patch(ctx);
    }
    ImGui::EndDisabled();
    if (fke_needs_patch(&built) || orig.patched) {
        FksBuf t{};

        fke_patch_listing(&built, &t);
        ImGui::TextDisabled("The instructions (address, the game's word, the patched word):");
        ImGui::InputTextMultiline("##evpatchlist", t.p != nullptr ? t.p : (char*)"", t.n + 1, ImVec2(-1, 230), ImGuiInputTextFlags_ReadOnly);
        fks_buf_free(&t);
    }
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EventsTab::draw_panel(Context& ctx)
{
    ctxp = &ctx;
    load_autocomplete(ctx);
    if (dirty && ImGui::GetTime() - dirty_t > 0.3) {
        flush(ctx);
    }
    if (!loaded) {
        ImGui::TextWrapped("%s", load_error.empty() ? "No cut-scenes loaded." : load_error.c_str());
        return;
    }
    draw_list(ctx, 380.0f);
    ImGui::SameLine();
    ImGui::BeginGroup();
    Sect* s = current();

    if (s != nullptr) {
        int e = s->number + 1;

        if (s->number < 0) {
            ImGui::Text("Script -1 (no id): %s", fke_started_by(-1));
        } else {
            ImGui::Text("Script %d, id %u/%u: %s", s->number, fke_id_group(built.id[s->number]), fke_id_number(built.id[s->number]),
                        refs[s->number].empty() ? fke_started_by(s->number) : ("mission scripts " + refs[s->number]).c_str());
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%u bytes at 0x%04X%s", e >= 0 && e < FKE_MAX_ENTRIES ? sum[e].size : 0, built.entry[std::max(0, std::min(e, FKE_MAX_ENTRIES - 1))],
                            s->modified ? "  (edited)" : "");
        draw_toolbar(ctx);
        draw_find(ctx);
        float total = ImGui::GetContentRegionAvail().y;
        float dh = std::min(170.0f, total * 0.4f);

        draw_editor(ctx, std::max(120.0f, total - dh - 6.0f));
        draw_diag(ctx);
    }
    ImGui::EndGroup();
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
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New cut-scene##ev", nullptr)) {
        return;
    }
    ImGui::TextWrapped("A new cut-scene gets the next number (%d) and an id: a mission script plays it with `event group=G number=M`. New "
                       "numbers need \"More cut-scene numbers\", which changes 15 instructions of the game's code (Room... says more).",
                       last_number() + 1);
    {
        bool on = extend_opt;

        if (ImGui::Checkbox("Allow new cut-scene numbers (patches main.dol code)", &on)) {
            set_extend(ctx, on);
        }
    }
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("group", new_group, sizeof(new_group), ImGuiInputTextFlags_CharsDecimal);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("number", new_number, sizeof(new_number), ImGuiInputTextFlags_CharsDecimal);
    if (!new_error.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.45f, 1), "%s", new_error.c_str());
    }
    ImGui::BeginDisabled(!extend_opt);
    if (ImGui::Button("Make it")) {
        std::string why;

        if (new_script(ctx, (uint32_t)std::strtoul(new_group, nullptr, 10), (uint32_t)std::strtoul(new_number, nullptr, 10), why)) {
            ImGui::CloseCurrentPopup();
        } else {
            new_error = why;
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    {
        Sect* s = current();
        bool can = s != nullptr && s->number >= FKE_SCRIPTS && s->number == last_number();

        ImGui::BeginDisabled(!can);
        if (ImGui::Button("Remove the selected new cut-scene")) {
            remove_new_script(ctx);
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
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

/*
 * The Falsebound Kingdom Toolkit: the Scripts tab (mission script editor). Lists the 56 mission scripts of the open disc, shows one
 * as text (the disassembly of fks_core, SCRIPTS.md), lets you edit it line by line with colours, a slot gutter and label links, checks
 * it live (the assembler and validator of fks_core), builds the .lsc, saves text or file, and adds the built file to the Patch tab's
 * pending list as a replacement of the disc's script. The Bytes view shows the build as a hex editor would (fks_bytes.c names every
 * byte), side by side with the text if wanted, with the selection linked both ways and the changes against the disc's file.
 *
 * The text view is a code editor (code_edit.h): one document with a free caret, selections, clipboard, undo groups, indent, comment
 * and line moves, Find and Replace, label links and an optional completion popup. The check runs a moment after the typing stops.
 * Everything runs on the main thread (a script is 16 KB; assembling and checking take about a millisecond); file dialogs go through
 * the context.
 */
#include "tk_tab.h"
#include "code_edit.h"

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: the selection of the line being edited (Find's prefill) */

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "fks.h"
}

namespace tk {
namespace {

/* ---- small helpers ------------------------------------------------------------------------------------------------------ */

std::string trim_right(const std::string& s)
{
    size_t e = s.size();

    while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) {
        e--;
    }
    return s.substr(0, e);
}

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

std::string folder_of(const std::string& p)
{
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string() : p.substr(0, s);
}

using sted::comment_start;

/* A line with the runs of spaces inside its code collapsed (indent kept); the comment is kept as it is. */
std::string tidy(const std::string& s)
{
    size_t c = comment_start(s);
    std::string code = c == std::string::npos ? s : s.substr(0, c);
    std::string cm = c == std::string::npos ? std::string() : s.substr(c);
    size_t i = 0;
    std::string out;
    bool q = false, sp = false;

    while (i < code.size() && code[i] == ' ') {
        i++;
    }
    out.assign(std::min<size_t>(i, 4), ' ');
    for (; i < code.size(); i++) {
        char ch = code[i];

        if (ch == '"') {
            q = !q;
        }
        if (!q && (ch == ' ' || ch == '\t')) {
            sp = true;
            continue;
        }
        if (sp && !out.empty() && out.back() != ' ') {
            out.push_back(' ');
        }
        sp = false;
        out.push_back(ch);
    }
    if (!cm.empty()) {
        out += (out.find_first_not_of(' ') == std::string::npos ? std::string() : std::string("  ")) + cm;
    }
    return out;
}

/* Code of a line without comment, whitespace collapsed (for the diff). */
std::string normalized(const std::string& body)
{
    size_t c = comment_start(body);
    std::string code = c == std::string::npos ? body : body.substr(0, c);
    std::string out;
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

/* ---- lines -------------------------------------------------------------------------------------------------------------- */

using sted::Line;
using sted::Pos;
using sted::Seg;

struct Snapshot {
    std::vector<std::pair<std::string, std::string>> lines;
    sted::EdState ed; /* the caret and selection at the time */
};

struct Script {
    std::string file;      /* as the disc spells it: "y01.lsc" */
    char story = 'y';      /* y, s, j */
    int number = 0;
    int stage = -1;        /* map stage from the mission table, -1 when the script has none */
    std::string desc;      /* the first win condition */
    bool loaded = false;
    bool modified = false;
    std::vector<uint8_t> orig;
    std::vector<Line> lines;
    std::vector<std::string> orig_norm; /* normalized code lines of the original dump */
    std::vector<Snapshot> undo, redo;
    int sel = -1;      /* the caret's line (the line the Bytes view and the lookups use) */
    int sel_seen = -1; /* `sel` as last matched with the caret: a different value was set from outside (a jump, a match) */
    sted::EdState ed;  /* caret and selection in the text */
    float scroll = 0;
    long long iso_off = -1; /* where the file starts in the disc image */
};

/* The Bytes view's colours (the legend draws the same ones). */
const ImU32 BG_HEADER_A = IM_COL32(125, 85, 175, 95);
const ImU32 BG_HEADER_B = IM_COL32(160, 115, 210, 95);
const ImU32 BG_KIND = IM_COL32(40, 150, 150, 120);
const ImU32 BG_OPCODE = IM_COL32(215, 130, 35, 150);
const ImU32 BG_ARG_A = IM_COL32(55, 105, 200, 100);
const ImU32 BG_ARG_B = IM_COL32(85, 145, 235, 100);
const ImU32 BG_UNKNOWN = IM_COL32(190, 60, 60, 110);
const ImU32 TX_BYTE = IM_COL32(225, 225, 230, 255);
const ImU32 TX_UNUSED = IM_COL32(120, 120, 132, 255);
const ImU32 TX_EMPTY = IM_COL32(78, 78, 90, 255);
const ImU32 TX_CHANGED = IM_COL32(255, 215, 70, 255);
const ImU32 LN_CHANGED = IM_COL32(240, 70, 60, 255);
const ImU32 BG_SELECT = IM_COL32(255, 255, 255, 46);
const ImU32 LN_SELECT = IM_COL32(255, 255, 255, 200);
const ImU32 COL_HIT = IM_COL32(230, 160, 40, 70);      /* a Find match */
const ImU32 COL_HIT_CUR = IM_COL32(255, 190, 40, 165); /* the current match */

/* A Find match: a part of a text line (line, col, len in the line as drawn) or bytes of the file (off, blen). */
struct FindHit {
    int line = -1, col = 0, len = 0;
    int off = -1, blen = 0;
};

enum { CAT_STORY, CAT_FLOW, CAT_GIVE, CAT_UNIT, CAT_BATTLE, CAT_COND, CAT_COUNT };
const char* const cat_names[CAT_COUNT] = { "Story and screen", "Flow, flags and sound", "Give and remove", "Units and map", "Battles", "Conditions (if_...)" };

int category_of(const FksOp* op)
{
    switch (op->op) {
    case 12: case 13: case 14: case 22: case 23: case 24: case 25: case 26: case 37: case 38: case 40: case 43:
        return CAT_STORY;
    case 18: case 19: case 27: case 28: case 30: case 31: case 64:
        return CAT_FLOW;
    case 35: case 36:
        return CAT_GIVE;
    case 32: case 33: case 34:
        return CAT_BATTLE;
    default:
        return op->flow == FLOW_COND ? CAT_COND : CAT_UNIT;
    }
}

const ImU32 COL_COMMENT = IM_COL32(110, 165, 110, 255);
const ImU32 COL_RAW = IM_COL32(105, 105, 120, 255);
const ImU32 COL_DIRECTIVE = IM_COL32(205, 150, 255, 255);
const ImU32 COL_LABELDEF = IM_COL32(255, 220, 120, 255);
const ImU32 COL_COND = IM_COL32(255, 170, 90, 255);
const ImU32 COL_FLOW = IM_COL32(110, 220, 230, 255);
const ImU32 COL_OP = IM_COL32(235, 235, 235, 255);
const ImU32 COL_KEY = IM_COL32(150, 170, 205, 255);
const ImU32 COL_EQ = IM_COL32(120, 120, 135, 255);
const ImU32 COL_NUM = IM_COL32(140, 200, 255, 255);
const ImU32 COL_STR = IM_COL32(255, 190, 140, 255);
const ImU32 COL_SYM = IM_COL32(200, 180, 255, 255);
const ImU32 COL_LABELREF = IM_COL32(120, 235, 140, 255);

bool is_number(const std::string& v)
{
    size_t i = 0;

    if (v.empty()) {
        return false;
    }
    if (v[0] == '-' || v[0] == '+') {
        i = 1;
    }
    if (i >= v.size()) {
        return false;
    }
    if (v.size() > i + 2 && v[i] == '0' && (v[i + 1] == 'x' || v[i + 1] == 'X')) {
        for (size_t k = i + 2; k < v.size(); k++) {
            if (!std::isxdigit((unsigned char)v[k])) {
                return false;
            }
        }
        return true;
    }
    for (size_t k = i; k < v.size(); k++) {
        if (!std::isdigit((unsigned char)v[k])) {
            return false;
        }
    }
    return true;
}

class ScriptsTab : public Tab, public sted::CodeEditHost {
public:
    ScriptsTab() { editor.set_host(this); }
    ~ScriptsTab() override
    {
        free_names();
        if (bmap) {
            fks_bytemap_free(bmap.get());
        }
        fks_bytediff_free(&bdiff);
    }

    const char* id() const override { return "scripts"; }
    const char* title() const override { return "Scripts"; }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void draw_panel(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    void frame(Context& ctx) override;
    bool idle() const override { return inject.empty(); }
    void view_menu(Context& ctx) override;
    /* patch freshness (tk_tab.h): a script's version is a hash of its text; the Patch tab's "Update" rebuilds it here */
    bool patch_version(Context& ctx, const std::string& disc_path, int record, uint64_t& version) override;
    bool patch_rebuild(Context& ctx, const std::string& disc_path, int record) override;
    std::string patch_stale_note(Context& ctx, const std::string& disc_path, int record) override;

    /* the code editor's host (code_edit.h) */
    void ed_before_edit(sted::EditKind kind) override;
    void ed_after_edit() override;
    void ed_colorize(Line& l) override;
    void ed_line_hits(int line, std::vector<std::pair<int, int>>& out, int& current) override;
    std::string ed_line_problems(int line) override;
    void ed_jump_label(const std::string& label) override;
    bool ed_complete(const std::vector<Line>& lines, Pos caret, bool explicit_request, int& start_col, std::vector<sted::CompItem>& out) override;
    bool ed_signature(const std::vector<Line>& lines, Pos caret, std::string& text, std::string& doc) override;
    void ed_context_menu() override;
    void ed_undo(bool redo) override;
    std::string ed_clipboard() override;
    void ed_set_clipboard(const std::string& text) override;

private:
    /* the code editor */
    sted::CodeEdit editor;
    Context* ctxp = nullptr;          /* the context of the current frame (the editor's callbacks run inside draw_panel) */
    bool dirty = false;               /* the text changed since the last check */
    double dirty_t = 0;
    int edit_version = 0;             /* every edit (Find's marks follow it) */
    sted::EditKind last_kind = sted::EditKind::Other;
    Pos last_caret{ -1, -1 };
    double last_edit_t = -100;
    bool undo_merge_ok = false;       /* the last undo step may take the next typed characters */
    bool autocomplete = true, autocomplete_loaded = false;
    std::map<std::string, std::pair<int, uint64_t>> pv_cache;      /* file -> (edit_version, hash of its text) */
    std::map<std::string, std::vector<std::string>> built_lines;  /* file -> its lines when it was last added to the patch */
    int script_index(const std::string& disc_path) const;
    std::string pending_jump;         /* a label Ctrl+clicked in the editor */
    bool want_editor_focus = false;
    std::string test_clip;            /* the clipboard of test runs */
    double last_refresh_ms = 0;

    void flush(Context& ctx);
    void sync_sel(Script& s);
    void set_caret_range(Script& s, Pos a, Pos b);
    void load_autocomplete(Context& ctx);
    void set_autocomplete(Context& ctx, bool on);
    bool op_of_line(const std::string& body, std::string& head, size_t& head_end) const;
    std::string event_link_of_line(int line) const; /* the Cut-scenes tab's link of an `event` line */
    bool open_event_link(Context& ctx, const std::string& link);

    /* test hooks: input events fed to ImGui one step per frame (keys, characters, mouse) */
    struct Inject {
        int type = 0; /* 0 key, 1 characters, 2 click, 3 wait, 4 drag, 5 gutter click */
        ImGuiKey key = ImGuiKey_None;
        int mods = 0; /* 1 ctrl, 2 shift, 4 alt */
        std::string text;
        Pos a, b;
        int clicks = 1;
        int frames = 0;
    };
    std::deque<Inject> inject;
    int inject_phase = 0;
    bool queue_keys(const std::string& chord);
    bool editor_test(Context& ctx, Script& s, const std::string& verb, const std::string& arg);

    /* disc */
    FksNames* names = nullptr;
    std::vector<Script> scripts;
    int cur = -1;
    bool plain = false;

    /* the current build */
    uint8_t img[FKS_LSC_SIZE] = {};
    int slot_line[FKS_CMD_COUNT] = {};
    FksDiag diag{};
    bool asm_ok = false;
    int slots_used = 0;
    int last_errors = 0, last_warnings = 0;
    bool built_ok = false; /* the last Build / refresh had no errors */
    std::string build_summary;
    bool strict = false;
    bool show_raw = false;
    bool show_diff = true;
    std::map<std::string, int> labels; /* label -> line index */
    int label_version = 0;
    std::vector<std::string> removed_lines; /* original code lines that are gone (diff popup) */
    int changed_lines = 0;

    /* editor state */
    int scroll_to = -1;
    std::vector<int> back_stack;
    float diag_h = 170.0f;
    bool show_info = true, show_warn = true, show_err = true;
    int filter_story = 0; /* 0 all, 1 y, 2 s, 3 j */
    char list_filter[64] = {};
    bool open_finder = false, open_diff = false;

    /* finder */
    std::vector<std::string> msg_cache;
    char find_text[96] = {};
    int find_tab = 0;

    void free_names();
    Script* current() { return cur >= 0 && cur < (int)scripts.size() ? &scripts[(size_t)cur] : nullptr; }

    /* script handling */
    void load_script(Context& ctx, Script& s);
    void select_script(Context& ctx, int index);
    void set_text(Script& s, const std::string& text);
    std::string text_of(const Script& s) const;
    void refresh(Context& ctx, bool strict_check);
    void push_undo(Script& s);
    void do_undo(Context& ctx, bool redo);
    void revert(Context& ctx);
    void recolor(Line& l);
    void jump_to_row(int row, bool remember);

    /* editing */
    void begin_edit(Script& s, int row);
    void end_edit(Context& ctx, bool commit);
    void insert_line(Context& ctx, int after, const std::string& text, bool edit_it);
    void delete_line(Context& ctx, int row);
    void insert_command(Context& ctx, const FksOp* op);
    void insert_pseudo(Context& ctx, const std::string& text);
    std::string template_of(const FksOp* op) const;

    /* actions */
    void build(Context& ctx);
    bool add_to_patch(Context& ctx);
    void save_text(Context& ctx, const std::string& path);
    void save_lsc(Context& ctx, const std::string& path);
    bool load_text_file(Context& ctx, const std::string& path);

    /* drawing */
    void draw_list(Context& ctx, float width);
    void draw_toolbar(Context& ctx);
    void draw_editor(Context& ctx, float width, float height);
    void draw_diagnostics(Context& ctx, float height);
    void draw_finder(Context& ctx);
    void use_message_id(Context& ctx, const std::string& id);
    void draw_diff_popup(Context& ctx);
    void draw_insert_menu(Context& ctx);
    const std::string& message_text(int id);

    /* the Bytes view (SCRIPTS.md "The bytes"): the built file (or the disc's while the text does not assemble), what every byte is,
     * which line made it, and the bytes that differ from the disc's file */
    enum { VIEW_TEXT = 0, VIEW_BYTES, VIEW_BOTH };
    int view_mode = VIEW_TEXT;
    bool iso_offsets = false;
    std::unique_ptr<FksByteMap> bmap;
    std::vector<uint8_t> view;          /* FKS_LSC_SIZE bytes shown */
    bool view_built = false;            /* view = the build of the text (else the disc's file) */
    std::vector<int> byte_line;         /* line index of every byte, -1 none */
    std::vector<std::pair<int, int>> line_range; /* per line: first byte, byte count (0 = none) */
    FksByteDiff bdiff{};
    int sel_a = -1, sel_b = -1;         /* selected bytes [a, b] */
    int sel_anchor = -1;
    int synced_sel = -2;                /* the text line the byte selection was last taken from */
    int byte_scroll_row = -1;
    int hover_off = -1;
    std::string hover_tip;              /* the tooltip of the last hovered byte (test hook) */
    std::string last_copy;              /* what the last Copy put on the clipboard (test runs do not touch the clipboard) */
    bool open_bytediff = false;
    float bytes_scroll_x = 0;
    /* Both view: scrolling one side scrolls the other (the side the user scrolled leads; the follower is quiet for a few frames) */
    bool sync_scroll = true;
    float text_scroll_prev = -1, bytes_scroll_prev = -1;
    int text_sync_quiet = 0, bytes_sync_quiet = 0;
    int text_follow_line = -1, bytes_follow_row = -1;
    int test_scroll_text = -1, test_scroll_bytes = -1; /* test hooks: a scroll as if by the user */
    int text_top = 0, bytes_top = 0;                  /* first visible line / row */

    void rebuild_bytes(Script& s);
    void select_bytes_of_line(int line, bool scroll);
    void click_byte(Context& ctx, int off, bool extend);
    std::string byte_tooltip(int off) const;
    std::string offset_text(long long off) const;
    std::string selection_hex() const;
    void copy_text(Context& ctx, const std::string& what, const std::string& text);
    void draw_view_bar(Context& ctx);
    void draw_bytes(Context& ctx, float width, float height);
    void draw_legend();
    void draw_bytediff_popup(Context& ctx);
    std::string listing_text(const Script& s) const;
    std::string changes_text(const Script& s) const;
    void export_text(Context& ctx, const char* what, const std::string& file_name, std::function<std::string()> make);

    /* Find (Ctrl+F) and Go to offset (Ctrl+G): inside the open script, in the pane in use (the text, or the bytes) */
    enum { FIND_BYTES_TEXT = 0, FIND_BYTES_HEX };
    bool find_open = false, find_focus = false, goto_focus = false, find_input_active = false, goto_input_active = false;
    char find_q[160] = {};
    char goto_q[40] = {};
    bool find_case = false, find_word = false, find_all = false;
    int find_mode = FIND_BYTES_TEXT;  /* how the Bytes pane is searched */
    int find_pane = 0;                /* the pane used last in Both: 0 text, 1 bytes */
    int find_hits_pane = -1;          /* the pane `hits` belong to */
    std::vector<FindHit> hits;
    int hit_cur = -1;
    std::string hits_key, hits_query_key, find_note, find_error, goto_note;
    bool goto_bad = false;
    std::map<int, std::vector<int>> line_hits; /* text line -> its hits */
    std::vector<uint8_t> byte_hit;             /* per byte: 0, 1 match, 2 current match */
    bool replace_open = false, replace_focus = false, replace_input_active = false;
    char replace_q[160] = {};
    std::string replace_note;
    ImGuiID goto_input_id = 0;
    void replace_one(Context& ctx);
    int replace_all(Context& ctx);
    bool goto_line(Context& ctx, const std::string& text);
    struct AllHit {
        int script;
        FindHit h;
        std::string text;
    };
    std::vector<AllHit> all_hits;
    std::string all_key;
    bool all_truncated = false;

    int find_pane_now() const { return view_mode == VIEW_TEXT ? 0 : view_mode == VIEW_BYTES ? 1 : find_pane; }
    void open_find_bar(bool go_to);
    void set_find_query(const std::string& q);
    ImGuiID find_input_id = 0;
    void find_in(const std::string& hay, std::vector<std::pair<size_t, size_t>>& out) const;
    void text_hits_of(Script& s, std::vector<FindHit>& out);
    bool byte_hits_of(const uint8_t* bytes, const FksByteMap* m, std::vector<FindHit>& out, std::string& err) const;
    void update_hits();
    void show_hit(Context& ctx, int i);
    void find_step(Context& ctx, int dir);
    bool goto_offset(Context& ctx, const std::string& text);
    void update_all_hits(Context& ctx);
    void pick_all_hit(Context& ctx, size_t i);
    void find_keys(Context& ctx);
    void draw_find_bar(Context& ctx);

    /* test hooks */
    int expect_lines = -1;
};

/* ---- names and the script list -------------------------------------------------------------------------------------------- */

void ScriptsTab::free_names()
{
    fks_names_free(names);
    names = nullptr;
    fks_diag_free(&diag);
    diag = FksDiag{};
}

void ScriptsTab::on_disc_opened(Context& ctx)
{
    free_names();
    editor.bind(nullptr, nullptr);
    scripts.clear();
    cur = -1;
    dirty = false;
    msg_cache.clear();
    plain = ctx.disc().iso != nullptr;
    if (!plain) {
        return;
    }
    FkDisc* d = ctx.disc().iso;
    std::vector<uint8_t> dol(d->dol_size);

    if (fk_disc_read(d, d->dol_off, dol.data(), dol.size())) {
        names = fks_names_from_dol(dol.data(), dol.size());
    }
    if (names == nullptr) {
        ctx.log(Level::Warn, "Scripts: the text bank was not found in main.dol: names and message texts are not shown");
    }
    for (int i = 0; i < d->n_files; i++) {
        const FkDiscFile& f = d->files[i];
        size_t l = std::strlen(f.path);

        if (l == 7 && std::strchr(f.path, '/') == nullptr && lower(f.path + 3) == ".lsc" && std::strchr("ysjYSJ", f.path[0]) != nullptr &&
            f.size == FKS_LSC_SIZE && std::isdigit((unsigned char)f.path[1]) && std::isdigit((unsigned char)f.path[2])) {
            Script s;

            s.file = f.path;
            s.story = (char)std::tolower((unsigned char)f.path[0]);
            s.number = (f.path[1] - '0') * 10 + (f.path[2] - '0');
            s.iso_off = (long long)f.off;
            scripts.push_back(std::move(s));
        }
    }
    std::sort(scripts.begin(), scripts.end(), [](const Script& a, const Script& b) {
        const std::string order = "ysj";
        size_t sa = order.find(a.story), sb = order.find(b.story);

        return sa != sb ? sa < sb : a.number < b.number;
    });
    static const uint32_t base[3] = { 0x80159118u, 0x80159D4Cu, 0x8015A8F4u };
    static const int count[3] = { 22, 21, 10 };

    for (Script& s : scripts) {
        size_t size = 0;
        uint8_t* b = fk_disc_original(d, s.file.c_str(), -1, &size);

        if (b != nullptr && size == FKS_LSC_SIZE) {
            int win = b[FKS_OFF_WIN_MSG] << 8 | b[FKS_OFF_WIN_MSG + 1];
            char t[300] = "";

            if (win != 0xFFFF && names != nullptr && fks_msg_text(names, win, t, sizeof(t))) {
                s.desc = t;
            }
        }
        free(b);
        int st = s.story == 'y' ? 0 : s.story == 's' ? 1 : 2;

        if (s.number - 1 < count[st]) {
            const uint8_t* m = fks_names_dol_at(names, base[st] + (uint32_t)(s.number - 1) * 0x8E, 1);

            s.stage = m != nullptr ? m[0] : -1;
        }
    }
    int want = -1;
    std::string last = ctx.setting("scripts_last");

    for (size_t i = 0; i < scripts.size(); i++) {
        if (lower(scripts[i].file) == lower(last)) {
            want = (int)i;
        }
    }
    if (want < 0 && !scripts.empty()) {
        want = 0;
    }
    if (want >= 0) {
        select_script(ctx, want);
    }
}

void ScriptsTab::on_disc_closing(Context& ctx)
{
    int edited = 0;

    for (const Script& s : scripts) {
        edited += s.modified ? 1 : 0;
    }
    if (edited > 0) {
        ctx.log(Level::Warn, "Scripts: %d edited script(s) were dropped with the disc (save the text first next time)", edited);
    }
    editor.bind(nullptr, nullptr);
    editor.unfocus();
    scripts.clear();
    cur = -1;
    dirty = false;
    inject.clear();
    free_names();
    msg_cache.clear();
    labels.clear();
}

/* ---- text <-> lines ---------------------------------------------------------------------------------------------------- */

/* "...  ;~ words" -> body, raw. Comments of the form "; 0123 rest" lose the slot number (the gutter shows the real one). */
void split_line(const std::string& in, Line& l)
{
    std::string s = in;
    size_t t = std::string::npos;
    bool q = false;

    for (size_t k = 0; k + 1 < s.size(); k++) {
        if (s[k] == '"') {
            q = !q;
        } else if (!q && s[k] == ';' && s[k + 1] == '~') {
            t = k;
            break;
        }
    }
    l.raw.clear();
    if (t != std::string::npos) {
        std::string r = s.substr(t + 2);

        s = s.substr(0, t);
        size_t a = r.find_first_not_of(" \t");

        l.raw = a == std::string::npos ? std::string() : trim_right(r.substr(a));
    }
    size_t c = comment_start(s);

    if (c != std::string::npos && c + 6 <= s.size() && s[c + 1] == ' ' && std::isdigit((unsigned char)s[c + 2]) && std::isdigit((unsigned char)s[c + 3]) &&
        std::isdigit((unsigned char)s[c + 4]) && std::isdigit((unsigned char)s[c + 5])) {
        std::string rest = s.substr(c + 6);
        size_t a = rest.find_first_not_of(' ');

        rest = a == std::string::npos ? std::string() : rest.substr(a);
        s = trim_right(s.substr(0, c)) + (rest.empty() ? std::string() : "  ; " + rest);
    }
    l.body = tidy(trim_right(s));
}

void ScriptsTab::set_text(Script& s, const std::string& text)
{
    s.lines.clear();
    std::istringstream in(text);
    std::string ln;

    while (std::getline(in, ln)) {
        Line l;

        if (!ln.empty() && ln.back() == '\r') {
            ln.pop_back();
        }
        split_line(ln, l);
        s.lines.push_back(std::move(l));
    }
    if (!s.lines.empty() && s.lines.back().body.empty() && s.lines.back().raw.empty()) {
        s.lines.pop_back();
    }
}

std::string ScriptsTab::text_of(const Script& s) const
{
    std::string out;

    for (const Line& l : s.lines) {
        out += l.body;
        if (!l.raw.empty()) {
            out += "  ;~ " + l.raw;
        }
        out += '\n';
    }
    return out;
}

void ScriptsTab::load_script(Context& ctx, Script& s)
{
    if (s.loaded) {
        return;
    }
    size_t n = 0;
    uint8_t* b = ctx.disc().iso != nullptr ? fk_disc_original(ctx.disc().iso, s.file.c_str(), -1, &n) : nullptr;

    if (b == nullptr || n != FKS_LSC_SIZE) {
        ctx.log(Level::Error, "Scripts: cannot read %s from the disc", s.file.c_str());
        free(b);
        return;
    }
    s.orig.assign(b, b + n);
    free(b);
    FksBuf out = {};
    FksDiag d = {};

    if (!fks_disassemble(s.orig.data(), s.orig.size(), s.file.c_str(), names, 0, &out, &d)) {
        ctx.log(Level::Error, "Scripts: cannot disassemble %s", s.file.c_str());
    } else {
        set_text(s, out.p != nullptr ? std::string(out.p, out.n) : std::string());
    }
    fks_buf_free(&out);
    fks_diag_free(&d);
    s.orig_norm.clear();
    for (const Line& l : s.lines) {
        std::string nrm = normalized(l.body);

        if (!nrm.empty()) {
            s.orig_norm.push_back(nrm);
        }
    }
    s.loaded = true;
    s.modified = false;
    s.undo.clear();
    s.redo.clear();
}

void ScriptsTab::select_script(Context& ctx, int index)
{
    if (index < 0 || index >= (int)scripts.size()) {
        return;
    }
    end_edit(ctx, true);
    cur = index;
    Script& s = scripts[(size_t)index];

    load_script(ctx, s);
    ctx.set_setting("scripts_last", s.file);
    back_stack.clear();
    scroll_to = s.sel >= 0 ? s.sel : 0;
    undo_merge_ok = false;
    dirty = false;
    editor.bind(&s.lines, &s.ed);
    editor.close_completion();
    refresh(ctx, false);
}

/* ---- live check ----------------------------------------------------------------------------------------------------------- */

/* The segments of a line: exactly its text, cut into coloured runs (spaces kept as typed), then the ';~' bytes when shown. */
void ScriptsTab::recolor(Line& l)
{
    l.segs.clear();
    l.seg_version = label_version;
    l.width = -1;
    const std::string& s = l.body;
    size_t cpos = comment_start(s);
    const size_t n = cpos == std::string::npos ? s.size() : cpos;
    bool head_done = false, label_done = false;

    auto add = [&](size_t a, size_t b, ImU32 c, const std::string& lab = std::string()) {
        if (b <= a) {
            return;
        }
        Seg g;

        g.text = s.substr(a, b - a);
        g.col = c;
        g.label = lab;
        l.segs.push_back(std::move(g));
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
        bool q = false;

        while (j < n && (q || (s[j] != ' ' && s[j] != '\t'))) {
            if (s[j] == '"') {
                q = !q;
            }
            j++;
        }
        std::string tok = s.substr(i, j - i);

        if (!head_done && !label_done && tok.size() > 1 && tok.back() == ':' && (std::isalpha((unsigned char)tok[0]) || tok[0] == '_')) {
            add(i, j, COL_LABELDEF);
            label_done = true;
            i = j;
            continue;
        }
        if (!head_done) {
            ImU32 col = COL_OP;

            if (tok[0] == '.') {
                col = COL_DIRECTIVE;
            } else if (tok == "marker" || tok == "skip" || tok == "call" || tok == "raw" || tok == "goto" || tok == "return" || tok == "return_all") {
                col = COL_FLOW;
            } else if (tok.rfind("if_", 0) == 0 || tok.rfind("battle_", 0) == 0) {
                col = COL_COND;
            }
            add(i, j, col);
            head_done = true;
            i = j;
            continue;
        }
        /* an argument: key=value, the value a list of comma separated items */
        size_t eq = std::string::npos;

        q = false;
        for (size_t k = i; k < j; k++) {
            if (s[k] == '"') {
                q = !q;
            } else if (s[k] == '=' && !q) {
                eq = k;
                break;
            }
        }
        size_t a = i;

        if (eq != std::string::npos) {
            add(i, eq, COL_KEY);
            add(eq, eq + 1, COL_EQ);
            a = eq + 1;
        }
        while (a <= j) {
            size_t b = a;

            q = false;
            while (b < j && (q || s[b] != ',')) {
                if (s[b] == '"') {
                    q = !q;
                }
                b++;
            }
            std::string item = s.substr(a, b - a);

            if (!item.empty()) {
                if (item[0] == '"') {
                    add(a, b, COL_STR);
                } else if (is_number(item)) {
                    add(a, b, COL_NUM);
                } else if (labels.count(item) != 0) {
                    add(a, b, COL_LABELREF, item);
                } else {
                    add(a, b, COL_SYM);
                }
            }
            if (b < j) {
                add(b, b + 1, COL_EQ);
            }
            a = b + 1;
        }
        i = j;
    }
    if (cpos != std::string::npos) {
        add(cpos, s.size(), COL_COMMENT);
    }
    l.ghost = show_raw && !l.raw.empty() ? "  ;~ " + l.raw : std::string();
    l.disp = l.body + l.ghost;
}

void ScriptsTab::refresh(Context& ctx, bool strict_check)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    fks_diag_free(&diag);
    diag = FksDiag{};
    std::string text = text_of(*s);

    std::memset(slot_line, 0, sizeof(slot_line));
    asm_ok = fks_assemble(text.data(), text.size(), names, img, slot_line, &diag) != 0;
    if (asm_ok) {
        fks_check(img, FKS_LSC_SIZE, names, (strict || strict_check) ? 1 : 0, slot_line, &diag);
    }
    last_errors = diag.errors;
    last_warnings = diag.warnings;
    built_ok = asm_ok && diag.errors == 0;
    slots_used = 0;
    for (int k = 0; k < (int)FKS_CMD_COUNT; k++) {
        if (slot_line[k] > 0) {
            slots_used++;
        }
    }
    /* labels */
    labels.clear();
    for (size_t k = 0; k < s->lines.size(); k++) {
        const std::string& b = s->lines[k].body;
        size_t c = 0;

        while (c < b.size() && (b[c] == ' ' || b[c] == '\t')) {
            c++;
        }
        size_t e = c;

        while (e < b.size() && (std::isalnum((unsigned char)b[e]) || b[e] == '_' || b[e] == '.')) {
            e++;
        }
        if (e > c && e < b.size() && b[e] == ':' && (std::isalpha((unsigned char)b[c]) || b[c] == '_')) {
            labels[b.substr(c, e - c)] = (int)k;
        }
    }
    label_version++;
    /* slots, diagnostics per line */
    for (Line& l : s->lines) {
        l.slot = -1;
        l.diag = 0;
    }
    for (int k = 0; k < (int)FKS_CMD_COUNT; k++) {
        int ln = slot_line[k];

        if (ln > 0 && ln <= (int)s->lines.size() && s->lines[(size_t)ln - 1].slot < 0) {
            s->lines[(size_t)ln - 1].slot = k;
        }
    }
    for (int k = 0; k < diag.n; k++) {
        const FksMsg& m = diag.v[k];

        if (m.line > 0 && m.line <= (int)s->lines.size() && m.level >= 1) {
            Line& l = s->lines[(size_t)m.line - 1];

            l.diag = std::max<uint8_t>(l.diag, m.level >= 2 ? 2 : 1);
        }
    }
    /* diff against the original (longest common subsequence of the normalized code lines) */
    removed_lines.clear();
    changed_lines = 0;
    {
        std::vector<std::string> cur_n;
        std::vector<int> row_of;

        for (size_t k = 0; k < s->lines.size(); k++) {
            std::string nrm = normalized(s->lines[k].body);

            if (!nrm.empty()) {
                cur_n.push_back(nrm);
                row_of.push_back((int)k);
            }
            s->lines[k].diff = 0;
        }
        const std::vector<std::string>& o = s->orig_norm;
        size_t n = o.size(), m = cur_n.size();

        if (n * m <= 4000000) {
            std::vector<uint16_t> t((n + 1) * (m + 1), 0);

            for (size_t a = n; a-- > 0;) {
                for (size_t b = m; b-- > 0;) {
                    t[a * (m + 1) + b] = o[a] == cur_n[b] ? (uint16_t)(t[(a + 1) * (m + 1) + b + 1] + 1)
                                                         : std::max(t[(a + 1) * (m + 1) + b], t[a * (m + 1) + b + 1]);
                }
            }
            size_t a = 0, b = 0;

            while (a < n && b < m) {
                if (o[a] == cur_n[b]) {
                    a++;
                    b++;
                } else if (t[(a + 1) * (m + 1) + b] >= t[a * (m + 1) + b + 1]) {
                    removed_lines.push_back(o[a++]);
                } else {
                    s->lines[(size_t)row_of[b]].diff = 1;
                    changed_lines++;
                    b++;
                }
            }
            for (; a < n; a++) {
                removed_lines.push_back(o[a]);
            }
            for (; b < m; b++) {
                s->lines[(size_t)row_of[b]].diff = 1;
                changed_lines++;
            }
        }
    }
    s->modified = changed_lines > 0 || !removed_lines.empty();
    {
        char b[160];

        std::snprintf(b, sizeof(b), "%d of %u command slots used, %d error(s), %d warning(s)", slots_used, FKS_CMD_COUNT, last_errors, last_warnings);
        build_summary = b;
    }
    rebuild_bytes(*s);
    (void)ctx;
}

/* ---- the Bytes view: data ------------------------------------------------------------------------------------------------- */

void ScriptsTab::rebuild_bytes(Script& s)
{
    view_built = asm_ok && s.orig.size() == FKS_LSC_SIZE;
    if (view_built) {
        view.assign(img, img + FKS_LSC_SIZE);
    } else if (s.orig.size() == FKS_LSC_SIZE) {
        view = s.orig;
    } else {
        view.assign(FKS_LSC_SIZE, 0);
    }
    if (!bmap) {
        bmap.reset(new FksByteMap());
        std::memset(bmap.get(), 0, sizeof(FksByteMap));
    }
    fks_bytemap_build(view.data(), bmap.get());
    fks_bytediff_free(&bdiff);
    if (view_built) {
        fks_bytediff(s.orig.data(), view.data(), names, &bdiff);
    }
    /* which line made which bytes: commands from the assembler's slot table, directives by their name, .space and .org by walking
     * the lines as the assembler places them */
    line_range.assign(s.lines.size(), std::make_pair(-1, 0));
    byte_line.assign(FKS_LSC_SIZE, -1);
    if (!view_built) {
        return;
    }
    auto cover = [&](int line, int a, int n) {
        if (line < 0 || line >= (int)line_range.size() || n <= 0) {
            return;
        }
        std::pair<int, int>& r = line_range[(size_t)line];

        if (r.second == 0) {
            r = std::make_pair(a, n);
        } else {
            int e = std::max(r.first + r.second, a + n);

            r.first = std::min(r.first, a);
            r.second = e - r.first;
        }
    };
    for (int k = 0; k < (int)FKS_CMD_COUNT; k++) {
        if (slot_line[k] > 0) {
            cover(slot_line[k] - 1, (int)FKS_CMD_BASE + k * (int)FKS_REC, (int)FKS_REC);
        }
    }
    int cur_slot = 0;

    for (size_t i = 0; i < s.lines.size(); i++) {
        std::string code = normalized(s.lines[i].body);
        std::istringstream in(code);
        std::string head, arg;

        in >> head >> arg;
        if (line_range[i].second > 0 && line_range[i].first >= (int)FKS_CMD_BASE) {
            cur_slot = (line_range[i].first + line_range[i].second - (int)FKS_CMD_BASE) / (int)FKS_REC;
            continue;
        }
        int n = std::atoi(arg.c_str());

        if (head == ".header") {
            cover((int)i, 0, (int)FKS_OFF_NODES);
        } else if (head == ".node" && n >= 0 && n < FKS_NODE_COUNT) {
            cover((int)i, (int)FKS_OFF_NODES + n * 0x11, 0x11);
        } else if (head == ".reward") {
            cover((int)i, (int)FKS_OFF_REWARD_SKILLS, 3);
        } else if (head == ".messages") {
            cover((int)i, (int)FKS_OFF_WIN_MSG, 12);
        } else if (head == ".place" && n >= 0 && n < FKS_PLACE_COUNT) {
            cover((int)i, (int)FKS_OFF_PLACEMENTS + n * 8, 8);
        } else if (head == ".entry") {
            cover((int)i, (int)FKS_OFF_ENTRY_A, 8);
        } else if (head == ".space" && n > 0) {
            int e = std::min(cur_slot + n, (int)FKS_CMD_COUNT);

            cover((int)i, (int)FKS_CMD_BASE + cur_slot * (int)FKS_REC, (e - cur_slot) * (int)FKS_REC);
            cur_slot = e;
        } else if (head == ".org" && arg.size() > 0) {
            cur_slot = std::max(cur_slot, (int)std::strtol(arg.c_str(), nullptr, 0));
        }
    }
    for (size_t i = 0; i < line_range.size(); i++) {
        for (int b = 0; b < line_range[i].second; b++) {
            int o = line_range[i].first + b;

            if (o >= 0 && o < (int)FKS_LSC_SIZE && byte_line[(size_t)o] < 0) {
                byte_line[(size_t)o] = (int)i;
            }
        }
    }
    synced_sel = -2; /* take the selection from the text again */
}

void ScriptsTab::select_bytes_of_line(int line, bool scroll)
{
    if (line >= 0 && line < (int)line_range.size() && line_range[(size_t)line].second > 0) {
        sel_a = line_range[(size_t)line].first;
        sel_b = sel_a + line_range[(size_t)line].second - 1;
        sel_anchor = sel_a;
        if (scroll) {
            byte_scroll_row = sel_a / 16;
        }
    } else {
        sel_a = sel_b = -1;
    }
}

void ScriptsTab::click_byte(Context& ctx, int off, bool extend)
{
    Script* s = current();

    if (s == nullptr || off < 0 || off >= (int)FKS_LSC_SIZE) {
        return;
    }
    if (extend && sel_anchor >= 0) {
        sel_a = std::min(sel_anchor, off);
        sel_b = std::max(sel_anchor, off);
        return;
    }
    int line = byte_line.empty() ? -1 : byte_line[(size_t)off];

    if (line >= 0) {
        end_edit(ctx, true);
        if (s->sel != line) {
            back_stack.push_back(s->sel);
        }
        s->sel = line;
        scroll_to = line;
        synced_sel = line;
        select_bytes_of_line(line, false);
    } else {
        /* a byte no line made (an empty slot, or the disc's bytes while the text has errors): select its field */
        const FksUnit& u = bmap->unit[bmap->of[off]];

        sel_a = u.start;
        sel_b = u.start + u.len - 1;
    }
    sel_anchor = off;
}

std::string ScriptsTab::offset_text(long long off) const
{
    const Script* s = cur >= 0 && cur < (int)scripts.size() ? &scripts[(size_t)cur] : nullptr;
    char b[40];

    if (iso_offsets && s != nullptr && s->iso_off >= 0) {
        std::snprintf(b, sizeof(b), "0x%08llX", (unsigned long long)(s->iso_off + off));
    } else {
        std::snprintf(b, sizeof(b), "0x%04llX", (unsigned long long)off);
    }
    return b;
}

std::string ScriptsTab::byte_tooltip(int off) const
{
    const Script* s = cur >= 0 && cur < (int)scripts.size() ? &scripts[(size_t)cur] : nullptr;
    FksBuf b = {};

    if (s == nullptr || !bmap || off < 0 || off >= (int)FKS_LSC_SIZE) {
        return std::string();
    }
    fks_byte_tooltip(view.data(), bmap.get(), (unsigned)off, names, s->file.c_str(), s->iso_off, &b);
    std::string t = b.p != nullptr ? std::string(b.p, b.n) : std::string();

    fks_buf_free(&b);
    if (view_built && off < (int)s->orig.size() && s->orig[(size_t)off] != view[(size_t)off]) {
        char c[64];

        std::snprintf(c, sizeof(c), "\nchanged: the disc's file has %02X here", s->orig[(size_t)off]);
        t += c;
    }
    if (!byte_line.empty() && byte_line[(size_t)off] >= 0) {
        t += "\nmade by line " + std::to_string(byte_line[(size_t)off] + 1) + " of the text";
    }
    return t;
}

std::string ScriptsTab::selection_hex() const
{
    std::string out;
    char b[4];

    for (int i = sel_a; i >= 0 && i <= sel_b && i < (int)view.size(); i++) {
        std::snprintf(b, sizeof(b), "%02X", view[(size_t)i]);
        if (!out.empty()) {
            out += ' ';
        }
        out += b;
    }
    return out;
}

void ScriptsTab::copy_text(Context& ctx, const std::string& what, const std::string& text)
{
    last_copy = text;
    if (!ctx.testing()) {
        ImGui::SetClipboardText(text.c_str());
    }
    ctx.log(Level::Info, "Scripts: copied %s: %s", what.c_str(), text.size() > 120 ? (text.substr(0, 117) + "...").c_str() : text.c_str());
}

std::string ScriptsTab::listing_text(const Script& s) const
{
    FksBuf b = {};

    fks_hexdump(view.data(), FKS_LSC_SIZE, s.file.c_str(), names, s.iso_off, FKS_HEX_ANNOTATE | (iso_offsets && s.iso_off >= 0 ? FKS_HEX_ISO : 0u), &b);
    std::string t = b.p != nullptr ? std::string(b.p, b.n) : std::string();

    fks_buf_free(&b);
    if (!view_built) {
        t = "; The text of this script has errors: this listing shows the disc's file.\n" + t;
    } else if (s.modified || bdiff.bytes > 0) {
        t = "; This listing shows the edited script as built by the toolkit, not the disc's file.\n" + t;
    }
    return t;
}

std::string ScriptsTab::changes_text(const Script& s) const
{
    FksBuf b = {};

    fks_bytediff_text(&bdiff, s.file.c_str(), s.iso_off, &b);
    std::string t = b.p != nullptr ? std::string(b.p, b.n) : std::string();

    fks_buf_free(&b);
    return t;
}

void ScriptsTab::export_text(Context& ctx, const char* what, const std::string& file_name, std::function<std::string()> make)
{
    end_edit(ctx, true);
    ctx.folder_dialog("scripts_export_dir", "Folder for the exported listing", ctx.setting("scripts_export_dir"),
                      [this, what, file_name, make](Context& c, const std::string& dir) {
                          std::string path = dir + (dir.find('\\') != std::string::npos ? "\\" : "/") + file_name;
                          std::string t = make();
                          std::ofstream o(path, std::ios::binary);

                          c.set_setting("scripts_export_dir", dir);
                          if (!o || !o.write(t.data(), (std::streamsize)t.size())) {
                              c.log(Level::Error, "Scripts: cannot write %s", path.c_str());
                              return;
                          }
                          c.log(Level::Info, "Scripts: %s written to %s", what, path.c_str());
                      });
}

/* ---- undo -------------------------------------------------------------------------------------------------------------- */

void ScriptsTab::push_undo(Script& s)
{
    Snapshot sn;

    for (const Line& l : s.lines) {
        sn.lines.emplace_back(l.body, l.raw);
    }
    sn.ed = s.ed;
    s.undo.push_back(std::move(sn));
    if (s.undo.size() > 300) {
        s.undo.erase(s.undo.begin());
    }
    s.redo.clear();
    undo_merge_ok = false;
}

void ScriptsTab::do_undo(Context& ctx, bool redo)
{
    Script* s = current();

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
        now.lines.emplace_back(l.body, l.raw);
    }
    now.ed = s->ed;
    to.push_back(std::move(now));
    Snapshot sn = std::move(from.back());

    from.pop_back();
    s->lines.clear();
    for (auto& p : sn.lines) {
        Line l;

        l.body = p.first;
        l.raw = p.second;
        s->lines.push_back(std::move(l));
    }
    s->ed = sn.ed;
    s->sel = s->sel_seen = s->ed.caret.line;
    undo_merge_ok = false;
    last_kind = sted::EditKind::Other;
    edit_version++;
    dirty = false;
    refresh(ctx, false);
    editor.bind(&s->lines, &s->ed);
    editor.scroll_into_view();
}

void ScriptsTab::revert(Context& ctx)
{
    Script* s = current();

    if (s == nullptr || !s->loaded) {
        return;
    }
    push_undo(*s);
    FksBuf out = {};
    FksDiag d = {};

    if (fks_disassemble(s->orig.data(), s->orig.size(), s->file.c_str(), names, 0, &out, &d)) {
        set_text(*s, out.p != nullptr ? std::string(out.p, out.n) : std::string());
    }
    fks_buf_free(&out);
    fks_diag_free(&d);
    s->sel = -1;
    s->ed = sted::EdState{};
    edit_version++;
    dirty = false;
    refresh(ctx, false);
    ctx.log(Level::Info, "Scripts: %s reverted to the disc's version (Undo brings your edits back)", s->file.c_str());
}

/* ---- the code editor's host -------------------------------------------------------------------------------------------------- */

void ScriptsTab::ed_before_edit(sted::EditKind kind)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    const double now = ImGui::GetTime();
    /* a run of typed characters (or of deletions) at the caret the last one left is one undo step */
    const bool merge = undo_merge_ok && kind != sted::EditKind::Other && kind == last_kind && s->ed.caret == last_caret &&
                       s->ed.caret == s->ed.anchor && now - last_edit_t < 3.0 && !s->undo.empty();
    if (!merge) {
        push_undo(*s);
    }
    last_kind = kind;
}

void ScriptsTab::ed_after_edit()
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    last_caret = s->ed.caret;
    last_edit_t = ImGui::GetTime();
    undo_merge_ok = true;
    dirty = true;
    dirty_t = last_edit_t;
    edit_version++;
    s->modified = true; /* the check a moment later says whether it still differs */
    s->sel = s->sel_seen = s->ed.caret.line;
}

void ScriptsTab::ed_colorize(Line& l)
{
    if (l.seg_version != label_version) {
        recolor(l);
    }
}

void ScriptsTab::ed_line_hits(int line, std::vector<std::pair<int, int>>& out, int& current_hit)
{
    current_hit = -1;
    if (!find_open || find_hits_pane != 0) {
        return;
    }
    update_hits();
    auto it = line_hits.find(line);

    if (it == line_hits.end()) {
        return;
    }
    for (int k : it->second) {
        if (k == hit_cur) {
            current_hit = (int)out.size();
        }
        out.emplace_back(hits[(size_t)k].col, hits[(size_t)k].len);
    }
}

std::string ScriptsTab::ed_line_problems(int line)
{
    std::string out;

    if (dirty) {
        return "(checking...)";
    }
    for (int k = 0; k < diag.n; k++) {
        if (diag.v[k].line == line + 1 && diag.v[k].level >= 1) {
            if (!out.empty()) {
                out += '\n';
            }
            out += std::string(diag.v[k].level >= 2 ? "error: " : "warning: ") + diag.v[k].text;
        }
    }
    return out;
}

void ScriptsTab::ed_jump_label(const std::string& label)
{
    pending_jump = label;
}

void ScriptsTab::ed_context_menu()
{
    Script* s = current();

    ImGui::Separator();
    if (ImGui::BeginMenu("Insert command")) {
        for (int c = 0; c < CAT_COUNT; c++) {
            if (ImGui::BeginMenu(cat_names[c])) {
                for (int k = 0; k < fks_op_count(); k++) {
                    const FksOp* op = fks_op_at(k);

                    if (category_of(op) == c && ImGui::MenuItem(op->name) && ctxp != nullptr) {
                        insert_command(*ctxp, op);
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndMenu();
    }
    if (s != nullptr && ImGui::MenuItem("Back", nullptr, false, !back_stack.empty())) {
        int r = back_stack.back();

        back_stack.pop_back();
        jump_to_row(r, false);
    }
    /* an `event` line: its cut-scene in the Cut-scenes tab */
    std::string link = s != nullptr ? event_link_of_line(s->ed.caret.line) : std::string();

    if (!link.empty() && ctxp != nullptr && ctxp->find_tab("events") != nullptr && ImGui::MenuItem("Open this cut-scene")) {
        open_event_link(*ctxp, link);
    }
}

/* "event:<group>/<number>" for an `event` command line, or "". */
std::string ScriptsTab::event_link_of_line(int line) const
{
    const Script* s = cur >= 0 && cur < (int)scripts.size() ? &scripts[(size_t)cur] : nullptr;

    if (s == nullptr || line < 0 || line >= (int)s->lines.size()) {
        return std::string();
    }
    std::string b = " " + s->lines[(size_t)line].body;
    size_t c = sted::comment_start(b);

    if (c != std::string::npos) {
        b = b.substr(0, c);
    }
    std::istringstream in(b);
    std::string w, g, n;
    bool is_event = false;

    while (in >> w) {
        if (w == "event") {
            is_event = true;
        } else if (w.rfind("group=", 0) == 0) {
            g = w.substr(6);
        } else if (w.rfind("number=", 0) == 0) {
            n = w.substr(7);
        }
    }
    if (!is_event || g.empty() || n.empty()) {
        return std::string();
    }
    return "event:" + std::to_string(std::strtol(g.c_str(), nullptr, 0)) + "/" + std::to_string(std::strtol(n.c_str(), nullptr, 0));
}

bool ScriptsTab::open_event_link(Context& ctx, const std::string& link)
{
    Tab* t = ctx.find_tab("events");

    if (t == nullptr || !t->navigate(ctx, link)) {
        return false;
    }
    ctx.select_tab("events");
    return true;
}

void ScriptsTab::ed_undo(bool redo)
{
    if (ctxp != nullptr) {
        do_undo(*ctxp, redo);
    }
}

std::string ScriptsTab::ed_clipboard()
{
    if (ctxp != nullptr && ctxp->testing()) {
        return test_clip;
    }
    const char* t = ImGui::GetClipboardText();

    return t != nullptr ? std::string(t) : std::string();
}

void ScriptsTab::ed_set_clipboard(const std::string& text)
{
    last_copy = text;
    if (ctxp != nullptr && ctxp->testing()) {
        test_clip = text;
        return;
    }
    ImGui::SetClipboardText(text.c_str());
}

/* The check runs a moment after the typing stops (and at once before anything that needs the build). */
void ScriptsTab::flush(Context& ctx)
{
    if (dirty) {
        dirty = false;
        refresh(ctx, false);
    }
}

/* `sel` and the caret: the caret moved (the editor) -> sel follows; sel was set from outside (a jump, the Bytes view, a check message)
 * -> the caret goes to the start of that line's code. */
void ScriptsTab::sync_sel(Script& s)
{
    if (s.sel != s.sel_seen) {
        if (s.sel >= 0 && s.sel < (int)s.lines.size() && s.ed.caret.line != s.sel) {
            int c = sted::indent_of(s.lines[(size_t)s.sel].body);

            s.ed.caret = s.ed.anchor = Pos{ s.sel, c };
            s.ed.want_x = -1;
        }
    } else if (s.ed.caret.line != s.sel && s.ed.caret.line < (int)s.lines.size()) {
        s.sel = s.ed.caret.line;
    }
    s.sel_seen = s.sel;
}

void ScriptsTab::set_caret_range(Script& s, Pos a, Pos b)
{
    s.ed.anchor = a;
    s.ed.caret = b;
    s.ed.want_x = -1;
    s.sel = s.sel_seen = b.line;
}

/* ---- editing ------------------------------------------------------------------------------------------------------------- */

void ScriptsTab::begin_edit(Script& s, int row)
{
    if (row < 0 || row >= (int)s.lines.size()) {
        return;
    }
    set_caret_range(s, Pos{ row, (int)s.lines[(size_t)row].body.size() }, Pos{ row, (int)s.lines[(size_t)row].body.size() });
    scroll_to = row;
    want_editor_focus = true;
}

void ScriptsTab::end_edit(Context& ctx, bool)
{
    flush(ctx);
}

void ScriptsTab::insert_line(Context& ctx, int after, const std::string& text, bool edit_it)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    flush(ctx);
    push_undo(*s);
    Line l;

    l.body = text;
    int at = std::min<int>(std::max(after + 1, 0), (int)s->lines.size());

    s->lines.insert(s->lines.begin() + at, std::move(l));
    edit_version++;
    refresh(ctx, false);
    set_caret_range(*s, Pos{ at, (int)text.size() }, Pos{ at, (int)text.size() });
    scroll_to = at;
    if (edit_it) {
        want_editor_focus = true;
    }
}

void ScriptsTab::delete_line(Context& ctx, int row)
{
    Script* s = current();

    if (s == nullptr || row < 0 || row >= (int)s->lines.size()) {
        return;
    }
    flush(ctx);
    push_undo(*s);
    s->lines.erase(s->lines.begin() + row);
    if (s->lines.empty()) {
        s->lines.emplace_back();
    }
    int r = std::min(row, (int)s->lines.size() - 1);

    set_caret_range(*s, Pos{ r, 0 }, Pos{ r, 0 });
    edit_version++;
    refresh(ctx, false);
}

std::string ScriptsTab::template_of(const FksOp* op) const
{
    std::string t = std::string("    ") + op->name;

    for (int k = 0; k < op->nf; k++) {
        const FksField& f = op->f[k];
        std::string v = "0";
        const char* none = nullptr;
        const char* zero = nullptr;

        for (const FksSym* s = f.syms; s != nullptr && s->name != nullptr; s++) {
            if (std::strcmp(s->name, "none") == 0) {
                none = s->name;
            }
            if (s->value == 0 && zero == nullptr) {
                zero = s->name;
            }
        }
        if (f.sem == SEM_TARGET && f.role != ROLE_JUMP) {
            v = "next";
        } else if (f.sem == SEM_TARGET) {
            v = "L0000";
        } else if (none != nullptr) {
            v = none;
        } else if (zero != nullptr) {
            v = zero;
        } else if (f.sem == SEM_MSG) {
            v = "0x0000";
        }
        t += std::string(" ") + f.name + "=" + v;
    }
    return t;
}

/* A command template at the caret: on a blank line it fills the line, before a line's code it goes above, else below; the first
 * argument's value is selected so typing replaces it. */
void ScriptsTab::insert_command(Context& ctx, const FksOp* op)
{
    insert_pseudo(ctx, template_of(op));
}

void ScriptsTab::insert_pseudo(Context& ctx, const std::string& text)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    sync_sel(*s);
    editor.bind(&s->lines, &s->ed);
    const int ln = std::max(0, std::min(s->ed.caret.line, (int)s->lines.size() - 1));
    const std::string& b = s->lines[(size_t)ln].body;
    const int len = (int)b.size();
    int line = ln;

    if (b.find_first_not_of(" \t") == std::string::npos) {
        editor.replace_range(Pos{ ln, 0 }, Pos{ ln, len }, text);
    } else if (s->ed.caret.col <= sted::indent_of(b)) {
        editor.replace_range(Pos{ ln, 0 }, Pos{ ln, 0 }, text + "\n");
    } else {
        editor.replace_range(Pos{ ln, len }, Pos{ ln, len }, "\n" + text);
        line = ln + 1;
    }
    /* select the first value */
    const std::string& t = s->lines[(size_t)line].body;
    size_t eq = t.find('=');

    if (eq != std::string::npos) {
        size_t e = t.find(' ', eq);

        set_caret_range(*s, Pos{ line, (int)eq + 1 }, Pos{ line, (int)(e == std::string::npos ? t.size() : e) });
    } else {
        set_caret_range(*s, Pos{ line, (int)t.size() }, Pos{ line, (int)t.size() });
    }
    editor.scroll_into_view();
    want_editor_focus = true;
    (void)ctx;
}

void ScriptsTab::jump_to_row(int row, bool remember)
{
    Script* s = current();

    if (s == nullptr || row < 0 || row >= (int)s->lines.size()) {
        return;
    }
    if (remember && s->sel >= 0) {
        back_stack.push_back(s->sel);
    }
    int c = sted::indent_of(s->lines[(size_t)row].body);

    set_caret_range(*s, Pos{ row, c }, Pos{ row, c });
    scroll_to = row;
}

/* ---- completion and the signature hint (the Autocomplete switch) ---------------------------------------------------------------- */

void ScriptsTab::load_autocomplete(Context& ctx)
{
    if (!autocomplete_loaded) {
        autocomplete = ctx.setting("scripts_autocomplete", "1") != "0";
        autocomplete_loaded = true;
    }
}

void ScriptsTab::set_autocomplete(Context& ctx, bool on)
{
    autocomplete = on;
    autocomplete_loaded = true;
    if (!on) {
        editor.close_completion();
    }
    ctx.set_setting("scripts_autocomplete", on ? "1" : "0");
    ctx.log(Level::Info, "Scripts: autocomplete %s", on ? "on" : "off");
}

void ScriptsTab::view_menu(Context& ctx)
{
    load_autocomplete(ctx);
    bool ac = autocomplete;

    if (ImGui::MenuItem("Autocomplete in the script editor", nullptr, &ac)) {
        set_autocomplete(ctx, ac);
    }
}

namespace {

struct Tok {
    size_t start;
    std::string text;
};

/* The words of a line's code before the caret (quotes keep their spaces); a label at the start is left out. `cur` is the word the caret
 * is in (empty when the caret follows a space). */
void tokens_before(const std::string& pre, std::vector<Tok>& out, Tok& cur, bool& had_label)
{
    out.clear();
    had_label = false;
    size_t i = 0;
    bool q = false;
    Tok t{ 0, std::string() };
    bool in = false;

    for (; i < pre.size(); i++) {
        char c = pre[i];

        if (!q && (c == ' ' || c == '\t')) {
            if (in) {
                out.push_back(t);
                in = false;
            }
            continue;
        }
        if (!in) {
            t = Tok{ i, std::string() };
            in = true;
        }
        if (c == '"') {
            q = !q;
        }
        t.text.push_back(c);
    }
    cur = in ? t : Tok{ pre.size(), std::string() };
    if (in) {
        out.push_back(t);
    }
    if (!out.empty()) {
        const std::string& f = out[0].text;

        if (f.size() > 1 && f.back() == ':' && (std::isalpha((unsigned char)f[0]) || f[0] == '_') && (out.size() > 1 || !in || cur.start != out[0].start)) {
            out.erase(out.begin());
            had_label = true;
        }
    }
}

std::string squash(const std::string& s)
{
    std::string o;

    for (char c : s) {
        if (std::isalnum((unsigned char)c)) {
            o.push_back((char)std::tolower((unsigned char)c));
        }
    }
    return o;
}

std::string first_sentence(const char* doc, size_t max = 80)
{
    std::string d = doc != nullptr ? doc : "";
    size_t e = d.find(". ");

    if (e != std::string::npos) {
        d = d.substr(0, e + 1);
    }
    if (d.size() > max) {
        d = d.substr(0, max - 3) + "...";
    }
    return d;
}

struct DirKeys {
    const char* dir;
    const char* keys;
};
const DirKeys dir_keys[] = {
    { ".header", "day_sounds mission start end h08 prices h10" },
    { ".node", "owner unk1 kind facility_a facility_b value unk6 chance shop pad tag reward" },
    { ".reward", "skills" },
    { ".messages", "win lose" },
    { ".place", "tag mode base x z" },
    { ".entry", "hub map tail" },
    { "marker", "mode" },
    { "call", "target" },
};
const char* const directives[] = { ".header", ".node", ".reward", ".messages", ".place", ".entry", ".code", ".org", ".space" };
const char* const pseudo_ops[] = { "marker", "skip", "raw", "call" };

} // namespace

bool ScriptsTab::op_of_line(const std::string& body, std::string& head, size_t& head_end) const
{
    std::vector<Tok> toks;
    Tok cur;
    bool lab = false;
    size_t cs = comment_start(body);

    tokens_before(cs == std::string::npos ? body : body.substr(0, cs), toks, cur, lab);
    if (toks.empty()) {
        return false;
    }
    head = toks[0].text;
    head_end = toks[0].start + toks[0].text.size();
    return true;
}

bool ScriptsTab::ed_complete(const std::vector<Line>& lines, Pos caret, bool explicit_request, int& start_col, std::vector<sted::CompItem>& out)
{
    out.clear();
    if (caret.line < 0 || caret.line >= (int)lines.size()) {
        return false;
    }
    const std::string& body = lines[(size_t)caret.line].body;
    std::string pre = body.substr(0, (size_t)std::min<int>(caret.col, (int)body.size()));

    if (comment_start(pre) != std::string::npos) {
        return false; /* in a comment */
    }
    std::vector<Tok> toks;
    Tok cur;
    bool had_label = false;

    tokens_before(pre, toks, cur, had_label);
    const bool cur_is_head = toks.empty() || (toks.size() == 1 && !cur.text.empty() && toks[0].start == cur.start);
    std::vector<sted::CompItem> starts, contains;
    auto offer = [&](const std::string& label, const std::string& insert, const std::string& detail, int kind, const std::string& prefix, bool by_squash) {
        std::string l = lower(label), p = lower(prefix);
        bool st = false, ct = false;

        if (by_squash) {
            std::string a = squash(label), b = squash(prefix);

            st = a.rfind(b, 0) == 0;
            ct = !st && b.size() >= 2 && a.find(b) != std::string::npos;
        } else {
            st = l.rfind(p, 0) == 0;
            ct = !st && p.size() >= 2 && l.find(p) != std::string::npos;
        }
        if (st || ct) {
            sted::CompItem it;

            it.label = label;
            it.insert = insert;
            it.detail = detail;
            it.kind = kind;
            (st ? starts : contains).push_back(std::move(it));
        }
    };
    if (cur_is_head) {
        const std::string& prefix = cur.text;
        const int indent = sted::indent_of(body);

        start_col = (int)cur.start;
        if (prefix.empty() && !explicit_request) {
            return false;
        }
        if (!had_label && indent == 0 && !explicit_request && (prefix.empty() || prefix[0] != '.')) {
            return false; /* a label is being typed at the start of the line */
        }
        if (prefix.empty() || prefix[0] == '.') {
            for (const char* d : directives) {
                offer(d, d, "directive", 5, prefix, false);
            }
        }
        if (prefix.empty() || prefix[0] != '.') {
            std::vector<const FksOp*> ops;

            for (int i = 0; i < fks_op_count(); i++) {
                ops.push_back(fks_op_at(i));
            }
            std::sort(ops.begin(), ops.end(), [](const FksOp* a, const FksOp* b) { return std::strcmp(a->name, b->name) < 0; });
            for (const FksOp* op : ops) {
                offer(op->name, op->name, first_sentence(op->doc), 0, prefix, false);
            }
            offer("marker", "marker", "block header / mode marker (kind 0x4C)", 0, prefix, false);
            offer("skip", "skip", "section end (kind 0xFF)", 0, prefix, false);
            offer("call", "call", "call a block (target=<label>)", 0, prefix, false);
            offer("raw", "raw", "one record as 32 hex digits", 0, prefix, false);
        }
    } else {
        const std::string head = toks[0].text;
        const FksOp* op = fks_op_by_name(head.c_str());
        size_t eq = std::string::npos;
        bool q = false;

        for (size_t k = 0; k < cur.text.size(); k++) {
            if (cur.text[k] == '"') {
                q = !q;
            } else if (cur.text[k] == '=' && !q) {
                eq = k;
                break;
            }
        }
        if (eq == std::string::npos) {
            /* an argument name */
            const std::string& prefix = cur.text;

            start_col = (int)cur.start;
            if (prefix.empty() && !explicit_request) {
                return false;
            }
            if (!prefix.empty() && (std::isdigit((unsigned char)prefix[0]) || prefix[0] == '-' || prefix[0] == '"')) {
                return false;
            }
            std::set<std::string> used;

            for (size_t k = 1; k < toks.size(); k++) {
                size_t e = toks[k].text.find('=');

                if (e != std::string::npos && toks[k].start != cur.start) {
                    used.insert(lower(toks[k].text.substr(0, e)));
                }
            }
            /* the arguments already written after the caret count too */
            {
                std::vector<Tok> all;
                Tok c2;
                bool l2 = false;
                size_t cs = comment_start(body);

                tokens_before(cs == std::string::npos ? body : body.substr(0, cs), all, c2, l2);
                for (const Tok& t : all) {
                    size_t e = t.text.find('=');

                    if (e != std::string::npos && t.start != cur.start) {
                        used.insert(lower(t.text.substr(0, e)));
                    }
                }
            }
            if (op != nullptr) {
                for (int k = 0; k < op->nf; k++) {
                    if (used.count(lower(op->f[k].name)) == 0) {
                        offer(op->f[k].name, std::string(op->f[k].name) + "=", first_sentence(op->f[k].doc, 70), 1, prefix, false);
                    }
                }
            } else {
                for (const DirKeys& d : dir_keys) {
                    if (lower(head) == d.dir) {
                        std::istringstream in(d.keys);
                        std::string k;

                        while (in >> k) {
                            if (used.count(k) == 0) {
                                offer(k, k + "=", "", 1, prefix, false);
                            }
                        }
                    }
                }
            }
        } else {
            /* a value: the item after the last comma */
            const std::string key = lower(cur.text.substr(0, eq));
            std::string val = cur.text.substr(eq + 1);
            size_t comma = std::string::npos;

            q = false;
            for (size_t k = 0; k < val.size(); k++) {
                if (val[k] == '"') {
                    q = !q;
                } else if (val[k] == ',' && !q) {
                    comma = k;
                }
            }
            std::string prefix = comma == std::string::npos ? val : val.substr(comma + 1);

            start_col = (int)(cur.start + eq + 1 + (comma == std::string::npos ? 0 : comma + 1));
            int sem = -1;
            const FksSym* syms = nullptr;
            bool target = false;

            if (op != nullptr) {
                for (int k = 0; k < op->nf; k++) {
                    if (lower(op->f[k].name) == key) {
                        sem = op->f[k].sem;
                        syms = op->f[k].syms;
                        target = sem == SEM_TARGET;
                    }
                }
                /* give / remove: what `id` names follows the line's mode / kind */
                if (key == "id" && (head == "give" || head == "remove")) {
                    std::string b = lower(body);
                    const char* k = head == "give" ? "mode=" : "kind=";
                    size_t at = b.find(k);
                    std::string v = at == std::string::npos ? std::string() : b.substr(at + 5, b.find(' ', at) == std::string::npos ? std::string::npos : b.find(' ', at) - at - 5);

                    if (head == "give") {
                        sem = v == "monster" || v == "0" ? SEM_MONSTER : v == "skill" || v == "1" ? SEM_SKILL : sem;
                    } else {
                        sem = v == "marshal" || v == "0" ? SEM_MARSHAL : !v.empty() ? SEM_MONSTER : sem;
                    }
                }
            } else {
                std::string h = lower(head);

                if ((h == "call" && key == "target") || (h == ".entry" && (key == "hub" || key == "map"))) {
                    target = true;
                } else if ((h == ".reward" && key == "skills") || (h == ".node" && key == "shop")) {
                    sem = SEM_SKILL;
                }
                static const FksSym owner_syms[] = { { 0, "player" }, { 1, "enemy" }, { 2, "other" }, { 0xFF, "none" }, { 0, nullptr } };
                static const FksSym place_syms[] = { { 0, "base" }, { 1, "map" }, { 0, nullptr } };
                static const FksSym none_syms[] = { { 0xFF, "none" }, { 0, nullptr } };

                if (h == ".node" && key == "owner") {
                    syms = owner_syms;
                } else if (h == ".place" && key == "mode") {
                    syms = place_syms;
                } else if ((h == ".node" && (key == "facility_a" || key == "facility_b")) || (h == ".messages")) {
                    syms = none_syms;
                }
            }
            const bool quoted = !prefix.empty() && prefix[0] == '"';
            std::string bare = quoted ? prefix.substr(1) : prefix;

            if (!bare.empty() && bare.back() == '"') {
                return false; /* a closed name */
            }
            if (target) {
                std::vector<std::pair<int, std::string>> ls;

                for (const auto& kv : labels) {
                    ls.emplace_back(kv.second, kv.first);
                }
                std::sort(ls.begin(), ls.end());
                for (const auto& l : ls) {
                    offer(l.second, l.second, "line " + std::to_string(l.first + 1), 3, prefix, false);
                }
                offer("next", "next", "carry on with the next command", 2, prefix, false);
                offer("return", "return", "return from the block (0xFFFF)", 2, prefix, false);
            }
            for (const FksSym* sy = syms; sy != nullptr && sy->name != nullptr && !quoted; sy++) {
                char d[32];

                std::snprintf(d, sizeof(d), "= %d", sy->value);
                offer(sy->name, sy->name, d, 2, prefix, false);
            }
            /* event group= number=: the cut-scene ids of the Cut-scenes tab (with its new cut-scenes) */
            if (lower(head) == "event" && (key == "group" || key == "number") && ctxp != nullptr && !quoted) {
                Tab* ev = ctxp->find_tab("events");
                std::vector<std::pair<std::string, std::string>> ids;

                if (ev != nullptr) {
                    ev->link_values(*ctxp, "event_ids", ids);
                }
                std::string lb = " " + lower(body);
                size_t gp = lb.find(" group=");
                std::string line_group = gp == std::string::npos ? std::string() : lb.substr(gp + 7, lb.find_first_of(" \t;", gp + 7) - gp - 7);
                std::set<std::string> seen;

                for (const auto& kv : ids) {
                    size_t sl = kv.first.find('/');
                    std::string g = kv.first.substr(0, sl), n = kv.first.substr(sl + 1);

                    if (key == "group" && seen.insert(g).second) {
                        offer(g, g, kv.second, 2, prefix, false);
                    } else if (key == "number" && (line_group.empty() || std::strtoul(line_group.c_str(), nullptr, 0) == std::strtoul(g.c_str(), nullptr, 10))) {
                        offer(n, n, kv.first + " " + kv.second, 2, prefix, false);
                    }
                }
            }
            if ((sem == SEM_MONSTER || sem == SEM_MARSHAL || sem == SEM_SKILL) && names != nullptr && (quoted || !bare.empty() || explicit_request)) {
                int n = sem == SEM_MONSTER ? FKS_MONSTER_TABLE : sem == SEM_MARSHAL ? FKS_MARSHAL_COUNT : FKS_SKILL_COUNT;
                const char* what = sem == SEM_MONSTER ? "monster" : sem == SEM_MARSHAL ? "marshal" : "skill card";
                std::set<std::string> seen;

                for (int id = 0; id < n; id++) {
                    const char* nm = sem == SEM_MONSTER ? fks_monster_name(names, id) : sem == SEM_MARSHAL ? fks_marshal_name(names, id) : fks_skill_name(names, id);
                    char d[48];

                    if (nm == nullptr || nm[0] == '\0' || !seen.insert(nm).second) {
                        continue;
                    }
                    std::snprintf(d, sizeof(d), "%s 0x%02X", what, id);
                    offer(std::string("\"") + nm + "\"", std::string("\"") + nm + "\"", d, 4, bare, true);
                }
            }
        }
    }
    out = std::move(starts);
    out.insert(out.end(), contains.begin(), contains.end());
    if (out.size() > 400) {
        out.resize(400);
    }
    return !out.empty();
}

bool ScriptsTab::ed_signature(const std::vector<Line>& lines, Pos caret, std::string& text, std::string& doc)
{
    if (caret.line < 0 || caret.line >= (int)lines.size()) {
        return false;
    }
    const std::string& body = lines[(size_t)caret.line].body;
    size_t cs = comment_start(body);

    if (cs != std::string::npos && (size_t)caret.col > cs) {
        return false;
    }
    std::string head;
    size_t head_end = 0;

    if (!op_of_line(body, head, head_end)) {
        return false;
    }
    /* only while the command is being written: no selection, the caret in its arguments, on the line edited last */
    {
        Script* s = current();

        if (s == nullptr || s->ed.caret != s->ed.anchor || caret.line != last_caret.line || (size_t)caret.col <= head_end) {
            return false;
        }
    }
    const FksOp* op = fks_op_by_name(head.c_str());
    std::vector<std::string> keys;

    if (op != nullptr) {
        for (int k = 0; k < op->nf; k++) {
            keys.push_back(op->f[k].name);
        }
    } else {
        for (const DirKeys& d : dir_keys) {
            if (lower(head) == d.dir) {
                std::istringstream in(d.keys);
                std::string k;

                while (in >> k) {
                    keys.push_back(k);
                }
            }
        }
        if (keys.empty()) {
            return false;
        }
    }
    /* the argument the caret is in */
    std::vector<Tok> toks;
    Tok cur;
    bool lab = false;
    std::string key;

    tokens_before(body.substr(0, (size_t)std::min<int>(caret.col, (int)body.size())), toks, cur, lab);
    if (!cur.text.empty() && cur.text.find('=') != std::string::npos && (size_t)caret.col > head_end) {
        key = lower(cur.text.substr(0, cur.text.find('=')));
    }
    text = head;
    for (const std::string& k : keys) {
        text += lower(k) == key ? "  [" + k + "=]" : "  " + k + "=";
    }
    doc.clear();
    if (op != nullptr) {
        if (!key.empty()) {
            for (int k = 0; k < op->nf; k++) {
                if (lower(op->f[k].name) == key && op->f[k].doc != nullptr) {
                    doc = std::string(op->f[k].name) + ": " + first_sentence(op->f[k].doc, 120);
                }
            }
        } else {
            doc = first_sentence(op->doc, 120);
        }
    }
    return true;
}

/* ---- actions --------------------------------------------------------------------------------------------------------------- */

void ScriptsTab::build(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    refresh(ctx, true);
    std::string r = s->file + ": " + build_summary;

    if (built_ok) {
        ctx.log(last_warnings ? Level::Warn : Level::Info, "Scripts: built %s", r.c_str());
    } else {
        ctx.log(Level::Error, "Scripts: %s: NOT built", r.c_str());
        for (int k = 0; k < diag.n; k++) {
            if (diag.v[k].level >= 2) {
                ctx.log(Level::Error, "  %s line %d: %s", s->file.c_str(), diag.v[k].line, diag.v[k].text);
            }
        }
    }
}

bool ScriptsTab::add_to_patch(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return false;
    }
    end_edit(ctx, true);
    refresh(ctx, true);
    if (!built_ok) {
        ctx.log(Level::Error, "Scripts: %s has %d error(s): fix them before adding it to the patch", s->file.c_str(), last_errors);
        return false;
    }
    if (!s->modified) {
        ctx.log(Level::Warn, "Scripts: %s is the disc's version; adding it anyway", s->file.c_str());
    }
    if (!ctx.add_pending(s->file, -1, img, FKS_LSC_SIZE, "Scripts tab: " + s->file)) {
        return false;
    }
    {
        std::vector<std::string>& b = built_lines[s->file];
        b.clear();
        for (const Line& l : s->lines) {
            b.push_back(l.body);
        }
    }
    ctx.log(Level::Info, "Scripts: %s added to the patch (Patch tab: write the patched image or an .fkp file)", s->file.c_str());
    return true;
}

int ScriptsTab::script_index(const std::string& disc_path) const
{
    size_t sl = disc_path.find_last_of("/\\");
    std::string f = sl == std::string::npos ? disc_path : disc_path.substr(sl + 1);

    for (size_t i = 0; i < scripts.size(); i++) {
        const std::string& n = scripts[i].file;
        if (n.size() == f.size() && std::equal(n.begin(), n.end(), f.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
            return (int)i;
        }
    }
    return -1;
}

bool ScriptsTab::patch_version(Context&, const std::string& disc_path, int record, uint64_t& version)
{
    int i = record < 0 ? script_index(disc_path) : -1;
    if (i < 0) {
        return false;
    }
    const Script& s = scripts[(size_t)i];
    if (!s.loaded) {
        version = 1;
        return true;
    }
    auto& c = pv_cache[s.file];
    if (c.first != edit_version || c.second == 0) {
        std::string t = text_of(s);
        uint64_t h = 1469598103934665603ull;
        for (unsigned char ch : t) {
            h = (h ^ ch) * 1099511628211ull;
        }
        c = { edit_version, h | 2u };
    }
    version = c.second;
    return true;
}

bool ScriptsTab::patch_rebuild(Context& ctx, const std::string& disc_path, int record)
{
    int i = record < 0 ? script_index(disc_path) : -1;
    if (i < 0) {
        return false;
    }
    int prev = cur;
    if (i != cur) {
        select_script(ctx, i);
    }
    bool ok = add_to_patch(ctx);
    if (prev >= 0 && prev != i) {
        select_script(ctx, prev);
    }
    return ok;
}

std::string ScriptsTab::patch_stale_note(Context&, const std::string& disc_path, int record)
{
    int i = record < 0 ? script_index(disc_path) : -1;
    if (i < 0) {
        return std::string();
    }
    const Script& s = scripts[(size_t)i];
    auto b = built_lines.find(s.file);
    if (b == built_lines.end()) {
        return std::string();
    }
    std::multiset<std::string> was(b->second.begin(), b->second.end()), now;
    int added = 0, gone = 0;
    for (const Line& l : s.lines) {
        auto it = was.find(l.body);
        if (it != was.end()) {
            was.erase(it);
        } else {
            added++;
        }
        now.insert(l.body);
    }
    gone = (int)was.size();
    int n = std::max(added, gone);
    if (n <= 0) {
        return "Scripts has newer changes";
    }
    return "Scripts has " + std::to_string(n) + " newer changed line" + (n == 1 ? "" : "s");
}

void ScriptsTab::save_text(Context& ctx, const std::string& path)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    std::ofstream o(path, std::ios::binary);
    std::string t = text_of(*s);

    if (!o || !o.write(t.data(), (std::streamsize)t.size())) {
        ctx.log(Level::Error, "Scripts: cannot write %s", path.c_str());
        return;
    }
    ctx.log(Level::Info, "Scripts: text of %s saved to %s", s->file.c_str(), path.c_str());
}

void ScriptsTab::save_lsc(Context& ctx, const std::string& path)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    refresh(ctx, true);
    if (!built_ok) {
        ctx.log(Level::Error, "Scripts: %s has %d error(s): not written", s->file.c_str(), last_errors);
        return;
    }
    std::ofstream o(path, std::ios::binary);

    if (!o || !o.write((const char*)img, FKS_LSC_SIZE)) {
        ctx.log(Level::Error, "Scripts: cannot write %s", path.c_str());
        return;
    }
    ctx.log(Level::Info, "Scripts: %s written to %s (%u bytes)", s->file.c_str(), path.c_str(), FKS_LSC_SIZE);
}

bool ScriptsTab::load_text_file(Context& ctx, const std::string& path)
{
    Script* s = current();

    if (s == nullptr) {
        return false;
    }
    std::ifstream in(path, std::ios::binary);

    if (!in) {
        ctx.log(Level::Error, "Scripts: cannot read %s", path.c_str());
        return false;
    }
    std::stringstream ss;

    ss << in.rdbuf();
    end_edit(ctx, false);
    push_undo(*s);
    set_text(*s, ss.str());
    s->sel = -1;
    s->ed = sted::EdState{};
    edit_version++;
    dirty = false;
    refresh(ctx, false);
    scroll_to = 0;
    ctx.log(Level::Info, "Scripts: %s text loaded from %s (%zu lines)", s->file.c_str(), path.c_str(), s->lines.size());
    return true;
}

/* ---- drawing ------------------------------------------------------------------------------------------------------------- */

const char* story_name(char c)
{
    return c == 'y' ? "Yugi" : c == 's' ? "Seto" : "Joey";
}

void ScriptsTab::draw_list(Context& ctx, float width)
{
    ImGui::BeginChild("##scripts_list", ImVec2(width, 0), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Mission scripts");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##sf", "filter (name, text)", list_filter, sizeof(list_filter));
    ImGui::SetNextItemWidth(-1);
    {
        const char* items[] = { "All stories", "Yugi (y)", "Seto (s)", "Joey (j)" };

        ImGui::Combo("##story", &filter_story, items, 4);
    }
    ImGui::Separator();
    std::string f = lower(list_filter);

    if (ImGui::BeginTable("##tbl", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthFixed, 74.0f);
        ImGui::TableSetupColumn("Story", ImGuiTableColumnFlags_WidthFixed, 46.0f);
        ImGui::TableSetupColumn("Map", ImGuiTableColumnFlags_WidthFixed, 34.0f);
        ImGui::TableSetupColumn("Win condition");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < scripts.size(); i++) {
            const Script& s = scripts[i];

            if (filter_story != 0 && s.story != "ysj"[filter_story - 1]) {
                continue;
            }
            if (!f.empty() && lower(s.file).find(f) == std::string::npos && lower(s.desc).find(f) == std::string::npos &&
                lower(story_name(s.story)).find(f) == std::string::npos) {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID((int)i);
            std::string label = s.file + (s.modified ? " *" : "");

            if (ImGui::Selectable(label.c_str(), (int)i == cur, ImGuiSelectableFlags_SpanAllColumns)) {
                select_script(ctx, (int)i);
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(story_name(s.story));
            ImGui::TableNextColumn();
            if (s.stage >= 0) {
                ImGui::Text("%d", s.stage);
            } else {
                ImGui::TextDisabled("-");
            }
            ImGui::TableNextColumn();
            if (s.desc.empty()) {
                ImGui::TextDisabled(s.stage < 0 ? "(story ending)" : "");
            } else {
                ImGui::TextUnformatted(s.desc.c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", s.desc.c_str());
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void ScriptsTab::draw_insert_menu(Context& ctx)
{
    if (ImGui::BeginPopup("##insert")) {
        for (int c = 0; c < CAT_COUNT; c++) {
            if (ImGui::BeginMenu(cat_names[c])) {
                for (int i = 0; i < fks_op_count(); i++) {
                    const FksOp* op = fks_op_at(i);

                    if (category_of(op) != c) {
                        continue;
                    }
                    if (ImGui::MenuItem(op->name)) {
                        insert_command(ctx, op);
                    }
                    if (ImGui::IsItemHovered()) {
                        std::string tip = std::string(op->doc) + "\n\n" + template_of(op);

                        ImGui::SetTooltip("%s", tip.c_str());
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("marker mode=...")) {
            insert_pseudo(ctx, "    marker             mode=40");
        }
        if (ImGui::MenuItem("skip")) {
            insert_pseudo(ctx, "    skip");
        }
        if (ImGui::MenuItem("call target=<label>")) {
            insert_pseudo(ctx, "    call               target=L0000");
        }
        if (ImGui::MenuItem("label")) {
            insert_pseudo(ctx, "NEW_LABEL:");
        }
        if (ImGui::MenuItem("comment")) {
            insert_pseudo(ctx, "    ; ");
        }
        ImGui::EndPopup();
    }
}

void ScriptsTab::draw_toolbar(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    /* puts the next button on this row, or on a new one when it does not fit */
    auto place = [&](const char* label) {
        float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;

        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };

    place("Build");
    if (ImGui::Button("Build")) {
        build(ctx);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Assemble the text and run the full check (including unreachable code)");
    }
    place("Add to patch");
    if (ImGui::Button("Add to patch")) {
        add_to_patch(ctx);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Build, and put the file in the Patch tab's pending list as the replacement of %s", s->file.c_str());
    }
    place("Patch tab");
    if (ImGui::Button("Patch tab")) {
        ctx.select_tab("patch");
    }
    place("Save text...");
    if (ImGui::Button("Save text...")) {
        end_edit(ctx, true);
        ctx.save_file_dialog("scripts_save_txt", "Save the script text", { { "Script text", "txt" }, { "All files", "*" } },
                             ctx.setting("scripts_dir").empty() ? s->file.substr(0, 3) + ".txt" : ctx.setting("scripts_dir") + "/" + s->file.substr(0, 3) + ".txt",
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("scripts_dir", folder_of(p));
                                 save_text(c, p);
                             });
    }
    place("Save .lsc...");
    if (ImGui::Button("Save .lsc...")) {
        end_edit(ctx, true);
        ctx.save_file_dialog("scripts_save_lsc", "Save the built script", { { "Mission script", "lsc" }, { "All files", "*" } },
                             ctx.setting("scripts_dir").empty() ? s->file : ctx.setting("scripts_dir") + "/" + s->file, [this](Context& c, const std::string& p) {
                                 c.set_setting("scripts_dir", folder_of(p));
                                 save_lsc(c, p);
                             });
    }
    place("Open text...");
    if (ImGui::Button("Open text...")) {
        end_edit(ctx, true);
        ctx.open_file_dialog("scripts_open_txt", "Load script text into this script", { { "Script text", "txt" }, { "All files", "*" } }, ctx.setting("scripts_dir"),
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("scripts_dir", folder_of(p));
                                 load_text_file(c, p);
                             });
    }
    place("Revert");
    if (ImGui::Button("Revert")) {
        revert(ctx);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Back to the disc's version of %s (Undo brings the edits back)", s->file.c_str());
    }
    place("Undo");
    ImGui::BeginDisabled(s->undo.empty());
    if (ImGui::Button("Undo")) {
        do_undo(ctx, false);
    }
    ImGui::EndDisabled();
    place("Redo");
    ImGui::BeginDisabled(s->redo.empty());
    if (ImGui::Button("Redo")) {
        do_undo(ctx, true);
    }
    ImGui::EndDisabled();
    place("Insert command...");
    if (ImGui::Button("Insert command...")) {
        ImGui::OpenPopup("##insert");
    }
    draw_insert_menu(ctx);
    place("Find (Ctrl+F)");
    if (ImGui::Button("Find (Ctrl+F)")) {
        open_find_bar(false);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Search this script (text, or bytes in the Bytes view). Enter / F3 next, Shift+Enter / Shift+F3 previous, Esc closes;\n"
                          "Ctrl+G goes to an offset");
    }
    place("Look up names...");
    if (ImGui::Button("Look up names...")) {
        open_finder = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Look up message texts, monsters, marshals and skill cards of the game by text or id (not only those in this script)");
    }
    place("Changes...");
    if (ImGui::Button("Changes...")) {
        open_diff = true;
    }
    editor.bind(&s->lines, &s->ed);
    place("Line below");
    if (ImGui::Button("Line below")) {
        editor.insert_line_below(false);
        want_editor_focus = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A new line below the caret's line (Ctrl+Enter; Ctrl+Shift+Enter above)");
    }
    place("Duplicate");
    if (ImGui::Button("Duplicate")) {
        editor.duplicate_lines();
        want_editor_focus = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Duplicate the caret's line or the selected lines (Ctrl+D)");
    }
    place("Delete line");
    if (ImGui::Button("Delete line")) {
        editor.delete_lines();
        want_editor_focus = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Delete the caret's line or the selected lines (Ctrl+Shift+K)");
    }
    place("Back");
    ImGui::BeginDisabled(back_stack.empty());
    if (ImGui::Button("Back")) {
        int r = back_stack.back();

        back_stack.pop_back();
        jump_to_row(r, false);
    }
    ImGui::EndDisabled();
    place("original bytes");
    if (ImGui::Checkbox("original bytes", &show_raw)) {
        for (Line& l : s->lines) {
            l.seg_version = -1;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Show the bytes of each command that the game ignores (the ';~' comments)");
    }
    place("changes");
    ImGui::Checkbox("changes", &show_diff);
    place("unreachable code");
    if (ImGui::Checkbox("unreachable code", &strict)) {
        refresh(ctx, false);
    }
    place("Autocomplete");
    bool ac = autocomplete;

    if (ImGui::Checkbox("Autocomplete", &ac)) {
        set_autocomplete(ctx, ac);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Suggest command names, argument names, labels and the game's names while typing (Ctrl+Space asks),\n"
                          "show the arguments of the command on the caret's line and close quotes. Off: no popup, Enter and Tab only edit.");
    }
}

void ScriptsTab::draw_editor(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    sync_sel(*s);
    editor.bind(&s->lines, &s->ed);
    if (want_editor_focus) {
        editor.focus();
        want_editor_focus = false;
    }
    sted::EdView v;

    v.show_diff = show_diff;
    v.autocomplete = autocomplete;
    ImGui::BeginGroup(); /* the editor and its status line (the Both view puts the bytes beside this group) */
    const float status_h = ImGui::GetTextLineHeightWithSpacing();

    editor.draw("##editor", ImVec2(width, std::max(80.0f, height - status_h)), v, [&](float rh) {
        if (ImGui::IsWindowFocused()) {
            find_pane = 0; /* Find searches the pane that was used last */
        }
        if (scroll_to >= 0) {
            float y = (float)scroll_to * rh;
            float top = ImGui::GetScrollY(), vh = ImGui::GetWindowHeight();

            if (y < top || y + rh > top + vh - rh) { /* off screen: bring it to a third from the top */
                ImGui::SetScrollY(std::max(0.0f, y - height * 0.35f));
            }
            scroll_to = -1;
            text_sync_quiet = 3;
        } else if (test_scroll_text >= 0) {
            ImGui::SetScrollY((float)test_scroll_text * rh);
            test_scroll_text = -1;
        } else if (text_follow_line >= 0) {
            /* Both view: the bytes were scrolled, the text follows (that line at the top) */
            ImGui::SetScrollY((float)text_follow_line * rh);
            text_follow_line = -1;
            text_sync_quiet = 3;
        }
        if (view_mode == VIEW_BOTH && sync_scroll) {
            float sy = ImGui::GetScrollY();

            if (text_sync_quiet > 0) {
                text_sync_quiet--;
            } else if (sy != text_scroll_prev && text_scroll_prev >= 0 && s->lines.size() == line_range.size()) {
                /* the user scrolled the text: the bytes of the first line at the top that made bytes go to the top of the Bytes view */
                for (size_t i = (size_t)std::max(0.0f, sy / rh); i < line_range.size(); i++) {
                    if (line_range[i].second > 0) {
                        bytes_follow_row = line_range[i].first / 16;
                        break;
                    }
                }
            }
            text_scroll_prev = sy;
        }
        text_top = (int)(ImGui::GetScrollY() / rh + 0.5f);
    });
    sync_sel(*s);
    /* the status line: caret, selection, check state */
    {
        Pos c = s->ed.caret;
        char b[200];
        std::string sel = editor.selected_text();
        int nl = (int)std::count(sel.begin(), sel.end(), '\n');

        if (sel.empty()) {
            std::snprintf(b, sizeof(b), "Ln %d, Col %d", c.line + 1, c.col + 1);
        } else {
            std::snprintf(b, sizeof(b), "Ln %d, Col %d (%zu selected%s)", c.line + 1, c.col + 1, sel.size(),
                          nl > 0 ? (", " + std::to_string(nl + 1) + " lines").c_str() : "");
        }
        ImGui::TextDisabled("%s", b);
        ImGui::SameLine(0, 18.0f);
        ImGui::TextDisabled("%s", dirty ? "checking..." : "");
    }
    ImGui::EndGroup();
    if (!pending_jump.empty()) {
        std::string lab = pending_jump;

        pending_jump.clear();
        flush(ctx);
        auto it = labels.find(lab);

        if (it != labels.end()) {
            jump_to_row(it->second, true);
        }
    }
}

void ScriptsTab::draw_diagnostics(Context& ctx, float height)
{
    Script* s = current();

    ImGui::BeginChild("##diag", ImVec2(0, height), ImGuiChildFlags_Borders);
    ImGui::Text("Check: %s", build_summary.c_str());
    ImGui::SameLine();
    ImGui::Checkbox("errors", &show_err);
    ImGui::SameLine();
    ImGui::Checkbox("warnings", &show_warn);
    ImGui::SameLine();
    ImGui::Checkbox("notes", &show_info);
    if (ImGui::BeginTable("##dtbl", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 52.0f);
        ImGui::TableSetupColumn("Line", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableSetupColumn("Message");
        std::vector<int> order;

        for (int k = 0; k < diag.n; k++) {
            int lv = diag.v[k].level;

            if ((lv >= 2 && show_err) || (lv == 1 && show_warn) || (lv == 0 && show_info)) {
                order.push_back(k);
            }
        }
        std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
            int la = diag.v[a].line > 0 ? diag.v[a].line : 1 << 30, lb = diag.v[b].line > 0 ? diag.v[b].line : 1 << 30;

            return la < lb;
        });
        for (int k : order) {
            const FksMsg& m = diag.v[k];

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(k);
            ImGui::PushStyleColor(ImGuiCol_Text, m.level >= 2 ? IM_COL32(240, 100, 100, 255) : m.level == 1 ? IM_COL32(235, 205, 80, 255) : IM_COL32(150, 160, 175, 255));
            bool pick = ImGui::Selectable(m.level >= 2 ? "error" : m.level == 1 ? "warning" : "note", false, ImGuiSelectableFlags_SpanAllColumns);

            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            if (m.line > 0) {
                ImGui::Text("%d", m.line);
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(m.text);
            if (pick && m.line > 0 && s != nullptr) {
                end_edit(ctx, true);
                jump_to_row(m.line - 1, true);
                want_editor_focus = true;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

const std::string& ScriptsTab::message_text(int id)
{
    static const std::string none;

    if (names == nullptr || id < 0 || id >= FKS_TEXT_MESSAGES) {
        return none;
    }
    if (msg_cache.empty()) {
        msg_cache.resize(FKS_TEXT_MESSAGES);
        for (int k = 0; k < FKS_TEXT_MESSAGES; k++) {
            char t[400];

            if (fks_msg_text(names, k, t, sizeof(t))) {
                std::string m = t;
                size_t at;

                while ((at = m.find("[100]")) != std::string::npos) {
                    m.replace(at, 5, " / ");
                }
                msg_cache[(size_t)k] = m;
            }
        }
    }
    return msg_cache[(size_t)id];
}

/* A message id from the lookup: into the msg= of the caret's line when it has one, else at the caret. */
void ScriptsTab::use_message_id(Context& ctx, const std::string& id)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    sync_sel(*s);
    editor.bind(&s->lines, &s->ed);
    const int ln = s->ed.caret.line;
    const std::string& b = s->lines[(size_t)ln].body;
    size_t cs = comment_start(b);
    size_t at = b.find("msg=");

    if (at != std::string::npos && (cs == std::string::npos || at < cs)) {
        size_t e = at + 4;

        while (e < b.size() && b[e] != ' ' && b[e] != ';') {
            e++;
        }
        editor.replace_range(Pos{ ln, (int)at + 4 }, Pos{ ln, (int)e }, id);
    } else {
        editor.replace_range(editor.sel_min(), editor.sel_max(), id);
    }
    flush(ctx);
    ctx.log(Level::Info, "Scripts: message id %s written into line %d", id.c_str(), ln + 1);
}

void ScriptsTab::draw_finder(Context& ctx)
{
    if (open_finder) {
        ImGui::OpenPopup("Find a message, monster, marshal or skill card");
        open_finder = false;
    }
    ImGui::SetNextWindowSize(ImVec2(760, 460), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Find a message, monster, marshal or skill card", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    Script* s = current();
    const char* tabs[] = { "Messages", "Monsters", "Marshals", "Skill cards" };

    for (int t = 0; t < 4; t++) {
        if (t > 0) {
            ImGui::SameLine();
        }
        if (ImGui::RadioButton(tabs[t], find_tab == t)) {
            find_tab = t;
        }
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ft", "search text or number (0x.. or decimal)", find_text, sizeof(find_text));
    std::string f = lower(find_text);
    long num = -1;

    if (is_number(find_text)) {
        num = std::strtol(find_text, nullptr, 0);
    }
    int count = find_tab == 0 ? FKS_TEXT_MESSAGES : find_tab == 1 ? FKS_MONSTER_TABLE : find_tab == 2 ? FKS_MARSHAL_COUNT : FKS_SKILL_COUNT;

    if (names == nullptr) {
        ImGui::TextUnformatted("The text bank is not available.");
    } else if (ImGui::BeginTable("##ftbl", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp, ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 2))) {
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Text");
        int shown = 0;

        for (int id = 0; id < count && shown < 400; id++) {
            std::string text = find_tab == 0 ? message_text(id)
                               : find_tab == 1 ? std::string(fks_monster_name(names, id))
                               : find_tab == 2 ? std::string(fks_marshal_name(names, id))
                                               : std::string(fks_skill_name(names, id));

            if (!f.empty() && num < 0 && lower(text).find(f) == std::string::npos) {
                continue;
            }
            if (num >= 0 && id != num) {
                continue;
            }
            shown++;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(id);
            char ids[16];

            std::snprintf(ids, sizeof(ids), "0x%04X", id);
            if (ImGui::Selectable(ids, false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(0) && s != nullptr) {
                /* double click: write it into the selected line (msg= for messages) or copy it */
                if (find_tab == 0) {
                    use_message_id(ctx, ids);
                }
                if (!ctx.testing()) {
                    ImGui::SetClipboardText(ids);
                }
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Double-click a row: a message id goes into the msg= of the caret's line (or at the caret) and onto the clipboard. Monsters, marshals and");
    ImGui::TextDisabled("skill cards can also be written as their name in quotes, for example id=\"Silver Fang\".");
    if (ImGui::Button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ScriptsTab::draw_diff_popup(Context&)
{
    Script* s = current();

    if (open_diff) {
        ImGui::OpenPopup("Changes against the disc's version");
        open_diff = false;
    }
    ImGui::SetNextWindowSize(ImVec2(820, 460), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes against the disc's version", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    if (s != nullptr) {
        ImGui::Text("%s: %d line(s) added or changed, %zu line(s) of the disc's version gone or changed (comments and spacing are ignored)", s->file.c_str(),
                    changed_lines, removed_lines.size());
        ImGui::BeginChild("##difftext", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
        for (const std::string& r : removed_lines) {
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.45f, 1), "- %s", r.c_str());
        }
        for (size_t i = 0; i < s->lines.size(); i++) {
            if (s->lines[i].diff) {
                ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1), "+ %zu: %s", i + 1, normalized(s->lines[i].body).c_str());
            }
        }
        ImGui::EndChild();
    }
    if (ImGui::Button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ---- the Bytes view: drawing ---------------------------------------------------------------------------------------------- */

void ScriptsTab::draw_view_bar(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    /* the next item on this row, or on a new one when it does not fit (as the toolbar) */
    auto place = [&](float w) {
        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };
    auto button_w = [](const char* label) { return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f; };
    auto radio_w = [](const char* label) { return ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x; };

    ImGui::AlignTextToFramePadding();
    place(ImGui::CalcTextSize("View:").x);
    ImGui::TextUnformatted("View:");
    place(radio_w("Text"));
    ImGui::RadioButton("Text", &view_mode, VIEW_TEXT);
    place(radio_w("Bytes"));
    ImGui::RadioButton("Bytes", &view_mode, VIEW_BYTES);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The file as a hex editor shows it: 16 bytes per row (one command slot per row), offsets and bytes in hex");
    }
    place(radio_w("Both"));
    ImGui::RadioButton("Both", &view_mode, VIEW_BOTH);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Text and bytes side by side: selecting a line selects its bytes and the other way round");
    }
    if (view_mode == VIEW_TEXT) {
        return;
    }
    if (view_mode == VIEW_BOTH) {
        place(radio_w("follow scrolling"));
        ImGui::Checkbox("follow scrolling", &sync_scroll);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Scrolling one side scrolls the other to the same place");
        }
    }
    place(ImGui::CalcTextSize("Offsets:").x + 12.0f);
    ImGui::Dummy(ImVec2(8.0f, 0));
    ImGui::SameLine(0, 4.0f);
    ImGui::TextUnformatted("Offsets:");
    int om = iso_offsets ? 1 : 0;

    place(radio_w("in the file"));
    if (ImGui::RadioButton("in the file", &om, 0)) {
        iso_offsets = false;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Offsets in %s, as a hex editor shows the file extracted from the disc", s->file.c_str());
    }
    place(radio_w("in the disc image"));
    ImGui::BeginDisabled(s->iso_off < 0);
    if (ImGui::RadioButton("in the disc image", &om, 1)) {
        iso_offsets = true;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Offsets in the opened disc image (%s starts at 0x%08llX), as a hex editor shows the whole image", s->file.c_str(),
                          (unsigned long long)s->iso_off);
    }
    ImGui::BeginDisabled(sel_a < 0);
    place(button_w("Copy as hex"));
    if (ImGui::Button("Copy as hex")) {
        copy_text(ctx, "the selected bytes", selection_hex());
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Copy the selected bytes as hex (\"1B 11 11\"). Click a byte to select its line, Shift+click to select a range");
    }
    place(button_w("Copy offset"));
    if (ImGui::Button("Copy offset")) {
        copy_text(ctx, "the offset", offset_text(sel_a));
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Copy the offset of the first selected byte (%s)", iso_offsets ? "in the disc image" : "in the file");
    }
    ImGui::EndDisabled();
    place(button_w("Changes as bytes..."));
    if (ImGui::Button("Changes as bytes...")) {
        open_bytediff = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Every byte the edits change, with the offset in the file and in the disc image, old and new value and what it means");
    }
    place(button_w("Export listing..."));
    if (ImGui::Button("Export listing...")) {
        export_text(ctx, "the byte listing", s->file.substr(0, s->file.size() - 4) + "_bytes.txt",
                    [this]() { return current() != nullptr ? listing_text(*current()) : std::string(); });
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Write the whole script as an annotated hex listing (.txt) for people without the toolkit:\noffset, bytes and the meaning of every slot and header field");
    }
    place(button_w("Export changes..."));
    if (ImGui::Button("Export changes...")) {
        export_text(ctx, "the byte changes", s->file.substr(0, s->file.size() - 4) + "_byte_changes.txt",
                    [this]() { return current() != nullptr ? changes_text(*current()) : std::string(); });
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Write the byte changes against the disc's file as a .txt");
    }
}

void ScriptsTab::draw_legend()
{
    struct Item {
        ImU32 bg, tx;
        const char* name;
        const char* tip;
    };
    static const Item items[] = {
        { BG_HEADER_A, TX_BYTE, "header field", "the header (0x000-0x12F): mission settings, bases, reward cards, briefing, placements, entry points" },
        { BG_KIND, TX_BYTE, "kind", "byte +0 of a slot: 00 command, 4C marker, FF section end" },
        { BG_OPCODE, TX_BYTE, "opcode", "byte +1 of a command: which command it is" },
        { BG_ARG_A, TX_BYTE, "argument", "a value the command reads (16-bit values: high byte first)" },
        { 0, TX_UNUSED, "not read", "bytes the game ignores (the original files carry leftovers there)" },
        { 0, TX_EMPTY, "empty slot", "a slot of 16 zero bytes" },
        { BG_UNKNOWN, TX_BYTE, "unknown", "a record that is no known command" },
        { 0, TX_CHANGED, "changed", "differs from the disc's file (underlined)" },
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetTextLineHeight();

    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]) + 1; i++) {
        const bool help = i == sizeof(items) / sizeof(items[0]);
        const float w = ImGui::CalcTextSize("00").x + 4.0f;
        const float need = help ? ImGui::CalcTextSize("(?)").x : w + 4.0f + ImGui::CalcTextSize(items[i].name).x;

        /* wraps like the toolbar */
        if (i > 0 && ImGui::GetItemRectMax().x + 14.0f + need < right) {
            ImGui::SameLine(0, 14.0f);
        }
        if (help) {
            break;
        }
        ImVec2 p = ImGui::GetCursorScreenPos();

        if (items[i].bg != 0) {
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), items[i].bg);
        }
        dl->AddText(ImVec2(p.x + 2.0f, p.y), items[i].tx, "1B");
        if (items[i].tx == TX_CHANGED) {
            dl->AddLine(ImVec2(p.x + 1.0f, p.y + h), ImVec2(p.x + w - 1.0f, p.y + h), LN_CHANGED, 2.0f);
        }
        ImGui::Dummy(ImVec2(w, h));
        ImGui::SameLine(0, 4.0f);
        ImGui::TextUnformatted(items[i].name);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", items[i].tip);
        }
    }

    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("One row = 16 bytes; from 0x130 on, every row is one command slot (slot N at 0x130 + N * 0x10).\n"
                          "Lines between rows mark where a command starts. Hover a byte for its meaning; click it to select its line in the\n"
                          "text; Shift+click selects a range. The numbers are those a hex editor (HxD) shows: hexadecimal, 0-based.");
    }
}

void ScriptsTab::draw_bytes(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr || !bmap || view.size() != FKS_LSC_SIZE) {
        return;
    }
    const float top_y = ImGui::GetCursorScreenPos().y;

    /* the selection follows the text's selected line */
    if (synced_sel != s->sel) {
        synced_sel = s->sel;
        select_bytes_of_line(s->sel, true);
    }
    if (!view_built) {
        ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.45f, 1), "The text does not assemble: these are the disc's bytes, and lines are not linked to them.");
    } else if (bdiff.bytes > 0) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1), "The bytes of the build: %d byte(s) differ from the disc's file (marked).", bdiff.bytes);
    } else {
        ImGui::TextDisabled("The bytes of the build (the same as the disc's file).");
    }
    draw_legend();

    const float cw = ImGui::CalcTextSize("0").x;
    const float rh = ImGui::GetTextLineHeightWithSpacing() + 1.0f;
    const float x_off = 4.0f;
    const float x_hex = x_off + cw * 10.0f;
    const float cell = cw * 3.0f;
    const float x_asc = x_hex + cell * 16.0f + cw;
    const float x_dec = x_asc + cw * 17.0f + cw;
    const float content_w = x_dec + cw * 90.0f;
    ImDrawList* dl = nullptr;

    /* column header (HxD: "Offset(h) 00 01 ...") */
    {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* d = ImGui::GetWindowDrawList();
        char b[8];
        float vis_w = width > 0 ? width : ImGui::GetContentRegionAvail().x;

        d->PushClipRect(p, ImVec2(p.x + vis_w, p.y + ImGui::GetTextLineHeight()), true);
        p.x += ImGui::GetStyle().WindowPadding.x - bytes_scroll_x; /* line up with the rows inside the child window */
        d->AddText(ImVec2(p.x + x_off, p.y), IM_COL32(150, 150, 165, 255), "Offset(h)");
        for (int k = 0; k < 16; k++) {
            std::snprintf(b, sizeof(b), "%02X", k);
            d->AddText(ImVec2(p.x + x_hex + cell * (float)k, p.y), IM_COL32(150, 150, 165, 255), b);
        }
        d->AddText(ImVec2(p.x + x_asc, p.y), IM_COL32(150, 150, 165, 255), "ASCII");
        d->AddText(ImVec2(p.x + x_dec, p.y), IM_COL32(150, 150, 165, 255), "Decoded");
        d->PopClipRect();
        ImGui::Dummy(ImVec2(std::min(content_w, vis_w), ImGui::GetTextLineHeight()));
    }
    ImGui::BeginChild("##bytes", ImVec2(width, std::max(80.0f, height - (ImGui::GetCursorScreenPos().y - top_y))), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    if (ImGui::IsWindowFocused()) {
        find_pane = 1;
    }
    dl = ImGui::GetWindowDrawList();
    const int rows = (int)FKS_LSC_SIZE / 16;
    const float view_h = ImGui::GetWindowHeight();

    if (byte_scroll_row >= 0) {
        float y = (float)byte_scroll_row * rh;
        float top = ImGui::GetScrollY();

        if (y < top || y + rh > top + view_h - rh) {
            ImGui::SetScrollY(std::max(0.0f, y - view_h * 0.35f));
            bytes_sync_quiet = 3;
        }
        byte_scroll_row = -1;
    } else if (test_scroll_bytes >= 0) {
        ImGui::SetScrollY((float)test_scroll_bytes * rh);
        test_scroll_bytes = -1;
    } else if (bytes_follow_row >= 0) {
        ImGui::SetScrollY((float)bytes_follow_row * rh);
        bytes_follow_row = -1;
        bytes_sync_quiet = 3;
    }
    if (view_mode == VIEW_BOTH && sync_scroll) {
        float sy = ImGui::GetScrollY();

        if (bytes_sync_quiet > 0) {
            bytes_sync_quiet--;
        } else if (sy != bytes_scroll_prev && bytes_scroll_prev >= 0 && byte_line.size() == FKS_LSC_SIZE) {
            /* the user scrolled the bytes: the text follows with the line of the first row at the top that a line made */
            for (int o = std::max(0, (int)(sy / rh)) * 16; o < (int)FKS_LSC_SIZE; o++) {
                if (byte_line[(size_t)o] >= 0) {
                    text_follow_line = byte_line[(size_t)o];
                    break;
                }
            }
        }
        bytes_scroll_prev = sy;
        bytes_top = (int)(sy / rh + 0.5f);
    }
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 mouse = ImGui::GetMousePos();
    bool hovered_win = ImGui::IsWindowHovered();
    int hot = -1;

    ImGuiListClipper clip;
    clip.Begin(rows, rh);
    while (clip.Step()) {
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            const unsigned row = (unsigned)r * 16u;
            ImVec2 p(origin.x, origin.y + (float)r * rh);
            char b[32];

            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(content_w, rh));
            /* slot boundaries: a line over every row where a record starts; brighter at the header's end */
            if (row >= FKS_CMD_BASE) {
                const FksUnit& u0 = bmap->unit[bmap->of[row]];
                bool starts = u0.slot == (int)((row - FKS_CMD_BASE) / 16);

                if (starts) {
                    dl->AddLine(ImVec2(p.x + x_hex - 2.0f, p.y), ImVec2(p.x + x_asc - cw * 0.5f, p.y),
                                row == FKS_CMD_BASE ? IM_COL32(220, 220, 235, 200) : IM_COL32(95, 95, 110, 200));
                }
            }
            std::snprintf(b, sizeof(b), "%08llX", (unsigned long long)(row + (iso_offsets && s->iso_off >= 0 ? s->iso_off : 0)));
            dl->AddText(ImVec2(p.x + x_off, p.y), IM_COL32(140, 140, 155, 255), b);
            for (int k = 0; k < 16; k++) {
                const unsigned o = row + (unsigned)k;
                const FksUnit& u = bmap->unit[bmap->of[o]];
                ImVec2 c0(p.x + x_hex + cell * (float)k - cw * 0.5f, p.y);
                ImVec2 c1(c0.x + cell, p.y + rh - 1.0f);
                ImU32 bg = 0, tx = TX_BYTE;

                switch (u.role) {
                case FKS_BYTE_HEADER:
                    bg = (u.part & 1) ? BG_HEADER_B : BG_HEADER_A;
                    break;
                case FKS_BYTE_KIND:
                    bg = BG_KIND;
                    break;
                case FKS_BYTE_OPCODE:
                    bg = view[(size_t)u.start - 1] == 0 ? BG_OPCODE : BG_KIND; /* a marker's or section end's second byte: part of the kind */
                    break;
                case FKS_BYTE_ARG:
                    bg = (u.part & 1) ? BG_ARG_B : BG_ARG_A;
                    break;
                case FKS_BYTE_UNUSED:
                    tx = TX_UNUSED;
                    break;
                case FKS_BYTE_EMPTY:
                    tx = TX_EMPTY;
                    break;
                default:
                    bg = BG_UNKNOWN;
                    break;
                }
                /* a field spanning several cells is one block: a gap only where a field starts or ends */
                if (bg != 0) {
                    float l = o == u.start ? 1.5f : 0.0f, rr = o + 1 == (unsigned)u.start + u.len ? 1.5f : 0.0f;

                    dl->AddRectFilled(ImVec2(c0.x + l, c0.y), ImVec2(c1.x - rr, c1.y), bg);
                }
                bool changed = view_built && s->orig.size() == FKS_LSC_SIZE && s->orig[o] != view[o];

                if (changed) {
                    tx = TX_CHANGED;
                    dl->AddLine(ImVec2(c0.x + 2.0f, c1.y - 1.0f), ImVec2(c1.x - 2.0f, c1.y - 1.0f), LN_CHANGED, 2.0f);
                }
                const uint8_t hit = find_open && find_hits_pane == 1 && byte_hit.size() == FKS_LSC_SIZE ? byte_hit[o] : 0;

                if (hit != 0) {
                    dl->AddRectFilled(c0, c1, hit == 2 ? COL_HIT_CUR : COL_HIT);
                }
                if ((int)o >= sel_a && (int)o <= sel_b) {
                    dl->AddRectFilled(c0, c1, BG_SELECT);
                }
                std::snprintf(b, sizeof(b), "%02X", view[o]);
                dl->AddText(ImVec2(c0.x + cw * 0.5f, p.y), tx, b);
                /* ASCII */
                char ch[2] = { (char)(view[o] >= 0x20 && view[o] < 0x7F ? view[o] : '.'), 0 };
                ImVec2 a0(p.x + x_asc + cw * (float)k, p.y);

                if (hit != 0) {
                    dl->AddRectFilled(a0, ImVec2(a0.x + cw, p.y + rh - 1.0f), hit == 2 ? COL_HIT_CUR : COL_HIT);
                }
                if ((int)o >= sel_a && (int)o <= sel_b) {
                    dl->AddRectFilled(a0, ImVec2(a0.x + cw, p.y + rh - 1.0f), BG_SELECT);
                }
                dl->AddText(a0, changed ? TX_CHANGED : (u.role == FKS_BYTE_EMPTY || u.role == FKS_BYTE_UNUSED ? TX_UNUSED : IM_COL32(190, 190, 200, 255)), ch);
                if (hovered_win && mouse.y >= p.y && mouse.y < p.y + rh &&
                    ((mouse.x >= c0.x && mouse.x < c1.x) || (mouse.x >= a0.x && mouse.x < a0.x + cw))) {
                    hot = (int)o;
                }
            }
            /* the selection's outline */
            if (sel_a >= 0 && (int)row <= sel_b && (int)row + 15 >= sel_a) {
                int a = std::max(sel_a, (int)row) - (int)row, e = std::min(sel_b, (int)row + 15) - (int)row;

                dl->AddRect(ImVec2(p.x + x_hex + cell * (float)a - cw * 0.5f, p.y), ImVec2(p.x + x_hex + cell * (float)(e + 1) - cw * 0.5f, p.y + rh - 1.0f),
                            LN_SELECT);
            }
            /* decoded column */
            {
                FksBuf t = {};
                ImU32 col = IM_COL32(170, 200, 170, 255);

                if (row < FKS_CMD_BASE) {
                    int last = -1;

                    fks_buf_puts(&t, "header:");
                    for (unsigned k = row; k < row + 16; k++) {
                        int g = bmap->unit[bmap->of[k]].group;

                        if (g != last) {
                            fks_buf_puts(&t, last >= 0 ? ", " : " ");
                            if (g == 0) {
                                fks_buf_puts(&t, "mission settings");
                            } else if (g <= 8) {
                                fks_buf_printf(&t, "base %d", g - 1);
                            } else if (g == 9) {
                                fks_buf_puts(&t, "reward cards");
                            } else if (g == 10) {
                                fks_buf_puts(&t, "briefing messages");
                            } else if (g <= 26) {
                                fks_buf_printf(&t, "placement %d", g - 11);
                            } else {
                                fks_buf_puts(&t, "entry points");
                            }
                            last = g;
                        }
                    }
                    col = IM_COL32(190, 160, 225, 255);
                } else {
                    int slot = (int)((row - FKS_CMD_BASE) / 16);

                    fks_buf_printf(&t, "%4d  ", slot);
                    fks_slot_text(view.data(), bmap.get(), slot, &t);
                    if (bmap->unit[bmap->of[row]].role == FKS_BYTE_EMPTY) {
                        col = TX_EMPTY;
                    }
                }
                if (t.p != nullptr) {
                    dl->AddText(ImVec2(p.x + x_dec, p.y), col, t.p);
                }
                fks_buf_free(&t);
            }
        }
    }
    clip.End();
    /* hover: outline the field, tooltip; click: select the line */
    if (hot >= 0) {
        const FksUnit& u = bmap->unit[bmap->of[hot]];

        for (unsigned o = u.start; o < (unsigned)u.start + u.len; o++) {
            unsigned r = o / 16, k = o % 16;
            ImVec2 c0(origin.x + x_hex + cell * (float)k - cw * 0.5f, origin.y + (float)r * rh);

            dl->AddRect(c0, ImVec2(c0.x + cell, c0.y + rh - 1.0f), IM_COL32(255, 255, 255, 150));
        }
        if (hot != hover_off) {
            hover_off = hot;
            hover_tip = byte_tooltip(hot);
        }
        ImGui::SetTooltip("%s", hover_tip.c_str());
        if (ImGui::IsMouseClicked(0)) {
            click_byte(ctx, hot, ImGui::GetIO().KeyShift);
        }
    }
    bytes_scroll_x = ImGui::GetScrollX();
    ImGui::EndChild();
}

void ScriptsTab::draw_bytediff_popup(Context& ctx)
{
    Script* s = current();

    if (open_bytediff) {
        ImGui::OpenPopup("Changes as bytes");
        open_bytediff = false;
    }
    ImGui::SetNextWindowSize(ImVec2(std::min(1100.0f, ImGui::GetIO().DisplaySize.x * 0.92f), std::min(520.0f, ImGui::GetIO().DisplaySize.y * 0.8f)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes as bytes", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    if (s != nullptr) {
        if (!view_built) {
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.45f, 1), "The text has errors: there is no build to compare.");
        } else {
            ImGui::Text("%s: %d byte(s) differ from the disc's file, in %d row(s). Offsets in hex, 0-based (as in a hex editor).", s->file.c_str(), bdiff.bytes,
                        bdiff.n);
            if (bdiff.moved_count > 0) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1), "%d command(s) moved to another slot (lines inserted or deleted)%s", bdiff.moved_count,
                                   bdiff.moved_by != 0 ? "" : ".");
                if (bdiff.moved_by != 0) {
                    ImGui::SameLine(0, 0);
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1), ": the original slots %d-%d are now %+d slot(s) further on.", bdiff.moved_from, bdiff.moved_to,
                                       bdiff.moved_by);
                }
            }
        }
        if (ImGui::BeginTable("##bdtbl", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp,
                              ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.3f))) {
            ImGui::TableSetupColumn("File offset", ImGuiTableColumnFlags_WidthFixed, 96.0f);
            ImGui::TableSetupColumn("ISO offset", ImGuiTableColumnFlags_WidthFixed, 150.0f);
            ImGui::TableSetupColumn("Old", ImGuiTableColumnFlags_WidthFixed, 150.0f);
            ImGui::TableSetupColumn("New", ImGuiTableColumnFlags_WidthFixed, 150.0f);
            ImGui::TableSetupColumn("Meaning");
            ImGui::TableHeadersRow();
            for (int i = 0; i < bdiff.n; i++) {
                const FksByteChange& c = bdiff.v[i];
                char a[48], b[64];
                std::string oldh, newh;

                for (unsigned k = 0; k < c.len; k++) {
                    char h[4];

                    std::snprintf(h, sizeof(h), k ? " %02X" : "%02X", c.old_b[k]);
                    oldh += h;
                    std::snprintf(h, sizeof(h), k ? " %02X" : "%02X", c.new_b[k]);
                    newh += h;
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(i);
                if (c.len == 1) {
                    std::snprintf(a, sizeof(a), "0x%04X", c.off);
                } else {
                    std::snprintf(a, sizeof(a), "0x%04X-%04X", c.off, c.off + c.len - 1);
                }
                if (ImGui::Selectable(a, false, ImGuiSelectableFlags_SpanAllColumns)) {
                    sel_a = (int)c.off;
                    sel_b = (int)(c.off + c.len - 1);
                    sel_anchor = sel_a;
                    byte_scroll_row = sel_a / 16;
                    if (byte_line.size() == FKS_LSC_SIZE && byte_line[c.off] >= 0) {
                        s->sel = byte_line[c.off];
                        synced_sel = s->sel;
                        scroll_to = s->sel;
                    }
                    if (view_mode == VIEW_TEXT) {
                        view_mode = VIEW_BOTH;
                    }
                }
                ImGui::TableNextColumn();
                if (s->iso_off >= 0) {
                    if (c.len == 1) {
                        std::snprintf(b, sizeof(b), "0x%08llX", (unsigned long long)(s->iso_off + c.off));
                    } else {
                        std::snprintf(b, sizeof(b), "0x%08llX-%08llX", (unsigned long long)(s->iso_off + c.off), (unsigned long long)(s->iso_off + c.off + c.len - 1));
                    }
                    ImGui::TextUnformatted(b);
                }
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(oldh.c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1), "%s", newh.c_str());
                ImGui::TableNextColumn();
                std::string m = c.whole ? std::string(c.what) + ": " + c.old_v + "  ->  " + c.new_v : std::string(c.what) + ": " + c.old_v + " -> " + c.new_v;

                if (c.slot >= 0 && c.was_slot >= 0 && c.was_slot != c.slot) {
                    m += " (the command of the original slot " + std::to_string(c.was_slot) + ")";
                } else if (c.whole && c.was_slot < 0) {
                    m += " (new)";
                }
                ImGui::TextUnformatted(m.c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", m.c_str());
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    if (ImGui::Button("Copy as text")) {
        if (s != nullptr) {
            copy_text(ctx, "the byte changes", changes_text(*s));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Export...")) {
        if (s != nullptr) {
            export_text(ctx, "the byte changes", s->file.substr(0, s->file.size() - 4) + "_byte_changes.txt", [this]() { return current() != nullptr ? changes_text(*current()) : std::string(); });
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ---- Find (Ctrl+F) and Go to offset (Ctrl+G) ------------------------------------------------------------------------------- */

static bool is_word_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '_';
}

void ScriptsTab::find_in(const std::string& hay_in, std::vector<std::pair<size_t, size_t>>& out) const
{
    std::string needle = find_q;

    if (needle.empty()) {
        return;
    }
    std::string hay = find_case ? hay_in : lower(hay_in);

    if (!find_case) {
        needle = lower(needle);
    }
    size_t pos = 0;

    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        bool ok = true;

        if (find_word) {
            ok = (pos == 0 || !is_word_char(hay[pos - 1])) && (pos + needle.size() >= hay.size() || !is_word_char(hay[pos + needle.size()]));
        }
        if (ok) {
            out.emplace_back(pos, needle.size());
            pos += needle.size();
        } else {
            pos++;
        }
    }
}

void ScriptsTab::text_hits_of(Script& s, std::vector<FindHit>& out)
{
    for (size_t i = 0; i < s.lines.size(); i++) {
        Line& l = s.lines[i];
        std::vector<std::pair<size_t, size_t>> m;

        if (l.seg_version != label_version) {
            recolor(l);
        }
        find_in(l.disp, m);
        for (const auto& p : m) {
            FindHit h;

            h.line = (int)i;
            h.col = (int)p.first;
            h.len = (int)p.second;
            out.push_back(h);
        }
    }
}

/* Hex mode: byte values with optional spaces, "??" for any byte. Text mode: what the Decoded column says of a command, what each header
 * field and argument means (as the hover text), and the ASCII column read as one string (a match may run across rows). */
bool ScriptsTab::byte_hits_of(const uint8_t* bytes, const FksByteMap* m, std::vector<FindHit>& out, std::string& err) const
{
    if (find_q[0] == '\0') {
        return true;
    }
    if (find_mode == FIND_BYTES_HEX) {
        std::string d;
        std::vector<int> pat;

        for (const char* c = find_q; *c; c++) {
            if (*c == ' ' || *c == '\t' || *c == ',') {
                continue;
            }
            if (*c == '0' && (c[1] == 'x' || c[1] == 'X') && d.size() % 2 == 0) {
                c++;
                continue;
            }
            d.push_back(*c);
        }
        if (d.size() % 2 != 0) {
            err = "hex: write whole bytes (two digits each, ?? for any byte)";
            return false;
        }
        for (size_t k = 0; k < d.size(); k += 2) {
            if (d[k] == '?' && d[k + 1] == '?') {
                pat.push_back(-1);
            } else if (std::isxdigit((unsigned char)d[k]) && std::isxdigit((unsigned char)d[k + 1])) {
                pat.push_back((int)std::strtol(d.substr(k, 2).c_str(), nullptr, 16));
            } else {
                err = "hex: \"" + d.substr(k, 2) + "\" is not a byte (use 00..FF or ??)";
                return false;
            }
        }
        if (pat.empty()) {
            return true;
        }
        for (size_t o = 0; o + pat.size() <= FKS_LSC_SIZE;) {
            size_t k = 0;

            while (k < pat.size() && (pat[k] < 0 || pat[k] == bytes[o + k])) {
                k++;
            }
            if (k == pat.size()) {
                FindHit h;

                h.off = (int)o;
                h.blen = (int)pat.size();
                out.push_back(h);
                o += pat.size();
            } else {
                o++;
            }
        }
        return true;
    }
    std::vector<std::pair<size_t, size_t>> mm;
    std::vector<uint8_t> slot_hit(FKS_CMD_COUNT, 0);

    /* commands, as the Decoded column shows them: one match per command */
    for (int s = 0; s < (int)FKS_CMD_COUNT; s++) {
        unsigned o = FKS_CMD_BASE + (unsigned)s * FKS_REC;
        const FksUnit& u = m->unit[m->of[o]];

        if (u.slot != s || u.role == FKS_BYTE_EMPTY) {
            continue;
        }
        FksBuf t = {};

        fks_slot_text(bytes, m, s, &t);
        mm.clear();
        find_in(t.p != nullptr ? std::string(t.p, t.n) : std::string(), mm);
        fks_buf_free(&t);
        if (!mm.empty()) {
            unsigned e = o;

            while (e < FKS_LSC_SIZE && e < o + 32 && m->unit[m->of[e]].slot == s) {
                e++;
            }
            FindHit h;

            h.off = (int)o;
            h.blen = (int)(e - o);
            out.push_back(h);
            slot_hit[(size_t)s] = 1;
        }
    }
    /* header fields and arguments with their meaning ("reward card 1 = 0x1B (Monster Reborn)") */
    for (int ui = 0; ui < m->n_units; ui++) {
        const FksUnit& u = m->unit[ui];

        if (u.role != FKS_BYTE_HEADER && u.role != FKS_BYTE_ARG) {
            continue;
        }
        if (u.role == FKS_BYTE_ARG && u.slot >= 0 && slot_hit[(size_t)u.slot]) {
            continue;
        }
        FksBuf lb = {}, vb = {};

        fks_unit_label(bytes, m, ui, &lb);
        fks_unit_value(bytes, m, ui, names, &vb);
        std::string label = lb.p != nullptr ? std::string(lb.p, lb.n) : std::string();

        if (u.role == FKS_BYTE_ARG && label.find(": ") != std::string::npos) {
            label = label.substr(label.find(": ") + 2);
        }
        mm.clear();
        find_in(label + " = " + (vb.p != nullptr ? std::string(vb.p, vb.n) : std::string()), mm);
        fks_buf_free(&lb);
        fks_buf_free(&vb);
        if (!mm.empty()) {
            FindHit h;

            h.off = u.start;
            h.blen = u.len;
            out.push_back(h);
        }
    }
    /* the ASCII column */
    {
        std::string asc(FKS_LSC_SIZE, '.');

        for (size_t o = 0; o < FKS_LSC_SIZE; o++) {
            if (bytes[o] >= 0x20 && bytes[o] < 0x7F) {
                asc[o] = (char)bytes[o];
            }
        }
        mm.clear();
        find_in(asc, mm);
        for (const auto& p : mm) {
            FindHit h;

            h.off = (int)p.first;
            h.blen = (int)p.second;
            out.push_back(h);
        }
    }
    std::sort(out.begin(), out.end(), [](const FindHit& a, const FindHit& b) { return a.off != b.off ? a.off < b.off : a.blen > b.blen; });
    out.erase(std::unique(out.begin(), out.end(), [](const FindHit& a, const FindHit& b) { return a.off == b.off && a.blen == b.blen; }), out.end());
    return true;
}

void ScriptsTab::update_hits()
{
    Script* s = current();
    int pane = find_pane_now();
    char key[256];

    std::snprintf(key, sizeof(key), "%d|%d|%d|%d|%d|%d|%d|%d|%d|", cur, pane, find_mode, find_case ? 1 : 0, find_word ? 1 : 0, label_version, show_raw ? 1 : 0,
                  view_built ? 1 : 0, edit_version);
    std::string k = std::string(key) + find_q;

    if (k == hits_key) {
        return;
    }
    hits_key = k;
    /* after an edit the current match stays where it was; a new query or option starts without one */
    std::snprintf(key, sizeof(key), "%d|%d|%d|%d|%d|", cur, pane, find_mode, find_case ? 1 : 0, find_word ? 1 : 0);
    std::string qk = std::string(key) + find_q;
    int was_line = -1, was_off = -1;

    if (qk != hits_query_key) {
        hits_query_key = qk;
        hit_cur = -1;
    }
    if (hit_cur >= 0 && hit_cur < (int)hits.size()) {
        was_line = hits[(size_t)hit_cur].line;
        was_off = hits[(size_t)hit_cur].off;
    }
    hits.clear();
    find_error.clear();
    find_hits_pane = pane;
    if (s != nullptr) {
        if (pane == 0) {
            text_hits_of(*s, hits);
        } else if (bmap && view.size() == FKS_LSC_SIZE) {
            byte_hits_of(view.data(), bmap.get(), hits, find_error);
        }
    }
    hit_cur = -1;
    if (was_line >= 0 || was_off >= 0) {
        for (size_t i = 0; i < hits.size(); i++) {
            if ((pane == 0 && hits[i].line >= was_line) || (pane == 1 && hits[i].off >= was_off)) {
                hit_cur = (int)i;
                break;
            }
        }
    }
    line_hits.clear();
    byte_hit.assign(FKS_LSC_SIZE, 0);
    for (size_t i = 0; i < hits.size(); i++) {
        if (hits[i].line >= 0) {
            line_hits[hits[i].line].push_back((int)i);
        }
        for (int b = 0; b < hits[i].blen; b++) {
            if (hits[i].off + b < (int)FKS_LSC_SIZE) {
                byte_hit[(size_t)(hits[i].off + b)] = (int)i == hit_cur ? 2 : std::max<uint8_t>(byte_hit[(size_t)(hits[i].off + b)], 1);
            }
        }
    }
}

void ScriptsTab::show_hit(Context& ctx, int i)
{
    Script* s = current();

    if (s == nullptr || i < 0 || i >= (int)hits.size()) {
        return;
    }
    if (hit_cur >= 0 && hit_cur < (int)hits.size() && byte_hit.size() == FKS_LSC_SIZE) {
        for (int b = 0; b < hits[(size_t)hit_cur].blen; b++) {
            byte_hit[(size_t)(hits[(size_t)hit_cur].off + b)] = 1;
        }
    }
    hit_cur = i;
    const FindHit& h = hits[(size_t)i];

    if (h.line >= 0) {
        const int len = (int)s->lines[(size_t)h.line].body.size();

        set_caret_range(*s, Pos{ h.line, std::min(h.col, len) }, Pos{ h.line, std::min(h.col + h.len, len) });
        scroll_to = h.line;
        /* Both: the Bytes view takes the line's bytes (draw_bytes, synced_sel) */
    } else {
        for (int b = 0; b < h.blen && byte_hit.size() == FKS_LSC_SIZE; b++) {
            byte_hit[(size_t)(h.off + b)] = 2;
        }
        sel_a = h.off;
        sel_b = h.off + h.blen - 1;
        sel_anchor = sel_a;
        byte_scroll_row = h.off / 16;
        int line = byte_line.size() == FKS_LSC_SIZE ? byte_line[(size_t)h.off] : -1;

        if (line >= 0) {
            s->sel = line;
            synced_sel = line; /* keep the bytes of the match selected, not the whole line's */
            scroll_to = line;
        }
    }
    (void)ctx;
}

void ScriptsTab::find_step(Context& ctx, int dir)
{
    Script* s = current();

    update_hits();
    find_note.clear();
    if (s == nullptr || hits.empty()) {
        return;
    }
    const int pane = find_hits_pane;
    int n = (int)hits.size(), next = -1;
    /* the text: a match is current while it is the selection (as Find selected it) */
    auto text_span = [&](int i, Pos& a, Pos& b) {
        const FindHit& h = hits[(size_t)i];
        const int len = h.line < (int)s->lines.size() ? (int)s->lines[(size_t)h.line].body.size() : 0;

        a = Pos{ h.line, std::min(h.col, len) };
        b = Pos{ h.line, std::min(h.col + h.len, len) };
    };
    bool at_current = false;

    if (hit_cur >= 0 && hit_cur < n) {
        if (pane == 0) {
            Pos a, b;
            Pos lo = s->ed.caret < s->ed.anchor ? s->ed.caret : s->ed.anchor, hi = s->ed.caret < s->ed.anchor ? s->ed.anchor : s->ed.caret;

            text_span(hit_cur, a, b);
            at_current = a == lo && b == hi;
        } else {
            at_current = hits[(size_t)hit_cur].off == sel_a;
        }
    }
    if (at_current) {
        next = hit_cur + dir;
    } else if (pane == 0) {
        /* from the caret */
        Pos c = s->ed.caret;

        if (dir > 0) {
            for (int i = 0; i < n && next < 0; i++) {
                Pos a, b;

                text_span(i, a, b);
                if (c <= a) {
                    next = i;
                }
            }
            if (next < 0) {
                next = n;
            }
        } else {
            Pos lo = s->ed.caret < s->ed.anchor ? s->ed.caret : s->ed.anchor;

            for (int i = n - 1; i >= 0 && next < 0; i--) {
                Pos a, b;

                text_span(i, a, b);
                if (a < lo) {
                    next = i;
                }
            }
        }
    } else {
        /* from the first selected byte */
        int pos = sel_a;

        if (dir > 0) {
            for (int i = 0; i < n && next < 0; i++) {
                if (hits[(size_t)i].off >= std::max(pos, 0)) {
                    next = i;
                }
            }
            if (next < 0) {
                next = n;
            }
        } else {
            for (int i = n - 1; i >= 0 && next < 0; i--) {
                if (hits[(size_t)i].off <= (pos < 0 ? 1 << 30 : pos)) {
                    next = i;
                }
            }
        }
    }
    if (next >= n) {
        next = 0;
        find_note = "Reached the end: wrapped to the first match";
    } else if (next < 0) {
        next = n - 1;
        find_note = "Reached the start: wrapped to the last match";
    }
    show_hit(ctx, next);
}

/* Go to a line: ":12", "line 12" or "L12" (1-based). */
bool ScriptsTab::goto_line(Context& ctx, const std::string& text)
{
    Script* s = current();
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
        goto_note = "no script";
        return false;
    }
    if (t.empty() || t.find_first_not_of("0123456789") != std::string::npos) {
        goto_note = "Go to: \"" + text + "\" is not a line number (\":12\" or \"line 12\")";
        return false;
    }
    int n = std::atoi(t.c_str());

    if (n < 1 || n > (int)s->lines.size()) {
        goto_note = "Go to: line " + t + " is outside the text (1-" + std::to_string(s->lines.size()) + ")";
        return false;
    }
    goto_bad = false;
    jump_to_row(n - 1, true);
    goto_note = "Went to line " + std::to_string(n);
    want_editor_focus = true;
    ctx.log(Level::Info, "Scripts: %s", goto_note.c_str());
    return true;
}

/* Replace: the current match when it is selected (then on to the next one), else the next match is selected first. */
void ScriptsTab::replace_one(Context& ctx)
{
    Script* s = current();

    if (s == nullptr || find_pane_now() != 0) {
        return;
    }
    update_hits();
    replace_note.clear();
    if (hit_cur >= 0 && hit_cur < (int)hits.size()) {
        const FindHit h = hits[(size_t)hit_cur];
        Pos a{ h.line, h.col }, b{ h.line, h.col + h.len };
        Pos lo = s->ed.caret < s->ed.anchor ? s->ed.caret : s->ed.anchor, hi = s->ed.caret < s->ed.anchor ? s->ed.anchor : s->ed.caret;

        if (h.line < (int)s->lines.size() && h.col + h.len <= (int)s->lines[(size_t)h.line].body.size() && lo == a && hi == b) {
            editor.bind(&s->lines, &s->ed);
            editor.replace_range(a, b, replace_q);
            replace_note = "Replaced 1";
            hit_cur = -1;
            update_hits();
        }
    }
    find_step(ctx, 1);
}

int ScriptsTab::replace_all(Context& ctx)
{
    Script* s = current();

    if (s == nullptr || find_pane_now() != 0) {
        return 0;
    }
    update_hits();
    std::vector<FindHit> todo;

    for (const FindHit& h : hits) {
        if (h.line >= 0 && h.line < (int)s->lines.size() && h.col + h.len <= (int)s->lines[(size_t)h.line].body.size()) {
            todo.push_back(h);
        }
    }
    if (todo.empty()) {
        replace_note = "No matches to replace";
        return 0;
    }
    push_undo(*s);
    for (size_t k = todo.size(); k-- > 0;) {
        Line& l = s->lines[(size_t)todo[k].line];

        l.body.replace((size_t)todo[k].col, (size_t)todo[k].len, replace_q);
        l.seg_version = -1;
        l.width = -1;
    }
    s->ed.caret = s->ed.anchor = Pos{ std::min(s->ed.caret.line, (int)s->lines.size() - 1), 0 };
    s->sel = s->sel_seen = s->ed.caret.line;
    edit_version++;
    dirty = true;
    flush(ctx);
    hit_cur = -1;
    replace_note = "Replaced " + std::to_string(todo.size());
    ctx.log(Level::Info, "Scripts: replaced %zu occurrence(s) of \"%s\" with \"%s\" in %s (Undo takes them back)", todo.size(), find_q, replace_q,
            s->file.c_str());
    return (int)todo.size();
}

bool ScriptsTab::goto_offset(Context& ctx, const std::string& text)
{
    Script* s = current();
    std::string t;

    {
        std::string a = lower(text);
        size_t f = a.find_first_not_of(' ');

        if (f != std::string::npos && (a[f] == ':' || a.compare(f, 4, "line") == 0)) {
            return goto_line(ctx, text);
        }
    }

    goto_bad = true;
    for (char c : text) {
        if (c != ' ' && c != '\t') {
            t.push_back(c);
        }
    }
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        t = t.substr(2);
    } else if (!t.empty() && (t.back() == 'h' || t.back() == 'H')) {
        t.pop_back();
    }
    if (s == nullptr) {
        goto_note = "no script";
        return false;
    }
    if (t.empty() || t.size() > 12 || t.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        goto_note = "Go to: \"" + text + "\" is not a hex offset";
        return false;
    }
    long long v = (long long)std::strtoull(t.c_str(), nullptr, 16);
    bool iso = iso_offsets && s->iso_off >= 0;
    long long off = iso ? v - s->iso_off : v;
    char b[160];

    if (off < 0 || off >= (long long)FKS_LSC_SIZE) {
        if (iso) {
            std::snprintf(b, sizeof(b), "Go to: 0x%llX is outside %s, which is 0x%08llX-0x%08llX in the disc image", (unsigned long long)v, s->file.c_str(),
                          (unsigned long long)s->iso_off, (unsigned long long)(s->iso_off + FKS_LSC_SIZE - 1));
        } else {
            std::snprintf(b, sizeof(b), "Go to: 0x%llX is outside %s (0x0000-0x%04X)", (unsigned long long)v, s->file.c_str(), FKS_LSC_SIZE - 1);
        }
        goto_note = b;
        return false;
    }
    goto_bad = false;
    sel_a = sel_b = sel_anchor = (int)off;
    byte_scroll_row = (int)off / 16;
    int line = byte_line.size() == FKS_LSC_SIZE ? byte_line[(size_t)off] : -1;

    if (line >= 0) {
        s->sel = line;
        synced_sel = line;
        scroll_to = line;
    }
    std::string tip = byte_tooltip((int)off);

    goto_note = "Went to " + tip.substr(0, tip.find('\n'));
    ctx.log(Level::Info, "Scripts: %s", goto_note.c_str());
    return true;
}

void ScriptsTab::update_all_hits(Context& ctx)
{
    const int pane = find_pane_now();
    char key[160];

    std::snprintf(key, sizeof(key), "%d|%d|%d|%d|%d|%d|%d|%d|", cur, pane, find_mode, find_case ? 1 : 0, find_word ? 1 : 0, label_version, show_raw ? 1 : 0,
                  edit_version);
    std::string k = std::string(key) + find_q;

    if (k == all_key) {
        return;
    }
    all_key = k;
    all_hits.clear();
    all_truncated = false;
    if (find_q[0] == '\0') {
        return;
    }
    const size_t cap = 2000;

    for (size_t si = 0; si < scripts.size() && !all_truncated; si++) {
        Script& sc = scripts[si];
        std::vector<FindHit> hs;

        if (pane == 0) {
            load_script(ctx, sc);
            text_hits_of(sc, hs);
            for (const FindHit& h : hs) {
                std::string t = sc.lines[(size_t)h.line].disp;

                if (t.size() > 140) {
                    t = t.substr(0, 137) + "...";
                }
                all_hits.push_back(AllHit{ (int)si, h, sc.file + "  line " + std::to_string(h.line + 1) + ":  " + t });
                if (all_hits.size() >= cap) {
                    all_truncated = true;
                    break;
                }
            }
            continue;
        }
        /* the bytes: the open script's build; another script's text when it was edited, else the disc's file */
        std::vector<uint8_t> bytes;

        if ((int)si == cur && view.size() == FKS_LSC_SIZE) {
            bytes = view;
        } else {
            load_script(ctx, sc);
            bytes = sc.orig;
            if (sc.modified) {
                std::string text = text_of(sc);
                std::vector<uint8_t> img2(FKS_LSC_SIZE);
                FksDiag d = {};

                if (fks_assemble(text.data(), text.size(), names, img2.data(), nullptr, &d)) {
                    bytes = img2;
                }
                fks_diag_free(&d);
            }
        }
        if (bytes.size() != FKS_LSC_SIZE) {
            continue;
        }
        FksByteMap* m = new FksByteMap();

        std::memset(m, 0, sizeof(*m));
        fks_bytemap_build(bytes.data(), m);
        std::string err;

        byte_hits_of(bytes.data(), m, hs, err);
        for (const FindHit& h : hs) {
            FksBuf t = {};
            char b[32];

            fks_byte_tooltip(bytes.data(), m, (unsigned)h.off, names, sc.file.c_str(), -1, &t);
            std::string line = t.p != nullptr ? std::string(t.p, t.n) : std::string();

            fks_buf_free(&t);
            line = line.substr(0, line.find('\n'));
            if (line.find(": ") != std::string::npos) {
                line = line.substr(line.find(": ") + 2);
            }
            std::snprintf(b, sizeof(b), "  0x%04X:  ", h.off);
            all_hits.push_back(AllHit{ (int)si, h, sc.file + b + line });
            if (all_hits.size() >= cap) {
                all_truncated = true;
                break;
            }
        }
        fks_bytemap_free(m);
        delete m;
    }
}

void ScriptsTab::pick_all_hit(Context& ctx, size_t i)
{
    if (i >= all_hits.size()) {
        return;
    }
    AllHit a = all_hits[i];

    if (a.script != cur) {
        select_script(ctx, a.script);
    }
    update_hits();
    for (size_t k = 0; k < hits.size(); k++) {
        if (hits[k].line == a.h.line && hits[k].col == a.h.col && hits[k].off == a.h.off && hits[k].blen == a.h.blen) {
            show_hit(ctx, (int)k);
            return;
        }
    }
}

/* Sets the query from outside the input field (prefill, test hooks): an active field keeps its own copy, so it is told to reload. */
void ScriptsTab::set_find_query(const std::string& q)
{
    std::snprintf(find_q, sizeof(find_q), "%s", q.c_str());
    if (ImGuiInputTextState* st = ImGui::GetInputTextState(find_input_id)) {
        st->ReloadUserBufAndMoveToEnd();
    }
}

void ScriptsTab::open_find_bar(bool go_to)
{
    find_open = true;
    if (go_to) {
        goto_focus = true;
        /* in the text, Go to starts with ':' (a line number); a hex offset works too */
        if (find_pane_now() == 0) {
            std::snprintf(goto_q, sizeof(goto_q), ":");
            if (ImGuiInputTextState* st = ImGui::GetInputTextState(goto_input_id)) {
                st->ReloadUserBufAndMoveToEnd();
            }
        }
        return;
    }
    find_focus = true;
    /* start with the selection when it is short: the selected text of the line being edited, or a few selected bytes */
    if (find_pane_now() == 0) {
        std::string t = editor.bound() ? editor.selected_text() : std::string();

        if (!t.empty() && t.size() <= 60 && t.find('\n') == std::string::npos) {
            set_find_query(t);
        }
    } else if (sel_a >= 0 && sel_b - sel_a < 8) {
        find_mode = FIND_BYTES_HEX;
        set_find_query(selection_hex());
    }
}

std::string find_counter(int cur_hit, size_t n, const std::string& err, const char* q)
{
    if (!err.empty()) {
        return err;
    }
    if (q[0] == '\0') {
        return "";
    }
    if (n == 0) {
        return "No matches";
    }
    if (cur_hit < 0) {
        return std::to_string(n) + (n == 1 ? " match" : " matches");
    }
    return std::to_string(cur_hit + 1) + " of " + std::to_string(n);
}

void ScriptsTab::find_keys(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ctx.dialog_open()) {
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        open_find_bar(false);
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        open_find_bar(true);
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_H, false) && find_pane_now() == 0) {
        open_find_bar(false);
        replace_open = true;
        if (find_q[0] != '\0') {
            find_focus = false; /* a query is there already: the replacement next */
            replace_focus = true;
        }
    }
    if (io.KeyAlt && !io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && !back_stack.empty()) {
        int r = back_stack.back(); /* Back, as a browser's or VS Code's Alt+Left */

        back_stack.pop_back();
        jump_to_row(r, false);
    }
    if (find_open && ImGui::IsKeyPressed(ImGuiKey_F3, true)) {
        find_step(ctx, io.KeyShift ? -1 : 1);
    }
    if (find_open && editor.active() && !editor.popup_open() && !editor.has_selection() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false; /* Esc in the editor closes the bar too (after the completion list and the selection) */
    }
    if (find_open && (find_input_active || goto_input_active || replace_input_active) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
        want_editor_focus = find_pane_now() == 0;
    }
}

void ScriptsTab::draw_find_bar(Context& ctx)
{
    Script* s = current();

    if (!find_open || s == nullptr) {
        find_input_active = goto_input_active = false;
        find_note.clear();
        goto_note.clear();
        return;
    }
    const int pane = find_pane_now();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    auto place = [&](float w) {
        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };
    auto check_w = [](const char* label) { return ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x; };

    update_hits();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(40, 44, 58, 255));
    ImGui::BeginGroup();
    ImGui::AlignTextToFramePadding();
    place(ImGui::CalcTextSize("Find:").x);
    ImGui::TextUnformatted("Find:");
    place(280.0f);
    ImGui::SetNextItemWidth(280.0f);
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    const char* hint = pane == 1 && find_mode == FIND_BYTES_HEX ? "bytes, e.g. 1B 11 ?? (Enter: next)" : "text (Enter: next, Shift+Enter: previous)";

    if (ImGui::InputTextWithHint("##findq", hint, find_q, sizeof(find_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
        find_step(ctx, ImGui::GetIO().KeyShift ? -1 : 1);
        find_focus = true; /* keep typing */
    }
    find_input_active = ImGui::IsItemActive();
    find_input_id = ImGui::GetItemID();
    place(ImGui::GetFrameHeight() * 2.0f);
    if (ImGui::ArrowButton("##prev", ImGuiDir_Up)) {
        find_step(ctx, -1);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Previous match (Shift+Enter, Shift+F3)");
    }
    ImGui::SameLine(0, 2.0f);
    if (ImGui::ArrowButton("##next", ImGuiDir_Down)) {
        find_step(ctx, 1);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Next match (Enter, F3)");
    }
    std::string counter = find_counter(hit_cur, hits.size(), find_error, find_q);

    place(std::max(90.0f, ImGui::CalcTextSize(counter.c_str()).x));
    if (!find_error.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.45f, 1), "%s", counter.c_str());
    } else if (hits.empty() && find_q[0] != '\0') {
        ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.45f, 1), "%s", counter.c_str());
    } else {
        ImGui::Text("%-12s", counter.c_str());
    }
    const bool hex = pane == 1 && find_mode == FIND_BYTES_HEX;

    ImGui::BeginDisabled(hex);
    place(check_w("Match case"));
    ImGui::Checkbox("Match case", &find_case);
    place(check_w("Whole word"));
    ImGui::Checkbox("Whole word", &find_word);
    ImGui::EndDisabled();
    if (view_mode == VIEW_BOTH) {
        place(ImGui::CalcTextSize("in:").x + check_w("text") + check_w("bytes") + 12.0f);
        ImGui::Dummy(ImVec2(10.0f, 0));
        ImGui::SameLine(0, 0);
        ImGui::TextUnformatted("in:");
        ImGui::SameLine();
        ImGui::RadioButton("text##fp", &find_pane, 0);
        ImGui::SameLine();
        ImGui::RadioButton("bytes##fp", &find_pane, 1);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Find searches the pane you used last; pick it here");
        }
    }
    if (pane == 1) {
        place(ImGui::CalcTextSize("bytes as:").x + check_w("Text") + check_w("Hex") + 12.0f);
        ImGui::Dummy(ImVec2(10.0f, 0));
        ImGui::SameLine(0, 0);
        ImGui::TextUnformatted("bytes as:");
        ImGui::SameLine();
        ImGui::RadioButton("Text##fm", &find_mode, FIND_BYTES_TEXT);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Search the Decoded column, the meaning of every header field and argument (\"Monster Reborn\"), and the ASCII column");
        }
        ImGui::SameLine();
        ImGui::RadioButton("Hex##fm", &find_mode, FIND_BYTES_HEX);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Search byte values as a hex editor does: \"1B 11 11\" (spaces optional), ?? for any byte; matches may run across rows");
        }
    }
    if (pane == 0) {
        place(check_w("Replace"));
        ImGui::Checkbox("Replace", &replace_open);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Replace matches in the text (Ctrl+H)");
        }
    }
    place(check_w("All scripts"));
    ImGui::Checkbox("All scripts", &find_all);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("List the matches in all 56 scripts; a click opens the script at the match");
    }
    place(ImGui::CalcTextSize("Go to:").x + 130.0f + 12.0f);
    ImGui::Dummy(ImVec2(10.0f, 0));
    ImGui::SameLine(0, 0);
    ImGui::TextUnformatted("Go to:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130.0f);
    if (goto_focus) {
        ImGui::SetKeyboardFocusHere();
        goto_focus = false;
    }
    if (ImGui::InputTextWithHint("##goto", pane == 0 ? ":line or hex offset" : iso_offsets && s->iso_off >= 0 ? "disc offset (hex)" : "file offset (hex)", goto_q,
                                 sizeof(goto_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
        goto_offset(ctx, goto_q);
        goto_focus = goto_bad;
    }
    goto_input_active = ImGui::IsItemActive();
    goto_input_id = ImGui::GetItemID();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Ctrl+G: go to a line (\":12\" or \"line 12\"; in the text Ctrl+G starts with ':'),\nor to an offset in hex (0x optional), %s, as a hex editor's Go to",
                          iso_offsets ? "in the disc image" : "in the file");
    }
    place(ImGui::GetFrameHeight());
    if (ImGui::Button("x##findclose")) {
        find_open = false;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Close (Esc)");
    }
    replace_input_active = false;
    if (replace_open && pane == 0) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Replace:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(280.0f - ImGui::CalcTextSize("Replace:").x + ImGui::CalcTextSize("Find:").x);
        if (replace_focus) {
            ImGui::SetKeyboardFocusHere();
            replace_focus = false;
        }
        if (ImGui::InputTextWithHint("##replq", "replacement (Enter: replace, then next)", replace_q, sizeof(replace_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
            replace_one(ctx);
            replace_focus = true;
        }
        replace_input_active = ImGui::IsItemActive();
        ImGui::SameLine();
        if (ImGui::Button("Replace##one")) {
            replace_one(ctx);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Replace the selected match and go to the next one (Enter in the field)");
        }
        ImGui::SameLine();
        if (ImGui::Button("Replace all")) {
            replace_all(ctx);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Replace every match in this script (one Undo step)");
        }
        if (!replace_note.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.6f, 0.85f, 0.6f, 1), "%s", replace_note.c_str());
        }
    }
    if (!find_note.empty() || !goto_note.empty()) {
        if (!find_note.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "%s", find_note.c_str());
            if (!goto_note.empty()) {
                ImGui::SameLine(0, 24.0f);
            }
        }
        if (!goto_note.empty()) {
            ImGui::TextColored(goto_bad ? ImVec4(0.95f, 0.45f, 0.45f, 1) : ImVec4(0.6f, 0.85f, 0.6f, 1), "%s", goto_note.c_str());
        }
    }
    if (find_all) {
        update_all_hits(ctx);
        ImGui::Text("%zu match(es) in all scripts%s", all_hits.size(), all_truncated ? " (the first 2000)" : "");
        ImGui::BeginChild("##allhits", ImVec2(0, 130.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        ImGuiListClipper clip;

        clip.Begin((int)all_hits.size());
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                ImGui::PushID(i);
                if (ImGui::Selectable(all_hits[(size_t)i].text.c_str(), false)) {
                    pick_all_hit(ctx, (size_t)i);
                }
                ImGui::PopID();
            }
        }
        clip.End();
        ImGui::EndChild();
    }
    ImGui::EndGroup();
    ImGui::PopStyleColor();
}

void ScriptsTab::draw_panel(Context& ctx)
{
    ctxp = &ctx;
    load_autocomplete(ctx);
    if (dirty && ImGui::GetTime() - dirty_t > 0.25) {
        flush(ctx); /* the check runs once the typing pauses */
    }
    if (!plain) {
        ImGui::TextWrapped("Mission scripts need a plain disc image (.iso or .gcm); this image is compressed.");
        return;
    }
    if (scripts.empty()) {
        ImGui::TextWrapped("No mission scripts were found on this disc.");
        return;
    }
    const float list_w = 330.0f;

    draw_list(ctx, list_w);
    ImGui::SameLine();
    ImGui::BeginGroup();
    Script* s = current();

    if (s != nullptr) {
        ImGui::Text("%s - %s mission %d%s%s", s->file.c_str(), story_name(s->story), s->number, s->stage >= 0 ? ", map " : "",
                    s->stage >= 0 ? std::to_string(s->stage).c_str() : "");
        ImGui::SameLine();
        ImGui::TextColored(built_ok ? ImVec4(0.5f, 0.9f, 0.55f, 1) : ImVec4(0.95f, 0.45f, 0.45f, 1), "%s", built_ok ? "OK" : "has errors");
        ImGui::SameLine();
        ImGui::TextDisabled("%s", s->modified ? "(edited)" : "(as on the disc)");
        draw_toolbar(ctx);
        find_keys(ctx);
        draw_view_bar(ctx);
        draw_find_bar(ctx);
        float total = ImGui::GetContentRegionAvail().y;
        float dh = std::min(std::max(diag_h, 80.0f), total * 0.5f);
        float eh = std::max(120.0f, total - dh - 6.0f);

        if (view_mode == VIEW_TEXT) {
            draw_editor(ctx, 0, eh);
        } else if (view_mode == VIEW_BYTES) {
            ImGui::BeginGroup();
            draw_bytes(ctx, 0, eh);
            ImGui::EndGroup();
        } else {
            /* side by side; the selection follows both ways */
            float w = ImGui::GetContentRegionAvail().x;
            float bw = std::floor(w * 0.5f);

            draw_editor(ctx, w - bw - ImGui::GetStyle().ItemSpacing.x, eh);
            ImGui::SameLine();
            ImGui::BeginGroup();
            draw_bytes(ctx, bw, eh);
            ImGui::EndGroup();
        }
        draw_diagnostics(ctx, 0);
    }
    ImGui::EndGroup();
    draw_finder(ctx);
    draw_diff_popup(ctx);
    draw_bytediff_popup(ctx);
}

/* ---- test hooks: input as the user gives it ---------------------------------------------------------------------------------- */

namespace {

/* "\n", "\t", "\\", "\s" (a space, for the end of an action line) in a test argument */
std::string unescape(const std::string& a)
{
    std::string o;

    for (size_t i = 0; i < a.size(); i++) {
        if (a[i] == '\\' && i + 1 < a.size()) {
            char c = a[++i];

            o.push_back(c == 'n' ? '\n' : c == 't' ? '\t' : c == 's' ? ' ' : c);
        } else {
            o.push_back(a[i]);
        }
    }
    return o;
}

std::string escape(const std::string& a)
{
    std::string o;

    for (char c : a) {
        if (c == '\n') {
            o += "\\n";
        } else if (c == '\t') {
            o += "\\t";
        } else if (c == '\\') {
            o += "\\\\";
        } else {
            o.push_back(c);
        }
    }
    return o;
}

ImGuiKey key_named(const std::string& n)
{
    static const std::map<std::string, ImGuiKey> keys = {
        { "left", ImGuiKey_LeftArrow }, { "right", ImGuiKey_RightArrow }, { "up", ImGuiKey_UpArrow }, { "down", ImGuiKey_DownArrow },
        { "home", ImGuiKey_Home }, { "end", ImGuiKey_End }, { "pgup", ImGuiKey_PageUp }, { "pageup", ImGuiKey_PageUp }, { "pgdn", ImGuiKey_PageDown },
        { "pagedown", ImGuiKey_PageDown }, { "backspace", ImGuiKey_Backspace }, { "bs", ImGuiKey_Backspace }, { "delete", ImGuiKey_Delete },
        { "del", ImGuiKey_Delete }, { "enter", ImGuiKey_Enter }, { "return", ImGuiKey_Enter }, { "tab", ImGuiKey_Tab }, { "esc", ImGuiKey_Escape },
        { "escape", ImGuiKey_Escape }, { "space", ImGuiKey_Space }, { "insert", ImGuiKey_Insert }, { "ins", ImGuiKey_Insert }, { "/", ImGuiKey_Slash },
        { "slash", ImGuiKey_Slash }, { "[", ImGuiKey_LeftBracket }, { "]", ImGuiKey_RightBracket }, { "kpenter", ImGuiKey_KeypadEnter },
    };
    auto it = keys.find(n);

    if (it != keys.end()) {
        return it->second;
    }
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') {
        return (ImGuiKey)(ImGuiKey_A + (n[0] - 'a'));
    }
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') {
        return (ImGuiKey)(ImGuiKey_0 + (n[0] - '0'));
    }
    if (n.size() >= 2 && n[0] == 'f' && std::isdigit((unsigned char)n[1])) {
        int f = std::atoi(n.c_str() + 1);

        if (f >= 1 && f <= 12) {
            return (ImGuiKey)(ImGuiKey_F1 + f - 1);
        }
    }
    return ImGuiKey_None;
}

} // namespace

/* "ctrl+shift+left", "backspace*3": key events (with their modifiers) for the input queue */
bool ScriptsTab::queue_keys(const std::string& chord_in)
{
    std::string chord = lower(chord_in);
    int rep = 1;
    size_t star = chord.rfind('*');

    if (star != std::string::npos && star + 1 < chord.size() && std::isdigit((unsigned char)chord[star + 1])) {
        rep = std::max(1, std::atoi(chord.c_str() + star + 1));
        chord = chord.substr(0, star);
    }
    int mods = 0;
    std::string k = chord;

    for (;;) {
        size_t plus = k.find('+');

        if (plus == std::string::npos || plus + 1 >= k.size()) {
            break;
        }
        std::string m = k.substr(0, plus);

        if (m == "ctrl") {
            mods |= 1;
        } else if (m == "shift") {
            mods |= 2;
        } else if (m == "alt") {
            mods |= 4;
        } else {
            return false;
        }
        k = k.substr(plus + 1);
    }
    ImGuiKey key = key_named(k);

    if (key == ImGuiKey_None) {
        return false;
    }
    for (int i = 0; i < rep; i++) {
        Inject e;

        e.type = 0;
        e.key = key;
        e.mods = mods;
        inject.push_back(e);
    }
    return true;
}

void ScriptsTab::frame(Context& ctx)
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
        if (m & 4) {
            io.AddKeyEvent(ImGuiMod_Alt, down);
        }
    };
    auto done = [&]() {
        inject.pop_front();
        inject_phase = 0;
    };
    switch (e.type) {
    case 0: /* a key: down this frame, up the next */
        if (inject_phase == 0) {
            mods(e.mods, true);
            io.AddKeyEvent(e.key, true);
            inject_phase = 1;
        } else {
            io.AddKeyEvent(e.key, false);
            mods(e.mods, false);
            done();
        }
        break;
    case 1:
        io.AddInputCharactersUTF8(e.text.c_str());
        done();
        break;
    case 3:
        if (--e.frames <= 0) {
            done();
        }
        break;
    case 2:
    case 4:
    case 5: {
        /* a click (or several) at a text position / on a line's gutter; a drag from a to b. The position goes in with every button
         * event: the platform layer adds the real mouse position each frame while the window has the focus, and ImGui applies a
         * position queued after a button change only in the next frame, so the button events see ours. Modifiers go in a frame
         * before the first button event (a key change holds back the mouse events queued after it). */
        auto at = [&](Pos q) {
            ImVec2 p = e.type == 5 ? editor.gutter_pos(q.line) : editor.screen_pos(q);

            if (e.type != 5) {
                p.x += 1.0f;
                p.y += editor.line_h() * 0.5f;
            }
            return p;
        };
        if (inject_phase == 0) {
            mods(e.mods, true);
            inject_phase = 1;
        } else if (inject_phase == 1) {
            ImVec2 p = at(e.a);

            io.AddMousePosEvent(p.x, p.y);
            io.AddMouseButtonEvent(0, true);
            inject_phase = 2;
        } else if (inject_phase == 2) {
            ImVec2 p = at(e.type == 4 ? e.b : e.a);

            io.AddMousePosEvent(p.x, p.y);
            io.AddMouseButtonEvent(0, false);
            inject_phase = --e.clicks > 0 ? 1 : 3;
        } else {
            mods(e.mods, false);
            done();
        }
        break;
    }
    default:
        done();
        break;
    }
}

/* the editor's test verbs; false when `verb` is not one of them */
bool ScriptsTab::editor_test(Context& ctx, Script& s, const std::string& verb, const std::string& arg)
{
    auto pos2 = [&](const std::string& a, size_t from, Pos& p) {
        /* "<line>:<col>" 1-based */
        p.line = std::atoi(a.c_str() + from) - 1;
        size_t c = a.find(':', from);

        p.col = c == std::string::npos ? 0 : std::atoi(a.c_str() + c + 1) - 1;
        return c;
    };
    auto wait = [&](int n) {
        Inject w;

        w.type = 3;
        w.frames = n;
        inject.push_back(w);
    };
    auto ensure_focus = [&]() {
        if (!editor.active()) {
            want_editor_focus = true;
            wait(3);
        }
    };
    char b[256];

    if (verb == "focus") {
        want_editor_focus = true;
        wait(3);
        return true;
    }
    if (verb == "back") {
        if (!back_stack.empty()) {
            int r = back_stack.back();

            back_stack.pop_back();
            jump_to_row(r, false);
        }
        return true;
    }
    if (verb == "blur") {
        editor.unfocus();
        return true;
    }
    if (verb == "key") { /* key:<chord>[*n], e.g. key:ctrl+shift+left, key:backspace*3 */
        ensure_focus();
        if (!queue_keys(arg)) {
            ctx.test_fail("scripts.key: unknown key " + arg);
        }
        return true;
    }
    if (verb == "type") { /* type:<text> (escapes \t \\ \s): characters as typed */
        ensure_focus();
        Inject e;

        e.type = 1;
        e.text = unescape(arg);
        inject.push_back(e);
        return true;
    }
    if (verb == "click" || verb == "gutterclick") { /* click:<line>:<col>[:shift][:ctrl][:x2|x3], gutterclick:<line>[:shift] */
        Inject e;
        Pos p;

        pos2(arg, 0, p);
        e.type = verb == "click" ? 2 : 5;
        e.a = p;
        e.mods = (arg.find(":ctrl") != std::string::npos ? 1 : 0) | (arg.find(":shift") != std::string::npos ? 2 : 0) | (arg.find(":alt") != std::string::npos ? 4 : 0);
        e.clicks = arg.find(":x3") != std::string::npos ? 3 : arg.find(":x2") != std::string::npos ? 2 : 1;
        scroll_to = p.line;
        wait(3);
        inject.push_back(e);
        return true;
    }
    if (verb == "drag") { /* drag:<l1>:<c1>:<l2>:<c2> */
        Inject e;
        size_t c = pos2(arg, 0, e.a);

        c = c == std::string::npos ? std::string::npos : arg.find(':', c + 1);
        if (c == std::string::npos) {
            ctx.test_fail("scripts.drag: bad argument " + arg);
            return true;
        }
        pos2(arg, c + 1, e.b);
        e.type = 4;
        scroll_to = e.a.line;
        wait(3);
        inject.push_back(e);
        return true;
    }
    if (verb == "setcaret" || verb == "setsel") { /* setcaret:<l>:<c>, setsel:<l1>:<c1>:<l2>:<c2> (anchor, caret) */
        Pos a, c;
        size_t k = pos2(arg, 0, a);

        c = a;
        if (verb == "setsel") {
            k = k == std::string::npos ? std::string::npos : arg.find(':', k + 1);
            if (k == std::string::npos) {
                ctx.test_fail("scripts.setsel: bad argument " + arg);
                return true;
            }
            pos2(arg, k + 1, c);
        }
        editor.bind(&s.lines, &s.ed);
        set_caret_range(s, editor.clamp(a), editor.clamp(c));
        editor.scroll_into_view();
        return true;
    }
    if (verb == "expectcaretline") { /* <a>-<b>: the caret's line is in this range (a page move, whose size follows the window) */
        int a = std::atoi(arg.c_str()), b = arg.find('-') != std::string::npos ? std::atoi(arg.c_str() + arg.find('-') + 1) : a;

        ctx.log(Level::Info, "Scripts test: caret line %d", s.ed.caret.line + 1);
        if (s.ed.caret.line + 1 < a || s.ed.caret.line + 1 > b) {
            ctx.test_fail("scripts.expectcaretline:" + arg + " but the caret is on line " + std::to_string(s.ed.caret.line + 1));
        }
        return true;
    }
    if (verb == "expectcaret") { /* <line>:<col> 1-based */
        std::snprintf(b, sizeof(b), "%d:%d", s.ed.caret.line + 1, s.ed.caret.col + 1);
        ctx.log(Level::Info, "Scripts test: caret %s", b);
        if (arg != b) {
            ctx.test_fail("scripts.expectcaret:" + arg + " but the caret is at " + b);
        }
        return true;
    }
    if (verb == "expectselection") { /* <l1>:<c1>:<l2>:<c2> (start, end; 1-based) or none */
        Pos lo = s.ed.caret < s.ed.anchor ? s.ed.caret : s.ed.anchor, hi = s.ed.caret < s.ed.anchor ? s.ed.anchor : s.ed.caret;

        if (lo == hi) {
            std::snprintf(b, sizeof(b), "none");
        } else {
            std::snprintf(b, sizeof(b), "%d:%d:%d:%d", lo.line + 1, lo.col + 1, hi.line + 1, hi.col + 1);
        }
        ctx.log(Level::Info, "Scripts test: selection %s", b);
        if (arg != b) {
            ctx.test_fail("scripts.expectselection:" + arg + " but it is " + b);
        }
        return true;
    }
    if (verb == "expectseltext") {
        editor.bind(&s.lines, &s.ed);
        std::string t = editor.selected_text();

        if (t != unescape(arg)) {
            ctx.test_fail("scripts.expectseltext:" + arg + " but the selection is \"" + escape(t) + "\"");
        }
        return true;
    }
    if (verb == "expectline") { /* <n>:<exact text of the line> (escapes) */
        size_t c = arg.find(':');
        int n = std::atoi(arg.c_str());
        std::string want = c == std::string::npos ? std::string() : unescape(arg.substr(c + 1));
        std::string have = n >= 1 && n <= (int)s.lines.size() ? s.lines[(size_t)n - 1].body : std::string("<no such line>");

        if (have != want) {
            ctx.test_fail("scripts.expectline:" + arg + " but line " + std::to_string(n) + " is \"" + escape(have) + "\"");
        } else {
            ctx.log(Level::Info, "Scripts test: line %d is \"%s\"", n, escape(have).c_str());
        }
        return true;
    }
    if (verb == "expectraw") { /* <n>:<the line's ';~' words> ("" none) */
        size_t c = arg.find(':');
        int n = std::atoi(arg.c_str());
        std::string want = c == std::string::npos ? std::string() : arg.substr(c + 1);
        std::string have = n >= 1 && n <= (int)s.lines.size() ? s.lines[(size_t)n - 1].raw : std::string("<no such line>");

        if (have != want) {
            ctx.test_fail("scripts.expectraw:" + arg + " but line " + std::to_string(n) + " has \"" + have + "\"");
        }
        return true;
    }
    if (verb == "setclipboard") { /* text (escapes), or @<file> */
        if (!arg.empty() && arg[0] == '@') {
            std::ifstream in(arg.substr(1), std::ios::binary);
            std::stringstream ss;

            if (!in) {
                ctx.test_fail("scripts.setclipboard: cannot read " + arg.substr(1));
                return true;
            }
            ss << in.rdbuf();
            test_clip = ss.str();
        } else {
            test_clip = unescape(arg);
        }
        return true;
    }
    if (verb == "expectclipboard") {
        if (test_clip != unescape(arg)) {
            ctx.test_fail("scripts.expectclipboard:" + arg + " but it is \"" + escape(test_clip) + "\"");
        }
        return true;
    }
    if (verb == "expectpopup") { /* 0 / 1 */
        bool open = editor.popup_open();

        ctx.log(Level::Info, "Scripts test: completion popup %s (%zu items)", open ? "open" : "closed", open ? editor.completion_items().size() : (size_t)0);
        if (open != (arg != "0")) {
            ctx.test_fail(std::string("scripts.expectpopup:") + arg + " but the popup is " + (open ? "open" : "closed"));
        }
        return true;
    }
    if (verb == "expectcompletion" || verb == "expectcompsel") { /* an item with this label is offered / is the chosen one */
        bool found = false;
        const auto& it = editor.completion_items();

        for (size_t i = 0; i < it.size(); i++) {
            if (it[i].label == arg && (verb == "expectcompletion" || (int)i == editor.completion_index())) {
                found = true;
            }
        }
        if (!editor.popup_open() || !found) {
            std::string list;

            for (size_t i = 0; i < it.size() && i < 12; i++) {
                list += (i ? ", " : "") + it[i].label;
            }
            ctx.test_fail("scripts." + verb + ":" + arg + (editor.popup_open() ? " but the popup offers " + list : " but the popup is closed"));
        }
        return true;
    }
    if (verb == "autocomplete") {
        set_autocomplete(ctx, arg != "0");
        return true;
    }
    if (verb == "expectautocomplete") {
        load_autocomplete(ctx);
        if (autocomplete != (arg != "0")) {
            ctx.test_fail(std::string("scripts.expectautocomplete:") + arg + " but it is " + (autocomplete ? "on" : "off"));
        }
        return true;
    }
    if (verb == "expectundo") { /* the number of undo steps */
        if ((int)s.undo.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectundo:" + arg + " but there are " + std::to_string(s.undo.size()) + " undo steps");
        }
        return true;
    }
    if (verb == "replaceopen") { /* as Ctrl+H */
        open_find_bar(false);
        replace_open = true;
        return true;
    }
    if (verb == "replacequery") {
        std::snprintf(replace_q, sizeof(replace_q), "%s", unescape(arg).c_str());
        return true;
    }
    if (verb == "replaceone") {
        replace_one(ctx);
        ctx.log(Level::Info, "Scripts test: replace: %s", replace_note.c_str());
        return true;
    }
    if (verb == "replaceall") {
        int n = replace_all(ctx);

        ctx.log(Level::Info, "Scripts test: replaced %d", n);
        if (!arg.empty() && n != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.replaceall:" + arg + " but " + std::to_string(n) + " were replaced");
        }
        return true;
    }
    if (verb == "gotoline") {
        if (!goto_line(ctx, arg)) {
            ctx.log(Level::Info, "Scripts test: %s", goto_note.c_str());
        }
        return true;
    }
    if (verb == "expectproblems") { /* <line>:<text>: the hover text of a line's squiggle / gutter bar contains the text */
        size_t c = arg.find(':');
        int n = std::atoi(arg.c_str());
        std::string want = c == std::string::npos ? std::string() : arg.substr(c + 1);
        std::string have = ed_line_problems(n - 1);
        bool squiggle = n >= 1 && n <= (int)s.lines.size() && s.lines[(size_t)n - 1].diag != 0;

        ctx.log(Level::Info, "Scripts test: problems of line %d: %s", n, escape(have).c_str());
        if (!squiggle || have.find(want) == std::string::npos) {
            ctx.test_fail("scripts.expectproblems:" + arg + " but line " + std::to_string(n) + (squiggle ? " says \"" + escape(have) + "\"" : " has no mark"));
        }
        return true;
    }
    if (verb == "usemsg") { /* as a double click on a message in the lookup */
        use_message_id(ctx, arg);
        return true;
    }
    if (verb == "expectdoc") { /* the whole text equals a file (line ends ignored) */
        std::ifstream in(arg, std::ios::binary);
        std::stringstream ss;

        if (!in) {
            ctx.test_fail("scripts.expectdoc: cannot read " + arg);
            return true;
        }
        ss << in.rdbuf();
        std::string want = ss.str(), have = text_of(s);

        want.erase(std::remove(want.begin(), want.end(), '\r'), want.end());
        if (want != have) {
            size_t k = 0;

            while (k < want.size() && k < have.size() && want[k] == have[k]) {
                k++;
            }
            ctx.test_fail("scripts.expectdoc: the text differs from " + arg + " at byte " + std::to_string(k) + ": \"" +
                          escape(have.substr(k, 40)) + "\" vs \"" + escape(want.substr(k, 40)) + "\"");
        }
        return true;
    }
    if (verb == "bench") { /* times the check of the whole script */
        auto t0 = std::chrono::steady_clock::now();
        int n = std::max(1, std::atoi(arg.c_str()));

        for (int i = 0; i < n; i++) {
            refresh(ctx, false);
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;

        ctx.log(Level::Info, "Scripts test: check of %s (%zu lines) took %.2f ms", s.file.c_str(), s.lines.size(), ms);
        return true;
    }
    return false;
}

/* ---- test hooks ----------------------------------------------------------------------------------------------------------- */

bool ScriptsTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    Script* s = current();

    if (verb == "select") {
        for (size_t i = 0; i < scripts.size(); i++) {
            if (lower(scripts[i].file).rfind(lower(arg), 0) == 0) {
                select_script(ctx, (int)i);
                ctx.log(Level::Info, "Scripts test: selected %s (%zu lines)", scripts[i].file.c_str(), scripts[i].lines.size());
                return true;
            }
        }
        ctx.test_fail("scripts.select: no script " + arg);
        return true;
    }
    if (s == nullptr) {
        ctx.test_fail("scripts." + verb + ": no script selected");
        return true;
    }
    ctxp = &ctx;
    flush(ctx);
    sync_sel(*s);
    if (editor_test(ctx, *s, verb, arg)) {
        return true;
    }
    if (verb == "build") {
        build(ctx);
        return true;
    }
    if (verb == "expectok") {
        refresh(ctx, true);
        if ((arg != "0") != built_ok) {
            ctx.test_fail("scripts.expectok:" + arg + " but the script " + (built_ok ? "builds" : "has errors: " + build_summary));
        }
        return true;
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        refresh(ctx, true);
        int want = std::atoi(arg.c_str()), have = verb == "expecterrors" ? last_errors : last_warnings;

        if (want != have) {
            ctx.test_fail("scripts." + verb + ":" + arg + " but there are " + std::to_string(have));
        }
        return true;
    }
    if (verb == "expectdiag") {
        for (int k = 0; k < diag.n; k++) {
            if (std::string(diag.v[k].text).find(arg) != std::string::npos) {
                return true;
            }
        }
        ctx.test_fail("scripts.expectdiag: no diagnostic contains \"" + arg + "\"");
        return true;
    }
    if (verb == "expecttext" || verb == "expectnotext") {
        bool found = false;

        for (const Line& l : s->lines) {
            found = found || l.body.find(arg) != std::string::npos;
        }
        if (found != (verb == "expecttext")) {
            ctx.test_fail("scripts." + verb + ": \"" + arg + "\" " + (found ? "is" : "is not") + " in the text");
        }
        return true;
    }
    if (verb == "expectlines") {
        if ((int)s->lines.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectlines:" + arg + " but the text has " + std::to_string(s->lines.size()));
        }
        return true;
    }
    if (verb == "expectidentical") { /* the built file equals the disc's file, byte for byte */
        refresh(ctx, false);
        if (!built_ok || s->orig.size() != FKS_LSC_SIZE || std::memcmp(img, s->orig.data(), FKS_LSC_SIZE) != 0) {
            ctx.test_fail("scripts.expectidentical: " + s->file + " does not rebuild to the disc's bytes (" + build_summary + ")");
        }
        return true;
    }
    if (verb == "expectmodified") {
        refresh(ctx, false);
        if (s->modified != (arg != "0")) {
            ctx.test_fail("scripts.expectmodified:" + arg + " but modified = " + (s->modified ? "1" : "0"));
        }
        return true;
    }
    if (verb == "expectchanges") {
        refresh(ctx, false);
        if (changed_lines != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectchanges:" + arg + " but " + std::to_string(changed_lines) + " lines changed");
        }
        return true;
    }
    if (verb == "expectsel") {
        if (s->sel + 1 != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectsel:" + arg + " but the selected line is " + std::to_string(s->sel + 1));
        }
        return true;
    }
    if (verb == "expectslot") {
        /* "<line>:<slot>" */
        size_t c = arg.find(':');
        int line = std::atoi(arg.c_str()), slot = c == std::string::npos ? -1 : std::atoi(arg.c_str() + c + 1);

        if (line < 1 || line > (int)s->lines.size() || s->lines[(size_t)line - 1].slot != slot) {
            ctx.test_fail("scripts.expectslot:" + arg + " but line " + std::to_string(line) + " has slot " +
                          std::to_string(line >= 1 && line <= (int)s->lines.size() ? s->lines[(size_t)line - 1].slot : -9));
        }
        return true;
    }
    if (verb == "edit") { /* edit:<line>:<text> */
        size_t c = arg.find(':');
        int line = std::atoi(arg.c_str());

        if (c == std::string::npos || line < 1 || line > (int)s->lines.size()) {
            ctx.test_fail("scripts.edit: bad line in " + arg);
            return true;
        }
        end_edit(ctx, true);
        push_undo(*s);
        s->lines[(size_t)line - 1].body = arg.substr(c + 1);
        refresh(ctx, false);
        return true;
    }
    if (verb == "editsel") { /* replaces the selected line */
        if (s->sel < 0) {
            ctx.test_fail("scripts.editsel: no line selected");
            return true;
        }
        end_edit(ctx, true);
        push_undo(*s);
        s->lines[(size_t)s->sel].body = arg;
        refresh(ctx, false);
        return true;
    }
    if (verb == "beginedit") { /* starts editing a line (screenshots) */
        begin_edit(*s, std::atoi(arg.c_str()) - 1);
        return true;
    }
    if (verb == "openfinder") {
        open_finder = true;
        std::snprintf(find_text, sizeof(find_text), "%s", arg.c_str());
        return true;
    }
    if (verb == "opendiff") {
        open_diff = true;
        return true;
    }
    if (verb == "closepopups") {
        open_finder = open_diff = false;
        return true;
    }
    if (verb == "openevent") { /* the caret's `event` line opens its cut-scene (the context menu's "Open this cut-scene") */
        std::string link = event_link_of_line(s->ed.caret.line);

        if (link.empty() || !open_event_link(ctx, link)) {
            ctx.test_fail("scripts.openevent: line " + std::to_string(s->ed.caret.line + 1) + " does not open a cut-scene");
        }
        return true;
    }
    if (verb == "expectaddrefused") { /* Add to patch must refuse (errors in the script) */
        size_t before = ctx.pending().n;

        if (add_to_patch(ctx) || (size_t)ctx.pending().n != before) {
            ctx.test_fail("scripts.expectaddrefused: the script was added to the patch");
        }
        return true;
    }
    if (verb == "insert") { /* insert:<after line>:<text> (0 = at the start) */
        size_t c = arg.find(':');

        if (c == std::string::npos) {
            ctx.test_fail("scripts.insert: bad argument " + arg);
            return true;
        }
        insert_line(ctx, std::atoi(arg.c_str()) - 1, arg.substr(c + 1), false);
        end_edit(ctx, true);
        return true;
    }
    if (verb == "delete") {
        delete_line(ctx, std::atoi(arg.c_str()) - 1);
        return true;
    }
    if (verb == "find") { /* selects the first line that contains the text */
        for (size_t i = 0; i < s->lines.size(); i++) {
            if (s->lines[i].body.find(arg) != std::string::npos) {
                jump_to_row((int)i, true);
                return true;
            }
        }
        ctx.test_fail("scripts.find: \"" + arg + "\" is not in the text");
        return true;
    }
    if (verb == "goto") { /* the line of a label */
        auto it = labels.find(arg);

        if (it == labels.end()) {
            ctx.test_fail("scripts.goto: no label " + arg);
        } else {
            jump_to_row(it->second, true);
        }
        return true;
    }
    if (verb == "insertcmd") { /* insert a template of the opcode below the selected line */
        const FksOp* op = fks_op_by_name(arg.c_str());

        if (op == nullptr) {
            ctx.test_fail("scripts.insertcmd: unknown command " + arg);
            return true;
        }
        insert_command(ctx, op);
        end_edit(ctx, true);
        return true;
    }
    if (verb == "undo" || verb == "redo") {
        do_undo(ctx, verb == "redo");
        return true;
    }
    if (verb == "revert") {
        revert(ctx);
        return true;
    }
    if (verb == "loadtext") { /* the file directly, or the dialog scripts_open_txt */
        if (!arg.empty()) {
            if (!load_text_file(ctx, arg)) {
                ctx.test_fail("scripts.loadtext: cannot load " + arg);
            }
        } else {
            ctx.open_file_dialog("scripts_open_txt", "Load script text", { { "Script text", "txt" } }, std::string(), [this](Context& c, const std::string& p) { load_text_file(c, p); });
        }
        return true;
    }
    if (verb == "savetxt") {
        ctx.save_file_dialog("scripts_save_txt", "Save the script text", { { "Script text", "txt" } }, s->file, [this](Context& c, const std::string& p) { save_text(c, p); });
        return true;
    }
    if (verb == "savelsc") {
        ctx.save_file_dialog("scripts_save_lsc", "Save the built script", { { "Mission script", "lsc" } }, s->file, [this](Context& c, const std::string& p) { save_lsc(c, p); });
        return true;
    }
    if (verb == "addpatch") {
        if (!add_to_patch(ctx)) {
            ctx.test_fail("scripts.addpatch: refused");
        }
        return true;
    }
    if (verb == "finder") { /* the message text of an id: expects it to contain the text, "<id>:<text>" */
        size_t c = arg.find(':');
        int id = std::atoi(arg.c_str());

        if (c == std::string::npos || message_text(id).find(arg.substr(c + 1)) == std::string::npos) {
            ctx.test_fail("scripts.finder: message " + std::to_string(id) + " is \"" + message_text(id) + "\"");
        }
        return true;
    }
    /* ---- the Bytes view ---- */
    if (verb == "view") { /* text | bytes | both */
        view_mode = arg == "bytes" ? VIEW_BYTES : arg == "both" ? VIEW_BOTH : VIEW_TEXT;
        return true;
    }
    if (verb == "offsets") { /* file | iso */
        iso_offsets = arg == "iso";
        return true;
    }
    if (verb == "expectbytesel") { /* <a>-<b> in hex (file offsets), or "none" */
        if (synced_sel != s->sel) {
            synced_sel = s->sel;
            select_bytes_of_line(s->sel, true);
        }
        char have[48];
        int a = -1, b = -1;

        if (arg != "none") {
            size_t c = arg.find('-');

            a = (int)std::strtol(arg.c_str(), nullptr, 16);
            b = c == std::string::npos ? a : (int)std::strtol(arg.c_str() + c + 1, nullptr, 16);
        }
        std::snprintf(have, sizeof(have), sel_a < 0 ? "none" : "%04X-%04X", sel_a, sel_b);
        ctx.log(Level::Info, "Scripts test: selected bytes %s", have);
        if (a != sel_a || b != sel_b) {
            ctx.test_fail("scripts.expectbytesel:" + arg + " but the selection is " + have);
        }
        return true;
    }
    if (verb == "clickbyte") { /* <off hex>[:shift] */
        click_byte(ctx, (int)std::strtol(arg.c_str(), nullptr, 16), arg.find(":shift") != std::string::npos);
        return true;
    }
    if (verb == "hoverbyte") { /* <off hex>: the tooltip the view shows for it */
        hover_off = (int)std::strtol(arg.c_str(), nullptr, 16);
        hover_tip = byte_tooltip(hover_off);
        ctx.log(Level::Info, "Scripts test: tooltip of 0x%04X: %s", hover_off, hover_tip.c_str());
        return true;
    }
    if (verb == "expecttip") {
        if (hover_tip.find(arg) == std::string::npos) {
            ctx.test_fail("scripts.expecttip: \"" + arg + "\" is not in the tooltip \"" + hover_tip + "\"");
        }
        return true;
    }
    if (verb == "copyhex" || verb == "copyoffset") {
        if (verb == "copyhex") {
            copy_text(ctx, "the selected bytes", selection_hex());
        } else {
            copy_text(ctx, "the offset", offset_text(sel_a));
        }
        return true;
    }
    if (verb == "expectcopy") {
        if (last_copy != arg) {
            ctx.test_fail("scripts.expectcopy:" + arg + " but the copy was \"" + last_copy + "\"");
        }
        return true;
    }
    if (verb == "expectbytechanges") { /* the number of bytes that differ from the disc's file */
        refresh(ctx, false);
        if (bdiff.bytes != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectbytechanges:" + arg + " but " + std::to_string(bdiff.bytes) + " bytes differ");
        }
        return true;
    }
    if (verb == "expectchangestext" || verb == "expectlisting") { /* the change listing / the byte listing contains the text */
        std::string t = verb == "expectlisting" ? listing_text(*s) : changes_text(*s);

        if (t.find(arg) == std::string::npos) {
            ctx.test_fail("scripts." + verb + ": \"" + arg + "\" is not in it");
        }
        return true;
    }
    if (verb == "expectbyteline") { /* <off hex>:<line> */
        size_t c = arg.find(':');
        int off = (int)std::strtol(arg.c_str(), nullptr, 16), line = c == std::string::npos ? -1 : std::atoi(arg.c_str() + c + 1);
        int have = off >= 0 && off < (int)byte_line.size() ? byte_line[(size_t)off] + 1 : -9;

        if (have != line) {
            ctx.test_fail("scripts.expectbyteline:" + arg + " but the byte belongs to line " + std::to_string(have));
        }
        return true;
    }
    if (verb == "scrolltext" || verb == "scrollbytes") { /* <line> / <row>: scroll that side as the user would (Both view follows) */
        (verb == "scrolltext" ? test_scroll_text : test_scroll_bytes) = std::max(0, std::atoi(arg.c_str()) - (verb == "scrolltext" ? 1 : 0));
        return true;
    }
    if (verb == "expecttexttop" || verb == "expectbytestop") { /* the first visible line (1-based) / row (0-based) */
        int have = verb == "expecttexttop" ? text_top + 1 : bytes_top;

        ctx.log(Level::Info, "Scripts test: %s %d", verb == "expecttexttop" ? "top line" : "top row", have);
        if (have != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts." + verb + ":" + arg + " but it is " + std::to_string(have));
        }
        return true;
    }
    /* ---- Find and Go to ---- */
    if (verb == "findopen" || verb == "gotoopen") { /* as Ctrl+F (prefill from the selection) / Ctrl+G; findopen:<query> sets the query too */
        open_find_bar(verb == "gotoopen");
        if (verb == "findopen" && !arg.empty()) {
            set_find_query(arg);
        }
        return true;
    }
    if (verb == "findquery") {
        set_find_query(arg);
        return true;
    }
    if (verb == "findmode") { /* text | hex (the Bytes pane) */
        find_mode = arg == "hex" ? FIND_BYTES_HEX : FIND_BYTES_TEXT;
        return true;
    }
    if (verb == "findpane") { /* text | bytes (Both view) */
        find_pane = arg == "bytes" ? 1 : 0;
        return true;
    }
    if (verb == "findcase" || verb == "findword" || verb == "findall") {
        (verb == "findcase" ? find_case : verb == "findword" ? find_word : find_all) = arg != "0";
        return true;
    }
    if (verb == "findnext" || verb == "findprev") {
        find_step(ctx, verb == "findnext" ? 1 : -1);
        ctx.log(Level::Info, "Scripts test: find %s: %s%s%s", find_q, find_counter(hit_cur, hits.size(), find_error, find_q).c_str(), find_note.empty() ? "" : "; ",
                find_note.c_str());
        return true;
    }
    if (verb == "findclose") { /* as Esc */
        find_open = false;
        return true;
    }
    if (verb == "expectfind") { /* the counter: "3 of 17", "17 matches", "No matches" */
        update_hits();
        std::string c = find_counter(hit_cur, hits.size(), find_error, find_q);

        if (c != arg) {
            ctx.test_fail("scripts.expectfind:" + arg + " but the counter says \"" + c + "\"");
        }
        return true;
    }
    if (verb == "expectfindnote" || verb == "expectfindquery" || verb == "expectgotonote") {
        std::string have = verb == "expectfindnote" ? find_note : verb == "expectgotonote" ? goto_note : std::string(find_q);

        if (verb == "expectfindquery" ? have != arg : have.find(arg) == std::string::npos) {
            ctx.test_fail("scripts." + verb + ":" + arg + " but it is \"" + have + "\"");
        }
        return true;
    }
    if (verb == "expecthit") { /* the current match: "line:<n>" (text) or "<a>-<b>" (bytes, hex) */
        update_hits();
        std::string have = "none";
        char b[48];

        if (hit_cur >= 0 && hit_cur < (int)hits.size()) {
            const FindHit& h = hits[(size_t)hit_cur];

            if (h.line >= 0) {
                std::snprintf(b, sizeof(b), "line:%d", h.line + 1);
            } else {
                std::snprintf(b, sizeof(b), "%04X-%04X", h.off, h.off + h.blen - 1);
            }
            have = b;
        }
        ctx.log(Level::Info, "Scripts test: current match %s", have.c_str());
        if (have != arg) {
            ctx.test_fail("scripts.expecthit:" + arg + " but it is " + have);
        }
        return true;
    }
    if (verb == "expecthitat") { /* some match covers this byte range "<a>-<b>" (bytes) or "line:<n>" */
        update_hits();
        bool found = false;
        char b[48];

        for (const FindHit& h : hits) {
            if (h.line >= 0) {
                std::snprintf(b, sizeof(b), "line:%d", h.line + 1);
            } else {
                std::snprintf(b, sizeof(b), "%04X-%04X", h.off, h.off + h.blen - 1);
            }
            found = found || arg == b;
        }
        if (!found) {
            ctx.test_fail("scripts.expecthitat:" + arg + ": no such match");
        }
        return true;
    }
    if (verb == "gotooffset") { /* as typing into Go to and Enter */
        std::snprintf(goto_q, sizeof(goto_q), "%s", arg.c_str());
        goto_offset(ctx, arg);
        ctx.log(Level::Info, "Scripts test: %s", goto_note.c_str());
        return true;
    }
    if (verb == "expectallhits") {
        update_all_hits(ctx);
        if ((int)all_hits.size() != std::atoi(arg.c_str())) {
            ctx.test_fail("scripts.expectallhits:" + arg + " but there are " + std::to_string(all_hits.size()));
        }
        return true;
    }
    if (verb == "pickallhit") {
        update_all_hits(ctx);
        pick_all_hit(ctx, (size_t)std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "expectscript") {
        if (lower(s->file).rfind(lower(arg), 0) != 0) {
            ctx.test_fail("scripts.expectscript:" + arg + " but the open script is " + s->file);
        }
        return true;
    }
    if (verb == "openbytediff") {
        open_bytediff = true;
        return true;
    }
    if (verb == "exportbytes") {
        export_text(ctx, "the byte listing", s->file.substr(0, s->file.size() - 4) + "_bytes.txt", [this]() { return current() != nullptr ? listing_text(*current()) : std::string(); });
        return true;
    }
    if (verb == "exportchanges") {
        export_text(ctx, "the byte changes", s->file.substr(0, s->file.size() - 4) + "_byte_changes.txt", [this]() { return current() != nullptr ? changes_text(*current()) : std::string(); });
        return true;
    }
    return false;
}

TK_REGISTER_TAB(ScriptsTab, 40);

} // namespace
} // namespace tk

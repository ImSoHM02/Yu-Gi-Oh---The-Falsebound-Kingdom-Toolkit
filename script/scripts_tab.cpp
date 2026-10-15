/*
 * The Falsebound Kingdom Toolkit: the Scripts tab (mission script editor). Lists the 56 mission scripts of the open disc, shows one
 * as text (the disassembly of fks_core, SCRIPTS.md), lets you edit it line by line with colours, a slot gutter and label links, checks
 * it live (the assembler and validator of fks_core), builds the .lsc, saves text or file, and adds the built file to the Patch tab's
 * pending list as a replacement of the disc's script. The Bytes view shows the build as a hex editor would (fks_bytes.c names every
 * byte), side by side with the text if wanted, with the selection linked both ways and the changes against the disc's file.
 *
 * The editor is a list of lines (not one big text box): a click on a line edits that line, Enter keeps it, Up and Down move on,
 * Esc cancels. Everything runs on the main thread (a script is 16 KB; assembling and checking take well under a millisecond per
 * hundred lines); file dialogs go through the context.
 */
#include "tk_tab.h"

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: the selection of the line being edited (Find's prefill) */

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

/* the first ';' outside quotes, or npos */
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

struct Seg {
    std::string text;
    ImU32 col = 0;
    std::string label; /* a reference to this label (clickable) */
};

struct Line {
    std::string body; /* the line without the original bytes */
    std::string raw;  /* hex words of the ';~' comment ("" when none) */
    std::vector<Seg> segs;
    int seg_version = -1;
    int slot = -1;
    uint8_t diag = 0; /* 0 none, 1 warning, 2 error */
    uint8_t diff = 0; /* 1 = not in the original */
    std::string disp; /* the text as drawn (the segments joined): what Find searches */
};

struct Snapshot {
    std::vector<std::pair<std::string, std::string>> lines;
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
    int sel = -1;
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

class ScriptsTab : public Tab {
public:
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

private:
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
    int edit_row = -1;
    char edit_buf[2048] = {};
    bool edit_focus = false;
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
    std::string edit_sel_text;                 /* selected text in the line being edited */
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
    scripts.clear();
    cur = -1;
    edit_row = -1;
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
    scripts.clear();
    cur = -1;
    edit_row = -1;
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
    refresh(ctx, false);
}

/* ---- live check ----------------------------------------------------------------------------------------------------------- */

void ScriptsTab::recolor(Line& l)
{
    l.segs.clear();
    l.seg_version = label_version;
    const std::string& s = l.body;
    size_t cpos = comment_start(s);
    std::string code = cpos == std::string::npos ? s : s.substr(0, cpos);
    std::string cm = cpos == std::string::npos ? std::string() : s.substr(cpos);
    size_t i = 0, n = code.size();
    bool first = true;

    auto add = [&](const std::string& t, ImU32 c, const std::string& lab = std::string()) {
        Seg g;

        g.text = t;
        g.col = c;
        g.label = lab;
        l.segs.push_back(std::move(g));
    };
    size_t indent = 0;

    while (indent < n && code[indent] == ' ') {
        indent++;
    }
    if (indent > 0) {
        add(std::string(std::min<size_t>(indent, 4), ' '), COL_OP);
    }
    i = indent;
    while (i < n) {
        while (i < n && (code[i] == ' ' || code[i] == '\t')) {
            i++;
        }
        if (i >= n) {
            break;
        }
        size_t j = i;
        bool q = false;

        while (j < n && (q || (code[j] != ' ' && code[j] != '\t'))) {
            if (code[j] == '"') {
                q = !q;
            }
            j++;
        }
        std::string tok = code.substr(i, j - i);

        if (first && tok.size() > 1 && tok.back() == ':' && (std::isalpha((unsigned char)tok[0]) || tok[0] == '_')) {
            add(tok + " ", COL_LABELDEF);
            i = j;
            continue;
        }
        if (first || l.segs.empty() || (l.segs.size() == 1 && l.segs[0].col == COL_LABELDEF)) {
            /* the head word */
            ImU32 col = COL_OP;

            if (tok[0] == '.') {
                col = COL_DIRECTIVE;
            } else if (tok == "marker" || tok == "skip" || tok == "call" || tok == "raw" || tok == "goto" || tok == "return" || tok == "return_all") {
                col = COL_FLOW;
            } else if (tok.rfind("if_", 0) == 0 || tok.rfind("battle_", 0) == 0) {
                col = COL_COND;
            }
            add(tok, col);
            first = false;
            i = j;
            continue;
        }
        first = false;
        size_t eq = std::string::npos;

        q = false;
        for (size_t k = 0; k < tok.size(); k++) {
            if (tok[k] == '"') {
                q = !q;
            } else if (tok[k] == '=' && !q) {
                eq = k;
                break;
            }
        }
        add(" ", COL_OP);
        std::string val = tok;

        if (eq != std::string::npos) {
            add(tok.substr(0, eq), COL_KEY);
            add("=", COL_EQ);
            val = tok.substr(eq + 1);
        }
        /* the value: comma separated items */
        size_t a = 0;

        while (a <= val.size()) {
            size_t b = a;

            q = false;
            while (b < val.size() && (q || val[b] != ',')) {
                if (val[b] == '"') {
                    q = !q;
                }
                b++;
            }
            std::string item = val.substr(a, b - a);

            if (!item.empty()) {
                if (item[0] == '"') {
                    add(item, COL_STR);
                } else if (is_number(item)) {
                    add(item, COL_NUM);
                } else if (labels.count(item) != 0) {
                    add(item, COL_LABELREF, item);
                } else {
                    add(item, COL_SYM);
                }
            }
            if (b < val.size()) {
                add(",", COL_EQ);
            }
            a = b + 1;
        }
        i = j;
    }
    if (!cm.empty()) {
        if (!code.empty()) {
            add("  ", COL_COMMENT);
        }
        add(cm, COL_COMMENT);
    }
    if (show_raw && !l.raw.empty()) {
        add("  ;~ " + l.raw, COL_RAW);
    }
    l.disp.clear();
    for (const Seg& g : l.segs) {
        l.disp += g.text;
    }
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
    s.undo.push_back(std::move(sn));
    if (s.undo.size() > 200) {
        s.undo.erase(s.undo.begin());
    }
    s.redo.clear();
}

void ScriptsTab::do_undo(Context& ctx, bool redo)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    std::vector<Snapshot>& from = redo ? s->redo : s->undo;
    std::vector<Snapshot>& to = redo ? s->undo : s->redo;

    if (from.empty()) {
        return;
    }
    Snapshot now;

    for (const Line& l : s->lines) {
        now.lines.emplace_back(l.body, l.raw);
    }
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
    refresh(ctx, false);
}

void ScriptsTab::revert(Context& ctx)
{
    Script* s = current();

    if (s == nullptr || !s->loaded) {
        return;
    }
    end_edit(ctx, false);
    push_undo(*s);
    FksBuf out = {};
    FksDiag d = {};

    if (fks_disassemble(s->orig.data(), s->orig.size(), s->file.c_str(), names, 0, &out, &d)) {
        set_text(*s, out.p != nullptr ? std::string(out.p, out.n) : std::string());
    }
    fks_buf_free(&out);
    fks_diag_free(&d);
    s->sel = -1;
    refresh(ctx, false);
    ctx.log(Level::Info, "Scripts: %s reverted to the disc's version (Undo brings your edits back)", s->file.c_str());
}

/* ---- editing ------------------------------------------------------------------------------------------------------------- */

void ScriptsTab::begin_edit(Script& s, int row)
{
    if (row < 0 || row >= (int)s.lines.size()) {
        return;
    }
    edit_row = row;
    s.sel = row;
    std::snprintf(edit_buf, sizeof(edit_buf), "%s", s.lines[(size_t)row].body.c_str());
    edit_focus = true;
}

void ScriptsTab::end_edit(Context& ctx, bool commit)
{
    Script* s = current();

    if (s == nullptr || edit_row < 0) {
        edit_row = -1;
        return;
    }
    int row = edit_row;

    edit_row = -1;
    if (commit && row < (int)s->lines.size() && s->lines[(size_t)row].body != edit_buf) {
        push_undo(*s);
        s->lines[(size_t)row].body = trim_right(edit_buf);
        refresh(ctx, false);
    }
}

void ScriptsTab::insert_line(Context& ctx, int after, const std::string& text, bool edit_it)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    push_undo(*s);
    Line l;

    l.body = text;
    int at = std::min<int>(std::max(after + 1, 0), (int)s->lines.size());

    s->lines.insert(s->lines.begin() + at, std::move(l));
    refresh(ctx, false);
    s->sel = at;
    scroll_to = at;
    if (edit_it) {
        begin_edit(*s, at);
    }
}

void ScriptsTab::delete_line(Context& ctx, int row)
{
    Script* s = current();

    if (s == nullptr || row < 0 || row >= (int)s->lines.size()) {
        return;
    }
    end_edit(ctx, true);
    push_undo(*s);
    s->lines.erase(s->lines.begin() + row);
    s->sel = std::min(row, (int)s->lines.size() - 1);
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

void ScriptsTab::insert_command(Context& ctx, const FksOp* op)
{
    Script* s = current();

    if (s != nullptr) {
        insert_line(ctx, s->sel >= 0 ? s->sel : (int)s->lines.size() - 1, template_of(op), true);
    }
}

void ScriptsTab::insert_pseudo(Context& ctx, const std::string& text)
{
    Script* s = current();

    if (s != nullptr) {
        insert_line(ctx, s->sel >= 0 ? s->sel : (int)s->lines.size() - 1, text, true);
    }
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
    s->sel = row;
    scroll_to = row;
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
    ctx.log(Level::Info, "Scripts: %s added to the patch (Patch tab: write the patched image or an .fkp file)", s->file.c_str());
    return true;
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
    ImGui::BeginDisabled(s->sel < 0);
    place("Line below");
    if (ImGui::Button("Line below")) {
        insert_line(ctx, s->sel, "    ", true);
    }
    place("Duplicate");
    if (ImGui::Button("Duplicate")) {
        if (s->sel >= 0 && s->sel < (int)s->lines.size()) {
            insert_line(ctx, s->sel, s->lines[(size_t)s->sel].body, false);
        }
    }
    place("Delete line");
    if (ImGui::Button("Delete line")) {
        delete_line(ctx, s->sel);
    }
    ImGui::EndDisabled();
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
}

void ScriptsTab::draw_editor(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    ImGui::BeginChild("##editor", ImVec2(width, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    if (ImGui::IsWindowFocused()) {
        find_pane = 0; /* Find searches the pane that was used last */
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));
    const float rh = ImGui::GetFrameHeightWithSpacing();
    const float sel_h = rh - ImGui::GetStyle().ItemSpacing.y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gutter_w = ImGui::CalcTextSize("0000 0000").x + 18.0f;
    int jump_row = -1;
    std::string jump_label;

    if (scroll_to >= 0) {
        float y = std::max(0.0f, (float)scroll_to * rh - height * 0.35f);

        ImGui::SetScrollY(y);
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
        text_top = (int)(sy / rh + 0.5f);
    }
    ImGuiListClipper clip;

    clip.Begin((int)s->lines.size(), rh);
    if (edit_row >= 0) {
        clip.IncludeItemByIndex(edit_row);
    }
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            Line& l = s->lines[(size_t)i];
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            const float avail = std::max(ImGui::GetContentRegionAvail().x, 1200.0f);

            ImGui::PushID(i);
            if (i == edit_row) {
                ImGui::Selectable("##r", true, ImGuiSelectableFlags_None, ImVec2(0, sel_h));
            } else {
                bool clicked = ImGui::Selectable("##r", i == s->sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(avail, sel_h));
                bool hovered = ImGui::IsItemHovered();

                if (l.seg_version != label_version) {
                    recolor(l);
                }
                /* find the label under the mouse */
                float x = p0.x + gutter_w + 6.0f;
                const std::string* hot = nullptr;
                float mx = ImGui::GetMousePos().x;

                for (const Seg& g : l.segs) {
                    float w = ImGui::CalcTextSize(g.text.c_str()).x;

                    if (hovered && !g.label.empty() && mx >= x && mx <= x + w) {
                        hot = &g.label;
                    }
                    x += w;
                }
                if (hovered && hot != nullptr) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s: click to jump (Back returns)", hot->c_str());
                }
                if (clicked) {
                    if (hot != nullptr) {
                        jump_row = labels.count(*hot) ? labels[*hot] : -1;
                        jump_label = *hot;
                    } else {
                        s->sel = i;
                        begin_edit(*s, i);
                    }
                }
                if (ImGui::BeginPopupContextItem("##rowmenu")) {
                    s->sel = i;
                    if (ImGui::MenuItem("Edit line")) {
                        begin_edit(*s, i);
                    }
                    if (ImGui::MenuItem("Insert line below")) {
                        insert_line(ctx, i, "    ", true);
                    }
                    if (ImGui::MenuItem("Duplicate line")) {
                        insert_line(ctx, i, l.body, false);
                    }
                    if (ImGui::MenuItem("Delete line")) {
                        delete_line(ctx, i);
                    }
                    ImGui::Separator();
                    if (ImGui::BeginMenu("Insert command below")) {
                        for (int c = 0; c < CAT_COUNT; c++) {
                            if (ImGui::BeginMenu(cat_names[c])) {
                                for (int k = 0; k < fks_op_count(); k++) {
                                    const FksOp* op = fks_op_at(k);

                                    if (category_of(op) == c && ImGui::MenuItem(op->name)) {
                                        insert_command(ctx, op);
                                    }
                                }
                                ImGui::EndMenu();
                            }
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::EndPopup();
                }
                /* gutter, then the coloured text */
                const float ty = p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f - 1.0f;
                char gb[24];

                if (l.slot >= 0) {
                    std::snprintf(gb, sizeof(gb), "%4d %4d", i + 1, l.slot);
                } else {
                    std::snprintf(gb, sizeof(gb), "%4d     ", i + 1);
                }
                dl->AddText(ImVec2(p0.x + 12.0f, ty), IM_COL32(130, 130, 145, 255), gb);
                if (l.diag != 0) {
                    dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p0.x + 4.0f, p0.y + sel_h), l.diag >= 2 ? IM_COL32(235, 80, 80, 255) : IM_COL32(235, 200, 70, 255));
                } else if (show_diff && l.diff) {
                    dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p0.x + 4.0f, p0.y + sel_h), IM_COL32(90, 200, 120, 255));
                }
                x = p0.x + gutter_w + 6.0f;
                /* Find: every match on the line, the current one stronger */
                if (find_open && find_hits_pane == 0) {
                    auto it = line_hits.find(i);

                    if (it != line_hits.end()) {
                        for (int k : it->second) {
                            const FindHit& h = hits[(size_t)k];
                            const char* t = l.disp.c_str();

                            if ((size_t)(h.col + h.len) > l.disp.size()) {
                                continue;
                            }
                            float x0 = x + ImGui::CalcTextSize(t, t + h.col).x, x1 = x + ImGui::CalcTextSize(t, t + h.col + h.len).x;

                            dl->AddRectFilled(ImVec2(x0, p0.y), ImVec2(x1, p0.y + sel_h), k == hit_cur ? COL_HIT_CUR : COL_HIT);
                            if (k == hit_cur) {
                                dl->AddRect(ImVec2(x0, p0.y), ImVec2(x1, p0.y + sel_h), IM_COL32(255, 230, 120, 255));
                            }
                        }
                    }
                }
                for (const Seg& g : l.segs) {
                    dl->AddText(ImVec2(x, ty), g.col, g.text.c_str());
                    float w = ImGui::CalcTextSize(g.text.c_str()).x;

                    if (!g.label.empty()) {
                        dl->AddLine(ImVec2(x, ty + ImGui::GetTextLineHeight()), ImVec2(x + w, ty + ImGui::GetTextLineHeight()), g.col);
                    }
                    x += w;
                }
            }
            if (i == edit_row) {
                {
                    char gb[24];

                    std::snprintf(gb, sizeof(gb), l.slot >= 0 ? "%4d %4d" : "%4d     ", i + 1, l.slot);
                    dl->AddText(ImVec2(p0.x + 12.0f, p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f - 1.0f), IM_COL32(200, 200, 90, 255), gb);
                }
                ImGui::SetCursorScreenPos(ImVec2(p0.x + gutter_w, p0.y));
                ImGui::SetNextItemWidth(std::max(400.0f, ImGui::GetContentRegionAvail().x - 8.0f));
                if (edit_focus) {
                    ImGui::SetKeyboardFocusHere();
                    edit_focus = false;
                }
                bool enter = ImGui::InputText("##edit", edit_buf, sizeof(edit_buf), ImGuiInputTextFlags_EnterReturnsTrue);
                bool active = ImGui::IsItemActive();

                /* the selected part of the line being edited: Ctrl+F starts with it */
                edit_sel_text.clear();
                if (ImGuiInputTextState* st = ImGui::GetInputTextState(ImGui::GetItemID())) {
                    if (st->HasSelection()) {
                        int a = std::min(st->GetSelectionStart(), st->GetSelectionEnd()), b = std::max(st->GetSelectionStart(), st->GetSelectionEnd());

                        if (a >= 0 && b <= st->TextLen) {
                            edit_sel_text.assign(st->TextA.Data + a, (size_t)(b - a));
                        }
                    }
                }

                if (enter) {
                    end_edit(ctx, true);
                    if (ImGui::GetIO().KeyCtrl) {
                        insert_line(ctx, i, "    ", true);
                    }
                } else if (active && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
                    end_edit(ctx, true);
                    if (i + 1 < (int)s->lines.size()) {
                        begin_edit(*s, i + 1);
                        scroll_to = std::max(0, i + 1 - 3);
                    }
                } else if (active && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
                    end_edit(ctx, true);
                    if (i > 0) {
                        begin_edit(*s, i - 1);
                    }
                } else if (active && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    end_edit(ctx, false);
                } else if (!active && !edit_focus && ImGui::IsMouseClicked(0)) {
                    end_edit(ctx, true); /* clicked elsewhere */
                }
            }
            ImGui::PopID();
        }
    }
    clip.End();
    ImGui::PopStyleVar(2);
    ImGui::EndChild();
    if (jump_row >= 0) {
        end_edit(ctx, true);
        jump_to_row(jump_row, true);
    }
    (void)jump_label;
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
                if (find_tab == 0 && s->sel >= 0) {
                    Line& l = s->lines[(size_t)s->sel];
                    size_t at = l.body.find("msg=");

                    if (at != std::string::npos) {
                        size_t e = at + 4;

                        while (e < l.body.size() && l.body[e] != ' ' && l.body[e] != ';') {
                            e++;
                        }
                        push_undo(*s);
                        l.body = l.body.substr(0, at + 4) + ids + l.body.substr(e);
                        refresh(ctx, false);
                    }
                }
                ImGui::SetClipboardText(ids);
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Double-click a row: the id goes into the msg= of the selected line (messages) and onto the clipboard. Monsters, marshals and");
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

    std::snprintf(key, sizeof(key), "%d|%d|%d|%d|%d|%d|%d|%d|", cur, pane, find_mode, find_case ? 1 : 0, find_word ? 1 : 0, label_version, show_raw ? 1 : 0,
                  view_built ? 1 : 0);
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
        s->sel = h.line;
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
    bool at_current = hit_cur >= 0 && hit_cur < n &&
                      ((pane == 0 && hits[(size_t)hit_cur].line == s->sel) || (pane == 1 && hits[(size_t)hit_cur].off == sel_a));

    if (at_current) {
        next = hit_cur + dir;
    } else {
        /* from the cursor: the selected line, or the first selected byte */
        int pos = pane == 0 ? s->sel : sel_a;

        if (dir > 0) {
            for (int i = 0; i < n && next < 0; i++) {
                if ((pane == 0 ? hits[(size_t)i].line : hits[(size_t)i].off) >= std::max(pos, 0)) {
                    next = i;
                }
            }
            if (next < 0) {
                next = n;
            }
        } else {
            for (int i = n - 1; i >= 0 && next < 0; i--) {
                if ((pane == 0 ? hits[(size_t)i].line : hits[(size_t)i].off) <= (pos < 0 ? 1 << 30 : pos)) {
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

bool ScriptsTab::goto_offset(Context& ctx, const std::string& text)
{
    Script* s = current();
    std::string t;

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

    std::snprintf(key, sizeof(key), "%d|%d|%d|%d|%d|%d|%d|", cur, pane, find_mode, find_case ? 1 : 0, find_word ? 1 : 0, label_version, show_raw ? 1 : 0);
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
        return;
    }
    find_focus = true;
    /* start with the selection when it is short: the selected text of the line being edited, or a few selected bytes */
    if (find_pane_now() == 0) {
        if (edit_row >= 0 && !edit_sel_text.empty() && edit_sel_text.size() <= 60) {
            set_find_query(edit_sel_text);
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
    if (find_open && ImGui::IsKeyPressed(ImGuiKey_F3, true)) {
        find_step(ctx, io.KeyShift ? -1 : 1);
    }
    if (find_open && (find_input_active || goto_input_active) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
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
    if (ImGui::InputTextWithHint("##goto", iso_offsets && s->iso_off >= 0 ? "disc offset (hex)" : "file offset (hex)", goto_q, sizeof(goto_q),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        goto_offset(ctx, goto_q);
        goto_focus = goto_bad;
    }
    goto_input_active = ImGui::IsItemActive();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Ctrl+G: go to an offset in hex (0x optional), %s, as a hex editor's Go to", iso_offsets ? "in the disc image" : "in the file");
    }
    place(ImGui::GetFrameHeight());
    if (ImGui::Button("x##findclose")) {
        find_open = false;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Close (Esc)");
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

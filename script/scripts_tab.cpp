/*
 * The Falsebound Kingdom Toolkit: the Scripts tab (mission script editor). Lists the 56 mission scripts of the open disc, shows one
 * as text (the disassembly of fks_core, SCRIPTS.md), lets you edit it line by line with colours, a slot gutter and label links, checks
 * it live (the assembler and validator of fks_core), builds the .lsc, saves text or file, and adds the built file to the Patch tab's
 * pending list as a replacement of the disc's script.
 *
 * The editor is a list of lines (not one big text box): a click on a line edits that line, Enter keeps it, Up and Down move on,
 * Esc cancels. Everything runs on the main thread (a script is 16 KB; assembling and checking take well under a millisecond per
 * hundred lines); file dialogs go through the context.
 */
#include "tk_tab.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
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
    ~ScriptsTab() override { free_names(); }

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
    void draw_editor(Context& ctx, float height);
    void draw_diagnostics(Context& ctx, float height);
    void draw_finder(Context& ctx);
    void draw_diff_popup(Context& ctx);
    void draw_insert_menu(Context& ctx);
    const std::string& message_text(int id);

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
    (void)ctx;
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
    place("Find...");
    if (ImGui::Button("Find...")) {
        open_finder = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Look up message texts, monsters, marshals and skill cards by text or id");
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

void ScriptsTab::draw_editor(Context& ctx, float height)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    ImGui::BeginChild("##editor", ImVec2(0, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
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
        float total = ImGui::GetContentRegionAvail().y;
        float dh = std::min(std::max(diag_h, 80.0f), total * 0.5f);

        draw_editor(ctx, std::max(120.0f, total - dh - 6.0f));
        draw_diagnostics(ctx, 0);
    }
    ImGui::EndGroup();
    draw_finder(ctx);
    draw_diff_popup(ctx);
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
    return false;
}

TK_REGISTER_TAB(ScriptsTab, 40);

} // namespace
} // namespace tk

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
#include "tk_ui.h"
#include "code_edit.h"
#include "placement_view.h"
#include "route_view.h"
#include "tk_modelpane.h" /* MouseScript: the route editor's real-mouse test hooks */
#include "routes.h"
#include "new_mission.h"
#include "fk_mod.h"
#include "fkm.h"

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: the selection of the line being edited (Find's prefill) */

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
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

#define ROUTES_PATH "mod:routes" /* the pending entry of the enemy routes (fk_iso.h FK_MODONLY_PREFIX): data/routes.toml */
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

/* The briefing's sentence for a tooltip: the game's line break code [100] as a space. */
std::string win_full_text(const std::string& desc)
{
    std::string s;
    for (size_t i = 0; i < desc.size(); i++) {
        if (desc.compare(i, 5, "[100]") == 0 || desc[i] == '\n') {
            if (!s.empty() && s.back() != ' ') {
                s += ' ';
            }
            i += desc[i] == '\n' ? 0 : 4;
        } else {
            s += desc[i];
        }
    }
    return s;
}

/* The script list's short form of a win condition. Almost every one starts with the side that has to do it ("Yugi's forces free
 * MAKHAD.", "Kaiba's forces take control of[100]RIZ-PHONN."), which the Story column says already: the short form drops that subject,
 * shortens "take control of" to "take" and drops the full stop ("Free MAKHAD", "Take RIZ-PHONN", "Wipe out Bandit Keith's team",
 * "Survive until time runs out"). Conditions about someone else ("Mai's team defeats Joey.", "All teams enter CRAW-VALLEY.") keep their
 * words. The whole sentence stays in the tooltip and the filter. */
std::string win_short_of(const std::string& desc)
{
    std::string s = win_full_text(desc);
    while (!s.empty() && (s.back() == '.' || s.back() == ' ')) {
        s.pop_back();
    }
    size_t f = s.find("'s forces ");
    if (f != std::string::npos && f > 0 && f < 24 && s.find(' ') >= f) {
        s = s.substr(f + 10);
        static const char k_take[] = "take control of ";
        if (s.rfind(k_take, 0) == 0) {
            s = "take " + s.substr(sizeof(k_take) - 1);
        }
        if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') {
            s[0] = (char)(s[0] - 'a' + 'A');
        }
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
    std::string win_short; /* the list's short form of it ("Free MAKHAD"; win_short_of) */
    bool loaded = false;
    bool modified = false;
    std::vector<uint8_t> orig;
    std::vector<Line> lines;
    std::vector<std::string> orig_norm; /* normalized code lines of the original dump */
    std::vector<std::pair<std::string, std::string>> orig_lines; /* the original dump's lines (body, ';~' bytes): Revert line */
    int orig_slots = -1;                /* command slots the disc's version uses */
    std::vector<Snapshot> undo, redo;
    int sel = -1;      /* the caret's line (the line the Bytes view and the lookups use) */
    int sel_seen = -1; /* `sel` as last matched with the caret: a different value was set from outside (a jump, a match) */
    sted::EdState ed;  /* caret and selection in the text */
    float scroll = 0;
    long long iso_off = -1; /* where the file starts in the disc image */
    std::shared_ptr<NewMission> nm; /* a new mission (new_mission.h): file is its pending path "newmission/y23.lsc" */
    uint64_t kept = 0;                /* a hash of the text as last saved to a file (Save text, Save .lsc); 0: never */
};

uint64_t text_hash(const std::string& t)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : t) {
        h = (h ^ c) * 1099511628211ull;
    }
    return h | 1;
}

/* The Bytes view's colours (the legend draws the same ones), from the design tokens: tints of the code colours over the well. */
struct BytePal {
    ImU32 header_a, header_b, kind, opcode, arg_a, arg_b, unknown; /* cell tints */
    ImU32 tx, unused, empty, changed;                              /* byte text */
    ImU32 sel, sel_line, hit, hit_cur;                             /* selection, Find matches */
    ImU32 slot_line, header_end, offset, decoded, decoded_dim;
};

BytePal byte_pal()
{
    const ui::Palette& p = ui::pal();
    const bool dark = ui::theme() == ui::Theme::Dark;
    BytePal b;

    b.header_a = ui::mix(p.well, p.str, dark ? 0.22f : 0.20f);
    b.header_b = ui::mix(p.well, p.str, dark ? 0.30f : 0.28f);
    b.kind = ui::mix(p.well, p.text, dark ? 0.18f : 0.15f);
    b.opcode = ui::mix(p.well, p.link, dark ? 0.32f : 0.22f);
    b.arg_a = ui::mix(p.well, p.ref, dark ? 0.22f : 0.24f);
    b.arg_b = ui::mix(p.well, p.ref, dark ? 0.30f : 0.32f);
    b.unknown = ui::mix(p.well, p.err, dark ? 0.30f : 0.20f);
    b.tx = p.text;
    b.unused = p.comment;
    b.empty = ui::mix(p.well, p.comment, 0.55f);
    b.changed = p.change;
    b.sel = ui::with_alpha(p.accent, dark ? 0.30f : 0.20f);
    b.sel_line = p.accent;
    b.hit = ui::mix(p.sel, p.accent, 0.12f);
    b.hit_cur = ui::mix(p.sel, p.accent, 0.35f);
    b.slot_line = p.line2;
    b.header_end = p.line;
    b.offset = p.dim;
    b.decoded = p.text;
    b.decoded_dim = p.dim;
    return b;
}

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

/* ---- the text format's own tables (SCRIPTS.md "The text format"): completion and the editor's colours ------------------------- */

struct DirKeys {
    const char* dir;
    const char* keys;
};
const DirKeys dir_keys[] = {
    { ".header", "day_sounds mission start end h08 prices h10" },
    { ".node", "owner attitude kind facility_a facility_b value card chance shop pad tag reward" },
    { ".reward", "skills" },
    { ".messages", "win lose" },
    { ".place", "tag mode base x z" },
    { ".entry", "hub map tail" },
    { "marker", "mode" },
    { "call", "target" },
};
const char* const directives[] = { ".header", ".node", ".reward", ".messages", ".place", ".entry", ".code", ".org", ".space" };
/* The records that are not opcodes; `flow`: they decide where the script goes (a call; a section end, which returns to an entry point
 * or waits for START), so the editor shows them with flow control. */
struct PseudoOp {
    const char* name;
    bool flow;
};
const PseudoOp pseudo_ops[] = { { "marker", false }, { "skip", true }, { "raw", false }, { "call", true } };

/* The names a directive's argument takes instead of a number (as the assembler reads them), or NULL. */
const FksSym* dir_syms(const std::string& dir, const std::string& key)
{
    static const FksSym owner_syms[] = { { 0, "player" }, { 1, "enemy" }, { 2, "other" }, { 0xFF, "none" }, { 0, nullptr } };
    static const FksSym place_syms[] = { { 0, "base" }, { 1, "map" }, { 0, nullptr } };
    static const FksSym none_syms[] = { { 0xFF, "none" }, { 0, nullptr } };

    if (dir == ".node" && key == "owner") {
        return owner_syms;
    }
    if (dir == ".place" && key == "mode") {
        return place_syms;
    }
    if ((dir == ".node" && (key == "facility_a" || key == "facility_b" || key == "card")) || dir == ".messages") {
        return none_syms;
    }
    return nullptr;
}

/* Arguments written as bare hex bytes (`pad=00,00,5a`, `tail=`, the record of `raw`): the assembler reads them in hex. */
bool hex_bytes_arg(const std::string& head, const std::string& key)
{
    return (head == ".node" && key == "pad") || (head == ".entry" && key == "tail") || head == "raw";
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
    bool idle() const override { return inject.empty() && !route_mouse.busy(); }
    void toolbar(Context& ctx) override;
    void edit_menu(Context& ctx) override;
    void view_menu(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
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
    std::string newmon_sig;             /* the New monsters tab's monsters with fixed ids, as last given to `names` */
    std::string arena_sig;              /* the New arenas tab's view version, as last given to `names` */
    std::vector<uint8_t> dol_bytes;     /* main.dol (the stages' base table) */
    /* the Map view (placement_view.h): the stages read so far, by id */
    std::map<int, std::unique_ptr<FkmStage>> stages;
    std::map<int, std::string> stage_src; /* where each cached map came from ("disc", "stages:<version>", "mod:<folder>") */
    std::string mission_dir;              /* the mod folder the new missions were read from (its stages for the Map view) */
    PlacementView place_view;
    /* enemy routes (routes.h, route_view.h): every mission's routes as one set (one pending entry, data/routes.toml), its own Undo
     * steps, and the Map view's mode */
    routes::Doc routes_doc;
    std::vector<routes::Doc> routes_undo, routes_redo;
    RouteView route_view;
    MouseScript route_mouse;            /* test hooks rtmapclick / rtmapdrag: real mouse events on the route map */
    int map_mode = 0;                   /* the Map view edits 0 the units and bases, 1 the enemy routes */
    std::string routes_built;           /* the set's text as last added to the patch */
    bool routes_active() const { return view_mode == VIEW_MAP && map_mode == 1; }
    static std::string route_id(const Script& s) { return lower(s.file); }
    std::string route_section(const Script& s, std::string* why = nullptr) const;
    std::map<std::string, std::string> route_sections() const;
    void route_info(Context& ctx, const Script& s, routes::MissionInfo& mi, RouteCtx& rc);
    void routes_step(bool redo);
    void routes_set(const std::string& id, const routes::Mission& m, bool undo_step);
    bool add_routes_to_patch(Context& ctx);
    bool routes_text(std::string& text, std::string& why) const;
    int read_routes_folder(Context& ctx, const std::string& dir);
    std::string set_default_key(Context& ctx, Script& s);
    bool route_test_action(Context& ctx, Script& s, const std::string& verb, const std::string& arg);
    /* new missions (new_mission.h) */
    bool new_mission_open = false;
    int new_mission_story = 0;
    std::string nm_scratch;             /* message_text's answer for a new mission's own line */
    Script* create_new_mission(Context& ctx, int story, std::shared_ptr<NewMission> loaded = nullptr);
    void open_mission_folder(Context& ctx, const std::string& dir);
    void draw_new_mission_popup(Context& ctx);
    void draw_entry(Context& ctx, float width, float height);
    std::string file_label(const Script& s) const { return s.nm ? nm_name(s.nm->story, s.nm->index) + ".lsc" : s.file; }
    void nm_changed(Script& s);
    const FkmStage* stage_of(Context& ctx, int id, std::string& note);
    void draw_map(Context& ctx, float width, float height);
    void apply_place(Context& ctx, const PlaceOut& out);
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
    void draw_list(Context& ctx);
    void draw_editor_frame(Context& ctx, float height);
    void draw_view_checks(Context& ctx);
    void draw_editor(Context& ctx, float width, float height);
    void draw_check(Context& ctx, float column_h);
    void draw_selected(Context& ctx);
    void draw_changes(Context& ctx);
    void draw_names(Context& ctx);
    void draw_finder(Context& ctx);
    void use_message_id(Context& ctx, const std::string& id);
    void draw_diff_popup(Context& ctx);
    void draw_insert_menu(Context& ctx);
    void draw_insert_items(Context& ctx);
    const std::string& message_text(int id);

    /* layout and the panels on the right */
    float list_css = 360.0f;          /* the script list's width (CSS px, setting scripts_list_w) */
    bool list_loaded = false, list_dragging = false;
    float check_h = 0;                /* last frame's height of the Check frame */
    float check_rows_h = 0;           /* last frame's height of its rows */
    int theme_seen = -1;
    bool names_in_data = false;       /* a name link opened the Text & Data tab */
    std::map<std::string, std::vector<int>> label_refs; /* label -> the lines that name it */
    struct NameRef {
        int kind; /* 0 message, 1 monster, 2 marshal, 3 skill card */
        int id;
    };
    void names_of_line(const Script& s, int line, std::vector<NameRef>& out) const;
    void open_name(Context& ctx, int kind, int id);
    std::string label_of_line(const Script& s, int line, bool& is_label) const;
    int slot_of_line(const Script& s, int line) const;
    int header_line_of(const Script& s, const std::string& msg) const;
    void go_back();
    bool line_revertable(const Script& s, int line) const;
    void revert_line(Context& ctx, int line);
    int lines_changed_since_build(const Script& s) const;
    int pending_index(Context& ctx, const Script& s) const;
    void open_text_dialog(Context& ctx);
    void save_text_dialog(Context& ctx);
    void save_lsc_dialog(Context& ctx);

    /* the Bytes view (SCRIPTS.md "The bytes"): the built file (or the disc's while the text does not assemble), what every byte is,
     * which line made it, and the bytes that differ from the disc's file */
    enum { VIEW_TEXT = 0, VIEW_BYTES, VIEW_BOTH, VIEW_MAP, VIEW_ENTRY };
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
    void draw_bytes_bar(Context& ctx);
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
    dol_bytes.clear();
    stages.clear();
    fks_diag_free(&diag);
    diag = FksDiag{};
}

void ScriptsTab::on_disc_opened(Context& ctx)
{
    free_names();
    newmon_sig.clear();
    arena_sig.clear();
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
        dol_bytes = dol;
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
                s.win_short = win_short_of(s.desc);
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
    std::vector<std::pair<std::string, std::string>> written; /* pending entries whose bytes went into the last output written */

    if (Tab* p = ctx.find_tab("patch")) {
        p->link_values(ctx, "written", written);
    }
    for (const Script& s : scripts) {
        bool kept = s.kept != 0 && s.loaded && s.kept == text_hash(text_of(s));
        for (const auto& w : written) {
            kept = kept || lower(w.first) == lower(s.file) || (s.nm && lower(w.first).find(lower(s.file)) != std::string::npos);
        }
        edited += s.modified && !kept ? 1 : 0;
    }
    if (edited > 0) {
        ctx.log(Level::Warn, "Scripts: %d edited %s lost when the disc closed. To keep edits, use Save text%s before closing.",
                edited, edited == 1 ? "script was" : "scripts were", TK_ELLIPSIS);
    }
    if (!routes_doc.m.empty()) {
        std::string t, why;
        bool kept = routes_text(t, why) && t == routes_built && !t.empty();
        bool out = false;
        for (const auto& w : written) {
            out = out || w.first == ROUTES_PATH;
        }
        if (!(kept && out)) {
            ctx.log(Level::Warn, "Scripts: the enemy routes were lost when the disc closed. To keep them, add them to the patch and write a mod folder "
                                 "before closing.");
        }
    }
    routes_doc.m.clear();
    routes_undo.clear();
    routes_redo.clear();
    routes_built.clear();
    route_view.sel_unit = -1;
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
    if (s.nm) {
        /* a new mission: the toolkit's blank skeleton is its "original" (Revert file and the change list go back to it) */
        std::string t = s.nm->start_text.empty() ? nm_skeleton(*s.nm, names) : s.nm->start_text;
        std::vector<int> sl(FKS_CMD_COUNT, 0);
        FksDiag d0 = {};

        s.orig.assign(FKS_LSC_SIZE, 0);
        fks_assemble(t.data(), t.size(), names, s.orig.data(), sl.data(), &d0);
        fks_diag_free(&d0);
        set_text(s, t);
    }
    uint8_t* b = s.nm ? nullptr : ctx.disc().iso != nullptr ? fk_disc_original(ctx.disc().iso, s.file.c_str(), -1, &n) : nullptr;

    if (!s.nm && (b == nullptr || n != FKS_LSC_SIZE)) {
        ctx.log(Level::Error, "Scripts: cannot read %s from the disc", s.file.c_str());
        free(b);
        return;
    }
    if (!s.nm) {
        s.orig.assign(b, b + n);
    }
    free(b);
    FksBuf out = {};
    FksDiag d = {};

    if (s.nm) {
        /* the text is set above */
    } else if (!fks_disassemble(s.orig.data(), s.orig.size(), s.file.c_str(), names, 0, &out, &d)) {
        ctx.log(Level::Error, "Scripts: cannot disassemble %s", s.file.c_str());
    } else {
        set_text(s, out.p != nullptr ? std::string(out.p, out.n) : std::string());
    }
    fks_buf_free(&out);
    fks_diag_free(&d);
    s.orig_norm.clear();
    s.orig_lines.clear();
    for (const Line& l : s.lines) {
        std::string nrm = normalized(l.body);

        if (!nrm.empty()) {
            s.orig_norm.push_back(nrm);
        }
        s.orig_lines.emplace_back(l.body, l.raw);
    }
    {
        /* the slots the disc's version uses, counted as the check counts them ("was N" in Changes) */
        std::string t = text_of(s);
        std::vector<uint8_t> b(FKS_LSC_SIZE);
        std::vector<int> sl(FKS_CMD_COUNT, 0);
        FksDiag d2 = {};

        s.orig_slots = 0;
        if (fks_assemble(t.data(), t.size(), names, b.data(), sl.data(), &d2)) {
            for (int v : sl) {
                s.orig_slots += v > 0 ? 1 : 0;
            }
        }
        fks_diag_free(&d2);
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
    place_view.reset();
    route_view.sel_unit = route_view.sel_point = -1;
    route_view.sel_route = 0;
    back_stack.clear();
    scroll_to = s.sel >= 0 ? s.sel : 0;
    undo_merge_ok = false;
    dirty = false;
    editor.bind(&s.lines, &s.ed);
    editor.close_completion();
    refresh(ctx, false);
}

/* ---- live check ----------------------------------------------------------------------------------------------------------- */

/* The segments of a line: exactly its text, cut into runs of one syntax class each (sted::Cls; spaces kept as typed), then the ';~'
 * bytes when shown. The classes come from the language's own tables: the opcode table (a command, or flow control by its flow and
 * pause columns; each argument's names), the directives and records above, and the script's labels. */
void ScriptsTab::recolor(Line& l)
{
    using sted::Cls;
    l.segs.clear();
    l.seg_version = label_version;
    l.width = -1;
    const std::string& s = l.body;
    size_t cpos = comment_start(s);
    const size_t n = cpos == std::string::npos ? s.size() : cpos;
    bool head_done = false, label_done = false;
    std::string head; /* the command, directive or record, lower case */
    const FksOp* op = nullptr;

    auto add = [&](size_t a, size_t b, Cls c, const std::string& lab = std::string()) {
        if (b <= a) {
            return;
        }
        const sted::ClsStyle st = sted::cls_style(c);
        Seg g;

        g.text = s.substr(a, b - a);
        g.col = st.col;
        g.bold = st.bold;
        g.cls = c;
        g.label = lab;
        l.segs.push_back(std::move(g));
    };
    auto field_of = [&](const std::string& key) -> const FksField* {
        for (int k = 0; op != nullptr && k < op->nf; k++) {
            if (lower(op->f[k].name) == key || (op->f[k].alias != nullptr && lower(op->f[k].alias) == key)) {
                return &op->f[k];
            }
        }
        return nullptr;
    };
    /* the class of one value (an item of a comma separated list) */
    auto value_cls = [&](const std::string& key, const std::string& item) -> Cls {
        if (item[0] == '"') {
            return Cls::Name; /* the assembler looks every quoted value up as a monster, marshal or skill card name */
        }
        if (is_number(item) || (item.size() > 1 && item[0] == '@' && is_number(item.substr(1)))) {
            return Cls::Number;
        }
        if (hex_bytes_arg(head, key) && std::all_of(item.begin(), item.end(), [](char c) { return std::isxdigit((unsigned char)c) != 0; })) {
            return Cls::Number;
        }
        if (labels.count(item) != 0) {
            return Cls::Label;
        }
        const FksField* f = field_of(key);
        const FksSym* syms = f != nullptr ? f->syms : dir_syms(head, key);
        const std::string li = lower(item);
        int v = 0;

        if (fks_sym_find(syms, item.c_str(), &v)) {
            return Cls::Name;
        }
        if (f != nullptr && f->sem == SEM_MSG && (li == "none" || li == "keep")) {
            return Cls::Name;
        }
        if ((f != nullptr && f->sem == SEM_TARGET && f->role != ROLE_JUMP) && (li == "next" || li == "return")) {
            return Cls::Name;
        }
        return Cls::Plain; /* not a value of this argument: the check says why */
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
        bool q = false;

        while (j < n && (q || (s[j] != ' ' && s[j] != '\t'))) {
            if (s[j] == '"') {
                q = !q;
            }
            j++;
        }
        std::string tok = s.substr(i, j - i);

        if (!head_done && !label_done && tok.size() > 1 && tok.back() == ':' && (std::isalpha((unsigned char)tok[0]) || tok[0] == '_')) {
            add(i, j, Cls::Label);
            label_done = true;
            i = j;
            continue;
        }
        if (!head_done) {
            Cls c = Cls::Plain; /* an unknown command: the check's squiggle */

            head = lower(tok);
            op = fks_op_by_name(tok.c_str());
            if (op != nullptr) {
                c = fks_op_is_flow(op) ? Cls::Flow : Cls::Command;
            } else if (std::find(std::begin(directives), std::end(directives), head) != std::end(directives)) {
                c = Cls::Directive;
            } else {
                for (const PseudoOp& po : pseudo_ops) {
                    if (head == po.name) {
                        c = po.flow ? Cls::Flow : Cls::Command;
                    }
                }
            }
            add(i, j, c);
            head_done = true;
            i = j;
            continue;
        }
        /* an argument: key=value (or a bare value: `.node 0`, `.org 256`), the value a list of comma separated items */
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
        std::string key;

        if (eq != std::string::npos) {
            key = lower(s.substr(i, eq - i));
            add(i, eq + 1, Cls::Key);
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
                Cls c = value_cls(key, item);

                add(a, b, c, c == Cls::Label ? item : std::string());
            }
            if (b < j) {
                add(b, b + 1, Cls::Key);
            }
            a = b + 1;
        }
        i = j;
    }
    if (cpos != std::string::npos) {
        add(cpos, s.size(), Cls::Comment);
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
        FksCheckOpts co = {};

        co.strict = (strict || strict_check) ? 1 : 0;
        if (s->nm) {
            co.new_mission = 1;
            co.has_text = [](void* c, int id) { return ((const NewMission*)c)->lines.count(id) != 0 ? 1 : 0; };
            co.text_ctx = s->nm.get();
            co.has_icon = [](void* c, int n) { return ((const NewMission*)c)->icons.count(n) != 0 ? 1 : 0; };
        }
        fks_check_ex(img, FKS_LSC_SIZE, names, &co, slot_line, &diag);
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
    /* the lines that name each label (Selected line: "Reached from") */
    label_refs.clear();
    for (size_t k = 0; k < s->lines.size(); k++) {
        const std::string& b = s->lines[k].body;
        size_t cs = comment_start(b);
        std::string code = cs == std::string::npos ? b : b.substr(0, cs);
        std::string w;
        bool q = false;

        code.push_back(' ');
        for (char ch : code) {
            if (ch == '"') {
                q = !q;
            }
            if (!q && (ch == ' ' || ch == '\t' || ch == ',' || ch == '=')) {
                if (!w.empty() && labels.count(w) != 0) {
                    std::vector<int>& r = label_refs[w];

                    if (r.empty() || r.back() != (int)k) {
                        r.push_back((int)k);
                    }
                }
                w.clear();
            } else {
                w.push_back(ch);
            }
        }
    }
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
    if (ctxp != nullptr && ImGui::BeginMenu("Insert command")) {
        draw_insert_items(*ctxp);
        ImGui::EndMenu();
    }
    if (s != nullptr && ImGui::MenuItem("Back", "Alt+Left", false, !back_stack.empty())) {
        go_back();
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
    ImGui::MenuItem("Change bars in the editor", nullptr, &show_diff);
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
                        /* remove kind=marshal takes a marshal slot of the story (a number), not a marshal */
                        sem = v == "marshal" || v == "0" ? SEM_NUM : !v.empty() ? SEM_MONSTER : sem;
                    }
                }
            } else {
                std::string h = lower(head);

                if ((h == "call" && key == "target") || (h == ".entry" && (key == "hub" || key == "map"))) {
                    target = true;
                } else if ((h == ".reward" && key == "skills") || (h == ".node" && (key == "shop" || key == "card"))) {
                    sem = SEM_SKILL;
                }
                if (const FksSym* ds = dir_syms(h, key)) {
                    syms = ds;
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
            if (sem == SEM_ARENA && names != nullptr) {
                /* the arenas a battle can use: the game's 0..18, the mod's own and those of the mods it requires (New arenas tab) */
                for (int id = 0; id <= 49; id++) {
                    if (fks_arena_usable(names, id, nullptr)) {
                        std::string s = std::to_string(id);
                        offer(s, s, id <= 18 ? "arena " + s : "arena " + s + " (the mod's)", 2, prefix, false);
                    }
                }
            }
            if ((sem == SEM_MONSTER || sem == SEM_MARSHAL || sem == SEM_SKILL) && names != nullptr && (quoted || !bare.empty() || explicit_request)) {
                /* monsters: the table, then the new monsters with a fixed id */
                int n = sem == SEM_MONSTER ? FKS_MONSTER_TABLE + fks_new_monster_count(names) : sem == SEM_MARSHAL ? FKS_MARSHAL_COUNT : FKS_SKILL_COUNT;
                const char* what = sem == SEM_MONSTER ? "monster" : sem == SEM_MARSHAL ? "marshal" : "skill card";
                std::set<std::string> seen;

                for (int i = 0; i < n; i++) {
                    int id = sem == SEM_MONSTER && i >= FKS_MONSTER_TABLE ? fks_new_monster_at(names, i - FKS_MONSTER_TABLE) : i;
                    const char* nm = sem == SEM_MONSTER ? fks_monster_name(names, id) : sem == SEM_MARSHAL ? fks_marshal_name(names, id) : fks_skill_name(names, id);
                    char d[48];

                    if (nm == nullptr || nm[0] == '\0' || !seen.insert(nm).second) {
                        continue;
                    }
                    std::snprintf(d, sizeof(d), id > 0xFF ? "%s %d" : "%s 0x%02X", what, id);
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
    if (s->nm) {
        /* script, table entry and lines as one entry; only the mod-folder output carries it */
        std::string why;

        for (const auto& kv : s->nm->lines) {
            if (!nm_line_ok(kv.second, why)) {
                ctx.log(Level::Error, "Scripts: %s line 0x%04X: %s: fix it before adding the mission to the patch", file_label(*s).c_str(), kv.first, why.c_str());
                return false;
            }
        }
        if (!s->nm->title.empty() && !nm_line_ok(s->nm->title, why)) {
            ctx.log(Level::Error, "Scripts: %s title: %s", file_label(*s).c_str(), why.c_str());
            return false;
        }
        std::string members = nm_members_toml(*s->nm), lines = nm_lines_toml(*s->nm);
        FkNewMission m = {};
        size_t n = 0;

        m.story = s->nm->story;
        m.index = s->nm->index;
        m.lsc = img;
        m.lsc_size = FKS_LSC_SIZE;
        m.members = members.c_str();
        m.lines = lines.c_str();
        uint8_t* bundle = fk_newmission_pack(&m, &n);
        bool ok = ctx.add_pending(s->file, -1, bundle, n, "Scripts tab: new mission " + nm_name(m.story, m.index));

        std::free(bundle);
        if (!ok) {
            return false;
        }
    } else {
        if (!s->modified) {
            ctx.log(Level::Warn, "Scripts: %s is the disc's version; adding it anyway", s->file.c_str());
        }
        if (!ctx.add_pending(s->file, -1, img, FKS_LSC_SIZE, "Scripts tab: " + s->file)) {
            return false;
        }
    }
    {
        std::vector<std::string>& b = built_lines[s->file];
        b.clear();
        for (const Line& l : s->lines) {
            b.push_back(l.body);
        }
    }
    if (s->nm) {
        ctx.log(Level::Info, "Scripts: %s added to the patch (a new mission: only the Patch tab's Mod folder output carries it)", s->file.c_str());
    } else {
        ctx.log(Level::Info, "Scripts: %s added to the patch (Patch tab: write a mod folder, the patched image or an .fkp file)", s->file.c_str());
    }
    return true;
}

int ScriptsTab::script_index(const std::string& disc_path) const
{
    size_t sl = disc_path.find_last_of("/\\");
    std::string f = sl == std::string::npos ? disc_path : disc_path.substr(sl + 1);

    if (fk_is_newmission(disc_path.c_str())) {
        for (size_t i = 0; i < scripts.size(); i++) {
            if (scripts[i].nm && scripts[i].file == disc_path) {
                return (int)i;
            }
        }
        return -1;
    }
    for (size_t i = 0; i < scripts.size(); i++) {
        const std::string& n = scripts[i].file;

        if (scripts[i].nm) {
            continue;
        }
        if (n.size() == f.size() && std::equal(n.begin(), n.end(), f.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
            return (int)i;
        }
    }
    return -1;
}

bool ScriptsTab::patch_version(Context&, const std::string& disc_path, int record, uint64_t& version)
{
    if (disc_path == ROUTES_PATH) {
        /* the enemy routes: the text the set would write */
        auto& c = pv_cache[ROUTES_PATH];
        if (c.first != edit_version || c.second == 0) {
            std::string t, why;
            routes_text(t, why);
            c = { edit_version, text_hash(t + "|" + why) | 2u };
        }
        version = c.second;
        return true;
    }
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
        if (s.nm) {
            h ^= nm_hash(*s.nm) * 31u;
        }
        c = { edit_version, h | 2u };
    }
    version = c.second;
    return true;
}

bool ScriptsTab::patch_rebuild(Context& ctx, const std::string& disc_path, int record)
{
    if (disc_path == ROUTES_PATH) {
        return add_routes_to_patch(ctx);
    }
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
    if (disc_path == ROUTES_PATH) {
        return "Scripts has newer route edits";
    }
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
    s->kept = text_hash(t);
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

#define MIDDOT "\xC2\xB7"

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

/* A frame's subtitle is one dim run; this draws a part of it again in another colour ("12 lines changed" in the change colour). The
 * position is the one ui::end_frame gives the subtitle: `p0` is where the frame began, `head_h` the height of its header row. */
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

std::string plural(int n, const char* one, const char* many)
{
    return ui::thousands((unsigned long long)std::max(0, n)) + " " + (n == 1 ? one : many);
}

/* "a, b and c" */
std::string join_and(const std::vector<std::string>& v)
{
    std::string o;

    for (size_t i = 0; i < v.size(); i++) {
        o += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
    }
    return o;
}

/* The "Fix: ..." line of a check message: only where the message itself states the remedy or the valid range (ui::rich markup). */
std::string fix_of(const std::string& m)
{
    char b[160];

    if (m.find("give `taken` a target") != std::string::npos) {
        return "give `taken` a label to call.";
    }
    if (m.find("start that block with a marker") != std::string::npos) {
        return "start the taken block with a `marker` command.";
    }
    if (m.find("needs no marker (or marker mode=3)") != std::string::npos) {
        return "remove the marker from that block, or use `marker mode=3`.";
    }
    if (m.find("0 frames divides by zero") != std::string::npos) {
        return "use 1 frame or more.";
    }
    if (m.find("(1..99 expected)") != std::string::npos) {
        return "use a level from 1 to 99.";
    }
    if (m.find("is beyond the text bank") != std::string::npos) {
        std::snprintf(b, sizeof(b), "use a message id from `0x0000` to `0x%04X` (Look up a name" TK_ELLIPSIS " lists them).", FKS_TEXT_MESSAGES - 1);
        return b;
    }
    if (m.find("is not a roster monster (0..0xB0)") != std::string::npos) {
        return "use a monster id from `0x00` to `0xB0`.";
    }
    if (m.find("is not in the monster table (0..0xBA)") != std::string::npos) {
        return "use a monster id from `0x00` to `0xBA`.";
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

/* A check message without its "slot N (offset 0x...): " prefix (the row says the line). */
std::string message_display(const std::string& m)
{
    if (m.rfind("slot ", 0) == 0) {
        size_t e = m.find("): ");

        if (e != std::string::npos && e < 40) {
            return m.substr(e + 3);
        }
    }
    return m;
}

void ScriptsTab::draw_list(Context& ctx)
{
    ui::FrameOpts fo;
    char sub[16];

    std::snprintf(sub, sizeof(sub), "%zu", scripts.size());
    fo.sub = sub;
    fo.height = -1;
    if (ui::begin_frame("Mission scripts", fo)) {
        const float combo_w = std::round(ui::px(100));
        static const char* const stories[] = { "All stories", "Yugi", "Seto", "Joey" };

        ui::input_filter("##sf", "Filter scripts", list_filter, sizeof(list_filter), ImGui::GetContentRegionAvail().x - combo_w - ui::px(8), false);
        ui::tooltip("A file name, story or win condition");
        ImGui::SameLine(0, ui::px(8));
        if (ui::begin_combo("##story", stories[filter_story], combo_w)) {
            for (int k = 0; k < 4; k++) {
                if (ImGui::Selectable(stories[k], filter_story == k)) {
                    filter_story = k;
                }
            }
            ImGui::EndCombo();
        }
        std::string f = lower(list_filter);
        int shown = 0;

        if (ui::begin_well("##slistwell", ImVec2(0, 0))) {
            /* the first three as wide as their contents, so the win condition gets the rest; a narrow list (a large text size) drops
             * Story, then Map, before the win condition gets too short (the row's tooltip names them) */
            ImFont* mf = ui::font(ui::Font::Mono);
            ImFont* bf = ui::font(ui::Font::Body);
            ImFont* hf = ui::font(ui::Font::CaptionBold);
            auto tw = [](ImFont* fo, const char* s) { return fo->CalcTextSizeA(fo->FontSize, FLT_MAX, 0, s).x; };
            const float file_w = std::ceil(std::max(tw(mf, "y01.lsc"), tw(hf, "File")) + 2.0f);
            const float story_w = std::ceil(std::max({ tw(bf, "Yugi"), tw(bf, "Seto"), tw(bf, "Joey"), tw(hf, "Story") }) + 2.0f);
            const float map_w = std::ceil(std::max(tw(bf, "00"), tw(hf, "Map")) + 2.0f);
            const float pad = std::round(ui::px(8)) * 2.0f; /* begin_table's cell padding */
            const float list_w = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize - pad;
            const float win_min = ui::px(150);
            const bool show_story = list_w - (file_w + story_w + map_w + 3.0f * pad) >= win_min;
            const bool show_map = show_story || list_w - (file_w + map_w + 2.0f * pad) >= win_min;
            const int ncol = 2 + (show_story ? 1 : 0) + (show_map ? 1 : 0);
            if (ui::begin_table(ncol == 4 ? "##tbl" : ncol == 3 ? "##tbl3" : "##tbl2", ncol, ImGuiTableFlags_SizingStretchProp, ImVec2(0, -1))) {
                static const char* const heads[] = { "File", "Story", "Map", "Win condition" };
                static const char* const tips[] = { "The script's file on the disc (an edited one is marked)", "Whose story it belongs to",
                                                    "The map stage the mission plays on", "The first win condition of the mission's briefing" };
                const char* hs[4];
                const char* ts[4];
                int nh = 0;
                for (int c = 0; c < 4; c++) {
                    if ((c == 1 && !show_story) || (c == 2 && !show_map)) {
                        continue;
                    }
                    hs[nh] = heads[c];
                    ts[nh++] = tips[c];
                }
                ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthFixed, file_w);
                if (show_story) {
                    ImGui::TableSetupColumn("Story", ImGuiTableColumnFlags_WidthFixed, story_w);
                }
                if (show_map) {
                    ImGui::TableSetupColumn("Map", ImGuiTableColumnFlags_WidthFixed, map_w);
                }
                ImGui::TableSetupColumn("Win condition", ImGuiTableColumnFlags_WidthStretch);
                ui::table_headers(hs, nh, nullptr, ts);
                const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);

                for (size_t i = 0; i < scripts.size(); i++) {
                    const Script& s = scripts[i];

                    if (filter_story != 0 && s.story != "ysj"[filter_story - 1]) {
                        continue;
                    }
                    if (!f.empty() && lower(s.file).find(f) == std::string::npos && lower(s.desc).find(f) == std::string::npos &&
                        lower(story_name(s.story)).find(f) == std::string::npos) {
                        continue;
                    }
                    shown++;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID((int)i);
                    if (s.modified) {
                        ui::edited_cell();
                    }
                    if (ui::selectable_row("##row", (int)i == cur)) {
                        select_script(ctx, (int)i);
                    }
                    if (!show_map || !show_story) {
                        /* the columns the narrow list leaves out */
                        std::string t = std::string(story_name(s.story)) + (s.stage >= 0 ? ", map " + std::to_string(s.stage) : std::string());
                        if (s.modified) {
                            t += "\nEdited (not the disc's version)";
                        }
                        ui::tooltip(t.c_str());
                    } else if (s.modified) {
                        ui::tooltip("Edited (not the disc's version)");
                    }
                    ImGui::PushFont(ui::font(ui::Font::Mono));
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                    ImGui::TextUnformatted(file_label(s).c_str());
                    ImGui::PopFont();
                    if (show_story) {
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(story_name(s.story));
                    }
                    if (show_map) {
                        ImGui::TableNextColumn();
                        if (s.stage >= 0) {
                            ImGui::Text("%d", s.stage);
                        } else {
                            ui::text_dim("\xE2\x80\x93");
                        }
                    }
                    ImGui::TableNextColumn();
                    if (s.nm) {
                        auto w = s.nm->lines.find(0x4000);
                        std::string d = !s.nm->title.empty() ? s.nm->title : w != s.nm->lines.end() ? w->second : std::string();

                        ui::text_fit("New: " + d, 0, 0, false);
                        ui::tooltip("A new mission after the story's last one. Only the mod-folder output carries it.");
                    } else if (s.stage < 0 && std::any_of(scripts.begin(), scripts.end(), [&](const Script& o) { return o.nm && o.story == s.story; })) {
                        int nnew = 0;
                        for (const Script& o : scripts) {
                            nnew += o.nm && o.story == s.story ? 1 : 0;
                        }
                        {
                            ui::text_fit("Story ending, after the " + std::to_string(nnew) + " new mission" + (nnew == 1 ? "" : "s"), 0, ui::pal().dim, false);
                            ui::tooltip(("The game plays the story's ending after its last mission. With new missions it comes after the last new one: "
                                         "this file stays the ending (now mission " +
                                         std::to_string(nm_retail_count(s.story == 'y' ? 0 : s.story == 's' ? 1 : 2) + nnew + 1) +
                                         "), while a new mission of the same number is a new script.")
                                            .c_str());
                        }
                    } else if (s.desc.empty()) {
                        ui::text_dim("%s", s.stage < 0 ? "Story ending" : "");
                    } else {
                        /* the short form, cut to the column; the briefing's whole sentence on hover either way */
                        ui::text_fit(s.win_short.empty() ? s.desc : s.win_short, 0, 0, false);
                        ui::tooltip(win_full_text(s.desc).c_str());
                    }
                    ImGui::PopID();
                }
                ui::end_table();
            }
            if (shown == 0) {
                ui::empty_state("No script matches.", "Clear the filter or pick **All stories**.");
            }
        }
        ui::end_well();
    }
    ui::end_frame();
}

void ScriptsTab::draw_insert_items(Context& ctx)
{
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
    if (ImGui::MenuItem("marker mode=" TK_ELLIPSIS)) {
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
}

void ScriptsTab::draw_insert_menu(Context& ctx)
{
    if (ImGui::BeginPopup("##insert")) {
        draw_insert_items(ctx);
        ImGui::EndPopup();
    }
}

void ScriptsTab::go_back()
{
    if (!back_stack.empty()) {
        int r = back_stack.back();

        back_stack.pop_back();
        jump_to_row(r, false);
        want_editor_focus = true;
    }
}

void ScriptsTab::open_text_dialog(Context& ctx)
{
    end_edit(ctx, true);
    ctx.open_file_dialog("scripts_open_txt", "Load script text into this script", { { "Script text", "txt" }, { "All files", "*" } }, ctx.setting("scripts_dir"),
                         [this](Context& c, const std::string& p) {
                             c.set_setting("scripts_dir", folder_of(p));
                             load_text_file(c, p);
                         });
}

void ScriptsTab::save_text_dialog(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    ctx.save_file_dialog("scripts_save_txt", "Save the script text", { { "Script text", "txt" }, { "All files", "*" } },
                         ctx.setting("scripts_dir").empty() ? s->file.substr(0, 3) + ".txt" : ctx.setting("scripts_dir") + "/" + s->file.substr(0, 3) + ".txt",
                         [this](Context& c, const std::string& p) {
                             c.set_setting("scripts_dir", folder_of(p));
                             save_text(c, p);
                         });
}

void ScriptsTab::save_lsc_dialog(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    end_edit(ctx, true);
    ctx.save_file_dialog("scripts_save_lsc", "Save the built script", { { "Mission script", "lsc" }, { "All files", "*" } },
                         ctx.setting("scripts_dir").empty() ? s->file : ctx.setting("scripts_dir") + "/" + s->file, [this](Context& c, const std::string& p) {
                             c.set_setting("scripts_dir", folder_of(p));
                             save_lsc(c, p);
                         });
}

void ScriptsTab::toolbar(Context& ctx)
{
    ctxp = &ctx;
    Script* s = current();
    const bool on = plain && s != nullptr && s->loaded;
    /* below 1440 px the shortcut hints move from the buttons into their tooltips, so the row fits */
    const bool wide = ImGui::GetIO().DisplaySize.x >= 1440.0f;

    if (on) {
        editor.bind(&s->lines, &s->ed);
    }
    ui::toolbar_cluster("Script");
    if (ui::button("New mission" TK_ELLIPSIS, 0, nullptr, "A new mission after a story's last one, from a blank skeleton (for a mod folder)", plain)) {
        new_mission_open = true;
        ImGui::OpenPopup("##newmission");
    }
    draw_new_mission_popup(ctx);
    ImGui::SameLine();
    if (ui::button("Open text" TK_ELLIPSIS, 0, nullptr, "Load script text from a file into this script (Undo brings the old text back)", on)) {
        open_text_dialog(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save text" TK_ELLIPSIS, 0, nullptr, "Save the text of this script to a file", on)) {
        save_text_dialog(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save .lsc" TK_ELLIPSIS, 0, nullptr, "Build the script and save the .lsc file", on)) {
        save_lsc_dialog(ctx);
    }
    ui::toolbar_cluster("Edit");
    if (on && routes_active()) {
        /* the Map view's Enemy routes mode: Undo and Redo step through the route edits */
        if (ui::icon_button("##undo", ui::Icon::Undo, "Undo the last route edit (Ctrl+Z)", !routes_undo.empty())) {
            routes_step(false);
        }
        ImGui::SameLine();
        if (ui::icon_button("##redo", ui::Icon::Redo, "Redo the route edit (Ctrl+Y)", !routes_redo.empty())) {
            routes_step(true);
        }
    } else {
        if (ui::icon_button("##undo", ui::Icon::Undo, "Undo (Ctrl+Z)", on && !s->undo.empty())) {
            do_undo(ctx, false);
            want_editor_focus = true;
        }
        ImGui::SameLine();
        if (ui::icon_button("##redo", ui::Icon::Redo, "Redo (Ctrl+Y)", on && !s->redo.empty())) {
            do_undo(ctx, true);
            want_editor_focus = true;
        }
    }
    ImGui::SameLine();
    if (ui::button("Duplicate", 0, nullptr, "Duplicate the caret's line or the selected lines (Ctrl+D)", on)) {
        editor.duplicate_lines();
        want_editor_focus = true;
    }
    ImGui::SameLine();
    if (ui::button("Insert command" TK_ELLIPSIS, 0, nullptr, "A command's template at the caret, by category", on)) {
        ImGui::OpenPopup("##insert");
    }
    draw_insert_menu(ctx);
    ui::toolbar_gap();
    if (ui::button("Delete line", ui::Button_None, nullptr, "Delete the caret's line or the selected lines (Ctrl+Shift+K)", on)) {
        editor.delete_lines();
        want_editor_focus = true;
    }
    ui::toolbar_cluster("Find");
    if (ui::button("Find", 0, wide ? "Ctrl+F" : nullptr,
                   "Search this script: the text, or the bytes in the Bytes view (Ctrl+F). Enter / F3 next, Shift+Enter / Shift+F3 previous, Esc closes", on)) {
        open_find_bar(false);
    }
    ImGui::SameLine();
    if (ui::button("Go to line", 0, wide ? "Ctrl+G" : nullptr, "Go to a line (\":12\"), or to an offset in hex (Ctrl+G)", on)) {
        open_find_bar(true);
    }
    ImGui::SameLine();
    {
        std::string b = back_stack.empty() ? std::string("Back to line###back") : "Back to line " + std::to_string(back_stack.back() + 1) + "###back";

        if (ui::button(b.c_str(), 0, nullptr,
                       back_stack.empty() ? "Back to where a jump came from (Alt+Left): no jump yet" : "Back to where the last jump came from (Alt+Left)",
                       on && !back_stack.empty())) {
            go_back();
        }
    }
    ui::toolbar_right();
    if (ui::button("Build", 0, nullptr, "Build the .lsc file and run the full check (including unreachable code)", on)) {
        build(ctx);
    }
    ImGui::SameLine();
    {
        PatchState ps = on ? ctx.patch_state(this, s->file, -1) : PatchState::NotIn;
        ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
        std::string tip = !on ? std::string("No script open")
                          : !built_ok ? std::string("Fix the errors first: the script does not build")
                          : slot == ui::PatchSlot::Update ? "Build, and replace the older " + s->file + " in the patch"
                          : slot == ui::PatchSlot::InPatch ? "The patch has this version of " + s->file
                                                           : "Build, and put " + s->file + " in the Patch tab's pending list as the replacement of the disc's file";

        if (ui::primary_slot(slot, tip.c_str(), on && built_ok)) {
            add_to_patch(ctx);
        }
    }
}

void ScriptsTab::edit_menu(Context& ctx)
{
    ctxp = &ctx;
    Script* s = current();

    if (!plain || s == nullptr || !s->loaded) {
        return;
    }
    editor.bind(&s->lines, &s->ed);
    const int ln = s->ed.caret.line;

    if (routes_active()) {
        if (ImGui::MenuItem("Undo route edit", "Ctrl+Z", false, !routes_undo.empty())) {
            routes_step(false);
        }
        if (ImGui::MenuItem("Redo route edit", "Ctrl+Y", false, !routes_redo.empty())) {
            routes_step(true);
        }
    } else {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !s->undo.empty())) {
            do_undo(ctx, false);
            want_editor_focus = true;
        }
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !s->redo.empty())) {
            do_undo(ctx, true);
            want_editor_focus = true;
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Find", "Ctrl+F")) {
        open_find_bar(false);
    }
    if (ImGui::MenuItem("Replace", "Ctrl+H", false, view_mode != VIEW_BYTES)) {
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
        want_editor_focus = true;
    }
    if (ImGui::MenuItem("Delete line", "Ctrl+Shift+K")) {
        editor.delete_lines();
        want_editor_focus = true;
    }
    if (ImGui::MenuItem("Line below", "Ctrl+Enter")) {
        editor.insert_line_below(false);
        want_editor_focus = true;
    }
    if (ImGui::MenuItem("Toggle comment", "Ctrl+/")) {
        editor.toggle_comment();
        want_editor_focus = true;
    }
    if (ImGui::BeginMenu("Insert command")) {
        draw_insert_items(ctx);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Revert line", nullptr, false, line_revertable(*s, ln))) {
        revert_line(ctx, ln);
    }
    if (ImGui::MenuItem("Revert file", nullptr, false, s->modified)) {
        revert(ctx);
    }
}

void ScriptsTab::status(Context&, std::vector<std::string>& parts)
{
    Script* s = current();

    if (!plain || s == nullptr || !s->loaded || s->lines.empty()) {
        return;
    }
    const Pos c = s->ed.caret;
    bool is_label = false;
    std::string lab = label_of_line(*s, c.line, is_label);
    std::string p = "**Line " + std::to_string(c.line + 1) + "**";

    if (!lab.empty()) {
        p += is_label ? " " + lab : " in " + lab;
    }
    parts.push_back(p);
    std::string q = "Col " + std::to_string(c.col + 1);
    int slot = slot_of_line(*s, c.line);

    if (slot >= 0) {
        char b[48];

        std::snprintf(b, sizeof(b), " " MIDDOT " slot %d " MIDDOT " file `0x%04X`", slot, (unsigned)(FKS_CMD_BASE + (unsigned)slot * FKS_REC));
        q += b;
    }
    if (editor.bound()) {
        std::string sel = editor.selected_text();

        if (!sel.empty()) {
            q += " " MIDDOT " " + ui::thousands(sel.size()) + " selected";
        }
    }
    parts.push_back(q);
    parts.push_back(std::to_string(slots_used) + " of " + ui::thousands(FKS_CMD_COUNT) + " slots");
}

/* The label a line is (is_label), or the one it is under; "" when none. */
std::string ScriptsTab::label_of_line(const Script& s, int line, bool& is_label) const
{
    is_label = false;
    for (int k = std::min(line, (int)s.lines.size() - 1); k >= 0; k--) {
        const std::string& b = s.lines[(size_t)k].body;
        size_t c = 0;

        while (c < b.size() && (b[c] == ' ' || b[c] == '\t')) {
            c++;
        }
        size_t e = c;

        while (e < b.size() && (std::isalnum((unsigned char)b[e]) || b[e] == '_' || b[e] == '.')) {
            e++;
        }
        if (e > c && e < b.size() && b[e] == ':' && (std::isalpha((unsigned char)b[c]) || b[c] == '_')) {
            is_label = k == line;
            return b.substr(c, e - c);
        }
        if (c < b.size() && b[c] == '.') {
            return std::string(); /* the header part: no label above */
        }
    }
    return std::string();
}

/* The command slot of a line; for a label line the slot of the command it names; -1 when the line makes no command. */
int ScriptsTab::slot_of_line(const Script& s, int line) const
{
    if (line < 0 || line >= (int)s.lines.size()) {
        return -1;
    }
    if (s.lines[(size_t)line].slot >= 0) {
        return s.lines[(size_t)line].slot;
    }
    bool is_label = false;

    if (label_of_line(s, line, is_label).empty() || !is_label) {
        return -1;
    }
    for (size_t k = (size_t)line + 1; k < s.lines.size(); k++) {
        if (s.lines[k].slot >= 0) {
            return s.lines[k].slot;
        }
        if (!normalized(s.lines[k].body).empty() && normalized(s.lines[k].body).back() != ':') {
            return -1;
        }
    }
    return -1;
}

/* The directive line a header message is about ("node 3: ..." -> the `.node 3` line), or -1. */
int ScriptsTab::header_line_of(const Script& s, const std::string& m) const
{
    std::string want;
    int n = -1;

    if (std::sscanf(m.c_str(), "node %d:", &n) == 1) {
        want = ".node " + std::to_string(n);
    } else if (std::sscanf(m.c_str(), "placement %d:", &n) == 1) {
        want = ".place " + std::to_string(n);
    } else if (m.rfind("reward", 0) == 0) {
        want = ".reward";
    } else if (m.rfind("win message", 0) == 0 || m.rfind("lose message", 0) == 0) {
        want = ".messages";
    } else if (m.rfind("entry", 0) == 0 || m.find("map entry") != std::string::npos) {
        want = ".entry";
    } else if (m.rfind("header", 0) == 0) {
        want = ".header";
    } else {
        return -1;
    }
    for (size_t k = 0; k < s.lines.size(); k++) {
        std::string t = normalized(s.lines[k].body);

        if (t == want || t.rfind(want + " ", 0) == 0) {
            return (int)k;
        }
    }
    return -1;
}

void ScriptsTab::draw_view_checks(Context& ctx)
{
    Script* s = current();
    bool raw = show_raw;

    if (ui::checkbox("Original bytes", &raw, "Show the bytes of each command that the game ignores (the ';~' comments)")) {
        show_raw = raw;
        if (s != nullptr) {
            for (Line& l : s->lines) {
                l.seg_version = -1;
            }
        }
    }
    ImGui::SameLine();
    bool st = strict;

    if (ui::checkbox("Unreachable code", &st, "Also report commands nothing reaches")) {
        strict = st;
        refresh(ctx, false);
    }
    ImGui::SameLine();
    bool ac = autocomplete;

    if (ui::checkbox("Autocomplete", &ac,
                     "Suggest command names, argument names, labels and the game's names while typing (Ctrl+Space asks), show the arguments of the command "
                     "on the caret's line and close quotes. Off: no popup, Enter and Tab only edit.")) {
        set_autocomplete(ctx, ac);
    }
}

void ScriptsTab::draw_editor_frame(Context& ctx, float height)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    static const char* const views[] = { "Text", "Bytes", "Both", "Map", "Mission" };
    if (!s->nm && view_mode == VIEW_ENTRY) {
        view_mode = VIEW_TEXT;
    }
    if (s->nm) {
        s->stage = s->nm->def[0];
    }
    const bool narrow = ImGui::GetContentRegionAvail().x < ui::px(860);
    std::string sub = std::string(story_name(s->story)) + " " MIDDOT " " + (s->nm ? "new mission " : "mission ") + std::to_string(s->number);
    std::string changed;

    if (s->stage >= 0) {
        sub += " " MIDDOT " map " + std::to_string(s->stage);
    }
    if (changed_lines > 0) {
        changed = plural(changed_lines, "line changed", "lines changed");
    } else if (!removed_lines.empty()) {
        changed = plural((int)removed_lines.size(), "line removed", "lines removed");
    }
    std::string sub_all = changed.empty() ? sub : sub + " " MIDDOT " " + changed;
    ui::FrameOpts fo;

    fo.sub = sub_all.c_str();
    fo.height = height;
    fo.header = [&]() {
        int vm = view_mode;

        if (ui::segmented("##view", &vm, views, s->nm ? 5 : 4)) {
            if (vm == VIEW_MAP) {
                flush(ctx);
            }
            view_mode = vm;
        }
        ui::tooltip("Text: the script as text. Bytes: the file as a hex editor shows it (one command slot per row). Both: side by side, the selection "
                    "linked both ways. Map: the units' start places and the bases on the mission's map. Mission (a new mission): its title, "
                    "stage, units, enemy army and its own lines.");
        if (!narrow) {
            ImGui::SameLine();
            draw_view_checks(ctx);
        }
    };
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const std::string title = file_label(*s) + "###editorframe";

    if (ui::begin_frame(title.c_str(), fo)) {
        if (narrow) {
            draw_view_checks(ctx);
        }
        if (view_mode != VIEW_MAP && view_mode != VIEW_ENTRY) {
            find_keys(ctx);
            draw_find_bar(ctx);
        }
        if (view_mode != VIEW_TEXT && view_mode != VIEW_MAP && view_mode != VIEW_ENTRY) {
            draw_bytes_bar(ctx);
        }
        float eh = std::max(ui::px(80), ImGui::GetContentRegionAvail().y);

        if (view_mode == VIEW_ENTRY) {
            draw_entry(ctx, ImGui::GetContentRegionAvail().x, eh);
        } else if (view_mode == VIEW_MAP) {
            draw_map(ctx, ImGui::GetContentRegionAvail().x, eh);
        } else if (view_mode == VIEW_TEXT) {
            draw_editor(ctx, 0, eh);
        } else if (view_mode == VIEW_BYTES) {
            ImGui::BeginGroup();
            draw_bytes(ctx, 0, eh);
            ImGui::EndGroup();
        } else {
            /* side by side; the selection follows both ways */
            float w = ImGui::GetContentRegionAvail().x;
            float bw = std::floor(w * 0.5f);

            draw_editor(ctx, w - bw - ui::px(10), eh);
            ImGui::SameLine(0, ui::px(10));
            ImGui::BeginGroup();
            draw_bytes(ctx, bw, eh);
            ImGui::EndGroup();
        }
    }
    ui::end_frame();
    if (!changed.empty()) {
        overdraw_subtitle(p0, std::max(ui::font(ui::Font::FrameTitle)->FontSize, ImGui::GetFrameHeight()), file_label(*s), sub + " " MIDDOT " ", changed,
                          ui::pal().change);
    }
}

/* ---- the Map view ---------------------------------------------------------------------------------------------------------- */

/* A stage's terrain (its map file on the disc) and its base slots (main.dol's table), read once. */
const FkmStage* ScriptsTab::stage_of(Context& ctx, int id, std::string& note)
{
    note.clear();
    if (id < 0) {
        note = "This script has no map in the mission table.";
        return nullptr;
    }
    /* where the map comes from: the Stages tab's stage of that id, else the mod folder the new missions came from, else the disc */
    std::string sig = "disc";
    Tab* stab = ctx.find_tab("stages");
    std::vector<std::pair<std::string, std::string>> sv;
    if (stab != nullptr) {
        stab->link_values(ctx, "stage_version", sv);
    }
    char name[40];
    fkm_terrain_name(id, name, sizeof name);
    std::string mod_terrain = mission_dir.empty() ? std::string() : mission_dir + "/files/" + name;
    if (!sv.empty() && std::atoi(sv[0].first.c_str()) == id) {
        sig = "stages:" + sv[0].second;
    } else if (!mod_terrain.empty() && std::filesystem::exists(std::filesystem::u8path(mod_terrain))) {
        sig = "mod:" + mission_dir;
    }
    auto it = stages.find(id);

    if (it == stages.end() || stage_src[id] != sig) {
        std::unique_ptr<FkmStage> st(new FkmStage);
        char why[160] = "";

        fkm_stage_init(st.get(), id);
        if (sig.rfind("stages:", 0) == 0) {
            std::vector<std::pair<std::string, std::string>> m;
            stab->link_values(ctx, "stage_map", m);
            for (const auto& kv : m) {
                if (kv.first == "terrain") {
                    std::vector<uint8_t> t(kv.second.size() / 2);
                    for (size_t i = 0; i < t.size(); i++) {
                        t[i] = (uint8_t)std::strtoul(kv.second.substr(i * 2, 2).c_str(), nullptr, 16);
                    }
                    fkm_terrain_parse(st.get(), t.data(), t.size(), why, sizeof why);
                } else if (kv.first.rfind("base.", 0) == 0) {
                    int i = std::atoi(kv.first.c_str() + 5);
                    FkmBase b{};
                    if (i >= 0 && i < FKM_BASES &&
                        std::sscanf(kv.second.c_str(), "%f %f %f %d %d %d", &b.x, &b.y, &b.z, &b.radius, &b.type, &b.heading) == 6) {
                        st->base[i] = b;
                        st->has_bases = 1;
                    }
                }
            }
            fkm_stage_count_bases(st.get());
        } else if (sig.rfind("mod:", 0) == 0) {
            std::vector<uint8_t> t;
            std::ifstream f(std::filesystem::u8path(mod_terrain), std::ios::binary);
            t.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            fkm_terrain_parse(st.get(), t.data(), t.size(), why, sizeof why);
            /* the bases of data/stageNN.toml (base.<n>.x / z / y / radius / type / heading), else the game's table */
            char tn[64];
            std::snprintf(tn, sizeof tn, "/data/stage%02d.toml", id);
            std::ifstream tf(std::filesystem::u8path(mission_dir + tn));
            std::string line;
            for (int i = 0; i < FKM_BASES; i++) {
                st->base[i].type = 0xFF;
            }
            bool any = false;
            while (std::getline(tf, line)) {
                int i = -1;
                char key[32] = "";
                float v = 0;
                if (std::sscanf(line.c_str(), "base.%d.%31[a-z] = %f", &i, key, &v) == 3 && i >= 0 && i < FKM_BASES) {
                    FkmBase& b = st->base[i];
                    std::string k = key;
                    any = true;
                    if (k == "x") b.x = 2.0f * v; /* the stage entry holds half the world position, as the game's table */
                    else if (k == "z") b.z = 2.0f * v;
                    else if (k == "y") b.y = v;
                    else if (k == "radius") b.radius = (int)v;
                    else if (k == "type") b.type = (int)v;
                    else if (k == "heading") b.heading = (int)v;
                }
            }
            if (any) {
                st->has_bases = 1;
                fkm_stage_count_bases(st.get());
            } else {
                fkm_bases_from_dol(st.get(), dol_bytes.data(), dol_bytes.size(), id);
            }
        } else {
            size_t n = 0;
            uint8_t* b = ctx.disc().iso != nullptr ? fk_disc_original(ctx.disc().iso, name, -1, &n) : nullptr;

            if (b != nullptr) {
                fkm_terrain_parse(st.get(), b, n, why, sizeof why);
            }
            free(b);
            fkm_bases_from_dol(st.get(), dol_bytes.data(), dol_bytes.size(), id);
        }
        stages[id] = std::move(st);
        stage_src[id] = sig;
        it = stages.find(id);
    }
    const FkmStage* st = it->second.get();

    if (!st->has_terrain) {
        note = "Map " + std::to_string(id) + ": no terrain for it (not on the disc, not in the Stages tab, not in the mod folder the missions "
               "came from); the ground is drawn plain.";
    } else if (!st->has_bases) {
        note = "Map " + std::to_string(id) + " is not in the game's base table: no bases are shown.";
    } else if (sig.rfind("stages:", 0) == 0) {
        note = "Map " + std::to_string(id) + ": the Stages tab's stage.";
    } else if (sig.rfind("mod:", 0) == 0) {
        note = "Map " + std::to_string(id) + ": from the mod folder " + mission_dir.substr(mission_dir.find_last_of("/\\") + 1) + ".";
    }
    return st;
}

void ScriptsTab::apply_place(Context& ctx, const PlaceOut& out)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    if (!out.edits.empty()) {
        if (out.begin) {
            flush(ctx);
            push_undo(*s);
        }
        for (const PlaceEdit& e : out.edits) {
            if (e.line >= 0 && e.line < (int)s->lines.size()) {
                Line& l = s->lines[(size_t)e.line];

                l.body = e.body;
                l.seg_version = -1;
                l.width = -1;
            } else {
                Line l;
                size_t at = e.after >= 0 && e.after < (int)s->lines.size() ? (size_t)e.after + 1 : s->lines.size();

                l.body = e.body;
                s->lines.insert(s->lines.begin() + (long)at, l);
            }
        }
        edit_version++;
        if (out.commit) {
            dirty = false;
            refresh(ctx, false);
        } else {
            dirty = true;
            dirty_t = ImGui::GetTime();
        }
        editor.bind(&s->lines, &s->ed);
    }
    if (out.goto_line >= 0) {
        view_mode = VIEW_TEXT;
        jump_to_row(out.goto_line, true);
    }
}

void ScriptsTab::draw_map(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    std::string note;
    const FkmStage* st = stage_of(ctx, s->stage, note);
    PlaceOut out;
    bool present[8];

    if (s->nm) {
        for (int u = 0; u < 8; u++) {
            present[u] = s->nm->def[6 + NM_UNIT_SIZE * u + 1] < FKS_MARSHAL_COUNT;
        }
    }
    /* the mode: the units' start places and the bases, or the enemy routes */
    static const char* const modes[] = { "Units and bases", "Enemy routes" };
    ui::segmented("##mapmode", &map_mode, modes, 2);
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Units and bases: where the script's units start and who owns its bases. Enemy routes: the ways the mission's enemy teams "
                    "walk (for a mod folder)");
    }
    height = std::max(ui::px(120), height - ImGui::GetFrameHeightWithSpacing());
    if (map_mode == 1) {
        routes::MissionInfo mi;
        RouteCtx rc;
        RouteOut ro;
        route_info(ctx, *s, mi, rc);
        auto it = routes_doc.m.find(route_id(*s));
        static const routes::Mission empty;
        route_view.draw(it != routes_doc.m.end() ? it->second : empty, mi, rc, place_view.view_state(), width, height, ro);
        if (ro.changed) {
            routes_set(route_id(*s), ro.edited, ro.begin);
        }
        if (ro.undo || ro.redo) {
            routes_step(ro.redo);
        }
        if (ro.add_to_patch) {
            add_routes_to_patch(ctx);
        }
        if (ro.set_key && s->nm) {
            if (!set_default_key(ctx, *s).empty()) {
                nm_changed(*s);
            }
        }
        if (ro.open_folder) {
            ctx.folder_dialog("scripts_open_mission", "Open the routes and new missions of a mod folder", ctx.setting("patch_mod_dir"),
                              [this](Context& c, const std::string& dir) { open_mission_folder(c, dir); });
        }
        return;
    }
    place_view.draw(s->lines, st, s->stage, note, names, s->nm ? present : nullptr, width, height, out);
    apply_place(ctx, out);
}

/* ---- enemy routes ----------------------------------------------------------------------------------------------------------- */
std::string ScriptsTab::set_default_key(Context& ctx, Script& s)
{
    if (!s.nm) {
        return std::string();
    }
    std::string mod = ctx.setting("patch_mod_name", "");
    if (Tab* pt = ctx.find_tab("patch")) {
        std::vector<std::pair<std::string, std::string>> mv;
        pt->link_values(ctx, "mod_name", mv);
        if (!mv.empty() && !mv[0].first.empty()) {
            mod = mv[0].first;
        }
    }
    std::string key;
    for (char c : mod) {
        if (std::isalnum((unsigned char)c) || c == '_' || c == '-') {
            key += c;
        }
    }
    if (key.empty()) {
        key = "MyMod";
    }
    std::string nm = nm_name(s.nm->story, s.nm->index);
    key = key.substr(0, NM_KEY_MAX - 1 - nm.size()) + "-" + nm;
    std::string why;
    if (!nm_key_ok(key, why)) {
        return std::string();
    }
    s.nm->key = key;
    return key;
}

std::string ScriptsTab::route_section(const Script& s, std::string* why) const
{
    int st = -1, ix = -1;

    if (s.nm) {
        std::string w;
        if (s.nm->key.empty() || !nm_key_ok(s.nm->key, w)) {
            if (why != nullptr) {
                *why = "Routes name a new mission by its key, and this one has none: give it a key (Set a key, or the Mission view).";
            }
            return std::string();
        }
        if (routes::parse_mission_name(s.nm->key, st, ix) && st >= 0) {
            if (why != nullptr) {
                *why = "The key \"" + s.nm->key + "\" has the form of a mission's number, which always means the story's mission: give it another key.";
            }
            return std::string();
        }
        return s.nm->key;
    }
    const int story = s.story == 'y' ? 0 : s.story == 's' ? 1 : 2;
    if (s.number < 1 || s.number > nm_retail_count(story)) {
        if (why != nullptr) {
            *why = "The story's ending is not a mission: it has no enemy army to send on routes.";
        }
        return std::string();
    }
    char b[8];
    std::snprintf(b, sizeof b, "%c%02d", s.story, s.number);
    return b;
}

std::map<std::string, std::string> ScriptsTab::route_sections() const
{
    std::map<std::string, std::string> m;

    for (const Script& s : scripts) {
        m[route_id(s)] = route_section(s);
    }
    for (const auto& kv : routes_doc.m) {
        if (!kv.first.empty() && kv.first[0] == '?') {
            m[kv.first] = kv.first.substr(1);
        }
    }
    return m;
}

void ScriptsTab::route_info(Context& ctx, const Script& s, routes::MissionInfo& mi, RouteCtx& rc)
{
    std::string note;
    const int story = s.story == 'y' ? 0 : s.story == 's' ? 1 : 2;
    static const uint32_t base[3] = { 0x80159118u, 0x80159D4Cu, 0x8015A8F4u };
    const uint8_t* def = nullptr;

    mi.stage = stage_of(ctx, s.stage, note);
    mi.stage_id = s.stage;
    rc.stage_note = note;
    rc.section = route_section(s, &rc.no_routes_why);
    rc.offer_key = s.nm && rc.section.empty();
    if (s.nm) {
        def = s.nm->def;
    } else if (s.number >= 1 && s.number <= nm_retail_count(story) && names != nullptr) {
        def = fks_names_dol_at(names, base[story] + (uint32_t)(s.number - 1) * NM_DEF_SIZE, NM_DEF_SIZE);
    }
    if (def != nullptr) {
        mi.present_known = true;
        for (int u = 0; u < RT_UNITS; u++) {
            const uint8_t* p = def + 6 + NM_UNIT_SIZE * u;
            mi.present[u] = p[1] < FKS_MARSHAL_COUNT;
            if (mi.present[u] && names != nullptr) {
                const char* n = fks_marshal_name(names, p[1]);
                rc.unit_name[u] = std::string(n != nullptr ? n : "?") + " (level " + std::to_string(p[0]) + ")";
            }
            /* the team's radius: 10 x its first monster's size class (the high nibble) */
            int mon = s.nm ? nm_enemy_monster(*s.nm, u, 0) : p[3];
            const uint8_t* md =
                mon >= 0 && mon < FKS_MONSTER_TABLE && names != nullptr ? fks_names_dol_at(names, 0x80175540u + (uint32_t)mon * 0x3Au, 0x3A) : nullptr;
            if (md != nullptr && (md[3] >> 4) > 0) {
                mi.team_radius[u] = (float)((md[3] >> 4) * 10);
                mi.radius_known[u] = true;
            }
        }
    }
    PlaceRow place[FKS_PLACE_COUNT];
    NodeRow node[FKS_NODE_COUNT];
    PlacementView::parse(s.lines, place, node);
    for (int b = 0; b < FKM_BASES; b++) {
        mi.owner[b] = node[b].line >= 0 ? node[b].owner : 0xFF;
    }
    for (int u = 0; u < RT_UNITS; u++) {
        const PlaceRow& p = place[8 + u];
        if (p.line < 0) {
            continue;
        }
        mi.start_mode[u] = p.mode == 0 || p.mode == 1 ? p.mode : -1;
        mi.start_base[u] = p.base;
        mi.start_x[u] = (float)p.x;
        mi.start_z[u] = (float)p.z;
    }
    PatchState ps = ctx.patch_state(this, ROUTES_PATH, -1);
    rc.patch_state = ps == PatchState::InPatch ? 1 : ps == PatchState::OutOfDate ? 2 : 0;
    rc.can_undo = !routes_undo.empty();
    rc.can_redo = !routes_redo.empty();
    for (const auto& kv : routes_doc.m) {
        rc.other_missions += kv.first != route_id(s) && !kv.second.empty() ? 1 : 0;
    }
}

void ScriptsTab::routes_set(const std::string& id, const routes::Mission& m, bool undo_step)
{
    if (undo_step) {
        routes_undo.push_back(routes_doc);
        if (routes_undo.size() > 200) {
            routes_undo.erase(routes_undo.begin());
        }
        routes_redo.clear();
    }
    routes_doc.m[id] = m;
    routes_doc.prune();
    edit_version++;
}

void ScriptsTab::routes_step(bool redo)
{
    std::vector<routes::Doc>& from = redo ? routes_redo : routes_undo;
    std::vector<routes::Doc>& to = redo ? routes_undo : routes_redo;

    if (from.empty()) {
        return;
    }
    to.push_back(routes_doc);
    routes_doc = from.back();
    from.pop_back();
    edit_version++;
}

bool ScriptsTab::routes_text(std::string& text, std::string& why) const
{
    std::map<std::string, std::string> sec = route_sections();

    for (const auto& kv : routes_doc.m) {
        if (kv.second.empty()) {
            continue;
        }
        auto it = sec.find(kv.first);
        if (it == sec.end() || it->second.empty()) {
            std::string w;
            for (const Script& s : scripts) {
                if (route_id(s) == kv.first) {
                    route_section(s, &w);
                    why = file_label(s) + ": " + w;
                }
            }
            if (why.empty()) {
                why = kv.first + ": the mission is not open";
            }
            return false;
        }
    }
    text = routes::to_toml(routes_doc, sec);
    return true;
}

bool ScriptsTab::add_routes_to_patch(Context& ctx)
{
    std::string text, why;

    if (routes_doc.m.empty()) {
        ctx.log(Level::Error, "Scripts: no enemy routes to add");
        return false;
    }
    if (!routes_text(text, why)) {
        ctx.log(Level::Error, "Scripts: the routes were not added: %s", why.c_str());
        return false;
    }
    /* the refusals of every mission's routes, as the game would leave them out */
    int refused = 0;
    for (const auto& kv : routes_doc.m) {
        for (size_t i = 0; i < scripts.size(); i++) {
            if (route_id(scripts[i]) != kv.first) {
                continue;
            }
            if (!scripts[i].loaded) {
                load_script(ctx, scripts[i]);
            }
            routes::MissionInfo mi;
            RouteCtx rc;
            std::vector<routes::Diag> d;
            std::vector<routes::Mark> mk;
            route_info(ctx, scripts[i], mi, rc);
            routes::check(kv.second, mi, d, mk);
            for (const routes::Diag& x : d) {
                if (x.level == routes::LV_REFUSED) {
                    ctx.log(Level::Error, "Scripts: %s E%d%s: %s", rc.section.c_str(), x.unit, x.route >= 0 ? (", route " + std::to_string(x.route)).c_str() : "",
                            x.msg.c_str());
                    refused++;
                }
            }
        }
    }
    if (refused > 0) {
        ctx.log(Level::Error, "Scripts: the routes were not added: %d refused by the game's checks (mend them first)", refused);
        return false;
    }
    std::vector<uint8_t> b = { 'F', 'K', 'M', 'B', 0, 0, 0, 1 };
    const std::string path = RT_FILE;
    b.push_back((uint8_t)(path.size() >> 8));
    b.push_back((uint8_t)path.size());
    b.insert(b.end(), path.begin(), path.end());
    uint32_t n = (uint32_t)text.size();
    b.push_back((uint8_t)(n >> 24));
    b.push_back((uint8_t)(n >> 16));
    b.push_back((uint8_t)(n >> 8));
    b.push_back((uint8_t)n);
    b.insert(b.end(), text.begin(), text.end());
    if (!ctx.add_pending(ROUTES_PATH, -1, b.data(), b.size(), "Scripts tab: enemy routes")) {
        return false;
    }
    routes_built = text;
    int units = 0;
    for (const auto& kv : routes_doc.m) {
        for (const routes::Unit& u : kv.second.unit) {
            units += u.routes.empty() ? 0 : 1;
        }
    }
    ctx.log(Level::Info, "Scripts: enemy routes of %d unit%s in %d mission%s added to the patch (only the Patch tab's Mod folder output carries them: %s)",
            units, units == 1 ? "" : "s", (int)routes_doc.m.size(), routes_doc.m.size() == 1 ? "" : "s", RT_FILE);
    return true;
}

/* The enemy routes of a mod folder's data/ *.toml files, matched to the open missions (a retail mission by its name, a new one by its
 * number or key); a section whose mission is not open is kept as read and written back. Returns how many entries were read. */
int ScriptsTab::read_routes_folder(Context& ctx, const std::string& dir)
{
    namespace fs = std::filesystem;
    std::vector<routes::Entry> entries;
    std::vector<std::string> refused;
    std::error_code ec;
    std::vector<fs::path> files;

    for (const auto& e : fs::directory_iterator(fs::u8path(dir) / "data", ec)) {
        if (e.is_regular_file() && lower(e.path().extension().string()) == ".toml") {
            files.push_back(e.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        std::ifstream in(f, std::ios::binary);
        std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (t.find("enemy_route") == std::string::npos) {
            continue;
        }
        routes::from_toml(t, "data/" + f.filename().string(), entries, refused);
    }
    for (const std::string& r : refused) {
        ctx.log(Level::Warn, "Scripts: %s", r.c_str());
    }
    if (entries.empty()) {
        return 0;
    }
    routes_undo.push_back(routes_doc);
    routes_redo.clear();
    for (const routes::Entry& e : entries) {
        int st = -1, ix = -1;
        std::string id;
        routes::parse_mission_name(e.mission, st, ix);
        for (const Script& s : scripts) {
            if (st >= 0) {
                const int sst = s.story == 'y' ? 0 : s.story == 's' ? 1 : 2;
                if (sst == st && s.number == ix + 1 && (s.nm || s.number <= nm_retail_count(st))) {
                    id = route_id(s);
                }
            } else if (s.nm && lower(s.nm->key) == lower(e.mission)) {
                id = route_id(s);
            }
        }
        if (id.empty()) {
            id = "?" + e.mission;
            ctx.log(Level::Warn, "Scripts: enemy_route.%s.%d: no mission %s is open here; its routes are kept as read and written back", e.mission.c_str(),
                    e.unit, e.mission.c_str());
        }
        routes_doc.m[id].unit[e.unit] = e.routes;
    }
    routes_doc.prune();
    edit_version++;
    ctx.log(Level::Info, "Scripts: %d enemy route entr%s read from %s", (int)entries.size(), entries.size() == 1 ? "y" : "ies", dir.c_str());
    return (int)entries.size();
}

/* The route editor's test hooks (DEVELOPING.md "Test hooks"): the edits a click, a drag, a key or a field makes, on the open mission. */
bool ScriptsTab::route_test_action(Context& ctx, Script& s, const std::string& verb, const std::string& arg)
{
    const std::string id = route_id(s);
    routes::MissionInfo mi;
    RouteCtx rc;
    route_info(ctx, s, mi, rc);
    routes::Mission m = routes_doc.m.count(id) ? routes_doc.m[id] : routes::Mission();
    RouteView& v = route_view;
    auto fail = [&](const std::string& why) {
        ctx.test_fail("scripts." + verb + ": " + why);
        return true;
    };
    /* "base:<n>" or "<x>,<z>" */
    auto point_of = [&](const std::string& a, routes::Point& p) {
        int b = -1;
        float x = 0, z = 0;
        if (std::sscanf(a.c_str(), "base:%d", &b) == 1) {
            p = routes::Point();
            p.base = b;
            return true;
        }
        if (std::sscanf(a.c_str(), "%f,%f", &x, &z) == 2) {
            p = RouteView::point_at(mi.stage, x, z, false);
            return true;
        }
        return false;
    };
    auto commit = [&](bool ok, const char* what) {
        if (!ok) {
            return fail(std::string(what) + " was refused");
        }
        if (rc.section.empty()) {
            return fail("this mission cannot have routes: " + rc.no_routes_why);
        }
        routes_set(id, m, true);
        return true;
    };
    const int u = v.sel_unit;

    if (verb == "rtunit") { /* <unit 0..7>: selects it (an empty slot is refused) */
        int n = std::atoi(arg.c_str());
        if (n < 0 || n >= RT_UNITS || (mi.present_known && !mi.present[n])) {
            return fail("no enemy unit " + arg + " in this mission");
        }
        v.sel_unit = n;
        v.sel_route = 0;
        v.sel_point = -1;
        return true;
    }
    if (verb == "rtexpectsection") { /* <name> | none: the mission's section name in the file (none: it cannot have routes) */
        if ((arg == "none" ? std::string() : arg) != rc.section) {
            return fail("the section is \"" + rc.section + "\"" + (rc.section.empty() ? " (" + rc.no_routes_why + ")" : ""));
        }
        return true;
    }
    if (u < 0 && verb != "rtexpect" && verb != "rtexpectnot" && verb != "rtdump" && verb != "rtundo" && verb != "rtredo" && verb != "rtaddpatch" &&
        verb != "rtaddpatchbad" && verb != "rtsetkey" && verb != "rtexpectcount") {
        return fail("select a unit first (rtunit)");
    }
    if (verb == "rtroute") { /* <r> */
        v.sel_route = std::atoi(arg.c_str());
        v.sel_point = -1;
        return true;
    }
    if (verb == "rtaddroute") {
        int r = -1;
        bool ok = RouteView::add_route(m, u, r);
        if (ok) {
            v.sel_route = r;
            v.sel_point = -1;
        }
        return commit(ok, "a new route");
    }
    if (verb == "rtdelroute") { /* [<r>] (the selected one) */
        int r = arg.empty() ? v.sel_route : std::atoi(arg.c_str());
        return commit(RouteView::delete_route(m, u, r), "deleting the route");
    }
    if (verb == "rtpoint") { /* <x>,<z> | base:<n>: appended to the selected route, as a click there (no line insertion) */
        routes::Point p;
        if (!point_of(arg, p)) {
            return fail("<x>,<z> or base:<n>");
        }
        if (p.base < 0 && v.snap_bases) {
            p = RouteView::point_at(mi.stage, p.x, p.z, true);
        }
        if (m.unit[u].routes.empty()) {
            int r;
            RouteView::add_route(m, u, r);
            v.sel_route = r;
        }
        bool ok = RouteView::add_point(m, u, v.sel_route, p);
        v.sel_point = ok ? (int)m.unit[u].routes[(size_t)v.sel_route].pts.size() - 1 : v.sel_point;
        return commit(ok, "the point");
    }
    if (verb == "rtclick") { /* <x>,<z>: a click on the map there (on one of the selected route's lines: inserted, within 12 units) */
        float x = 0, z = 0;
        if (std::sscanf(arg.c_str(), "%f,%f", &x, &z) != 2) {
            return fail("<x>,<z>");
        }
        if (m.unit[u].routes.empty()) {
            int r;
            RouteView::add_route(m, u, r);
            v.sel_route = r;
        }
        if (v.sel_route < 0 || v.sel_route >= (int)m.unit[u].routes.size()) {
            return fail("no route selected");
        }
        int at = RouteView::insert_index(m.unit[u].routes[(size_t)v.sel_route], mi, x, z, 12.0f);
        routes::Point p = RouteView::point_at(mi.stage, x, z, v.snap_bases);
        bool ok = RouteView::add_point(m, u, v.sel_route, p, at);
        v.sel_point = ok ? (at >= 0 ? at : (int)m.unit[u].routes[(size_t)v.sel_route].pts.size() - 1) : v.sel_point;
        return commit(ok, "the point");
    }
    if (verb == "rtinsert") { /* <k>:<x>,<z> | <k>:base:<n>: inserted before point k */
        int k = -1;
        size_t c = arg.find(':');
        routes::Point p;
        if (c == std::string::npos || std::sscanf(arg.c_str(), "%d", &k) != 1 || !point_of(arg.substr(c + 1), p)) {
            return fail("<k>:<x>,<z> or <k>:base:<n>");
        }
        return commit(RouteView::add_point(m, u, v.sel_route, p, k), "the point");
    }
    if (verb == "rtmove") { /* <k>:<x>,<z> | <k>:base:<n>: a drag of point k dropped there (into a base: snapped when snapping is on) */
        int k = -1;
        size_t c = arg.find(':');
        routes::Point p;
        if (c == std::string::npos || std::sscanf(arg.c_str(), "%d", &k) != 1 || !point_of(arg.substr(c + 1), p)) {
            return fail("<k>:<x>,<z> or <k>:base:<n>");
        }
        if (p.base < 0 && v.snap_bases) {
            p = RouteView::point_at(mi.stage, p.x, p.z, true);
        }
        v.sel_point = k;
        return commit(RouteView::move_point(m, u, v.sel_route, k, p), "moving the point");
    }
    if (verb == "rtdelpoint") { /* [<k>] (the selected one, as the Delete key) */
        int k = arg.empty() ? v.sel_point : std::atoi(arg.c_str());
        return commit(RouteView::delete_point(m, u, v.sel_route, k), "deleting the point");
    }
    if (verb == "rtset") { /* weight=<n> | after=ai|stay|loop | start=ai|mission (the selected route) */
        if (v.sel_route < 0 || v.sel_route >= (int)m.unit[u].routes.size()) {
            return fail("no route selected");
        }
        routes::Route& r = m.unit[u].routes[(size_t)v.sel_route];
        size_t eq = arg.find('=');
        std::string k = arg.substr(0, eq), val = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
        if (k == "weight") {
            r.weight = std::atoi(val.c_str());
        } else if (k == "after" && (val == "ai" || val == "stay" || val == "loop")) {
            r.after = val == "stay" ? routes::AFTER_STAY : val == "loop" ? routes::AFTER_LOOP : routes::AFTER_AI;
        } else if (k == "start" && (val == "ai" || val == "mission")) {
            r.start = val == "mission" ? routes::START_MISSION : routes::START_AI;
        } else {
            return fail("weight=<n>, after=ai|stay|loop or start=ai|mission");
        }
        return commit(true, "the value");
    }
    if (verb == "rtmapclick" || verb == "rtmapdrag") { /* <x>,<z> | <x0>,<z0>,<x1>,<z1>: real mouse events on the route map (one per frame) */
        float a[4] = {};
        int need = verb == "rtmapclick" ? 2 : 4;
        if (std::sscanf(arg.c_str(), "%f,%f,%f,%f", &a[0], &a[1], &a[2], &a[3]) != need || !routes_active()) {
            return fail(verb == "rtmapclick" ? "<x>,<z>, in the Map view's Enemy routes mode" : "<x0>,<z0>,<x1>,<z1>, in the Map view's Enemy routes mode");
        }
        ImVec2 p0 = mapview::to_screen(place_view.view_state(), a[0], a[1]);
        if (verb == "rtmapclick") {
            route_mouse.click(p0, 0);
        } else {
            route_mouse.drag(p0, mapview::to_screen(place_view.view_state(), a[2], a[3]), 0, 16);
        }
        return true;
    }
    if (verb == "rtsnap") { /* 1 | 0 */
        v.snap_bases = arg != "0";
        return true;
    }
    if (verb == "rtundo" || verb == "rtredo") {
        routes_step(verb == "rtredo");
        return true;
    }
    if (verb == "rtaddpatch") {
        if (!add_routes_to_patch(ctx)) {
            return fail("the routes were not added");
        }
        return true;
    }
    if (verb == "rtaddpatchbad") { /* the routes must be refused */
        if (add_routes_to_patch(ctx)) {
            return fail("the routes were added");
        }
        return true;
    }
    if (verb == "rtsetkey") { /* a new mission: the default key, as the Set a key button */
        if (!s.nm || set_default_key(ctx, s).empty()) {
            return fail("not a new mission, or no key could be made");
        }
        nm_changed(s);
        ctx.log(Level::Info, "Scripts test: key %s", s.nm->key.c_str());
        return true;
    }
    std::vector<routes::Diag> d;
    std::vector<routes::Mark> mk;
    routes::check(m, mi, d, mk);
    if (verb == "rtdump") { /* logs the set's text and the open mission's checks */
        std::string t, why;
        routes_text(t, why);
        ctx.log(Level::Info, "Scripts test: routes text%s%s:\n%s", why.empty() ? "" : " (not writable: ", why.empty() ? "" : (why + ")").c_str(), t.c_str());
        static const char* const lv[] = { "refused", "game warning", "warning", "info" };
        for (const routes::Diag& x : d) {
            ctx.log(Level::Info, "Scripts test: check E%d route %d [%s] %s", x.unit, x.route, lv[x.level], x.msg.c_str());
        }
        for (const routes::Mark& x : mk) {
            ctx.log(Level::Info, "Scripts test: mark E%d route %d point %d base %d kind %d at %.0f, %.0f", x.unit, x.route, x.point, x.base, x.kind, x.x, x.z);
        }
        return true;
    }
    if (verb == "rtexpect" || verb == "rtexpectnot") { /* <text>: a check of the open mission's routes contains it (or none does) */
        bool found = false;
        for (const routes::Diag& x : d) {
            found = found || x.msg.find(arg) != std::string::npos;
        }
        if (found != (verb == "rtexpect")) {
            return fail(std::string(found ? "a check says \"" : "no check says \"") + arg + "\"");
        }
        return true;
    }
    if (verb == "rtexpectcount") { /* <refused>,<game warnings>,<toolkit warnings> of the open mission */
        int want[3] = { -1, -1, -1 }, have[4];
        std::sscanf(arg.c_str(), "%d,%d,%d", &want[0], &want[1], &want[2]);
        routes::count_levels(d, have);
        if (have[0] != want[0] || have[1] != want[1] || have[2] != want[2]) {
            char b[120];
            std::snprintf(b, sizeof b, "%d refused, %d game warnings, %d warnings (want %d, %d, %d)", have[0], have[1], have[2], want[0], want[1], want[2]);
            return fail(b);
        }
        return true;
    }
    if (verb == "rtexpectroute") { /* <r>:<points as written> (the selected unit's route r: `[912, -700], "base:1"`) */
        int r = -1;
        size_t c = arg.find(':');
        if (c == std::string::npos || std::sscanf(arg.c_str(), "%d", &r) != 1) {
            return fail("<r>:<points>");
        }
        std::string have;
        if (r >= 0 && r < (int)m.unit[u].routes.size()) {
            for (const routes::Point& p : m.unit[u].routes[(size_t)r].pts) {
                have += (have.empty() ? "" : ", ") + routes::point_text(p);
            }
        } else {
            have = "(no route)";
        }
        if (have != arg.substr(c + 1)) {
            return fail("route " + std::to_string(r) + " is " + have);
        }
        return true;
    }
    if (verb == "rtexpectpoint") { /* <r>:<k>:<x>,<z>[,<tolerance>] | <r>:<k>:base:<n>: the selected unit's route r, point k (real-mouse checks) */
        int r = -1, k = -1, b = -1;
        float x = 0, z = 0, tol = 2;
        const routes::Point* p = nullptr;
        bool ok = std::sscanf(arg.c_str(), "%d:%d:base:%d", &r, &k, &b) == 3 || std::sscanf(arg.c_str(), "%d:%d:%f,%f,%f", &r, &k, &x, &z, &tol) >= 4;
        if (!ok) {
            return fail("<r>:<k>:<x>,<z>[,<tolerance>] or <r>:<k>:base:<n>");
        }
        if (r >= 0 && r < (int)m.unit[u].routes.size() && k >= 0 && k < (int)m.unit[u].routes[(size_t)r].pts.size()) {
            p = &m.unit[u].routes[(size_t)r].pts[(size_t)k];
        }
        if (p == nullptr || (b >= 0 ? p->base != b : (p->base >= 0 || std::fabs(p->x - x) > tol || std::fabs(p->z - z) > tol))) {
            return fail("route " + std::to_string(r) + " point " + std::to_string(k) + " is " + (p != nullptr ? routes::point_text(*p) : std::string("missing")));
        }
        return true;
    }
    if (verb == "rtexpectpoints") { /* <r>:<n>: the selected unit's route r has n points */
        int r = -1, n = -1;
        std::sscanf(arg.c_str(), "%d:%d", &r, &n);
        int have = r >= 0 && r < (int)m.unit[u].routes.size() ? (int)m.unit[u].routes[(size_t)r].pts.size() : -1;
        if (have != n) {
            return fail("route " + std::to_string(r) + " has " + std::to_string(have) + " points");
        }
        return true;
    }
    if (verb == "rtexpectroutes") { /* <n>: the selected unit's route count */
        if ((int)m.unit[u].routes.size() != std::atoi(arg.c_str())) {
            return fail("the unit has " + std::to_string(m.unit[u].routes.size()) + " routes");
        }
        return true;
    }
    if (verb == "rtexpectmark") { /* <route>,<point>,pass|garrison|enter|taken */
        int r = -1, k = -1;
        char w[16] = "";
        std::sscanf(arg.c_str(), "%d,%d,%15[a-z]", &r, &k, w);
        const int kind = std::strcmp(w, "pass") == 0 ? routes::MK_PASS : std::strcmp(w, "garrison") == 0 ? routes::MK_GARRISON
                       : std::strcmp(w, "enter") == 0 ? routes::MK_ENTER : std::strcmp(w, "taken") == 0 ? routes::MK_TAKEN : -1;
        for (const routes::Mark& x : mk) {
            if (x.unit == u && x.route == r && x.point == k && x.kind == kind) {
                return true;
            }
        }
        return fail("no such mark");
    }
    return fail("unknown route action");
}

/* ---- new missions ------------------------------------------------------------------------------------------------------------ */

Script* ScriptsTab::create_new_mission(Context& ctx, int story, std::shared_ptr<NewMission> loaded)
{
    int have = 0;

    for (const Script& o : scripts) {
        have += o.nm && o.nm->story == story ? 1 : 0;
    }
    if (story < 0 || story > 2 || have >= NM_MAX_PER_STORY) {
        ctx.log(Level::Error, "Scripts: a story can have %d new missions at most", NM_MAX_PER_STORY);
        return nullptr;
    }
    Script s;
    char path[64];

    if (loaded) {
        if (loaded->index != nm_retail_count(story) + have) {
            ctx.log(Level::Error, "Scripts: the folder's [mission.%s.%d] does not follow the story's last mission here (the next one is %d): not opened",
                    story == 0 ? "yugi" : story == 1 ? "seto" : "joey", loaded->index, nm_retail_count(story) + have);
            return nullptr;
        }
        s.nm = loaded;
    } else {
        s.nm = std::make_shared<NewMission>();
        s.nm->story = story;
        s.nm->index = nm_retail_count(story) + have;
        nm_blank_def(s.nm->def);
        nm_skeleton_lines(*s.nm);
        /* the save key, pre-filled from the mod's name (the Patch tab's) and the mission ("Riverlands-y23"); editable in the Mission view */
        set_default_key(ctx, s);
    }
    fk_newmission_path(story, s.nm->index, path, sizeof path);
    s.file = path;
    s.story = "ysj"[story];
    s.number = s.nm->index + 1;
    s.stage = 0;
    /* after the story's last script (its retail ones and the new missions before it) */
    size_t at = 0;
    for (size_t i = 0; i < scripts.size(); i++) {
        if (std::string("ysj").find(scripts[i].story) <= (size_t)story) {
            at = i + 1;
        }
    }
    scripts.insert(scripts.begin() + (long)at, std::move(s));
    if (cur >= (int)at) {
        cur++;
    }
    select_script(ctx, (int)at);
    Script* ns = current();
    if (ns != nullptr) {
        ns->modified = true;
        refresh(ctx, false);
    }
    ctx.log(Level::Info, "Scripts: new mission %s (mission %d of %s's story) %s; the Mission view holds its table entry and lines",
            nm_name(story, nm_retail_count(story) + have).c_str(), nm_retail_count(story) + have + 1, story == 0 ? "Yugi" : story == 1 ? "Kaiba" : "Joey",
            loaded ? "opened from a mod folder" : "from the blank skeleton");
    return ns;
}

/* New missions read back from a mod folder that the mod-folder output wrote (data/mission.toml, data/text.toml, the scripts). */
void ScriptsTab::open_mission_folder(Context& ctx, const std::string& dir)
{
    std::vector<NmLoaded> v;
    std::string why;

    const bool missions = nm_read_mod(dir, v, why);

    mission_dir = dir; /* its own stages feed the Map view */
    std::sort(v.begin(), v.end(), [](const NmLoaded& a, const NmLoaded& b) { return a.m.story != b.m.story ? a.m.story < b.m.story : a.m.index < b.m.index; });
    for (NmLoaded& n : v) {
        FksBuf out = {};
        FksDiag d = {};
        auto m = std::make_shared<NewMission>(n.m);

        fks_disassemble(n.lsc.data(), n.lsc.size(), n.script_path.c_str(), names, 0, &out, &d);
        m->start_text = out.p != nullptr ? std::string(out.p, out.n) : std::string();
        fks_buf_free(&out);
        fks_diag_free(&d);
        if (create_new_mission(ctx, m->story, m) == nullptr) {
            break;
        }
    }
    /* the enemy routes after the missions they may name (data/routes.toml, or any data file with enemy_route entries) */
    if (read_routes_folder(ctx, dir) == 0 && !missions) {
        ctx.log(Level::Error, "Scripts: %s: %s, and no enemy routes", dir.c_str(), why.c_str());
    }
}

void ScriptsTab::draw_new_mission_popup(Context& ctx)
{
    if (!ImGui::BeginPopup("##newmission")) {
        new_mission_open = false;
        return;
    }
    ui::FontScope fs(ui::Font::Body);
    static const char* const stories[] = { "Yugi", "Seto", "Joey" };
    int have = 0;

    for (const Script& o : scripts) {
        have += o.nm && o.nm->story == new_mission_story ? 1 : 0;
    }
    ImGui::TextUnformatted("A new mission after the story's last one");
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    ui::segmented("##nmstory", &new_mission_story, stories, 3);
    const int idx = nm_retail_count(new_mission_story) + have;
    ui::text_dim("It becomes mission %d (%s): the story's ending then comes after it.", idx + 1, nm_name(new_mission_story, idx).c_str());
    ui::text_dim("Only a mod folder carries a new mission; the .fkp and patched-image outputs refuse it.");
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Create", ui::Button_None, nullptr, "Write the blank skeleton: a base each, eight units each, the win and loss conditions", have < NM_MAX_PER_STORY)) {
        create_new_mission(ctx, new_mission_story);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::SameLine();
    if (ui::button("Open from a mod folder" TK_ELLIPSIS, ui::Button_None, nullptr,
                   "Read back the new missions of a mod folder this toolkit wrote (data/mission.toml, data/text.toml and the scripts)")) {
        ImGui::CloseCurrentPopup();
        ctx.folder_dialog("scripts_open_mission", "Open new missions from a mod folder", ctx.setting("patch_mod_dir"),
                          [this](Context& c, const std::string& dir) { open_mission_folder(c, dir); });
    }
    ImGui::SameLine();
    if (ui::button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ScriptsTab::nm_changed(Script& s)
{
    s.modified = true;
    edit_version++;
    dirty = true;
    dirty_t = ImGui::GetTime() - 1.0; /* the check (the lines it knows) runs at once */
}

void ScriptsTab::draw_entry(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr || !s->nm) {
        return;
    }
    /* stage names: the retail missions that use each stage */
    static std::vector<std::string> stage_names;
    if (stage_names.empty()) {
        for (int st = 0; st <= 28; st++) {
            std::string used;

            for (const Script& o : scripts) {
                if (!o.nm && o.stage == st) {
                    used += (used.empty() ? "" : ", ") + lower(o.file.substr(0, o.file.find('.')));
                }
            }
            stage_names.push_back("Stage " + std::to_string(st) + (st >= 27 ? " (a new stage of a mod)" : used.empty() ? (st > 22 ? " (unused)" : "") : " (" + used + ")"));
        }
    }
    /* how many lines of the script name each of the mission's ids */
    std::vector<int> uses(FKS_MOD_MSG_LAST - FKS_MOD_MSG_FIRST + 1, 0);
    for (const Line& l : s->lines) {
        std::string b = lower(l.body.substr(0, l.body.find(';')));

        for (const auto& kv : s->nm->lines) {
            char hx[12];

            std::snprintf(hx, sizeof hx, "0x%04x", kv.first);
            if (b.find(hx) != std::string::npos || b.find("=" + std::to_string(kv.first)) != std::string::npos) {
                uses[(size_t)(kv.first - FKS_MOD_MSG_FIRST)]++;
            }
        }
    }
    if (nm_draw_entry(*s->nm, names, width, height, stage_names, uses, nullptr)) {
        nm_changed(*s);
    }
    (void)ctx;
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
    editor.draw("##editor", ImVec2(width, std::max(80.0f, height)), v, [&](float rh) {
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

void ScriptsTab::draw_check(Context& ctx, float column_h)
{
    Script* s = current();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float avail_h = column_h;
    int n_err = 0, n_warn = 0, n_note = 0;
    auto slot_note = [](const FksMsg& m) { return m.level == 0 && m.line <= 0 && std::strstr(m.text, "command slots used,") != nullptr; };

    for (int k = 0; k < diag.n; k++) {
        const FksMsg& m = diag.v[k];

        if (slot_note(m)) {
            continue;
        }
        (m.level >= 2 ? n_err : m.level == 1 ? n_warn : n_note)++;
    }
    if (ui::begin_frame("Check")) {
        char l[48];

        std::snprintf(l, sizeof(l), "Errors %d###chk_err", n_err);
        ui::checkbox(l, &show_err, "Show the errors (the script does not build while it has any)");
        ImGui::SameLine(0, ui::px(16));
        std::snprintf(l, sizeof(l), "Warnings %d###chk_warn", n_warn);
        ui::checkbox(l, &show_warn, "Show the warnings (the script builds, but the game may not do what the text says)");
        ImGui::SameLine(0, ui::px(16));
        std::snprintf(l, sizeof(l), "Notes %d###chk_note", n_note);
        ui::checkbox(l, &show_info, "Show the notes");
        {
            std::string used = std::to_string(slots_used) + " of " + ui::thousands(FKS_CMD_COUNT) + " command slots used";
            ui::FontScope cap(ui::Font::Caption);
            float tw = ImGui::CalcTextSize(used.c_str()).x;

            ImGui::SameLine();
            /* a narrow frame: the short form, or nothing (the status bar has the count too) */
            const float room = ImGui::GetWindowContentRegionMax().x - ImGui::GetCursorPosX() - ui::px(10);
            if (tw > room) {
                used = std::to_string(slots_used) + " of " + ui::thousands(FKS_CMD_COUNT) + " slots";
                tw = ImGui::CalcTextSize(used.c_str()).x;
            }
            if (tw <= room) {
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + ui::px(10), ImGui::GetWindowContentRegionMax().x - tw));
                ImGui::AlignTextToFramePadding();
                ui::text_dim("%s", used.c_str());
                ui::tooltip("Command slots: a mission script is always 16,688 bytes, room for 1,024 commands");
            } else {
                ImGui::NewLine();
            }
        }
        std::vector<int> order;

        for (int k = 0; k < diag.n; k++) {
            int lv = diag.v[k].level;

            if (slot_note(diag.v[k])) {
                continue;
            }
            if ((lv >= 2 && show_err) || (lv == 1 && show_warn) || (lv == 0 && show_info)) {
                order.push_back(k);
            }
        }
        std::vector<int> line_of(order.size());

        for (size_t i = 0; i < order.size(); i++) {
            const FksMsg& m = diag.v[order[i]];

            line_of[i] = m.line > 0 ? m.line - 1 : s != nullptr ? header_line_of(*s, m.text) : -1;
        }
        {
            std::vector<size_t> idx(order.size());

            for (size_t i = 0; i < idx.size(); i++) {
                idx[i] = i;
            }
            std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
                int la = line_of[a] >= 0 ? line_of[a] : 1 << 30, lb = line_of[b] >= 0 ? line_of[b] : 1 << 30;
                return la < lb;
            });
            std::vector<int> o2, l2;

            for (size_t i : idx) {
                o2.push_back(order[i]);
                l2.push_back(line_of[i]);
            }
            order.swap(o2);
            line_of.swap(l2);
        }
        const float row_pad = ui::px(5);
        const float min_h = ui::px(34);
        const float max_h = std::max(min_h, std::round(avail_h * 0.32f));
        float well_h = std::min(max_h, std::max(min_h, check_rows_h + ImGui::GetStyle().ItemSpacing.y + 3.0f));

        ImGui::Dummy(ImVec2(1, ui::px(2)));
        if (ui::begin_well("##chkwell", ImVec2(0, std::round(well_h)))) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 o = ImGui::GetCursorScreenPos();
            const float inner_w = ImGui::GetContentRegionAvail().x;
            const float x_status = o.x + ui::px(8), x_line = o.x + ui::px(118), x_msg = o.x + ui::px(198);
            float y = o.y;

            if (order.empty()) {
                ImGui::SetCursorScreenPos(ImVec2(x_status, y + row_pad + 1.0f));
                if (diag.n == 0 || n_err + n_warn + n_note == 0) {
                    ImGui::TextUnformatted("No errors, warnings or notes.");
                } else {
                    ui::text_dim("Nothing to show with these filters.");
                }
                y = ImGui::GetCursorScreenPos().y + row_pad;
            }
            for (size_t i = 0; i < order.size(); i++) {
                const FksMsg& m = diag.v[order[i]];
                const int line = line_of[i];
                const std::string text = m.text;
                const std::string shown = message_display(text);
                const std::string fix = fix_of(text);
                const bool block = text.find("taken block") != std::string::npos;
                const ui::Status st = m.level >= 2 ? ui::Status::Error : m.level == 1 ? ui::Status::Warn : ui::Status::Info;
                /* the links on the right */
                const char* go_line = "Go to line";
                const char* go_block = "Go to the block";
                float lw = ImGui::CalcTextSize(go_line).x + (block ? ImGui::CalcTextSize("  " MIDDOT "  ").x + ImGui::CalcTextSize(go_block).x : 0.0f);
                float x_links = o.x + inner_w - ui::px(10) - lw;
                float msg_w = std::max(ui::px(80), x_links - ui::px(16) - x_msg);
                float y0 = y + row_pad;

                ImGui::PushID((int)i);
                ImGui::SetCursorScreenPos(ImVec2(x_status, y0));
                ui::status(st, m.level >= 2 ? "Error" : m.level == 1 ? "Warning" : "Note");
                float y_end = ImGui::GetItemRectMax().y;

                if (line >= 0) {
                    ImGui::SetCursorScreenPos(ImVec2(x_line, y0));
                    ImGui::Text("Line %d", line + 1);
                }
                ImGui::SetCursorScreenPos(ImVec2(x_msg, y0));
                ImGui::PushTextWrapPos(x_msg + msg_w - ImGui::GetWindowPos().x);
                ImGui::TextUnformatted(shown.c_str());
                ImGui::PopTextWrapPos();
                if (shown != text) {
                    ui::tooltip(text.c_str());
                }
                y_end = std::max(y_end, ImGui::GetItemRectMax().y);
                if (!fix.empty()) {
                    ImGui::SetCursorScreenPos(ImVec2(x_msg, y_end + ui::px(2)));
                    ui::rich("Fix: " + fix, msg_w, ui::Font::Caption, ui::pal().dim);
                    y_end = std::max(y_end, ImGui::GetItemRectMax().y);
                }
                if (line >= 0) {
                    ImGui::SetCursorScreenPos(ImVec2(x_links, y0));
                    if (ui::link(go_line, "Go to that line")) {
                        end_edit(ctx, true);
                        jump_to_row(line, true);
                        want_editor_focus = true;
                    }
                    if (block) {
                        ImGui::SameLine(0, 0);
                        ui::text_dim("  " MIDDOT "  ");
                        ImGui::SameLine(0, 0);
                        if (ui::link(go_block, "The taken block, where the condition calls") && s != nullptr && line < (int)s->lines.size()) {
                            std::string tk = std::string(" ") + s->lines[(size_t)line].body;
                            size_t at = tk.find(" taken=");

                            if (at != std::string::npos) {
                                std::string lab = tk.substr(at + 7, tk.find_first_of(" \t;", at + 7) - at - 7);
                                auto it = labels.find(lab);

                                if (it != labels.end()) {
                                    end_edit(ctx, true);
                                    jump_to_row(it->second, true);
                                    want_editor_focus = true;
                                }
                            }
                        }
                    }
                }
                y = y_end + row_pad;
                if (i + 1 < order.size()) {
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
}

int ScriptsTab::pending_index(Context& ctx, const Script& s) const
{
    const FkJob& pj = ctx.pending();

    for (int i = 0; i < pj.n; i++) {
        if (pj.r[i].record < 0 && lower(pj.r[i].path) == lower(s.file)) {
            return i;
        }
    }
    return -1;
}

int ScriptsTab::lines_changed_since_build(const Script& s) const
{
    auto b = built_lines.find(s.file);

    if (b == built_lines.end()) {
        return -1;
    }
    std::multiset<std::string> was(b->second.begin(), b->second.end());
    int added = 0;

    for (const Line& l : s.lines) {
        auto it = was.find(l.body);

        if (it != was.end()) {
            was.erase(it);
        } else {
            added++;
        }
    }
    return std::max(added, (int)was.size());
}

/* Revert line: the changed lines are paired with the disc's lines (a longest common subsequence of the code); the caret's line gets its
 * disc line back, or goes away when it is purely new. */
bool ScriptsTab::line_revertable(const Script& s, int line) const
{
    return line >= 0 && line < (int)s.lines.size() && s.lines[(size_t)line].diff != 0;
}

void ScriptsTab::revert_line(Context& ctx, int line)
{
    Script* s = current();

    if (s == nullptr || !line_revertable(*s, line)) {
        return;
    }
    flush(ctx);
    const std::vector<std::pair<std::string, std::string>>& o = s->orig_lines;
    std::vector<std::string> on(o.size()), cn(s->lines.size());

    for (size_t k = 0; k < o.size(); k++) {
        on[k] = normalized(o[k].first);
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
        for (size_t b = m; b-- > 0;) {
            t[a * (m + 1) + b] = on[a] == cn[b] ? (uint16_t)(t[(a + 1) * (m + 1) + b + 1] + 1) : std::max(t[(a + 1) * (m + 1) + b], t[a * (m + 1) + b + 1]);
        }
    }
    std::vector<int> match(m, -1); /* current line -> original line */
    size_t a = 0, b = 0;

    while (a < n && b < m) {
        if (on[a] == cn[b]) {
            match[b++] = (int)a++;
        } else if (t[(a + 1) * (m + 1) + b] >= t[a * (m + 1) + b + 1]) {
            a++;
        } else {
            b++;
        }
    }
    /* the gap around the line: the unmatched current lines between two matched ones, and the original lines between their partners */
    int b0 = line, b1 = line;

    while (b0 > 0 && match[(size_t)b0 - 1] < 0) {
        b0--;
    }
    while (b1 + 1 < (int)m && match[(size_t)b1 + 1] < 0) {
        b1++;
    }
    int a0 = b0 > 0 ? match[(size_t)b0 - 1] + 1 : 0;
    int a1 = b1 + 1 < (int)m ? match[(size_t)b1 + 1] : (int)n;
    /* pair by order, skipping the gap's lines that are the same as the disc's (blank lines and comments) */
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

    push_undo(*s);
    if (at < orig_rows.size()) {
        Line& l = s->lines[(size_t)line];

        l.body = o[(size_t)orig_rows[at]].first;
        l.raw = o[(size_t)orig_rows[at]].second;
        l.seg_version = -1;
        l.width = -1;
        ctx.log(Level::Info, "Scripts: line %d is the disc's line again (Undo brings your version back)", line + 1);
    } else {
        s->lines.erase(s->lines.begin() + line);
        if (s->lines.empty()) {
            s->lines.emplace_back();
        }
        ctx.log(Level::Info, "Scripts: the new line %d was removed (Undo brings it back)", line + 1);
    }
    int r = std::min(line, (int)s->lines.size() - 1);

    set_caret_range(*s, Pos{ r, sted::indent_of(s->lines[(size_t)r].body) }, Pos{ r, sted::indent_of(s->lines[(size_t)r].body) });
    edit_version++;
    dirty = false;
    refresh(ctx, false);
    editor.bind(&s->lines, &s->ed);
}

/* The messages, monsters, marshals and skill cards a line names (from the build of the line, so quoted names count too). */
void ScriptsTab::names_of_line(const Script& s, int line, std::vector<NameRef>& out) const
{
    out.clear();
    if (line < 0 || line >= (int)s.lines.size()) {
        return;
    }
    auto add = [&](int kind, int id) {
        for (const NameRef& r : out) {
            if (r.kind == kind && r.id == id) {
                return;
            }
        }
        out.push_back(NameRef{ kind, id });
    };
    const int slot = s.lines[(size_t)line].slot;

    if (asm_ok && slot >= 0 && slot < (int)FKS_CMD_COUNT) {
        const uint8_t* rec = img + FKS_CMD_BASE + (unsigned)slot * FKS_REC;
        const FksOp* op = rec[0] == 0 ? fks_op_by_code(rec[1]) : nullptr;

        if (op == nullptr || (op->records > 1 && slot + 1 >= (int)FKS_CMD_COUNT)) {
            return;
        }
        auto field = [&](const char* name) {
            for (int k = 0; k < op->nf; k++) {
                if (std::strcmp(op->f[k].name, name) == 0) {
                    return fks_field_get(&op->f[k], rec);
                }
            }
            return -1;
        };
        for (int k = 0; k < op->nf; k++) {
            const FksField& f = op->f[k];
            int v = fks_field_get(&f, rec);

            if (op->op == 35 && std::strcmp(f.name, "id") == 0) {
                int md = field("mode");

                if (md == 0 || md == 1) {
                    add(md == 0 ? 1 : 3, v);
                }
            } else if ((op->op == 36 || op->op == 43) && std::strcmp(f.name, "id") == 0) {
                add(field("kind") == 0 ? 2 : 1, v);
            } else if (op->op == 22 && std::strcmp(f.name, "face") == 0) {
                int kd = field("kind");

                if (v < 0xFF && (kd == 0 || kd == 1)) {
                    add(kd == 0 ? 2 : 1, v);
                }
            } else if (op->op == 60 && std::strcmp(f.name, "unit") == 0) {
                if (field("side") == 0) {
                    add(2, v);
                }
            } else if (f.sem == SEM_MSG && v != 0xFFFF && f.syms == nullptr) {
                add(0, v);
            } else if (f.sem == SEM_MSG && v != 0xFFFF && fks_sym_name(f.syms, v) == nullptr) {
                add(0, v);
            } else if (f.sem == SEM_MONSTER && fks_sym_name(f.syms, v) == nullptr) {
                add(1, v);
            } else if (f.sem == SEM_MARSHAL && fks_sym_name(f.syms, v) == nullptr) {
                add(2, v);
            } else if (f.sem == SEM_SKILL && fks_sym_name(f.syms, v) == nullptr) {
                add(3, v);
            }
        }
        return;
    }
    /* directives: the header fields they write */
    const std::string t = normalized(s.lines[(size_t)line].body);
    const uint8_t* h = asm_ok ? img : s.orig.size() == FKS_LSC_SIZE ? s.orig.data() : nullptr;

    if (h == nullptr) {
        return;
    }
    if (t.rfind(".reward", 0) == 0) {
        for (int k = 0; k < 3; k++) {
            if (h[FKS_OFF_REWARD_SKILLS + k] != 0xFF) {
                add(3, h[FKS_OFF_REWARD_SKILLS + k]);
            }
        }
    } else if (t.rfind(".messages", 0) == 0) {
        for (int k = 0; k < 6; k++) {
            int v = h[FKS_OFF_WIN_MSG + k * 2] << 8 | h[FKS_OFF_WIN_MSG + k * 2 + 1];

            if (v != 0xFFFF) {
                add(0, v);
            }
        }
    }
}

void ScriptsTab::open_name(Context& ctx, int kind, int id)
{
    static const char* const pre[] = { "message:", "monster:", "marshal:", "skill:" };
    char t[40];

    if (kind == 0) {
        std::snprintf(t, sizeof(t), "message:0x%04X", id);
    } else {
        std::snprintf(t, sizeof(t), "%s%d", pre[kind], id);
    }
    Tab* d = ctx.find_tab("data");

    if (d != nullptr && d->navigate(ctx, t)) {
        ctx.select_tab("data");
        names_in_data = true;
        return;
    }
    /* the Text & Data tab does not know it: the lookup at that id */
    find_tab = kind;
    std::snprintf(find_text, sizeof(find_text), kind == 0 ? "0x%04X" : "0x%02X", id);
    open_finder = true;
}

void ScriptsTab::draw_selected(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Selected line")) {
        const int ln = std::max(0, std::min(s->ed.caret.line, (int)s->lines.size() - 1));
        const Line& l = s->lines[(size_t)ln];
        bool is_label = false;
        const std::string lab = label_of_line(*s, ln, is_label);
        const int slot = slot_of_line(*s, ln);

        if (ui::begin_props("##selprops", 84)) {
            ui::prop_rich("Line", std::to_string(ln + 1) + (lab.empty() ? std::string() : is_label ? ", label `" + lab + "`" : ", in `" + lab + "`"));
            if (slot >= 0) {
                ui::prop_label("Slot");
                ImGui::Text("%d%s", slot, l.diff ? " (new)" : "");
                if (is_label) {
                    ui::tooltip("The slot of the command the label names");
                }
            }
            if (is_label) {
                ui::prop_label("Reached from");
                auto it = label_refs.find(lab);

                if (it == label_refs.end() || it->second.empty()) {
                    ui::text_dim("no jump names it");
                } else {
                    int shown = 0;

                    for (int r : it->second) {
                        if (shown > 0) {
                            ImGui::SameLine(0, 0);
                            ui::text_dim(", ");
                            ImGui::SameLine(0, 0);
                        }
                        if (shown == 4) {
                            ui::text_dim("and %zu more", it->second.size() - 4);
                            break;
                        }
                        std::string t = "line " + std::to_string(r + 1) + "##rf" + std::to_string(r);

                        if (ui::link(t.c_str(), "Go to that line")) {
                            jump_to_row(r, true);
                            want_editor_focus = true;
                        }
                        shown++;
                    }
                }
            }
            if (slot >= 0) {
                char b[40];
                unsigned off = FKS_CMD_BASE + (unsigned)slot * FKS_REC;

                std::snprintf(b, sizeof(b), "0x%04X", off);
                ui::prop_label("File offset");
                ui::text_mono("%s", b);
                if (s->iso_off >= 0) {
                    std::snprintf(b, sizeof(b), "0x%08llX", (unsigned long long)(s->iso_off + off));
                    ui::prop_label("Disc offset");
                    ui::text_mono("%s", b);
                }
            }
            ui::prop_label("Bytes");
            {
                const float wrap = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;

                if (!asm_ok) {
                    ImGui::PushTextWrapPos(wrap);
                    ui::text_dim("No build: the text has errors.");
                    ImGui::PopTextWrapPos();
                } else if (is_label) {
                    ImGui::PushTextWrapPos(wrap);
                    ui::text_dim("A label has no bytes of its own.");
                    ImGui::PopTextWrapPos();
                } else if (ln < (int)line_range.size() && line_range[(size_t)ln].second > 0) {
                    std::string hx;
                    char h[4];
                    const auto& r = line_range[(size_t)ln];

                    for (int k = 0; k < r.second && k < 32; k++) {
                        std::snprintf(h, sizeof(h), "%02X", view[(size_t)(r.first + k)]);
                        hx += (k == 0 ? "" : k % 6 == 0 ? "\n" : " ") + std::string(h); /* rows of 6 */
                    }
                    ui::FontScope mono(ui::Font::Mono);

                    ImGui::PushTextWrapPos(wrap);
                    ImGui::TextUnformatted(hx.c_str());
                    ImGui::PopTextWrapPos();
                } else {
                    std::string t = normalized(l.body);

                    ImGui::PushTextWrapPos(wrap);
                    ui::text_dim(t.empty() && comment_start(l.body) != std::string::npos ? "A comment has no bytes." : "This line makes no bytes.");
                    ImGui::PopTextWrapPos();
                }
            }
            ui::end_props();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        const bool rv = line_revertable(*s, ln);

        if (ui::button("Revert line", 0, nullptr, rv ? "Back to the disc's version of this line (a new line goes away); Undo brings it back" : "This line is the disc's own",
                       rv)) {
            revert_line(ctx, ln);
        }
    }
    ui::end_frame();
}

void ScriptsTab::draw_changes(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Changes")) {
        if (ui::begin_props("##chgprops", 84)) {
            /* what the lines new or changed against the disc are */
            int cmds = 0, checks = 0, labs = 0, dirs = 0;

            for (const Line& l : s->lines) {
                if (!l.diff) {
                    continue;
                }
                std::string t = normalized(l.body);
                std::string head = t.substr(0, t.find(' '));

                if (!head.empty() && head.back() == ':') {
                    labs++;
                    std::string rest = t.find(' ') == std::string::npos ? std::string() : t.substr(t.find(' ') + 1);

                    head = rest.substr(0, rest.find(' '));
                    if (head.empty()) {
                        continue;
                    }
                }
                const FksOp* op = fks_op_by_name(head.c_str());

                if (head[0] == '.') {
                    dirs++;
                } else if (op != nullptr && op->flow == FLOW_COND) {
                    checks++;
                } else {
                    cmds++;
                }
            }
            std::vector<std::string> parts;

            if (cmds) {
                parts.push_back(plural(cmds, "command", "commands"));
            }
            if (checks) {
                parts.push_back(plural(checks, "check", "checks"));
            }
            if (labs) {
                parts.push_back(plural(labs, "label", "labels"));
            }
            if (dirs) {
                parts.push_back(plural(dirs, "header line", "header lines"));
            }
            ui::prop("Added", "%s", parts.empty() ? "nothing" : join_and(parts).c_str());
            if (!removed_lines.empty()) {
                ui::prop("Removed", "%s", plural((int)removed_lines.size(), "line", "lines").c_str());
            }
            /* jump targets of the disc's version (labels named after their slot) that sit at another slot now */
            int moved = 0;

            for (const auto& kv : labels) {
                const std::string& n = kv.first;

                if (n.size() == 5 && n[0] == 'L' && std::isdigit((unsigned char)n[1]) && std::isdigit((unsigned char)n[2]) && std::isdigit((unsigned char)n[3]) &&
                    std::isdigit((unsigned char)n[4])) {
                    int now = slot_of_line(*s, kv.second);

                    if (now >= 0 && now != std::atoi(n.c_str() + 1)) {
                        moved++;
                    }
                }
            }
            if (moved > 0) {
                ui::prop("Moved", "%s", plural(moved, "jump target", "jump targets").c_str());
                ui::tooltip("Labels of the disc's version (named after their slot) that sit at another slot now; the build moves every jump to them");
            }
            ui::prop_label("Slots used");
            ImGui::Text("%d of %s", slots_used, ui::thousands(FKS_CMD_COUNT).c_str());
            if (s->orig_slots >= 0 && s->orig_slots != slots_used) {
                ui::was("%d", s->orig_slots);
            }
            ui::prop_label("Fits");
            if (built_ok) {
                ui::status(ui::Status::Ok, "In place");
                ui::tooltip("A mission script is always the same size: the build is written over the disc's file");
            } else {
                ui::status(ui::Status::Error, "The text does not build");
            }
            ui::prop_label("In the patch");
            {
                PatchState ps = ctx.patch_state(this, s->file, -1);
                int pi = pending_index(ctx, *s);
                const PendingInfo* info = pi >= 0 ? ctx.pending_info(pi) : nullptr;
                std::string when;

                if (info != nullptr && info->built > 0) {
                    std::time_t tt = (std::time_t)info->built;
                    std::tm lt{};
                    char b[16];

#ifdef _WIN32
                    localtime_s(&lt, &tt);
#else
                    localtime_r(&tt, &lt);
#endif
                    std::strftime(b, sizeof(b), "%H:%M", &lt);
                    when = std::string("Built ") + b;
                }
                if (ps == PatchState::NotIn) {
                    ui::status(ui::Status::Info, "Not added");
                } else if (ps == PatchState::InPatch) {
                    ui::status(ui::Status::Ok, "Current");
                    if (!when.empty()) {
                        ui::rich(when, 0, ui::Font::Caption, ui::pal().dim);
                    }
                } else {
                    ui::status(ui::Status::Warn, "Out of date");
                    int n = lines_changed_since_build(*s);

                    if (n > 0) {
                        when += (when.empty() ? "" : ", ") + plural(n, "line changed since", "lines changed since");
                    } else if (!when.empty()) {
                        when += ", changed since";
                    }
                    if (!when.empty()) {
                        ui::rich(when, 0, ui::Font::Caption, ui::pal().dim);
                    }
                }
            }
            ui::end_props();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        if (ui::button("List changes" TK_ELLIPSIS, 0, nullptr, "The lines added or changed and the disc's lines gone (comments and spacing are ignored)")) {
            open_diff = true;
        }
        ImGui::SameLine();
        if (ui::button("Show bytes", 0, nullptr, "Every byte the edits change, with the offset in the file and in the disc image, old and new value and what it means")) {
            open_bytediff = true;
        }
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        if (ui::button("Revert file", ui::Button_Danger, nullptr, ("Back to the disc's version of " + s->file + " (Undo brings the edits back)").c_str(), s->modified)) {
            revert(ctx);
        }
    }
    ui::end_frame();
}

void ScriptsTab::draw_names(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    if (ui::begin_frame("Names on this line")) {
        std::vector<NameRef> refs;

        names_of_line(*s, std::max(0, std::min(s->ed.caret.line, (int)s->lines.size() - 1)), refs);
        if (refs.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ui::text_dim("No message, monster, marshal or skill card on this line.");
            ImGui::PopTextWrapPos();
        } else if (ui::begin_props("##nameprops", 56)) {
            for (size_t i = 0; i < refs.size(); i++) {
                const NameRef& r = refs[i];
                char id[16];

                std::snprintf(id, sizeof(id), r.kind == 0 ? "0x%04X" : "0x%02X", r.id);
                ui::prop_label(id, ui::Font::MonoCaption);
                ImGui::PushID((int)i);
                if (r.kind == 0 && s->nm && r.id >= FKS_MOD_MSG_FIRST && r.id <= FKS_MOD_MSG_LAST) {
                    /* a new mission's own line: edited here, next to the script */
                    auto it = s->nm->lines.find(r.id);

                    if (it == s->nm->lines.end()) {
                        ui::status(ui::Status::Warn, "No line yet");
                        if (ui::button("Add the line", ui::Button_Small, nullptr, "A line of this mission's own text for this id")) {
                            s->nm->lines[r.id] = "New line.";
                            nm_changed(*s);
                        }
                    } else {
                        static char buf[512];
                        std::snprintf(buf, sizeof buf, "%s", it->second.c_str());
                        int nl = 1 + (int)std::count(it->second.begin(), it->second.end(), '\n');

                        if (ImGui::InputTextMultiline("##nmline", buf, sizeof buf,
                                                      ImVec2(-1, ImGui::GetTextLineHeight() * (float)nl + ImGui::GetStyle().FramePadding.y * 2))) {
                            it->second = buf;
                            nm_changed(*s);
                        }
                        ui::tooltip("This mission's own line (the Mission view lists them all). Enter makes a new line in the window.");
                        std::string why;
                        if (!nm_line_ok(it->second, why)) {
                            ui::status(ui::Status::Error, why.c_str());
                        }
                    }
                } else if (r.kind == 0) {
                    const std::string& t = message_text(r.id);
                    std::string q = t.empty() ? std::string("(no text)") : "\"" + t + "\"";

                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextUnformatted(q.c_str());
                    ImGui::PopTextWrapPos();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    }
                    ui::tooltip("Look up this message");
                    if (ImGui::IsItemClicked(0)) {
                        open_name(ctx, 0, r.id);
                    }
                } else {
                    const char* nm = names == nullptr ? nullptr : r.kind == 1 ? fks_monster_name(names, r.id) : r.kind == 2 ? fks_marshal_name(names, r.id)
                                                                                                                             : fks_skill_name(names, r.id);
                    const char* what = r.kind == 1 ? "monster" : r.kind == 2 ? "marshal" : "skill card";
                    std::string tip = std::string("Look up this ") + what;

                    if (nm == nullptr || nm[0] == '\0') {
                        ui::text_dim("unknown %s", what);
                    } else if (ui::link((std::string(nm) + "##nm").c_str(), tip.c_str())) {
                        open_name(ctx, r.kind, r.id);
                    }
                }
                ImGui::PopID();
            }
            ui::end_props();
        }
        ImGui::Dummy(ImVec2(1, ui::px(4)));
        if (ui::button("Look up a name" TK_ELLIPSIS, 0, nullptr, "Look up message texts, monsters, marshals and skill cards of the game by text or id (not only those on this line)")) {
            open_finder = true;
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

const std::string& ScriptsTab::message_text(int id)
{
    static const std::string none;

    if (id >= FKS_MOD_MSG_FIRST && id <= FKS_MOD_MSG_LAST) {
        const Script* cs = current();
        auto it = cs != nullptr && cs->nm ? cs->nm->lines.find(id) : std::map<int, std::string>::const_iterator();

        if (cs == nullptr || !cs->nm || it == cs->nm->lines.end()) {
            return none;
        }
        nm_scratch = it->second;
        for (size_t at; (at = nm_scratch.find('\n')) != std::string::npos;) {
            nm_scratch.replace(at, 1, " / ");
        }
        return nm_scratch;
    }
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
    ImGui::SetNextWindowSize(ImVec2(ui::px(760), ui::px(460)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Find a message, monster, marshal or skill card", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    Script* s = current();
    static const char* const tabs[] = { "Messages", "Monsters", "Marshals", "Skill cards" };

    ui::segmented("##ftabs", &find_tab, tabs, 4);
    ImGui::SameLine(0, ui::px(12));
    ui::input_filter("##ft", "Text or id (0x.. or decimal)", find_text, sizeof(find_text), -1.0f, true);
    std::string f = lower(find_text);
    long num = -1;

    if (is_number(find_text)) {
        num = std::strtol(find_text, nullptr, 0);
    }
    int count = find_tab == 0 ? FKS_TEXT_MESSAGES : find_tab == 1 ? FKS_MONSTER_TABLE : find_tab == 2 ? FKS_MARSHAL_COUNT : FKS_SKILL_COUNT;
    const float foot = ImGui::GetFrameHeightWithSpacing() + ui::font(ui::Font::Caption)->FontSize * 2.0f + ui::px(26);

    ImGui::Dummy(ImVec2(1, ui::px(2)));
    if (names == nullptr) {
        ui::empty_state("The text bank is not available.", "This disc's game code has no text bank the toolkit can read.");
    } else if (ui::begin_well("##fwell", ImVec2(0, -foot))) {
        if (ui::begin_table("##ftbl", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(0, -1))) {
            static const char* const heads[] = { "Id", "Text" };

            ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(76)));
            ImGui::TableSetupColumn("Text");
            ui::table_headers(heads, 2);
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

                std::snprintf(ids, sizeof(ids), find_tab == 0 ? "0x%04X" : "0x%02X", id);
                bool pick = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap);

                ImGui::SameLine(0, 0);
                if (pick && ImGui::IsMouseDoubleClicked(0) && s != nullptr) {
                    /* double click: write it into the selected line (msg= for messages) or copy it */
                    char full[16];

                    std::snprintf(full, sizeof(full), "0x%04X", id);
                    if (find_tab == 0) {
                        use_message_id(ctx, full);
                    }
                    if (!ctx.testing()) {
                        ImGui::SetClipboardText(full);
                    }
                }
                {
                    ui::FontScope mono(ui::Font::Mono);

                    ImGui::TextUnformatted(ids);
                }
                ImGui::TableNextColumn();
                ui::text_fit(win_full_text(text));
                ImGui::PopID();
            }
            ui::end_table();
        }
    }
    if (names != nullptr) {
        ui::end_well();
    }
    ImGui::Dummy(ImVec2(1, ui::px(2)));
    ui::rich("Double-click a row: a message id goes into the `msg=` of the caret's line (or at the caret) and onto the clipboard. Monsters, marshals "
             "and skill cards can also be written as their name in quotes, for example `id=\"Silver Fang\"`.",
             0, ui::Font::Caption, ui::pal().dim);
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Close") || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())) {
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
    ImGui::SetNextWindowSize(ImVec2(ui::px(820), ui::px(460)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes against the disc's version", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    if (s != nullptr) {
        ui::rich("`" + s->file + "`: " + plural(changed_lines, "line added or changed", "lines added or changed") + ", " +
                     plural((int)removed_lines.size(), "line", "lines") + " of the disc's version gone or changed. Comments and spacing are ignored.",
                 0);
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        if (ui::begin_well("##difftext", ImVec2(0, -(ImGui::GetFrameHeightWithSpacing() + ui::px(6))), ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGui::Indent(ui::px(8));
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            ui::FontScope mono(ui::Font::Mono);

            for (const std::string& r : removed_lines) {
                ui::text_colored(ui::pal().err, "-        %s", r.c_str());
            }
            for (size_t i = 0; i < s->lines.size(); i++) {
                if (s->lines[i].diff) {
                    ui::text_colored(ui::pal().change, "+  %5zu %s", i + 1, normalized(s->lines[i].body).c_str());
                }
            }
            if (removed_lines.empty() && changed_lines == 0) {
                ui::text_dim("No line differs from the disc's version.");
            }
            ImGui::Unindent(ui::px(8));
        }
        ui::end_well();
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ---- the Bytes view: drawing ---------------------------------------------------------------------------------------------- */

/* The row over the bytes: offsets, copy and export, then whether the bytes differ from the disc's file and the legend. */
void ScriptsTab::draw_bytes_bar(Context& ctx)
{
    Script* s = current();

    if (s == nullptr) {
        return;
    }
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    /* the next item on this row, or on a new one when it does not fit */
    auto place = [&](float w) {
        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };
    static const char* const offs[] = { "In the file", "In the disc image" };
    ImFont* bf = ui::font(ui::Font::BodyBold);
    float seg_w = 0;

    for (const char* o : offs) {
        seg_w += std::round(bf->CalcTextSizeA(bf->FontSize, FLT_MAX, 0, o).x + ui::px(22));
    }
    {
        ui::FontScope cap(ui::Font::Caption);

        place(ImGui::CalcTextSize("Offsets").x + ui::px(6) + seg_w);
        ImGui::AlignTextToFramePadding();
        ui::text_dim("Offsets");
    }
    ImGui::SameLine(0, ui::px(6));
    int om = iso_offsets && s->iso_off >= 0 ? 1 : 0;

    if (ui::segmented("##offsets", &om, offs, 2)) {
        iso_offsets = om == 1 && s->iso_off >= 0;
    }
    ui::tooltip("Offsets in the file (as a hex editor shows the file extracted from the disc), or in the opened disc image");
    if (view_mode == VIEW_BOTH) {
        place(ImGui::CalcTextSize("Follow scrolling").x + ui::px(24));
        ui::checkbox("Follow scrolling", &sync_scroll, "Scrolling one side scrolls the other to the same place");
    }
    place(ui::button_width("Copy as hex"));
    if (ui::button("Copy as hex", 0, nullptr, "Copy the selected bytes as hex (\"1B 11 11\"). Click a byte to select its line, Shift+click to select a range", sel_a >= 0)) {
        copy_text(ctx, "the selected bytes", selection_hex());
    }
    place(ui::button_width("Copy offset"));
    if (ui::button("Copy offset", 0, nullptr, iso_offsets ? "Copy the offset of the first selected byte, in the disc image" : "Copy the offset of the first selected byte, in the file",
                   sel_a >= 0)) {
        copy_text(ctx, "the offset", offset_text(sel_a));
    }
    place(ui::button_width("Export listing" TK_ELLIPSIS));
    if (ui::button("Export listing" TK_ELLIPSIS, 0, nullptr,
                   "Write the whole script as an annotated hex listing (.txt) for people without the toolkit: offset, bytes and the meaning of every slot and "
                   "header field")) {
        export_text(ctx, "the byte listing", s->file.substr(0, s->file.size() - 4) + "_bytes.txt",
                    [this]() { return current() != nullptr ? listing_text(*current()) : std::string(); });
    }
    place(ui::button_width("Export changes" TK_ELLIPSIS));
    if (ui::button("Export changes" TK_ELLIPSIS, 0, nullptr, "Write the byte changes against the disc's file as a .txt")) {
        export_text(ctx, "the byte changes", s->file.substr(0, s->file.size() - 4) + "_byte_changes.txt",
                    [this]() { return current() != nullptr ? changes_text(*current()) : std::string(); });
    }
    /* the state of the bytes shown */
    ImGui::Dummy(ImVec2(1, ui::px(1)));
    if (!view_built) {
        ui::status(ui::Status::Error, "The text does not build");
        ImGui::SameLine(0, ui::px(8));
        ui::text_dim("These are the disc's bytes, not linked to the lines.");
    } else if (bdiff.bytes > 0) {
        std::string t = ui::thousands((unsigned long long)bdiff.bytes) + (bdiff.bytes == 1 ? " byte differs" : " bytes differ") + " from the disc's file";

        ui::status(ui::Status::Changed, t.c_str());
    } else {
        ui::status(ui::Status::Ok, "The same bytes as the disc's file.");
    }
    draw_legend();
}

void ScriptsTab::draw_legend()
{
    const BytePal bp = byte_pal();
    struct Item {
        ImU32 bg, tx;
        const char* name;
        const char* tip;
    };
    const Item items[] = {
        { bp.header_a, bp.tx, "Header field", "The header (0x000-0x12F): mission settings, bases, reward cards, briefing, placements, entry points" },
        { bp.kind, bp.tx, "Kind", "Byte +0 of a slot: 00 command, 4C marker, FF section end" },
        { bp.opcode, bp.tx, "Opcode", "Byte +1 of a command: which command it is" },
        { bp.arg_a, bp.tx, "Argument", "A value the command reads (16-bit values: high byte first)" },
        { 0, bp.unused, "Not read", "Bytes the game ignores (the original files carry leftovers there)" },
        { 0, bp.empty, "Empty slot", "A slot of 16 zero bytes" },
        { bp.unknown, bp.tx, "Unknown", "A record that is no known command" },
        { 0, bp.changed, "Changed", "Differs from the disc's file (underlined)" },
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* mono = ui::font(ui::Font::MonoCaption);
    ui::FontScope cap(ui::Font::Caption);
    const float h = ImGui::GetTextLineHeight() + ui::px(2);
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float w = std::round(mono->CalcTextSizeA(mono->FontSize, FLT_MAX, 0, "00").x + ui::px(6));

    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        const float need = w + ui::px(5) + ImGui::CalcTextSize(items[i].name).x;

        /* wraps like the toolbar */
        if (i > 0 && ImGui::GetItemRectMax().x + ui::px(14) + need < right) {
            ImGui::SameLine(0, ui::px(14));
        }
        ImVec2 p = ImGui::GetCursorScreenPos();

        if (items[i].bg != 0) {
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), items[i].bg, ui::px(2));
        }
        dl->AddText(mono, mono->FontSize, ImVec2(std::round(p.x + ui::px(3)), std::round(p.y + (h - mono->FontSize) * 0.5f)), items[i].tx, "1B");
        if (items[i].tx == bp.changed) {
            float y = std::floor(p.y + h - 1.0f) + 0.5f;

            dl->AddLine(ImVec2(p.x + ui::px(2), y), ImVec2(p.x + w - ui::px(2), y), bp.changed, 1.0f);
        }
        ImGui::BeginGroup();
        ImGui::Dummy(ImVec2(w, h));
        ImGui::SameLine(0, ui::px(5));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round((h - ImGui::GetTextLineHeight()) * 0.5f));
        ui::text_dim("%s", items[i].name);
        ImGui::EndGroup();
        ui::tooltip(items[i].tip);
    }
    ImGui::SameLine(0, ui::px(14));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round((h - ImGui::GetTextLineHeight()) * 0.5f));
    ui::icon(ui::Icon::Info, ui::pal().dim);
    ui::tooltip("One row = 16 bytes; from 0x130 on, every row is one command slot (slot N at 0x130 + N * 0x10). Lines between rows mark where a command "
                "starts. Hover a byte for its meaning; click it to select its line in the text; Shift+click selects a range. The numbers are those a hex "
                "editor shows: hexadecimal, 0-based.");
    ImGui::Dummy(ImVec2(1, ui::px(2)));
}

void ScriptsTab::draw_bytes(Context& ctx, float width, float height)
{
    Script* s = current();

    if (s == nullptr || !bmap || view.size() != FKS_LSC_SIZE) {
        return;
    }
    const float top_y = ImGui::GetCursorScreenPos().y;
    const BytePal bp = byte_pal();
    ui::FontScope mono_font(ui::Font::Mono);

    /* the selection follows the text's selected line */
    if (synced_sel != s->sel) {
        synced_sel = s->sel;
        select_bytes_of_line(s->sel, true);
    }
    const float cw = ImGui::CalcTextSize("0").x;
    const float rh = std::round(ImGui::GetTextLineHeightWithSpacing() + ui::px(3));
    const float x_off = ui::px(8);
    const float x_hex = x_off + cw * 10.0f;
    const float cell = cw * 3.0f;
    const float x_asc = x_hex + cell * 16.0f + cw;
    const float x_dec = x_asc + cw * 17.0f + cw;
    const float content_w = x_dec + cw * 90.0f;
    const float pad_y = std::round((rh - ImGui::GetTextLineHeight()) * 0.5f);
    ImDrawList* dl = nullptr;

    /* column header (as a hex editor: "Offset(h) 00 01 ...") */
    {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* d = ImGui::GetWindowDrawList();
        char b[8];
        float vis_w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
        const float hh = ImGui::GetTextLineHeight() + ui::px(6);

        d->PushClipRect(p, ImVec2(p.x + vis_w, p.y + hh), true);
        p.x += 1.0f - bytes_scroll_x; /* line up with the rows inside the well */
        d->AddText(ImVec2(p.x + x_off, p.y), bp.offset, "Offset(h)");
        for (int k = 0; k < 16; k++) {
            std::snprintf(b, sizeof(b), "%02X", k);
            d->AddText(ImVec2(p.x + x_hex + cell * (float)k, p.y), bp.offset, b);
        }
        d->AddText(ImVec2(p.x + x_asc, p.y), bp.offset, "ASCII");
        d->AddText(ImVec2(p.x + x_dec, p.y), bp.offset, "Decoded");
        d->PopClipRect();
        ImGui::Dummy(ImVec2(std::min(content_w, vis_w), hh - ImGui::GetStyle().ItemSpacing.y));
    }
    if (ui::begin_well("##bytes", ImVec2(width, std::max(80.0f, height - (ImGui::GetCursorScreenPos().y - top_y))), ImGuiWindowFlags_HorizontalScrollbar)) {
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
                const float ty = p.y + pad_y;
                char b[32];

                ImGui::SetCursorScreenPos(p);
                ImGui::Dummy(ImVec2(content_w, rh));
                /* slot boundaries: a line over every row where a record starts; stronger at the header's end */
                if (row >= FKS_CMD_BASE) {
                    const FksUnit& u0 = bmap->unit[bmap->of[row]];
                    bool starts = u0.slot == (int)((row - FKS_CMD_BASE) / 16);

                    if (starts) {
                        float ly = std::floor(p.y) + 0.5f;

                        dl->AddLine(ImVec2(p.x + x_hex - cw * 0.5f, ly), ImVec2(p.x + x_asc - cw * 0.5f, ly), row == FKS_CMD_BASE ? bp.header_end : bp.slot_line);
                    }
                }
                std::snprintf(b, sizeof(b), "%08llX", (unsigned long long)(row + (iso_offsets && s->iso_off >= 0 ? s->iso_off : 0)));
                dl->AddText(ImVec2(p.x + x_off, ty), bp.offset, b);
                for (int k = 0; k < 16; k++) {
                    const unsigned o = row + (unsigned)k;
                    const FksUnit& u = bmap->unit[bmap->of[o]];
                    ImVec2 c0(p.x + x_hex + cell * (float)k - cw * 0.5f, p.y + 1.0f);
                    ImVec2 c1(c0.x + cell, p.y + rh - 1.0f);
                    ImU32 bg = 0, tx = bp.tx;

                    switch (u.role) {
                    case FKS_BYTE_HEADER:
                        bg = (u.part & 1) ? bp.header_b : bp.header_a;
                        break;
                    case FKS_BYTE_KIND:
                        bg = bp.kind;
                        break;
                    case FKS_BYTE_OPCODE:
                        bg = view[(size_t)u.start - 1] == 0 ? bp.opcode : bp.kind; /* a marker's or section end's second byte: part of the kind */
                        break;
                    case FKS_BYTE_ARG:
                        bg = (u.part & 1) ? bp.arg_b : bp.arg_a;
                        break;
                    case FKS_BYTE_UNUSED:
                        tx = bp.unused;
                        break;
                    case FKS_BYTE_EMPTY:
                        tx = bp.empty;
                        break;
                    default:
                        bg = bp.unknown;
                        break;
                    }
                    /* a field spanning several cells is one block: a gap only where a field starts or ends */
                    if (bg != 0) {
                        float l = o == u.start ? 1.5f : 0.0f, rr = o + 1 == (unsigned)u.start + u.len ? 1.5f : 0.0f;

                        dl->AddRectFilled(ImVec2(c0.x + l, c0.y), ImVec2(c1.x - rr, c1.y), bg);
                    }
                    bool changed = view_built && s->orig.size() == FKS_LSC_SIZE && s->orig[o] != view[o];

                    if (changed) {
                        float uy = std::floor(c1.y - 1.0f) + 0.5f;

                        tx = bp.changed;
                        dl->AddLine(ImVec2(c0.x + 3.0f, uy), ImVec2(c1.x - 3.0f, uy), bp.changed, 1.0f);
                    }
                    const uint8_t hit = find_open && find_hits_pane == 1 && byte_hit.size() == FKS_LSC_SIZE ? byte_hit[o] : 0;

                    if (hit != 0) {
                        dl->AddRectFilled(c0, c1, hit == 2 ? bp.hit_cur : bp.hit);
                        if (hit == 2) {
                            dl->AddRect(ImVec2(std::floor(c0.x) + 0.5f, std::floor(c0.y) + 0.5f), ImVec2(std::floor(c1.x) - 0.5f, std::floor(c1.y) - 0.5f), bp.sel_line);
                        }
                    }
                    if ((int)o >= sel_a && (int)o <= sel_b) {
                        dl->AddRectFilled(c0, c1, bp.sel);
                    }
                    std::snprintf(b, sizeof(b), "%02X", view[o]);
                    dl->AddText(ImVec2(c0.x + cw * 0.5f, ty), tx, b);
                    /* ASCII */
                    char ch[2] = { (char)(view[o] >= 0x20 && view[o] < 0x7F ? view[o] : '.'), 0 };
                    ImVec2 a0(p.x + x_asc + cw * (float)k, p.y + 1.0f);

                    if (hit != 0) {
                        dl->AddRectFilled(a0, ImVec2(a0.x + cw, p.y + rh - 1.0f), hit == 2 ? bp.hit_cur : bp.hit);
                    }
                    if ((int)o >= sel_a && (int)o <= sel_b) {
                        dl->AddRectFilled(a0, ImVec2(a0.x + cw, p.y + rh - 1.0f), bp.sel);
                    }
                    dl->AddText(ImVec2(a0.x, ty), changed ? bp.changed : (u.role == FKS_BYTE_EMPTY || u.role == FKS_BYTE_UNUSED ? bp.unused : bp.decoded_dim), ch);
                    if (hovered_win && mouse.y >= p.y && mouse.y < p.y + rh && ((mouse.x >= c0.x && mouse.x < c1.x) || (mouse.x >= a0.x && mouse.x < a0.x + cw))) {
                        hot = (int)o;
                    }
                }
                /* the selection's outline */
                if (sel_a >= 0 && (int)row <= sel_b && (int)row + 15 >= sel_a) {
                    int a = std::max(sel_a, (int)row) - (int)row, e = std::min(sel_b, (int)row + 15) - (int)row;

                    dl->AddRect(ImVec2(std::floor(p.x + x_hex + cell * (float)a - cw * 0.5f) + 0.5f, std::floor(p.y + 1.0f) + 0.5f),
                                ImVec2(std::floor(p.x + x_hex + cell * (float)(e + 1) - cw * 0.5f) - 0.5f, std::floor(p.y + rh - 1.0f) - 0.5f), bp.sel_line);
                }
                /* decoded column */
                {
                    FksBuf t = {};
                    ImU32 col = bp.decoded;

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
                        col = bp.decoded_dim;
                    } else {
                        int slot = (int)((row - FKS_CMD_BASE) / 16);

                        fks_buf_printf(&t, "%4d  ", slot);
                        fks_slot_text(view.data(), bmap.get(), slot, &t);
                        if (bmap->unit[bmap->of[row]].role == FKS_BYTE_EMPTY) {
                            col = bp.empty;
                        }
                    }
                    if (t.p != nullptr) {
                        dl->AddText(ImVec2(p.x + x_dec, ty), col, t.p);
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
                ImVec2 c0(origin.x + x_hex + cell * (float)k - cw * 0.5f, origin.y + (float)r * rh + 1.0f);

                dl->AddRect(c0, ImVec2(c0.x + cell, c0.y + rh - 2.0f), ui::with_alpha(ui::pal().text, 0.55f));
            }
            if (hot != hover_off) {
                hover_off = hot;
                hover_tip = byte_tooltip(hot);
            }
            {
                ui::FontScope body(ui::Font::Body);

                ImGui::SetTooltip("%s", hover_tip.c_str());
            }
            if (ImGui::IsMouseClicked(0)) {
                click_byte(ctx, hot, ImGui::GetIO().KeyShift);
            }
        }
        bytes_scroll_x = ImGui::GetScrollX();
    }
    ui::end_well();
}

void ScriptsTab::draw_bytediff_popup(Context& ctx)
{
    Script* s = current();

    if (open_bytediff) {
        ImGui::OpenPopup("Changes as bytes");
        open_bytediff = false;
    }
    ImGui::SetNextWindowSize(ImVec2(std::min(ui::px(1100), ImGui::GetIO().DisplaySize.x * 0.92f), std::min(ui::px(520), ImGui::GetIO().DisplaySize.y * 0.8f)),
                             ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes as bytes", nullptr, ImGuiWindowFlags_None)) {
        return;
    }
    if (s != nullptr) {
        if (!view_built) {
            ui::status(ui::Status::Error, "The text has errors: there is no build to compare.");
        } else {
            ui::rich("`" + s->file + "`: " + ui::thousands((unsigned long long)bdiff.bytes) + (bdiff.bytes == 1 ? " byte differs" : " bytes differ") +
                         " from the disc's file, in " + plural(bdiff.n, "row", "rows") + ". Offsets in hex, 0-based, as in a hex editor.",
                     0);
            if (bdiff.moved_count > 0) {
                char b[200];

                if (bdiff.moved_by != 0) {
                    std::snprintf(b, sizeof(b), "%d %s moved to another slot (lines inserted or deleted): the original slots %d-%d are now %+d further on.",
                                  bdiff.moved_count, bdiff.moved_count == 1 ? "command" : "commands", bdiff.moved_from, bdiff.moved_to, bdiff.moved_by);
                } else {
                    std::snprintf(b, sizeof(b), "%d %s moved to another slot (lines inserted or deleted).", bdiff.moved_count,
                                  bdiff.moved_count == 1 ? "command" : "commands");
                }
                ui::text_dim("%s", b);
            }
        }
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        if (ui::begin_well("##bdwell", ImVec2(0, -(ImGui::GetFrameHeightWithSpacing() + ui::px(6))))) {
            if (ui::begin_table("##bdtbl", 5, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable, ImVec2(0, -1))) {
                static const char* const heads[] = { "File offset", "Disc offset", "Old", "New", "Meaning" };

                ImGui::TableSetupColumn("File offset", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(110)));
                ImGui::TableSetupColumn("Disc offset", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(170)));
                ImGui::TableSetupColumn("Old", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(150)));
                ImGui::TableSetupColumn("New", ImGuiTableColumnFlags_WidthFixed, std::round(ui::px(150)));
                ImGui::TableSetupColumn("Meaning");
                ui::table_headers(heads, 5);
                const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);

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
                    if (ui::selectable_row("##bd", false)) {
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
                    ImGui::PushFont(ui::font(ui::Font::Mono));
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                    ImGui::TextUnformatted(a);
                    ImGui::TableNextColumn();
                    if (s->iso_off >= 0) {
                        if (c.len == 1) {
                            std::snprintf(b, sizeof(b), "0x%08llX", (unsigned long long)(s->iso_off + c.off));
                        } else {
                            std::snprintf(b, sizeof(b), "0x%08llX-%08llX", (unsigned long long)(s->iso_off + c.off), (unsigned long long)(s->iso_off + c.off + c.len - 1));
                        }
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ImGui::TextUnformatted(b);
                    }
                    ImGui::TableNextColumn();
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                    ui::text_fit(oldh);
                    ImGui::TableNextColumn();
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                    ui::text_fit(newh, 0, ui::pal().change);
                    ImGui::PopFont();
                    ImGui::TableNextColumn();
                    std::string m = c.whole ? std::string(c.what) + ": " + c.old_v + "  ->  " + c.new_v : std::string(c.what) + ": " + c.old_v + " -> " + c.new_v;

                    if (c.slot >= 0 && c.was_slot >= 0 && c.was_slot != c.slot) {
                        m += " (the command of the original slot " + std::to_string(c.was_slot) + ")";
                    } else if (c.whole && c.was_slot < 0) {
                        m += " (new)";
                    }
                    ui::text_fit(m, 0, 0, false);
                    ui::tooltip(m.c_str());
                    ImGui::PopID();
                }
                ui::end_table();
            }
        }
        ui::end_well();
    }
    ImGui::Dummy(ImVec2(1, ui::px(4)));
    if (ui::button("Copy as text", 0, nullptr, "The change listing on the clipboard")) {
        if (s != nullptr) {
            copy_text(ctx, "the byte changes", changes_text(*s));
        }
    }
    ImGui::SameLine();
    if (ui::button("Export" TK_ELLIPSIS, 0, nullptr, "Write the byte changes against the disc's file as a .txt")) {
        if (s != nullptr) {
            export_text(ctx, "the byte changes", s->file.substr(0, s->file.size() - 4) + "_byte_changes.txt", [this]() { return current() != nullptr ? changes_text(*current()) : std::string(); });
        }
    }
    ImGui::SameLine();
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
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
    auto check_w = [](const char* label) { return ImGui::CalcTextSize(label).x + ui::px(22); };
    auto seg_w = [](const char* const* l, int n) {
        ImFont* bf = ui::font(ui::Font::BodyBold);
        float w = 0;

        for (int i = 0; i < n; i++) {
            w += std::round(bf->CalcTextSizeA(bf->FontSize, FLT_MAX, 0, l[i]).x + ui::px(22));
        }
        return w;
    };
    auto caption = [](const char* t) {
        ui::FontScope cap(ui::Font::Caption);

        ImGui::AlignTextToFramePadding();
        ui::text_dim("%s", t);
    };
    const float input_w = std::round(ui::px(240));

    update_hits();
    ImGui::BeginGroup();
    place(input_w);
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    const bool hex = pane == 1 && find_mode == FIND_BYTES_HEX;
    const char* hint = hex ? "Bytes, e.g. 1B 11 ??" : pane == 0 ? "Find in this script" : "Find in the bytes";

    ui::input_filter("##findq", hint, find_q, sizeof(find_q), input_w, true);
    find_input_active = ImGui::IsItemActive();
    find_input_id = ImGui::GetItemID();
    /* Enter validates the field (it lets go of the keyboard): the next match, and the field takes the keyboard again */
    if (ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        find_step(ctx, ImGui::GetIO().KeyShift ? -1 : 1);
        find_focus = true; /* keep typing */
    }
    ui::tooltip(hex ? "Byte values as a hex editor searches them; ?? stands for any byte. Enter: next, Shift+Enter: previous"
                    : "Enter: next, Shift+Enter: previous, Esc: close");
    place(ui::button_width("Previous", ui::Button_Small) + ui::button_width("Next", ui::Button_Small) + ui::px(4));
    if (ui::button("Previous", ui::Button_Small, nullptr, "Previous match (Shift+Enter, Shift+F3)")) {
        find_step(ctx, -1);
    }
    ImGui::SameLine(0, ui::px(4));
    if (ui::button("Next", ui::Button_Small, nullptr, "Next match (Enter, F3)")) {
        find_step(ctx, 1);
    }
    std::string counter = find_counter(hit_cur, hits.size(), find_error, find_q);

    place(std::max(ui::px(70), ImGui::CalcTextSize(counter.c_str()).x));
    ImGui::AlignTextToFramePadding();
    if (!find_error.empty()) {
        ui::text_colored(ui::pal().err, "%s", counter.c_str());
    } else if (counter.empty()) {
        ImGui::Dummy(ImVec2(ui::px(70), 1));
    } else {
        ui::text_dim("%s", counter.c_str());
    }
    if (!hex) {
        place(check_w("Match case"));
        ui::checkbox("Match case", &find_case);
        place(check_w("Whole word"));
        ui::checkbox("Whole word", &find_word);
    }
    if (view_mode == VIEW_BOTH) {
        static const char* const panes[] = { "Text", "Bytes" };

        place(ImGui::CalcTextSize("In").x + ui::px(6) + seg_w(panes, 2));
        caption("In");
        ImGui::SameLine(0, ui::px(6));
        ui::segmented("##fpane", &find_pane, panes, 2);
        ui::tooltip("Find searches the pane you used last; pick it here");
    }
    if (pane == 1) {
        static const char* const modes[] = { "Text", "Hex" };

        place(ImGui::CalcTextSize("Bytes as").x + ui::px(6) + seg_w(modes, 2));
        caption("Bytes as");
        ImGui::SameLine(0, ui::px(6));
        ui::segmented("##fmode", &find_mode, modes, 2);
        ui::tooltip("Text: the Decoded column, the meaning of every header field and argument (\"Monster Reborn\") and the ASCII column.\nHex: byte values as a "
                    "hex editor searches them, \"1B 11 11\" (spaces optional), ?? for any byte; matches may run across rows.");
    }
    if (pane == 0) {
        place(check_w("Replace"));
        ui::checkbox("Replace", &replace_open, "Replace matches (Ctrl+H)");
    }
    place(check_w("All scripts"));
    ui::checkbox("All scripts", &find_all, "List the matches in all 56 scripts; a click opens the script at the match");
    place(ImGui::CalcTextSize("Go to").x + ui::px(6) + ui::px(150) + ImGui::GetFrameHeight() + ui::px(8));
    caption("Go to");
    ImGui::SameLine(0, ui::px(6));
    ImGui::SetNextItemWidth(std::round(ui::px(150)));
    if (goto_focus) {
        ImGui::SetKeyboardFocusHere();
        goto_focus = false;
    }
    if (ImGui::InputTextWithHint("##goto", pane == 0 ? ":line or hex offset" : iso_offsets && s->iso_off >= 0 ? "Disc offset (hex)" : "File offset (hex)", goto_q,
                                 sizeof(goto_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
        goto_offset(ctx, goto_q);
        goto_focus = goto_bad;
    }
    goto_input_active = ImGui::IsItemActive();
    goto_input_id = ImGui::GetItemID();
    {
        char tip[200];

        std::snprintf(tip, sizeof(tip), "Ctrl+G: go to a line (\":12\" or \"line 12\"; in the text Ctrl+G starts with ':'), or to an offset in hex (0x optional), %s",
                      iso_offsets ? "in the disc image" : "in the file");
        ui::tooltip(tip);
    }
    ImGui::SameLine(0, ui::px(8));
    if (ui::icon_button("##findclose", ui::Icon::Close, "Close (Esc)")) {
        find_open = false;
    }
    replace_input_active = false;
    if (replace_open && pane == 0) {
        ImGui::SetNextItemWidth(input_w);
        if (replace_focus) {
            ImGui::SetKeyboardFocusHere();
            replace_focus = false;
        }
        if (ImGui::InputTextWithHint("##replq", "Replace with", replace_q, sizeof(replace_q), ImGuiInputTextFlags_EnterReturnsTrue)) {
            replace_one(ctx);
            replace_focus = true;
        }
        replace_input_active = ImGui::IsItemActive();
        ui::tooltip("Enter: replace the selected match, then go to the next one");
        ImGui::SameLine();
        if (ui::button("Replace##one", ui::Button_Small, nullptr, "Replace the selected match and go to the next one")) {
            replace_one(ctx);
        }
        ImGui::SameLine(0, ui::px(4));
        if (ui::button("Replace all", ui::Button_Small, nullptr, "Replace every match in this script (one Undo step)")) {
            replace_all(ctx);
        }
        if (!replace_note.empty()) {
            ImGui::SameLine(0, ui::px(10));
            ImGui::AlignTextToFramePadding();
            ui::status(ui::Status::Ok, replace_note.c_str());
        }
    }
    if (!find_note.empty() || !goto_note.empty()) {
        if (!find_note.empty()) {
            ui::status(ui::Status::Info, find_note.c_str());
            if (!goto_note.empty()) {
                ImGui::SameLine(0, ui::px(24));
            }
        }
        if (!goto_note.empty()) {
            ui::status(goto_bad ? ui::Status::Error : ui::Status::Info, goto_note.c_str());
        }
    }
    if (find_all) {
        update_all_hits(ctx);
        std::string t = ui::thousands(all_hits.size()) + (all_hits.size() == 1 ? " match" : " matches") + " in all scripts" + (all_truncated ? " (the first 2,000)" : "");

        ui::text_dim("%s", t.c_str());
        if (ui::begin_well("##allhits", ImVec2(0, std::round(ui::px(130))), ImGuiWindowFlags_HorizontalScrollbar)) {
            ui::FontScope mono(ui::Font::Mono);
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
        }
        ui::end_well();
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, ui::px(2)));
}

void ScriptsTab::draw_panel(Context& ctx)
{
    ctxp = &ctx;
    load_autocomplete(ctx);
    if ((int)ui::theme() != theme_seen) { /* the colours of the lines are rebuilt for the new theme */
        theme_seen = (int)ui::theme();
        label_version++;
    }
    if (dirty && ImGui::GetTime() - dirty_t > 0.25) {
        flush(ctx); /* the check runs once the typing pauses */
    }
    if (!plain) {
        ui::empty_state("Mission scripts need a plain disc image", "This image is compressed. Open the `.iso` or `.gcm` image to read and edit the scripts.");
        return;
    }
    if (scripts.empty()) {
        ui::empty_state("No mission scripts on this disc", "The Scripts tab lists the 56 `.lsc` files of the disc's top folder; this disc has none.");
        return;
    }
    if (!list_loaded) {
        float w = (float)std::atof(ctx.setting("scripts_list_w", "360").c_str());

        list_css = w >= 200.0f && w <= 1200.0f ? w : 360.0f;
        list_loaded = true;
    }
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = std::round(ui::px(12));
    const float split_w = std::round(ui::px(8));
    const float right_w = std::round(std::max(ui::px(232), std::min(ui::px(300), avail.x * 0.17f)));
    const float k = ui::px(100.0f) / 100.0f;
    const float max_list = std::max(ui::px(220), avail.x - right_w - gap - split_w - ui::px(480));
    float lw = std::round(std::max(ui::px(220), std::min(max_list, list_css * k)));

    ImGui::BeginChild("##slist", ImVec2(lw, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_list(ctx);
    ImGui::EndChild();
    ImGui::SameLine(0, 1.0f);
    {
        float w = lw;

        if (ui::splitter("##listsplit", &w, ui::px(220), max_list, avail.y)) {
            list_css = w / k;
        }
        if (ImGui::IsItemActive()) {
            list_dragging = true;
        } else if (list_dragging) {
            list_dragging = false;
            ctx.set_setting("scripts_list_w", std::to_string((int)std::lround(list_css)));
        }
    }
    ImGui::SameLine(0, ui::px(4));
    const float mid_w = std::max(ui::px(200), avail.x - lw - 1.0f - split_w - ui::px(4) - gap - right_w);
    Script* s = current();

    ImGui::BeginChild("##smid", ImVec2(mid_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (s != nullptr) {
        const float h = ImGui::GetContentRegionAvail().y;
        const float ch = check_h > 0 ? check_h : ui::px(110);
        const float eh = std::max(ui::px(160), h - ch - gap);
        const float y0 = ImGui::GetCursorPosY();

        draw_editor_frame(ctx, eh);
        ImGui::SetCursorPosY(y0 + eh + gap);
        draw_check(ctx, h);
    } else {
        ui::empty_state("No script selected", "Pick a mission script in the list on the left.");
    }
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##sright", ImVec2(right_w, avail.y), ImGuiChildFlags_NavFlattened);
    if (s != nullptr) {
        draw_selected(ctx);
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        draw_changes(ctx);
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        draw_names(ctx);
    }
    ImGui::EndChild();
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
    route_mouse.step();
    /* the new monsters a script may name (the New monsters tab's fixed ids): names, completion and the checker */
    if (names != nullptr) {
        std::vector<std::pair<std::string, std::string>> nv;
        if (Tab* t = ctx.find_tab("monsters")) {
            t->link_values(ctx, "new_monsters", nv);
        }
        std::string sig;
        for (const auto& kv : nv) {
            sig += kv.first + "=" + kv.second + ";";
        }
        if (sig != newmon_sig) {
            std::vector<int> ids;
            std::vector<const char*> nms;
            for (const auto& kv : nv) {
                ids.push_back(std::atoi(kv.first.c_str()));
                nms.push_back(kv.second.c_str());
            }
            fks_names_set_new_monsters(names, ids.data(), nms.data(), (int)ids.size());
            newmon_sig = sig;
            refresh(ctx, false);
        }
        /* the New arenas tab's arena view: engagements may name the mod's own arenas and those of the mods it requires */
        if (Tab* t = ctx.find_tab("arenas")) {
            std::vector<std::pair<std::string, std::string>> av;
            t->link_values(ctx, "arena_version", av);
            if (!av.empty() && av[0].first != arena_sig) {
                arena_sig = av[0].first;
                av.clear();
                t->link_values(ctx, "arena_view", av);
                std::vector<unsigned char> ok(256, 0);
                std::vector<std::string> why(256);
                std::vector<const char*> wp(256, "");
                for (const auto& kv : av) {
                    int id = std::atoi(kv.first.c_str());
                    size_t a = kv.second.find('|'), b = a == std::string::npos ? a : kv.second.find('|', a + 1);
                    if (id >= 0 && id < 256 && b != std::string::npos) {
                        ok[(size_t)id] = kv.second[0] == '1';
                        why[(size_t)id] = kv.second.substr(b + 1);
                    }
                }
                for (int i = 0; i < 256; i++) {
                    wp[(size_t)i] = why[(size_t)i].c_str();
                }
                fks_names_set_arenas(names, ok.data(), wp.data());
                refresh(ctx, false);
            }
        }
    }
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
        if (e.type == 2) {
            editor.reveal(p); /* the column too: the editor may be narrower than the line */
        }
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
        editor.reveal(e.a);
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
    if (verb == "expectclass") { /* <n>:<text of a run>:<class>: the run's syntax class, colour and weight (sted::Cls) */
        size_t c1 = arg.find(':'), c2 = arg.rfind(':');
        int n = std::atoi(arg.c_str());

        if (c1 == std::string::npos || c2 == c1 || n < 1 || n > (int)s.lines.size()) {
            ctx.test_fail("scripts.expectclass: bad argument " + arg);
            return true;
        }
        Line& l = s.lines[(size_t)n - 1];
        std::string found;

        recolor(l);
        std::string err = sted::check_class(l, unescape(arg.substr(c1 + 1, c2 - c1 - 1)), arg.substr(c2 + 1), &found);

        if (!err.empty()) {
            ctx.test_fail("scripts.expectclass:" + arg + " but " + err);
        } else {
            ctx.log(Level::Info, "Scripts test: line %d \"%s\" is %s", n, arg.substr(c1 + 1, c2 - c1 - 1).c_str(), found.c_str());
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

    if (verb == "openmission") { /* <mod folder>: its new missions */
        open_mission_folder(ctx, arg);
        return true;
    }
    if (verb == "newmission") { /* yugi | seto | joey (or 0, 1, 2) */
        int st = arg == "seto" || arg == "kaiba" || arg == "1" ? 1 : arg == "joey" || arg == "2" ? 2 : 0;

        if (create_new_mission(ctx, st) == nullptr) {
            ctx.test_fail("scripts.newmission: refused");
        }
        return true;
    }
    if (verb == "nmsetbad") { /* nmsetbad:<member>=<value>: the value must be refused */
        size_t eq = arg.find('=');
        std::string why;
        if (s == nullptr || !s->nm || eq == std::string::npos) {
            ctx.test_fail("scripts.nmsetbad: select a new mission, <key>=<value>");
        } else if (nm_set_member(*s->nm, arg.substr(0, eq), arg.substr(eq + 1), why)) {
            ctx.test_fail("scripts.nmsetbad: " + arg + " was taken");
        }
        return true;
    }
    if (verb == "nmset" || verb == "nmline") { /* nmset:<member>=<value>; nmline:<id>=<text> (\n a line break; empty: remove) */
        size_t eq = arg.find('=');

        if (s == nullptr || !s->nm || eq == std::string::npos) {
            ctx.test_fail("scripts." + verb + ": select a new mission, <key>=<value>");
            return true;
        }
        std::string k = arg.substr(0, eq), v = arg.substr(eq + 1), why;

        for (size_t at; (at = v.find("\\n")) != std::string::npos;) {
            v.replace(at, 2, "\n");
        }
        if (verb == "nmset") {
            if (!nm_set_member(*s->nm, k, v, why)) {
                ctx.test_fail("scripts.nmset: " + k + ": " + why);
            }
        } else {
            int id = (int)std::strtol(k.c_str(), nullptr, 0);

            if (id < FKS_MOD_MSG_FIRST || id > FKS_MOD_MSG_LAST) {
                ctx.test_fail("scripts.nmline: ids 0x4000 to 0x7FFF");
            } else if (v.empty()) {
                s->nm->lines.erase(id);
            } else {
                s->nm->lines[id] = v;
            }
        }
        nm_changed(*s);
        flush(ctx);
        return true;
    }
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
    if (verb == "view") { /* text | bytes | both | map */
        view_mode = arg == "bytes" ? VIEW_BYTES : arg == "both" ? VIEW_BOTH : arg == "map" ? VIEW_MAP : arg == "mission" && s->nm ? VIEW_ENTRY : VIEW_TEXT;
        if (view_mode == VIEW_MAP) {
            flush(ctx);
        }
        return true;
    }
    /* ---- the Map view ---- */
    if (verb == "mapdrop") { /* <placement>,<x>,<z>: a drop on the map at that world point (into a base when it is inside one) */
        int i = 0, x = 0, z = 0;
        std::string note;

        if (std::sscanf(arg.c_str(), "%d,%d,%d", &i, &x, &z) != 3) {
            ctx.test_fail("scripts.mapdrop: <placement>,<x>,<z>");
            return true;
        }
        PlaceOut out;

        place_view.drop_place(s->lines, stage_of(ctx, s->stage, note), i, (float)x, (float)z, out);
        apply_place(ctx, out);
        return true;
    }
    if (verb == "mapnode") { /* <base>,owner|kind|attitude|value,<value> */
        int b = 0, v = 0;
        char key[16] = "";

        if (std::sscanf(arg.c_str(), "%d,%15[a-z],%i", &b, key, &v) != 3) {
            ctx.test_fail("scripts.mapnode: <base>,owner|kind,<value>");
            return true;
        }
        PlaceOut out;

        place_view.set_node(s->lines, b, key, v, out);
        apply_place(ctx, out);
        return true;
    }
    if (verb == "mapbases") { /* logs the stage's base slots */
        std::string note;
        const FkmStage* st = stage_of(ctx, s->stage, note);

        for (int b = 0; st != nullptr && st->has_bases && b < FKM_BASES; b++) {
            ctx.log(Level::Info, "Scripts test: stage %d base %d at x %.0f, z %.0f, type %d, radius %d", s->stage, b, st->base[b].x, st->base[b].z,
                    st->base[b].type, st->base[b].radius);
        }
        return true;
    }
    if (verb == "mapselect") { /* place:<n> | base:<n> */
        int n = 0;

        if (std::sscanf(arg.c_str(), "place:%d", &n) == 1) {
            place_view.select_place(n);
        } else if (std::sscanf(arg.c_str(), "base:%d", &n) == 1) {
            place_view.select_base(n);
        }
        return true;
    }
    if (verb == "mapzoom") { /* <pixels per unit>[,<x>,<z>]; 0 fits the map */
        float k = 0, x = 0, z = 0;
        int got = std::sscanf(arg.c_str(), "%f,%f,%f", &k, &x, &z);

        place_view.view_state().zoom = k;
        if (got == 3) {
            mapview::center_on(place_view.view_state(), x, z);
        }
        return true;
    }
    if (verb == "expectplace") { /* <placement>,base:<b> | <placement>,map:<x>:<z> */
        PlaceRow pr[FKS_PLACE_COUNT];
        NodeRow nr[FKS_NODE_COUNT];
        int i = 0, b = 0, x = 0, z = 0;

        PlacementView::parse(s->lines, pr, nr);
        if (std::sscanf(arg.c_str(), "%d,base:%d", &i, &b) == 2) {
            if (i < 0 || i >= FKS_PLACE_COUNT || pr[i].mode != 0 || pr[i].base != b) {
                ctx.test_fail("scripts.expectplace: placement " + std::to_string(i) + " is not in base " + std::to_string(b));
            }
        } else if (std::sscanf(arg.c_str(), "%d,map:%d:%d", &i, &x, &z) == 3) {
            if (i < 0 || i >= FKS_PLACE_COUNT || pr[i].mode != 1 || pr[i].x != x || pr[i].z != z) {
                ctx.test_fail("scripts.expectplace: placement " + std::to_string(i) + " is not at x " + std::to_string(x) + ", z " + std::to_string(z));
            }
        } else {
            ctx.test_fail("scripts.expectplace: <placement>,base:<b> or <placement>,map:<x>:<z>");
        }
        return true;
    }
    /* ---- the Map view's Enemy routes mode ---- */
    if (verb == "mapmode") { /* units | routes */
        map_mode = arg == "routes" ? 1 : 0;
        return true;
    }
    if (verb.size() > 2 && verb.compare(0, 2, "rt") == 0) {
        return route_test_action(ctx, *s, verb, arg);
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

/*
 * The Falsebound Kingdom Toolkit: the Text & Data tab. Edits the game's static tables (monsters, items, marshals, growth,
 * experience, affinity) and its 4,791 messages, all of which live in main.dol, through the engine fkd_core (data/fkd.h, DATA.md).
 * "Add to patch" puts the edited main.dol in the Patch tab's pending list (written in place into a patched image or an .fkp file);
 * the edits are exported and imported as a TOML file that people can read and share.
 *
 * Tables are grids: one row per monster (card, marshal...), one column per member, enums with their names, the names of rows from
 * the game's own text. A click on a cell edits it: Enter keeps the value, Up / Down / Tab keep it and move on, Esc cancels; a value
 * outside the member's range is refused with the reason. Edited cells are yellow; a right click reverts one. The Text view lists
 * every message with its text in the toolkit's notation (a line break is [100] in the list, [n] is any glyph, [[ a bracket).
 *
 * Undo keeps the whole edit state as an exported edits file (small: only the changes) before each change.
 */
#include "tk_tab.h"
#include "tk_options.h"
#include "tk_ui.h"
#include "tk_viewer.h"

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: the find bar's query set from outside */

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "fkd.h"
#include "fke.h" /* the Cut-scenes tab's tables: kept when that tab's main.dol is already in the pending list */
#include "fke_patch.h" /* the cut-scene area of the code patch "More cut-scene numbers" (the text stays below it) */
}

namespace tk {
namespace {

/* ---- helpers --------------------------------------------------------------------------------------------------------------- */

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();

    while (a < b && std::isspace((unsigned char)s[a])) {
        a++;
    }
    while (b > a && std::isspace((unsigned char)s[b - 1])) {
        b--;
    }
    return s.substr(a, b - a);
}

std::string folder_of(const std::string& p)
{
    size_t s = p.find_last_of("/\\");

    return s == std::string::npos ? std::string() : p.substr(0, s);
}

std::string buf_str(FkdBuf& b)
{
    std::string s = b.p != nullptr ? std::string(b.p, b.n) : std::string();

    fkd_buf_free(&b);
    return s;
}

/* one line for lists: the newline glyph as [100] */
std::string one_line(const std::string& s)
{
    std::string o;

    for (char c : s) {
        if (c == '\n') {
            o += "[100]";
        } else {
            o += c;
        }
    }
    return o;
}

/* 358720 -> "358,720" */
std::string thousands(uint64_t v)
{
    std::string s = std::to_string((unsigned long long)v), o;
    int k = 0;

    for (size_t i = s.size(); i-- > 0;) {
        o.insert(o.begin(), s[i]);
        if (++k % 3 == 0 && i > 0) {
            o.insert(o.begin(), ',');
        }
    }
    return o;
}

/* Tables whose rows are named by several ids (arena 3, placement 5): the id column shows "3.5" */
bool composite_ids(const FkdTable* t)
{
    return t->ndim >= 2 && (t->strides[0] != 0 || t->seg_addr != nullptr);
}

std::string id_text(const FkdTable* t, int row)
{
    int ids[3];

    fkd_row_ids(t, row, ids);
    std::string s = std::to_string(ids[0]);

    for (int k = 1; k < t->ndim; k++) {
        s += "." + std::to_string(ids[k]);
    }
    return s;
}

enum { FIND_NONE = -1 };

struct Hit {
    int row;   /* table row, or message id in the Text view */
    int field; /* field index, -1 = the row's name */
};

struct TableView {
    char filter[128] = "";
    bool edited_only = false;
    std::vector<bool> groups_on;
    int sel_row = -1, sel_field = -1;
    int scroll_row = -1;     /* scroll there on the next frame */
    int scroll_field = -1;   /* and horizontally to this column */
};

/* Units with new monsters (fkd.h "New monsters in the unit tables"): a mod-only entry of the pending list with one file */
#define DATA_UNITS_PATH "mod:units"
#define DATA_UNITS_FILE "data/mod_units.toml"

class DataTab : public Tab {
public:
    const char* id() const override { return "data"; }
    const char* title() const override { return "Text & Data"; }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void draw_panel(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void edit_menu(Context& ctx) override;
    void tools_menu(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    /* "monster:N", "marshal:N", "skill:N" (that table's row), "message:<id>" (the message): selected and scrolled to */
    bool navigate(Context& ctx, const std::string& target) override;
    /* patch freshness (tk_tab.h): main.dol follows every change of the tables and the text */
    bool patch_version(Context&, const std::string& disc_path, int record, uint64_t& version) override
    {
        if (record >= 0 || db == nullptr || (disc_display_name(disc_path, -1).rfind("Game code", 0) != 0 && disc_path != DATA_UNITS_PATH)) {
            return false;
        }
        version = gen;
        return true;
    }
    bool patch_rebuild(Context& ctx, const std::string&, int) override { return add_to_patch(ctx); }
    std::string patch_stale_note(Context&, const std::string&, int) override { return "Text & Data has newer edits"; }

private:
    FkdDb* db = nullptr;
    std::string open_error;
    int view = 0; /* 0..tables-1, tables = the Text view */
    std::vector<TableView> tviews;
    unsigned gen = 1;         /* bumped on every change */
    unsigned budget_gen = 0;
    FkdBudget budget{};
    int layout_choice = 0;    /* how Add to patch lays out the text: 0 automatic, 1 in order, 2 shared (fkd_build_layout) */
    int changes_n = 0;
    std::vector<std::string> undo_stack, redo_stack;
    std::string last_refusal;

    /* the cell being edited */
    int edit_row = -1, edit_field = -1;
    char edit_buf[1024] = "";
    bool edit_focus = false;
    std::string edit_err;
    int pending_move = 0; /* after a commit: 1 down, -1 up, 2 next column, -2 previous column */
    float picker_rgba[4] = { 0, 0, 0, 1 }; /* the colour picker of a colour cell */

    /* the Text view */
    char text_filter[160] = "";
    bool text_edited_only = false;
    int text_sel = -1;
    int text_scroll = -1;
    std::string text_buf; /* the editor's text (real line breaks) */
    bool text_wide = false;
    int text_buf_for = -1;
    std::string text_err;
    std::vector<std::string> text_cache; /* one line per message */
    unsigned text_cache_gen = 0;
    std::vector<int> text_rows;
    std::string text_rows_key;

    /* find (Ctrl+F) */
    bool find_open = false, find_focus = false, find_case = false, find_input_active = false;
    char find_q[160] = "";
    ImGuiID find_input_id = 0;
    std::vector<Hit> hits;
    int hit_cur = -1;
    std::string hits_key;
    std::string find_note;

    bool open_changes = false, close_changes = false;
    std::string import_report;

    int ntables() const { return fkd_table_count(); }
    bool text_view() const { return view == ntables(); }
    const FkdTable* table() const { return text_view() ? nullptr : fkd_table_at(view); }
    TableView& tv() { return tviews[(size_t)view]; }

    void changed(Context& ctx);
    void push_undo();
    void do_undo(Context& ctx, bool redo);
    void refresh_budget();
    std::string cell_text(const FkdTable* t, int row, const FkdField* f, bool for_list) const;
    bool parse_value(const FkdTable* t, int row, const FkdField* f, const std::string& in, int64_t& out, std::string& why) const;
    /* Whether a battle of the mod can use arena `id` (the New arenas tab's view: the mod's own arenas, those of the mods it requires). */
    bool mod_arena_usable(Context& ctx, int id, std::string& why) const
    {
        std::vector<std::pair<std::string, std::string>> v;
        if (Tab* t = ctx.find_tab("arenas")) {
            t->link_values(ctx, "arena_view", v);
        }
        for (const auto& kv : v) {
            if (std::atoi(kv.first.c_str()) == id) {
                size_t b = kv.second.find('|', kv.second.find('|') + 1);
                why = b == std::string::npos ? std::string() : kv.second.substr(b + 1);
                return kv.second[0] == '1';
            }
        }
        why = "arena " + std::to_string(id) + " is not an arena of this mod (New arenas tab)";
        return false;
    }
    /* Whether the New monsters tab defines a new monster with this fixed id. */
    bool new_monster_defined(Context& ctx, int id) const
    {
        std::vector<std::pair<std::string, std::string>> nv;
        if (Tab* t = ctx.find_tab("monsters")) {
            t->link_values(ctx, "new_monsters", nv);
        }
        for (const auto& kv : nv) {
            if (std::atoi(kv.first.c_str()) == id) {
                return true;
            }
        }
        return false;
    }
    /* The units with new monsters as a mod-folder bundle (fk_iso.h FK_MODONLY_PREFIX): DATA_UNITS_FILE. */
    std::vector<uint8_t> wide_bundle() const
    {
        std::string toml = "# Unit monsters that are new monsters (written by the Falsebound Kingdom Toolkit): main.dol's tables hold a byte, so\n"
                           "# these ids live in this file. The game uses an id when an installed mod defines that monster.\n";
        std::map<std::string, std::map<std::string, int32_t>> secs; /* one section each, in a stable order */
        for (int i = 0; i < fkd_wide_count(db); i++) {
            const FkdTable* t;
            const FkdField* f;
            int row;
            int32_t v;
            char sec[64], key[96];
            fkd_wide_at(db, i, &t, &row, &f, &v);
            fkd_row_section(t, row, sec, sizeof(sec));
            fkd_field_key(t, row, f, key, sizeof(key));
            secs[sec][key] = v;
        }
        for (const auto& s : secs) {
            toml += "\n[" + s.first + "]\n";
            for (const auto& kv : s.second) {
                toml += kv.first + " = " + std::to_string(kv.second) + "\n";
            }
        }
        std::vector<uint8_t> b = { 'F', 'K', 'M', 'B', 0, 0, 0, 1 };
        const std::string path = DATA_UNITS_FILE;
        b.push_back((uint8_t)(path.size() >> 8));
        b.push_back((uint8_t)path.size());
        b.insert(b.end(), path.begin(), path.end());
        uint32_t n = (uint32_t)toml.size();
        b.push_back((uint8_t)(n >> 24));
        b.push_back((uint8_t)(n >> 16));
        b.push_back((uint8_t)(n >> 8));
        b.push_back((uint8_t)n);
        b.insert(b.end(), toml.begin(), toml.end());
        return b;
    }
    std::string fmt_value(const FkdTable* t, int row, const FkdField* f, int32_t v) const;
    bool set_cell(Context& ctx, const FkdTable* t, int row, const FkdField* f, const std::string& value, bool log_it);
    void begin_edit(const FkdTable* t, int row, int field);
    bool commit_edit(Context& ctx);
    void end_edit(Context& ctx, bool commit);
    std::vector<int> visible_rows(const FkdTable* t);
    std::vector<int> visible_fields(const FkdTable* t);
    bool add_to_patch(Context& ctx);
    void export_edits(Context& ctx, const std::string& path, unsigned flags);
    bool import_edits(Context& ctx, const std::string& path);
    void select_text(int id, bool scroll);
    bool apply_text_editor(Context& ctx);
    const std::string& message_line(int id);
    void rebuild_text_cache();

    void draw_table(Context& ctx, const FkdTable* t);
    void draw_text(Context& ctx);
    void draw_changes_popup(Context& ctx);
    void draw_find_field(Context& ctx);
    void draw_tree(Context& ctx, float height);
    void draw_bank(Context& ctx);
    void draw_inspector(Context& ctx, float height);
    void draw_used_by(Context& ctx, float cap);
    void draw_changes_frame(Context& ctx);
    void compute_widths(const FkdTable* t);
    void refresh_counts();
    void refresh_refs();
    bool record_span(const FkdTable* t, int row, uint32_t& a0, uint32_t& a1) const;
    bool layout_fits() const;
    void go_to_cell(const FkdTable* t, int row, int field);
    void pick_view(int i);
    /* the area (tk_areas.h): the tree shows its groups (and the current table's); a table is remembered per area */
    int view_cat(int i) const;
    bool cat_shown(Context& ctx, int k) const;
    void follow_area(Context& ctx);
    std::string shown_cats(Context& ctx);
    Area seen_area = Area::All;
    bool area_checked = false;
    int area_view[kAreaCount] = { -1, -1, -1, -1, -1 };
    void revert_all(Context& ctx);
    void revert_row(Context& ctx, const FkdTable* t, int r);

    /* layout */
    Context* ctx_ = nullptr;
    float tree_w = 0;                          /* the tables column (a splitter; setting data_tree_w) */
    float bank_h = 0, used_h = 0, changes_h = 0, used_nat = 0; /* heights of the last frame (the frames above fill what they leave) */
    float insp_foot_h = 0;                                      /* the record's foot (raw bytes, row buttons), last frame */
    bool insp_raw_compact = false;                              /* a short inspector: the raw bytes on one row, the rows on hover */
    /* The right column's budget (draw_panel): the record's values come first (at least about 12 rows when it has them); Used by
     * shows two lines per kind and the raw bytes their rows only while that room is left. Heights measured in each mode. */
    bool used_compact = false;                                  /* Used by: one link per kind with its count */
    bool insp_tight = false;     /* a very short column (a large text size): Used by folds to its title (a chevron opens it), Changes is one
                                    row with its count in the title, and the raw bytes' row scrolls with the values */
    bool used_tight_open = false; /* Used by opened by its chevron while the column is short */
    float changes_full_h = 0;     /* Changes at its usual two rows (the budget decides on it) */
    int used_mode_kinds = -1;                                   /* the kinds of reference used_mode_h was measured for */
    float foot_mode_h[2] = { 0, 0 };                            /* the record's foot: [0] raw bytes on one row, [1] with the rows */
    float used_mode_h[2] = { 0, 0 };                            /* Used by: [0] one line per kind, [1] two */
    float insp_extra = 0;                                       /* the inspector frame's own height (title, padding) */
    float vals_nat = 0;                                         /* the record's values at their natural height */
    ImVec2 used_all_top = ImVec2(0, 0);                         /* the top of the "and N more" link (the list opens above it when low) */
    bool open_more_cols = false;                                /* test hook data.columnsmenu: open the Columns... popup */
    std::string used_all;                                       /* Used by's "and N more": the group listed in full (popup) */
    std::string open_used_all;                                  /* test hook data.usedall: open that group's full list */
    ImVec2 used_all_at = ImVec2(0, 0);                          /* where that list opens (under its link) */
    int close_small = 0;                                        /* test hook data.closepopups: frames left to close those two */
    bool cat_open[5] = { true, true, false, false, true };
    bool cat_seen[5] = {};
    std::vector<int> tcount;                   /* edits per table */
    int text_count = 0, tables_edited = 0;
    unsigned counts_gen = 0;
    struct Ref {
        std::string group;                     /* the table that refers ("Enemy armies"), or "Messages" */
        const FkdTable* t = nullptr;
        int row = -1;
        const FkdField* f = nullptr;
        int msg = -1;
    };
    std::vector<Ref> refs;                     /* Used by */
    std::string used_label(const Ref& r);
    void used_go(Context& ctx, const Ref& r);
    void draw_used_all(Context& ctx);
    std::string refs_key;
    std::string widths_key;                    /* column widths of the current table */
    std::vector<float> col_w;
    float name_w = 0, id_w = 0;
    void find_keys(Context& ctx);
    void update_hits();
    void find_step(Context& ctx, int dir);
    void show_hit(int i);
    void set_find_query(const std::string& q);
    void go_to_change(const FkdChange& c);
    bool resolve_target(const std::string& sec, const std::string& key, const FkdTable*& t, int& row, const FkdField*& f, std::string& why) const;
};

/* ---- disc ------------------------------------------------------------------------------------------------------------------- */

void DataTab::on_disc_opened(Context& ctx)
{
    area_checked = false;
    fkd_db_free(db);
    db = nullptr;
    open_error.clear();
    tviews.assign((size_t)ntables(), TableView());
    for (int i = 0; i < ntables(); i++) {
        const FkdTable* t = fkd_table_at(i);
        int ng = 0;

        while (t->groups[ng] != nullptr) {
            ng++;
        }
        tviews[(size_t)i].groups_on.assign((size_t)ng, true);
    }
    undo_stack.clear();
    redo_stack.clear();
    text_cache.clear();
    text_sel = -1;
    text_buf_for = -1;
    edit_row = edit_field = -1;
    counts_gen = 0;
    refs_key.clear();
    widths_key.clear();
    gen++;
    FkDisc* d = ctx.disc().iso;

    if (d == nullptr) {
        open_error = "Text & Data needs a plain disc image (.iso or .gcm); this image is compressed.";
        return;
    }
    std::vector<uint8_t> dol(d->dol_size);
    char err[300] = "";

    if (d->dol_size == 0 || !fk_disc_read(d, d->dol_off, dol.data(), dol.size())) {
        open_error = "main.dol cannot be read from this image.";
        return;
    }
    db = fkd_db_open(dol.data(), dol.size(), err, sizeof(err));
    if (db == nullptr) {
        open_error = err;
        ctx.log(Level::Warn, "Text & Data: %s", err);
        return;
    }
    std::string last = ctx.setting("data_view");

    for (int i = 0; i <= ntables(); i++) {
        if ((i < ntables() && last == fkd_table_at(i)->key) || (i == ntables() && last == "text")) {
            view = i;
        }
    }
    refresh_budget();
}

void DataTab::on_disc_closing(Context& ctx)
{
    if (db != nullptr) {
        int n = fkd_change_count(db);

        if (n > 0) {
            ctx.log(Level::Warn, "Text & Data: %d %s lost when the disc closed. To keep edits, use Export edits%s before closing.", n,
                    n == 1 ? "edit was" : "edits were", TK_ELLIPSIS);
        }
    }
    fkd_db_free(db);
    db = nullptr;
    text_cache.clear();
    hits.clear();
    undo_stack.clear();
    redo_stack.clear();
}

/* ---- state ------------------------------------------------------------------------------------------------------------------- */

void DataTab::changed(Context&)
{
    gen++;
    redo_stack.clear();
    refresh_budget();
}

void DataTab::refresh_budget()
{
    if (db == nullptr || budget_gen == gen) {
        return;
    }
    fkd_text_budget(db, &budget);
    changes_n = fkd_change_count(db);
    budget_gen = gen;
}

void DataTab::push_undo()
{
    FkdBuf b = {};

    fkd_export(db, FKD_EXPORT_NO_COMMENTS, nullptr, &b);
    undo_stack.push_back(buf_str(b));
    if (undo_stack.size() > 200) {
        undo_stack.erase(undo_stack.begin());
    }
}

void DataTab::do_undo(Context& ctx, bool redo)
{
    std::vector<std::string>& from = redo ? redo_stack : undo_stack;
    std::vector<std::string>& to = redo ? undo_stack : redo_stack;

    if (db == nullptr || from.empty()) {
        ctx.log(Level::Info, "Text & Data: nothing to %s", redo ? "redo" : "undo");
        return;
    }
    FkdBuf b = {};
    FkdDiag d = {};

    end_edit(ctx, false);
    fkd_export(db, FKD_EXPORT_NO_COMMENTS, nullptr, &b);
    to.push_back(buf_str(b));
    std::string state = from.back();

    from.pop_back();
    fkd_revert_all(db);
    fkd_import(db, state.data(), state.size(), &d);
    fkd_diag_free(&d);
    gen++;
    text_buf_for = -1;
    refresh_budget();
    ctx.log(Level::Info, "Text & Data: %s (%d change(s) now)", redo ? "redone" : "undone", changes_n);
}

/* ---- values ----------------------------------------------------------------------------------------------------------------- */

std::string DataTab::cell_text(const FkdTable* t, int row, const FkdField* f, bool for_list) const
{
    if (f->width == 0) {
        int m = fkd_field_message(t, row, f);

        if (m < 0) {
            return "";
        }
        FkdBuf b = {};
        int wide = 0;

        fkd_text_get(db, m, 0, &b, &wide);
        return one_line(buf_str(b));
    }
    int32_t v = fkd_get(db, t, row, f, 0);
    char vt[64];

    fkd_format(db, t, row, f, v, vt, sizeof(vt));
    std::string s = vt;

    if (for_list) {
        char en[200];

        fkd_value_name(db, t, row, f, v, en, sizeof(en));
        if (en[0] != '\0') {
            std::string e = en;

            if (e.size() > 34) {
                e = e.substr(0, 31) + "...";
            }
            s += " (" + e + ")";
        }
    }
    return s;
}

bool DataTab::parse_value(const FkdTable* t, int row, const FkdField* f, const std::string& in, int64_t& out, std::string& why) const
{
    char w[300] = "";

    if (!fkd_parse(db, t, row, f, in.c_str(), &out, w, sizeof(w))) {
        why = w;
        return false;
    }
    return true;
}

std::string DataTab::fmt_value(const FkdTable* t, int row, const FkdField* f, int32_t v) const
{
    char b[64];

    fkd_format(db, t, row, f, v, b, sizeof(b));
    return b;
}

bool DataTab::set_cell(Context& ctx, const FkdTable* t, int row, const FkdField* f, const std::string& value, bool log_it)
{
    char why[400];
    char sec[64], key[96];

    fkd_row_section(t, row, sec, sizeof(sec));
    fkd_field_key(t, row, f, key, sizeof(key));
    if (f->width == 0) {
        int m = fkd_field_message(t, row, f);
        FkdBuf ob = {};
        int wide = 0;

        if (m < 0) {
            last_refusal = std::string(key) + ": this row has no such message";
            ctx.log(Level::Error, "Text & Data: %s", last_refusal.c_str());
            return false;
        }
        fkd_text_get(db, m, 1, &ob, &wide);
        fkd_buf_free(&ob);
        std::string before;
        {
            FkdBuf cb = {};
            int w2;

            fkd_text_get(db, m, 0, &cb, &w2);
            before = buf_str(cb);
        }
        std::string val = value;
        /* the cell shows line breaks as [100]; both forms are taken */
        push_undo();
        if (!fkd_text_set(db, m, val.c_str(), wide, why, sizeof(why))) {
            undo_stack.pop_back();
            last_refusal = why;
            ctx.log(Level::Error, "Text & Data: [%s] %s: %s", sec, key, why);
            return false;
        }
        {
            FkdBuf cb = {};
            int w2;

            fkd_text_get(db, m, 0, &cb, &w2);
            if (buf_str(cb) == before) {
                undo_stack.pop_back(); /* nothing changed */
                return true;
            }
        }
        changed(ctx);
        if (log_it) {
            ctx.log(Level::Info, "Text & Data: [%s] %s (message %d) = \"%s\"", sec, key, m, one_line(value).c_str());
        }
        return true;
    }
    int64_t v = 0;
    std::string w;

    if (t->readonly) {
        last_refusal = std::string(t->title) + " is read-only: " + t->doc;
        ctx.log(Level::Error, "Text & Data: [%s] %s: the table is read-only", sec, key);
        return false;
    }
    if (!parse_value(t, row, f, value, v, w)) {
        last_refusal = std::string(key) + ": " + w;
        ctx.log(Level::Error, "Text & Data: [%s] %s", sec, last_refusal.c_str());
        return false;
    }
    int32_t old = fkd_get(db, t, row, f, 0);

    if (f->width == 4 ? (uint32_t)old == (uint32_t)v : old == v) {
        return true;
    }
    if (fkd_is_wide_id(f, v) && std::strcmp(f->key, "scene_arg") == 0) {
        std::string why;
        if (!mod_arena_usable(ctx, (int)v, why)) {
            last_refusal = std::string(key) + ": " + why;
            ctx.log(Level::Error, "Text & Data: [%s] %s", sec, last_refusal.c_str());
            return false;
        }
    } else if (fkd_is_wide_id(f, v) && !new_monster_defined(ctx, (int)v)) {
        last_refusal = std::string(key) + ": " + std::to_string(v) +
                       " is no new monster with a fixed id in the New monsters tab (a unit can name a new monster the mod folder defines)";
        ctx.log(Level::Error, "Text & Data: [%s] %s", sec, last_refusal.c_str());
        return false;
    }
    push_undo();
    if (!fkd_set(db, t, row, f, v, why, sizeof(why))) {
        undo_stack.pop_back();
        last_refusal = why;
        ctx.log(Level::Error, "Text & Data: [%s] %s", sec, why);
        return false;
    }
    changed(ctx);
    if (log_it) {
        ctx.log(Level::Info, "Text & Data: [%s] %s = %s (was %s)", sec, key, fmt_value(t, row, f, fkd_get(db, t, row, f, 0)).c_str(),
                fmt_value(t, row, f, old).c_str());
    }
    return true;
}

bool DataTab::resolve_target(const std::string& sec, const std::string& key, const FkdTable*& t, int& row, const FkdField*& f, std::string& why) const
{
    char w[300] = "";

    if (!fkd_locate(sec.c_str(), key.c_str(), &t, &row, &f, w, sizeof(w))) {
        why = w;
        return false;
    }
    return true;
}

/* ---- the cell editor ---------------------------------------------------------------------------------------------------------- */

void DataTab::begin_edit(const FkdTable* t, int row, int field)
{
    edit_row = row;
    edit_field = field;
    edit_focus = true;
    edit_err.clear();
    std::snprintf(edit_buf, sizeof(edit_buf), "%s", cell_text(t, row, &t->f[field], false).c_str());
    tv().sel_row = row;
    tv().sel_field = field;
}

bool DataTab::commit_edit(Context& ctx)
{
    const FkdTable* t = table();

    if (t == nullptr || edit_row < 0 || edit_field < 0) {
        return true;
    }
    if (!set_cell(ctx, t, edit_row, &t->f[edit_field], edit_buf, true)) {
        edit_err = last_refusal;
        return false;
    }
    edit_err.clear();
    return true;
}

void DataTab::end_edit(Context& ctx, bool commit)
{
    if (edit_row < 0) {
        return;
    }
    if (commit && !commit_edit(ctx)) {
        return; /* keeps the editor open with the reason */
    }
    edit_row = edit_field = -1;
    edit_err.clear();
}

std::vector<int> DataTab::visible_rows(const FkdTable* t)
{
    std::vector<int> rows;
    TableView& v = tv();
    std::string f = lower(trim(v.filter));
    char* end = nullptr;
    long num = f.empty() ? -1 : std::strtol(f.c_str(), &end, 0);
    bool is_num = !f.empty() && end != nullptr && *end == '\0';

    for (int r = 0; r < t->rows; r++) {
        if (!fkd_row_exists(t, r)) {
            continue;
        }
        if (v.edited_only) {
            bool any = false;

            for (int fi = 0; fi < t->nf && !any; fi++) {
                any = fkd_changed(db, t, r, &t->f[fi]) != 0;
            }
            if (!any) {
                continue;
            }
        }
        if (!f.empty()) {
            char name[200];

            fkd_row_name(db, t, r, name, sizeof(name));
            int shown_id = t->ndim == 0 ? r + t->first : r;
            bool id_hit = is_num && shown_id == num;

            if (composite_ids(t)) {
                /* "3" or "3.1": the rows of arena 3, of arena 3 at time 1 */
                std::string id = id_text(t, r) + ".";

                id_hit = !f.empty() && std::isdigit((unsigned char)f[0]) && id.compare(0, f.size() + 1, f + ".") == 0;
            }
            if (!id_hit && lower(name).find(f) == std::string::npos) {
                continue;
            }
        }
        rows.push_back(r);
    }
    return rows;
}

std::vector<int> DataTab::visible_fields(const FkdTable* t)
{
    std::vector<int> out;
    TableView& v = tv();

    for (int fi = 0; fi < t->nf; fi++) {
        size_t g = t->f[fi].group;

        if (g < v.groups_on.size() && !v.groups_on[g]) {
            continue;
        }
        if (t->f[fi].width == 0 && t->name_text >= 0 && t->f[fi].text_base == (uint16_t)t->name_text && t->f[fi].text_mul == 1) {
            continue; /* the name column is the frozen one */
        }
        out.push_back(fi);
    }
    return out;
}

/* ---- actions ---------------------------------------------------------------------------------------------------------------------- */

bool DataTab::add_to_patch(Context& ctx)
{
    if (db == nullptr) {
        return false;
    }
    end_edit(ctx, true);
    apply_text_editor(ctx);
    size_t n = 0;
    char why[400];
    std::string source = "Text & Data tab: " + std::to_string(changes_n) + " change(s)";
    const FkDiscFile* df = ctx.disc().iso != nullptr ? fk_disc_find(ctx.disc().iso, FK_DOL_PATH) : nullptr;
    const FkRepl* evr = nullptr;

    /* a main.dol from the Cut-scenes tab in the list: its cut-scene tables go into this build (this tab never edits them). With the code
     * patch "More cut-scene numbers" its area takes the end of the text region, so the text must stay below it. */
    for (int i = 0; df != nullptr && i < ctx.pending().n; i++) {
        const FkRepl& r = ctx.pending().r[i];

        if (r.record < 0 && std::strcmp(r.path, df->path) == 0 && std::strstr(r.source, "Cut-scenes") != nullptr) {
            evr = &r;
        }
    }
    uint32_t own_limit = fkd_text_limit(db);

    if (evr != nullptr) {
        FkePatch ep;

        if (fke_patch_read(evr->data, evr->size, &ep) == 1) {
            fkd_text_set_limit(db, std::min<uint32_t>(own_limit, (ep.area - FKD_TEXT_BLOB_ADDR) / 2u));
        }
    }
    uint8_t* built = fkd_build_layout(db, layout_choice, &n, why, sizeof(why));

    fkd_text_set_limit(db, own_limit);
    if (built == nullptr) {
        last_refusal = why;
        ctx.log(Level::Error, "Text & Data: not added: %s", why);
        return false;
    }
    if (changes_n == 0) {
        ctx.log(Level::Warn, "Text & Data: nothing is edited; main.dol is added as it is");
    }
    if (evr != nullptr && evr->size == n) {
        std::unique_ptr<FkeBlock> ev(new FkeBlock());
        char e[300];

        if (!fke_block_from_dol(evr->data, evr->size, ev.get(), e, sizeof(e)) || !fke_block_to_dol(ev.get(), built, n, e, sizeof(e))) {
            last_refusal = std::string("the Cut-scenes tab's block does not go with this text: ") + e;
            ctx.log(Level::Error, "Text & Data: not added: %s", last_refusal.c_str());
            std::free(built);
            return false;
        }
        source += " + Cut-scenes tab";
    }
    bool ok = ctx.add_pending(FK_DOL_PATH, -1, built, n, source);

    std::free(built);
    if (!ok) {
        last_refusal = "the Patch tab refused main.dol";
        return false;
    }
    if (fkd_wide_count(db) > 0) {
        /* units with new monsters: main.dol's byte cannot hold the id, so they go into a mod folder of their own entry */
        std::vector<uint8_t> b = wide_bundle();
        if (!ctx.add_pending(DATA_UNITS_PATH, -1, b.data(), b.size(), "Text & Data: units with new monsters or arenas")) {
            last_refusal = "the Patch tab refused the units with new monsters";
            return false;
        }
        int undefined = 0;
        for (int i = 0; i < fkd_wide_count(db); i++) {
            const FkdTable* wt;
            const FkdField* wf;
            int wr;
            int32_t wv;
            fkd_wide_at(db, i, &wt, &wr, &wf, &wv);
            std::string why;
            undefined += std::strcmp(wf->key, "scene_arg") == 0 ? (mod_arena_usable(ctx, wv, why) ? 0 : 1) : new_monster_defined(ctx, wv) ? 0 : 1;
        }
        ctx.log(undefined > 0 ? Level::Warn : Level::Info,
                "Text & Data: %d unit value%s with a new monster or a mod's arena added as a mod-folder entry (%s)%s", fkd_wide_count(db),
                fkd_wide_count(db) == 1 ? "" : "s", DATA_UNITS_FILE,
                undefined > 0 ? "; some name a new monster or arena the New monsters or New arenas tab does not define: the game leaves those "
                                "values as they are unless an installed mod defines them"
                              : "");
    }
    ctx.log(Level::Info, "Text & Data: main.dol with %d change(s) added to the patch (Patch tab: write the patched image or an .fkp file)", changes_n);
    return true;
}

void DataTab::export_edits(Context& ctx, const std::string& path, unsigned flags)
{
    end_edit(ctx, true);
    apply_text_editor(ctx);
    FkdBuf b = {};

    fkd_export(db, flags, nullptr, &b);
    std::string t = buf_str(b);
    std::ofstream o(path, std::ios::binary);

    if (!o || !o.write(t.data(), (std::streamsize)t.size())) {
        ctx.log(Level::Error, "Text & Data: cannot write %s", path.c_str());
        return;
    }
    ctx.log(Level::Info, "Text & Data: %s written to %s (%zu bytes)", (flags & FKD_EXPORT_ALL) ? "everything" : "the edits", path.c_str(), t.size());
}

bool DataTab::import_edits(Context& ctx, const std::string& path)
{
    std::ifstream in(path, std::ios::binary);

    if (!in) {
        ctx.log(Level::Error, "Text & Data: cannot read %s", path.c_str());
        return false;
    }
    std::stringstream ss;

    ss << in.rdbuf();
    std::string text = ss.str();
    FkdDiag d = {};

    end_edit(ctx, false);
    push_undo();
    int applied = fkd_import(db, text.data(), text.size(), &d);

    import_report.clear();
    for (int k = 0; k < d.n; k++) {
        char line[400];

        std::snprintf(line, sizeof(line), "line %d: %s: %s\n", d.v[k].line, d.v[k].level >= 2 ? "error" : "warning", d.v[k].text);
        import_report += line;
        ctx.log(d.v[k].level >= 2 ? Level::Error : Level::Warn, "Text & Data: %s line %d: %s", path.c_str(), d.v[k].line, d.v[k].text);
    }
    bool ok = d.errors == 0;

    fkd_diag_free(&d);
    if (!ok) {
        undo_stack.pop_back();
        last_refusal = "the file has errors: nothing was applied";
        ctx.log(Level::Error, "Text & Data: %s has errors: nothing was applied", path.c_str());
        return false;
    }
    changed(ctx);
    text_buf_for = -1;
    ctx.log(Level::Info, "Text & Data: imported %s (%d entries; %d change(s) now)", path.c_str(), applied, changes_n);
    return true;
}

/* ---- text ---------------------------------------------------------------------------------------------------------------------- */

void DataTab::rebuild_text_cache()
{
    if (text_cache_gen == gen && (int)text_cache.size() == FKD_TEXT_MESSAGES) {
        return;
    }
    text_cache.assign(FKD_TEXT_MESSAGES, std::string());
    for (int id = 0; id < FKD_TEXT_MESSAGES; id++) {
        FkdBuf b = {};
        int w = 0;

        fkd_text_get(db, id, 0, &b, &w);
        text_cache[(size_t)id] = one_line(buf_str(b));
    }
    text_cache_gen = gen;
}

const std::string& DataTab::message_line(int id)
{
    static const std::string none;

    rebuild_text_cache();
    return id >= 0 && id < FKD_TEXT_MESSAGES ? text_cache[(size_t)id] : none;
}

void DataTab::select_text(int id, bool scroll)
{
    text_sel = id;
    if (scroll) {
        text_scroll = id;
    }
    text_buf_for = -1;
}

/* Applies the editor's text to the selected message; false (and the reason) when it is refused. */
bool DataTab::apply_text_editor(Context& ctx)
{
    if (db == nullptr || text_sel < 0 || text_buf_for != text_sel) {
        return true;
    }
    FkdBuf cb = {};
    int w = 0;

    fkd_text_get(db, text_sel, 0, &cb, &w);
    std::string cur = buf_str(cb);

    if (cur == text_buf && (bool)w == text_wide) {
        text_err.clear();
        return true;
    }
    char why[400];

    push_undo();
    if (!fkd_text_set(db, text_sel, text_buf.c_str(), text_wide ? 1 : 0, why, sizeof(why))) {
        undo_stack.pop_back();
        text_err = why;
        last_refusal = why;
        ctx.log(Level::Error, "Text & Data: message %d: %s", text_sel, why);
        return false;
    }
    text_err.clear();
    changed(ctx);
    ctx.log(Level::Info, "Text & Data: message %d = \"%s\"", text_sel, one_line(text_buf).c_str());
    return true;
}

/* ---- find ------------------------------------------------------------------------------------------------------------------------ */

void DataTab::set_find_query(const std::string& q)
{
    std::snprintf(find_q, sizeof(find_q), "%s", q.c_str());
    if (ImGuiInputTextState* st = ImGui::GetInputTextState(find_input_id)) {
        st->ReloadUserBufAndMoveToEnd();
    }
}

void DataTab::update_hits()
{
    std::string key = std::to_string(view) + "|" + std::to_string(gen) + "|" + (find_case ? "1" : "0") + "|" + find_q + "|" +
                      (text_view() ? std::string(text_filter) : std::string(tv().filter)) + (text_view() ? (text_edited_only ? "e" : "") : (tv().edited_only ? "e" : ""));

    if (!text_view()) {
        for (bool g : tv().groups_on) {
            key += g ? "1" : "0";
        }
    }
    if (key == hits_key) {
        return;
    }
    hits_key = key;
    hits.clear();
    hit_cur = -1;
    std::string q = find_case ? std::string(find_q) : lower(find_q);

    if (q.empty() || db == nullptr) {
        return;
    }
    auto match = [&](const std::string& s) { return (find_case ? s : lower(s)).find(q) != std::string::npos; };

    if (text_view()) {
        rebuild_text_cache();
        for (int id = 0; id < FKD_TEXT_MESSAGES; id++) {
            if (match(text_cache[(size_t)id]) || match(std::to_string(id))) {
                hits.push_back({ id, -1 });
            }
        }
        return;
    }
    const FkdTable* t = table();
    std::vector<int> rows = visible_rows(t), fields = visible_fields(t);

    for (int r : rows) {
        char name[200];

        fkd_row_name(db, t, r, name, sizeof(name));
        if (match(name)) {
            hits.push_back({ r, -1 });
        }
        for (int fi : fields) {
            if (match(cell_text(t, r, &t->f[fi], true))) {
                hits.push_back({ r, fi });
            }
        }
    }
}

void DataTab::show_hit(int i)
{
    if (i < 0 || i >= (int)hits.size()) {
        return;
    }
    hit_cur = i;
    if (text_view()) {
        select_text(hits[(size_t)i].row, true);
    } else {
        tv().sel_row = hits[(size_t)i].row;
        tv().sel_field = hits[(size_t)i].field;
        tv().scroll_row = hits[(size_t)i].row;
        tv().scroll_field = hits[(size_t)i].field;
    }
}

void DataTab::find_step(Context&, int dir)
{
    update_hits();
    find_note.clear();
    if (hits.empty()) {
        return;
    }
    int n = (int)hits.size(), next;

    if (hit_cur < 0) {
        /* from the selection */
        int sel_row = text_view() ? text_sel : tv().sel_row;
        int sel_f = text_view() ? -1 : tv().sel_field;

        next = dir > 0 ? 0 : n - 1;
        for (int k = 0; k < n; k++) {
            const Hit& h = hits[(size_t)(dir > 0 ? k : n - 1 - k)];
            bool after = h.row > sel_row || (h.row == sel_row && h.field > sel_f);
            bool before = h.row < sel_row || (h.row == sel_row && h.field < sel_f);

            if ((dir > 0 && after) || (dir < 0 && before)) {
                next = dir > 0 ? k : n - 1 - k;
                break;
            }
        }
    } else {
        next = hit_cur + dir;
        if (next >= n) {
            next = 0;
            find_note = "Wrapped to the first match";
        } else if (next < 0) {
            next = n - 1;
            find_note = "Wrapped to the last match";
        }
    }
    show_hit(next);
}

std::string find_counter(int cur_hit, size_t n, const char* q)
{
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

/* ---- names and small helpers of the layout ---------------------------------------------------------------------------------- */

/* The table as the frame title names it: the arena and stage views say which. */
std::string table_name(const FkdTable* t)
{
    std::string c = t->category != nullptr ? t->category : "", title = t->title;
    if (c == "Arenas" && title != "Battle camera") {
        return "Arena " + lower(title);
    }
    if (c == "Stages") {
        return "Stage " + lower(title);
    }
    return title;
}

/* One record of the table (the inspector's title). */
std::string record_name(const FkdTable* t)
{
    static const char* const map[][2] = {
        { "monster", "Monster" },        { "skill", "Item" },         { "marshal", "Marshal" },           { "growth", "Growth" },
        { "exp", "Level" },              { "marshal_growth", "Marshal growth" }, { "affinity", "Affinity bonus" }, { "affinity_thresholds", "Threshold" },
        { "arena_place", "Arena placement" }, { "arena_fog", "Arena fog" }, { "arena_light", "Arena light" },   { "arena_camera", "Battle camera" },
        { "stage_place", "Stage placement" }, { "stage_fog", "Stage fog" }, { "stage_light", "Stage light" },   { "mission", "Mission" },
        { "enemy", "Enemy unit" },        { "start_unit", "Start unit" },    { "debug_duel", "Debug duel" },     { "mission_count", "Mission count" },
    };
    for (const auto& m : map) {
        if (std::strcmp(t->key, m[0]) == 0) {
            return m[1];
        }
    }
    return t->title;
}

std::string row_id_text(const FkdTable* t, int r)
{
    char b[32];
    if (t->ndim == 0) {
        std::snprintf(b, sizeof(b), "%d", r + t->first);
    } else if (composite_ids(t)) {
        std::snprintf(b, sizeof(b), "%s", id_text(t, r).c_str());
    } else if (t->rows > 100) {
        std::snprintf(b, sizeof(b), "0x%02X", r);
    } else {
        std::snprintf(b, sizeof(b), "%d", r);
    }
    return b;
}

bool is_name_field(const FkdTable* t, const FkdField* f)
{
    return f->width == 0 && t->name_text >= 0 && f->text_base == (uint16_t)t->name_text && f->text_mul == 1;
}

/* Numbers sit at the right of their cell; enums, texts and colours at the left. */
bool right_aligned(const FkdField* f)
{
    return f->width != 0 && f->en == FKD_EN_NONE && f->type != FKD_T_RGBA;
}

bool mono_field(const FkdField* f)
{
    return f->width != 0 && (f->type == FKD_T_HEX || f->type == FKD_T_RGBA);
}

/* A label wrapped to two lines at most for a column `w` wide (the header row). */
std::vector<std::string> wrap2(const char* label, float w, ImFont* f)
{
    std::vector<std::string> words, lines;
    std::string cur;
    std::istringstream in(label);
    for (std::string wd; in >> wd;) {
        words.push_back(wd);
    }
    auto width = [&](const std::string& s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s.c_str()).x; };
    for (size_t i = 0; i < words.size(); i++) {
        std::string next = cur.empty() ? words[i] : cur + " " + words[i];
        if (!cur.empty() && width(next) > w && lines.empty()) {
            lines.push_back(cur);
            cur = words[i];
        } else {
            cur = next;
        }
    }
    if (!cur.empty()) {
        lines.push_back(cur);
    }
    return lines;
}

/* ---- finding ---------------------------------------------------------------------------------------------------------------------- */

void DataTab::draw_find_field(Context& ctx)
{
    const ui::Palette& p = ui::pal();

    update_hits();
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    const char* hint = text_view() ? "Find in the messages" : "Find in this table";
    ImVec2 at = ImGui::GetCursorScreenPos();
    float fw = ui::px(240);
    ui::toolbar_natural(fw);
    if (ui::toolbar_room() < fw) { /* a narrow row: a shorter field; Next and Match case go to the More menu */
        fw = std::max(ui::px(120), std::floor(ui::toolbar_room()));
    }
    if (ui::input_filter("##findq", hint, find_q, sizeof(find_q), fw)) {
        find_open = find_q[0] != '\0';
        hit_cur = -1;
    }
    find_input_id = ImGui::GetItemID();
    find_input_active = ImGui::IsItemActive();
    if (find_q[0] == '\0' && !find_input_active && fw >= ui::px(220)) { /* the shortcut inside the empty field, dim */
        ImFont* cf = ui::font(ui::Font::Caption);
        const char* sc = "Ctrl+F";
        float tw = cf->CalcTextSizeA(cf->FontSize, FLT_MAX, 0, sc).x;
        ImGui::GetWindowDrawList()->AddText(cf, cf->FontSize, ImVec2(std::round(at.x + fw - tw - ui::px(8)), std::round(at.y + (ImGui::GetFrameHeight() - cf->FontSize) * 0.5f)),
                                            p.dim, sc);
    }
    if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        find_open = true;
        find_step(ctx, ImGui::GetIO().KeyShift ? -1 : 1);
    }
    if (find_input_active && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
    }
    std::string counter = find_open ? find_counter(hit_cur, hits.size(), find_q) : std::string();
    if (!counter.empty()) {
        ImGui::SameLine(0, ui::px(8));
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(ui::font(ui::Font::Caption));
        ImGui::TextColored(ui::v4(p.dim), "%s", (find_note.empty() ? counter : counter + ", " + lower(find_note.substr(0, 1)) + find_note.substr(1)).c_str());
        ImGui::PopFont();
    }
    ImGui::SameLine();
    if (ui::button("Next", 0, "F3", "Next match (Enter, F3); previous: Shift+Enter, Shift+F3", find_q[0] != '\0')) {
        find_open = true;
        find_step(ctx, 1);
    }
    ImGui::SameLine(0, ui::px(8));
    ui::checkbox("Match case", &find_case);
}

void DataTab::find_keys(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ctx.dialog_open()) {
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        find_focus = true;
        find_open = find_q[0] != '\0';
    }
    if (find_q[0] != '\0' && ImGui::IsKeyPressed(ImGuiKey_F3, true)) {
        find_open = true;
        find_step(ctx, io.KeyShift ? -1 : 1);
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false) && edit_row < 0 && !ImGui::GetIO().WantTextInput) {
        do_undo(ctx, false);
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false) && edit_row < 0 && !ImGui::GetIO().WantTextInput) {
        do_undo(ctx, true);
    }
}

/* ---- the toolbar, the menus and the status bar ----------------------------------------------------------------------------------- */

void DataTab::toolbar(Context& ctx)
{
    bool ok = db != nullptr, dlg = ctx.dialog_open();

    ui::toolbar_cluster("Edits file");
    if (ui::button("Export edits" TK_ELLIPSIS, 0, nullptr, "Write your edits as a TOML file to share or keep (only the values you changed)", ok && !dlg)) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        ctx.save_file_dialog("data_export", "Export the edits", { { "Edits (TOML)", "toml" }, { "All files", "*" } },
                             ctx.setting("data_dir").empty() ? std::string("edits.toml") : ctx.setting("data_dir") + "/edits.toml",
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 export_edits(c, p, 0);
                             });
    }
    ImGui::SameLine();
    if (ui::button("Import edits" TK_ELLIPSIS, 0, nullptr, "Apply an edits file; a file with errors changes nothing", ok && !dlg)) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        ctx.open_file_dialog("data_import", "Import edits", { { "Edits (TOML)", "toml" }, { "All files", "*" } }, ctx.setting("data_dir"),
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 import_edits(c, p);
                             });
    }
    ui::toolbar_cluster("Edit");
    if (ui::icon_button("##undo", ui::Icon::Undo, "Undo (Ctrl+Z)", ok && !undo_stack.empty())) {
        do_undo(ctx, false);
    }
    ImGui::SameLine();
    if (ui::icon_button("##redo", ui::Icon::Redo, "Redo (Ctrl+Y)", ok && !redo_stack.empty())) {
        do_undo(ctx, true);
    }
    ui::toolbar_cluster("Find");
    if (ok) {
        draw_find_field(ctx);
    }
    ui::toolbar_right();
    PatchState ps = ok ? ctx.patch_state(this, FK_DOL_PATH, -1) : PatchState::NotIn;
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    std::string tip = ps == PatchState::InPatch ? "The patch already holds main.dol with these " + std::to_string(changes_n) + " edits"
                                                : "Build main.dol with every edit and put it in the Patch tab's list (written in place into a patched image or an .fkp file)";
    if (ui::primary_slot(slot, tip.c_str(), ok && ctx.disc().iso != nullptr)) {
        add_to_patch(ctx);
    }
}

void DataTab::edit_menu(Context& ctx)
{
    bool ok = db != nullptr;

    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, ok && !undo_stack.empty())) {
        do_undo(ctx, false);
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, ok && !redo_stack.empty())) {
        do_undo(ctx, true);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Find", "Ctrl+F", false, ok)) {
        find_focus = true;
    }
    if (ImGui::MenuItem("Find next", "F3", false, ok && find_q[0] != '\0')) {
        find_open = true;
        find_step(ctx, 1);
    }
    if (ImGui::MenuItem("Find previous", "Shift+F3", false, ok && find_q[0] != '\0')) {
        find_open = true;
        find_step(ctx, -1);
    }
    ImGui::MenuItem("Match case", nullptr, &find_case, ok);
    ImGui::Separator();
    if (ImGui::MenuItem("List changes" TK_ELLIPSIS, nullptr, false, ok)) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        open_changes = true;
    }
    if (ImGui::MenuItem("Revert all", nullptr, false, ok && changes_n > 0)) {
        revert_all(ctx);
    }
}

void DataTab::tools_menu(Context& ctx)
{
    if (db == nullptr) {
        return;
    }
    if (ImGui::MenuItem("Text & Data: dump every table and message" TK_ELLIPSIS)) {
        ctx.save_file_dialog("data_dump", "Dump the game's tables and text (for your own use)", { { "TOML", "toml" }, { "All files", "*" } },
                             ctx.setting("data_dir").empty() ? std::string("game_data.toml") : ctx.setting("data_dir") + "/game_data.toml",
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 export_edits(c, p, FKD_EXPORT_ALL);
                             });
    }
}

void DataTab::status(Context&, std::vector<std::string>& parts)
{
    if (db == nullptr) {
        return;
    }
    char b[64];
    if (text_view()) {
        if (text_sel < 0) {
            return;
        }
        std::snprintf(b, sizeof(b), "0x%03X", text_sel);
        parts.push_back("**Message " + std::to_string(text_sel) + "**, `" + b + "`");
        char role[120];
        fkd_text_role(db, text_sel, role, sizeof(role));
        if (role[0] != '\0') {
            parts.push_back(role);
        }
        uint16_t codes[FKD_TEXT_MAX_GLYPHS + 64];
        int n = fkd_text_codes(db, text_sel, 0, codes, FKD_TEXT_MAX_GLYPHS + 64);
        parts.push_back(std::to_string(n) + (n == 1 ? " glyph" : " glyphs") + ", " + std::to_string(n * 2) + " bytes");
        return;
    }
    const FkdTable* t = table();
    TableView& v = tv();
    if (t == nullptr || v.sel_row < 0 || v.sel_row >= t->rows) {
        return;
    }
    std::string s = "**" + table_name(t) + ", " + row_id_text(t, v.sel_row);
    const FkdField* f = v.sel_field >= 0 && v.sel_field < t->nf ? &t->f[v.sel_field] : nullptr;
    if (f != nullptr) {
        s += std::string(", ") + f->label;
    }
    parts.push_back(s + "**");
    if (f != nullptr && f->width != 0) {
        std::snprintf(b, sizeof(b), "0x%08X", fkd_field_addr(t, v.sel_row, f));
        parts.push_back(std::string("`") + b + "`");
        parts.push_back(f->bits < 8 * f->width ? std::to_string(f->bits) + (f->bits == 1 ? " bit" : " bits")
                                               : std::to_string(f->width) + (f->width == 1 ? " byte" : " bytes"));
    } else if (f != nullptr) {
        int m = fkd_field_message(t, v.sel_row, f);
        std::snprintf(b, sizeof(b), "0x%03X", m);
        parts.push_back(std::string("message `") + b + "`");
    } else {
        uint32_t a0 = 0, a1 = 0;
        if (record_span(t, v.sel_row, a0, a1)) {
            std::snprintf(b, sizeof(b), "0x%08X", a0);
            parts.push_back(std::string("`") + b + "`");
            parts.push_back(std::to_string(a1 - a0) + " bytes");
        }
    }
}

/* ---- counts, references, records -------------------------------------------------------------------------------------------------- */

void DataTab::refresh_counts()
{
    if (db == nullptr || counts_gen == gen) {
        return;
    }
    counts_gen = gen;
    tcount.assign((size_t)ntables(), 0);
    text_count = 0;
    FkdChange* v = nullptr;
    int n = fkd_changes(db, &v);
    for (int k = 0; k < n; k++) {
        if (v[k].t == nullptr) {
            text_count++;
            continue;
        }
        for (int i = 0; i < ntables(); i++) {
            if (fkd_table_at(i) == v[k].t) {
                tcount[(size_t)i]++;
            }
        }
    }
    std::free(v);
    tables_edited = text_count > 0 ? 1 : 0;
    for (int c : tcount) {
        tables_edited += c > 0 ? 1 : 0;
    }
}

/* The bytes of a record in main.dol: from its first member to the end of its last (members kept in other tables not counted). */
bool DataTab::record_span(const FkdTable* t, int row, uint32_t& a0, uint32_t& a1) const
{
    bool any = false;
    for (int fi = 0; fi < t->nf; fi++) {
        const FkdField* f = &t->f[fi];
        if (f->width == 0 || f->ext_addr != 0) {
            continue;
        }
        uint32_t a = fkd_field_addr(t, row, f);
        if (a == 0) {
            continue;
        }
        if (!any || a < a0) {
            a0 = a;
        }
        if (!any || a + f->width > a1) {
            a1 = a + f->width;
        }
        any = true;
    }
    return any;
}

/* What refers to the selected row: the members of other tables that name it (monsters, marshals, items by id) and the messages
 * it owns; for a message, the rows that show it. Only what the tables say; nothing is guessed. */
void DataTab::refresh_refs()
{
    std::string key = std::to_string(view) + "|" + std::to_string(gen) + "|" + std::to_string(text_view() ? text_sel : tv().sel_row);
    if (key == refs_key) {
        return;
    }
    refs_key = key;
    refs.clear();
    auto add = [&](const std::string& group, const FkdTable* t, int row, const FkdField* f, int msg) {
        Ref r;
        r.group = group;
        r.t = t;
        r.row = row;
        r.f = f;
        r.msg = msg;
        refs.push_back(r);
    };
    if (text_view()) {
        if (text_sel < 0) {
            return;
        }
        for (int i = 0; i < ntables(); i++) {
            const FkdTable* t = fkd_table_at(i);
            for (int fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];
                if (f->width != 0 || f->text_mul == 0) {
                    continue;
                }
                int d = text_sel - (int)f->text_base - (int)f->text_add;
                if (d < 0 || d % f->text_mul != 0) {
                    continue;
                }
                int row = d / f->text_mul;
                if (row < t->rows && fkd_field_message(t, row, f) == text_sel) {
                    add(table_name(t), t, row, f, -1);
                }
            }
        }
        return;
    }
    const FkdTable* t = table();
    int row = tv().sel_row;
    if (t == nullptr || row < 0 || row >= t->rows) {
        return;
    }
    for (int fi = 0; fi < t->nf; fi++) {
        const FkdField* f = &t->f[fi];
        int m = f->width == 0 ? fkd_field_message(t, row, f) : -1;
        if (m >= 0) {
            add("Messages", nullptr, -1, f, m);
        }
    }
    int en = std::strcmp(t->key, "monster") == 0 ? FKD_EN_MONSTER : std::strcmp(t->key, "marshal") == 0 ? FKD_EN_MARSHAL
                                                                 : std::strcmp(t->key, "skill") == 0     ? FKD_EN_SKILL
                                                                                                         : -1;
    if (en < 0) {
        return;
    }
    for (int i = 0; i < ntables(); i++) {
        const FkdTable* o = fkd_table_at(i);
        for (int r = 0; r < o->rows; r++) {
            if (!fkd_row_exists(o, r)) {
                continue;
            }
            for (int fi = 0; fi < o->nf; fi++) {
                const FkdField* f = &o->f[fi];
                if (f->en == en && f->width != 0 && fkd_get(db, o, r, f, 0) == row) {
                    if (refs.empty() || refs.back().t != o || refs.back().row != r) { /* a row once (a unit names a monster in any of its slots) */
                        add(table_name(o), o, r, f, -1);
                    }
                }
            }
        }
    }
}

void DataTab::go_to_cell(const FkdTable* t, int row, int field)
{
    for (int i = 0; i < ntables(); i++) {
        if (fkd_table_at(i) == t) {
            pick_view(i);
        }
    }
    TableView& v = tv();
    v.filter[0] = '\0';
    v.edited_only = false;
    v.sel_row = row;
    v.sel_field = field;
    v.scroll_row = row;
    v.scroll_field = field;
    if (field >= 0 && (size_t)t->f[field].group < v.groups_on.size()) {
        v.groups_on[t->f[field].group] = true;
    }
}

void DataTab::pick_view(int i)
{
    if (view == i) {
        return;
    }
    if (ctx_ != nullptr) {
        end_edit(*ctx_, true);
        apply_text_editor(*ctx_);
        ctx_->set_setting("data_view", i < ntables() ? fkd_table_at(i)->key : "text");
    }
    view = i;
    hits_key.clear();
}

void DataTab::revert_all(Context& ctx)
{
    end_edit(ctx, false);
    push_undo();
    fkd_revert_all(db);
    changed(ctx);
    text_buf_for = -1;
    ctx.log(Level::Info, "Text & Data: every edit reverted (Undo brings them back)");
}

/* ---- the left column: the tables and the text bank ------------------------------------------------------------------------------- */

namespace {
const char* const kCats[5] = { "Text", "Monsters and marshals", "Arenas", "Stages", "Missions" };
const char* const kCatKeys[5] = { "", "Cards and levels", "Arenas", "Stages", "Missions" };
} // namespace

int DataTab::view_cat(int i) const
{
    if (i >= ntables()) {
        return 0;
    }
    const char* c = fkd_table_at(i)->category != nullptr ? fkd_table_at(i)->category : "";
    for (int k = 1; k < 5; k++) {
        if (std::strcmp(c, kCatKeys[k]) == 0) {
            return k;
        }
    }
    return -1;
}

bool DataTab::cat_shown(Context& ctx, int k) const
{
    return area_has_data_category(ctx.area(), kCats[k]) || k == view_cat(view);
}

/* A new area: remember this one's table; a table the new area hides gives way to the one last used there, else its first. */
void DataTab::follow_area(Context& ctx)
{
    Area a = ctx.area();
    bool changed = a != seen_area;
    if (changed) {
        area_view[(int)seen_area] = view;
        seen_area = a;
    }
    if (db == nullptr || (!changed && area_checked) || a == Area::Explore) {
        return;
    }
    area_checked = true;
    int vc = view_cat(view);
    if (vc >= 0 && area_has_data_category(a, kCats[vc])) {
        return;
    }
    int r = area_view[(int)a];
    if (r >= 0 && r <= ntables() && view_cat(r) >= 0 && area_has_data_category(a, kCats[view_cat(r)])) {
        pick_view(r);
        return;
    }
    for (int k = 0; k < 5; k++) {
        if (!area_has_data_category(a, kCats[k])) {
            continue;
        }
        for (int i = 0; i <= ntables(); i++) {
            if (view_cat(i) == k) {
                pick_view(i);
                return;
            }
        }
    }
}

/* the groups the tree shows, in its order: "Text|Missions" */
std::string DataTab::shown_cats(Context& ctx)
{
    std::string out;
    for (int k = 0; k < 5; k++) {
        bool any = false;
        for (int i = 0; i <= ntables() && !any; i++) {
            any = view_cat(i) == k;
        }
        if (any && cat_shown(ctx, k)) {
            out += (out.empty() ? "" : "|") + std::string(kCats[k]);
        }
    }
    return out;
}

void DataTab::draw_tree(Context& ctx, float height)
{
    const ui::Palette& p = ui::pal();
    ui::FrameOpts fo;
    fo.height = height;

    if (!ui::begin_frame("Tables", fo)) {
        ui::end_frame();
        return;
    }
    /* the current table's group stays open */
    int cur_cat = 0;
    if (!text_view()) {
        const char* c = table()->category != nullptr ? table()->category : "";
        for (int k = 1; k < 5; k++) {
            cur_cat = std::strcmp(c, kCatKeys[k]) == 0 ? k : cur_cat;
        }
    }
    cat_open[cur_cat] = cat_open[cur_cat] || !cat_seen[cur_cat];
    cat_seen[cur_cat] = true;
    ImFont* bold = ui::font(ui::Font::BodyBold);
    ImFont* body = ui::font(ui::Font::Body);
    ImFont* cap = ui::font(ui::Font::CaptionBold);
    if (ui::begin_well("##tree", ImVec2(0, ImGui::GetContentRegionAvail().y - ui::px(2)))) {
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        float rw = ImGui::GetContentRegionAvail().x;
        float row_h = std::round(body->FontSize + ui::px(8));
        auto edits_text = [](int n) { return std::to_string(n) + (n == 1 ? " edit" : " edits"); };
        for (int k = 0; k < 5; k++) {
            std::vector<int> items;
            int edits = 0;
            if (!cat_shown(ctx, k)) {
                continue;
            }
            if (k == 0) {
                items.push_back(ntables());
                edits = text_count;
            } else {
                for (int i = 0; i < ntables(); i++) {
                    const char* c = fkd_table_at(i)->category != nullptr ? fkd_table_at(i)->category : "";
                    if (std::strcmp(c, kCatKeys[k]) == 0) {
                        items.push_back(i);
                        edits += tcount[(size_t)i];
                    }
                }
            }
            if (items.empty()) {
                continue;
            }
            /* the group's header row */
            ImGui::PushID(k);
            ImVec2 rp = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##cat", false, ImGuiSelectableFlags_None, ImVec2(rw, row_h))) {
                cat_open[k] = !cat_open[k];
            }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float is = ui::px(12);
            ui::draw_icon(dl, cat_open[k] ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, ImVec2(rp.x + ui::px(6), std::round(rp.y + (row_h - is) * 0.5f)), is,
                          p.text);
            float tx = rp.x + ui::px(22), ty = std::round(rp.y + (row_h - bold->FontSize) * 0.5f);
            dl->AddText(bold, bold->FontSize, ImVec2(tx, ty), p.text, kCats[k]);
            if (!cat_open[k]) {
                float nx = tx + bold->CalcTextSizeA(bold->FontSize, FLT_MAX, 0, kCats[k]).x + ui::px(6);
                ImFont* c12 = ui::font(ui::Font::Caption);
                std::string n = std::to_string(items.size()) + (items.size() == 1 ? " table" : " tables");
                dl->AddText(c12, c12->FontSize, ImVec2(nx, std::round(rp.y + (row_h - c12->FontSize) * 0.5f)), p.dim, n.c_str());
                if (edits > 0) {
                    std::string e = edits_text(edits);
                    float ew = cap->CalcTextSizeA(cap->FontSize, FLT_MAX, 0, e.c_str()).x;
                    dl->AddText(cap, cap->FontSize, ImVec2(rp.x + rw - ew - ui::px(10), std::round(rp.y + (row_h - cap->FontSize) * 0.5f)), p.change, e.c_str());
                }
            }
            ImGui::PopID();
            if (!cat_open[k]) {
                continue;
            }
            for (int i : items) {
                const FkdTable* t = i < ntables() ? fkd_table_at(i) : nullptr;
                const char* label = t != nullptr ? t->title : "Messages";
                int n = t != nullptr ? tcount[(size_t)i] : text_count;
                bool on = view == i;
                ImGui::PushID(1000 + i);
                ImVec2 ip = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##t", on, ImGuiSelectableFlags_None, ImVec2(rw, row_h))) {
                    pick_view(i);
                }
                if (t != nullptr) {
                    ui::tooltip(t->doc);
                }
                ImFont* f = on ? bold : body;
                float ew = 0;
                std::string e;
                if (n > 0) {
                    e = edits_text(n);
                    ew = cap->CalcTextSizeA(cap->FontSize, FLT_MAX, 0, e.c_str()).x;
                    dl->AddText(cap, cap->FontSize, ImVec2(ip.x + rw - ew - ui::px(10), std::round(ip.y + (row_h - cap->FontSize) * 0.5f)), p.change, e.c_str());
                }
                std::string shown = ui::fit(label, std::max(ui::px(30), rw - ui::px(28) - ui::px(14) - (ew > 0 ? ew + ui::px(10) : 0.0f)),
                                            on ? ui::Font::BodyBold : ui::Font::Body);
                dl->AddText(f, f->FontSize, ImVec2(ip.x + ui::px(28), std::round(ip.y + (row_h - f->FontSize) * 0.5f)), p.text, shown.c_str());
                if (shown != label && t == nullptr) {
                    ui::tooltip(label);
                }
                ImGui::PopID();
            }
        }
    }
    ui::end_well();
    ui::end_frame();
}

void DataTab::draw_bank(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    refresh_budget();
    const FkdBudget& b = budget;
    if (!ui::begin_frame("Text bank")) {
        ui::end_frame();
        return;
    }
    float cap = (float)std::max<uint32_t>(1, b.capacity);
    float text_f = std::min(1.0f, (float)std::min(b.shared, b.capacity) / cap);
    float freed_f = std::max(0.0f, std::min(1.0f - text_f, (float)((double)std::min(b.used, b.capacity) - std::min(b.shared, b.capacity)) / cap));
    if (b.used > b.capacity && b.shared <= b.capacity) {
        freed_f = 1.0f - text_f; /* over in order: sharing makes it fit */
    }
    ImU32 freed_col = ui::mix(p.accent, ui::theme() == ui::Theme::Dark ? p.text : p.well, 0.45f);
    /* the meter */
    {
        ImVec2 m0 = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = std::round(ui::px(8));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(m0, ImVec2(m0.x + w, m0.y + h), p.well, ui::px(2));
        float x1 = std::round(m0.x + w * text_f), x2 = std::round(x1 + w * freed_f);
        dl->AddRectFilled(m0, ImVec2(x1, m0.y + h), b.fits == 0 ? p.err : p.accent, ui::px(2), ImDrawFlags_RoundCornersLeft);
        if (x2 > x1) {
            dl->AddRectFilled(ImVec2(x1, m0.y), ImVec2(x2, m0.y + h), freed_col);
        }
        dl->AddRect(ImVec2(m0.x + 0.5f, m0.y + 0.5f), ImVec2(m0.x + w - 0.5f, m0.y + h - 0.5f), p.line, ui::px(2));
        ImGui::Dummy(ImVec2(w, h));
        ImGui::InvisibleButton("##meter", ImVec2(w, 1));
        ImGui::SetCursorScreenPos(ImVec2(m0.x, m0.y));
        ImGui::InvisibleButton("##metertip", ImVec2(w, h));
        ui::tooltip("The text bank's fixed region in main.dol (2 bytes a glyph): what the messages take, and what storing repeated text once frees.");
        ImGui::SetCursorScreenPos(ImVec2(m0.x, m0.y + h + ImGui::GetStyle().ItemSpacing.y));
    }
    /* the legend */
    {
        ImFont* c12 = ui::font(ui::Font::Caption);
        ImVec2 l0 = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float sw = std::round(ui::px(9)), y = std::round(l0.y + (c12->FontSize - sw) * 0.5f) + 1;
        dl->AddRectFilled(ImVec2(l0.x, y), ImVec2(l0.x + sw, y + sw), p.accent);
        dl->AddText(c12, c12->FontSize, ImVec2(l0.x + sw + ui::px(5), l0.y), p.dim, "Text");
        float x2 = l0.x + sw + ui::px(5) + c12->CalcTextSizeA(c12->FontSize, FLT_MAX, 0, "Text").x + ui::px(12);
        dl->AddRectFilled(ImVec2(x2, y), ImVec2(x2 + sw, y + sw), freed_col);
        dl->AddText(c12, c12->FontSize, ImVec2(x2 + sw + ui::px(5), l0.y), p.dim, "Freed by sharing");
        ImGui::Dummy(ImVec2(1, c12->FontSize));
    }
    const std::string capb = thousands(b.capacity * 2ull);
    if (ui::begin_props("##bank", 44)) {
        if (b.fits == 1) {
            ui::prop("Used", "%s of %s bytes", thousands(b.used * 2ull).c_str(), capb.c_str());
            ui::prop("Free", "%s, or %s with repeated text shared", thousands((b.capacity - b.used) * 2ull).c_str(),
                     thousands((b.capacity - std::min(b.shared, b.capacity)) * 2ull).c_str());
        } else if (b.fits == 2) {
            ui::prop("Used", "%s of %s bytes in order, %s over", thousands(b.used * 2ull).c_str(), capb.c_str(), thousands((b.used - b.capacity) * 2ull).c_str());
            ui::prop("Free", "%s with repeated text shared", thousands((b.capacity - b.shared) * 2ull).c_str());
        } else {
            ui::prop("Used", "%s of %s bytes even with repeated text shared", thousands(b.shared * 2ull).c_str(), capb.c_str());
            ui::prop("Over", "%s bytes", thousands((b.shared - b.capacity) * 2ull).c_str());
        }
        ui::end_props();
    }
    if (b.fits == 2) {
        ui::status(ui::Status::Warn, "Edits fit only with shared text");
    } else if (b.fits == 0) {
        ui::status(ui::Status::Error, "Edits do not fit: shorten them");
    }
    if (layout_choice != 0 && !layout_fits()) {
        ui::status(ui::Status::Error, layout_choice == 1 ? "Not enough room in order" : "Not enough room even shared");
    }
    static const char* const now_names[4] = { "none", "in place", "in order", "shared" };
    static const char* const choice_names[3] = { "", "in order", "shared" };
    std::string lab = std::string("Text layout: ") + (layout_choice == 0 ? now_names[b.layout + 1] : choice_names[layout_choice]) + TK_ELLIPSIS;
    if (ui::button(lab.c_str(), 0, nullptr, "How Add to patch writes the messages")) {
        ImGui::OpenPopup("##layout");
    }
    if (ImGui::BeginPopup("##layout")) {
        static const char* const titles[3] = { "Automatic", "In order", "Shared" };
        const char* now = now_names[b.layout + 1];
        const std::string descs[3] = {
            std::string("The smallest patch: unedited messages stay where they are when they can; otherwise in order, then shared. Now: ") + now + ".",
            "Every message repacked in message order.",
            "Repacked, with identical messages and messages that end another one stored once.",
        };
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui::px(320));
        for (int i = 0; i < 3; i++) {
            ImGui::PushID(i);
            if (ImGui::RadioButton(titles[i], layout_choice == i)) {
                layout_choice = i;
                gen++; /* the patch's main.dol is built differently now */
            }
            ImGui::Indent(ui::px(26));
            ui::rich(descs[i], 0, ui::Font::Caption, p.dim);
            ImGui::Unindent(ui::px(26));
            ImGui::PopID();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }
    (void)ctx;
    ui::end_frame();
}

bool DataTab::layout_fits() const
{
    if (layout_choice == 1) {
        return budget.used <= budget.capacity;
    }
    if (layout_choice == 2) {
        return budget.shared <= budget.capacity;
    }
    return budget.fits != 0;
}

/* ---- the centre: a table ------------------------------------------------------------------------------------------------------------ */

void DataTab::compute_widths(const FkdTable* t)
{
    std::string key = std::to_string(view) + "|" + std::to_string(gen) + "|" + std::to_string(ui::scale());
    if (key == widths_key) {
        return;
    }
    widths_key = key;
    col_w.assign((size_t)t->nf, 0.0f);
    ImFont* body = ui::font(ui::Font::Body);
    ImFont* bodyb = ui::font(ui::Font::BodyBold);
    ImFont* mono = ui::font(ui::Font::Mono);
    ImFont* hf = ui::font(ui::Font::CaptionBold);
    auto tw = [](ImFont* f, const std::string& s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s.c_str()).x; };
    float name_max = tw(body, t->name_text >= 0 ? "Name" : "Row");
    float id_max = tw(mono, "0x00");
    std::vector<float> val((size_t)t->nf, 0.0f);
    for (int r = 0; r < t->rows; r++) {
        if (!fkd_row_exists(t, r)) {
            continue;
        }
        char name[200];
        fkd_row_name(db, t, r, name, sizeof(name));
        name_max = std::max(name_max, tw(body, name));
        id_max = std::max(id_max, tw(mono, row_id_text(t, r)));
        for (int fi = 0; fi < t->nf; fi++) {
            const FkdField* f = &t->f[fi];
            if (is_name_field(t, f)) {
                continue;
            }
            std::string s = cell_text(t, r, f, true);
            float w = tw(mono_field(f) ? mono : (fkd_changed(db, t, r, f) ? bodyb : body), s);
            if (f->type == FKD_T_RGBA) {
                w += ImGui::GetFrameHeight();
            }
            val[(size_t)fi] = std::max(val[(size_t)fi], w);
        }
    }
    float pad = ui::px(16);
    for (int fi = 0; fi < t->nf; fi++) {
        const FkdField* f = &t->f[fi];
        std::istringstream in(f->label);
        float word = 0;
        for (std::string wd; in >> wd;) {
            word = std::max(word, tw(hf, wd));
        }
        float lab = std::max(word, tw(hf, f->label) * 0.55f);
        float cap = f->width == 0 ? ui::px(280) : ui::px(240);
        float inner = std::max(ui::px(40) - pad, std::min(cap, std::max(val[(size_t)fi], lab)));
        /* the header wraps to two lines at most: the column is as wide as the wider of them (up to the cap), so no label is cut in a word */
        for (const std::string& ln : wrap2(f->label, inner, hf)) {
            inner = std::max(inner, std::min(cap, tw(hf, ln)));
        }
        col_w[(size_t)fi] = std::round(inner + pad);
    }
    name_w = std::round(std::min(ui::px(260), name_max) + pad);
    id_w = std::round(id_max + pad);
}

void DataTab::draw_table(Context& ctx, const FkdTable* t)
{
    const ui::Palette& p = ui::pal();
    TableView& v = tv();
    std::vector<int> rows = visible_rows(t);
    int all_rows = 0;
    for (int r = 0; r < t->rows; r++) {
        all_rows += fkd_row_exists(t, r);
    }
    char sub[48];
    if ((int)rows.size() == all_rows) {
        std::snprintf(sub, sizeof(sub), "%s rows", thousands((uint64_t)all_rows).c_str());
    } else {
        std::snprintf(sub, sizeof(sub), "%zu of %s rows", rows.size(), thousands((uint64_t)all_rows).c_str());
    }
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.height = -1.0f;
    std::string title = table_name(t) + "##tbl";
    if (!ui::begin_frame(title.c_str(), fo)) {
        ui::end_frame();
        return;
    }
    if (!import_report.empty()) {
        ui::banner(ui::Status::Warn, "Import", import_report.substr(0, import_report.find('\n')));
        if (ui::link("Dismiss", "Hide this note (the log keeps every line)")) {
            import_report.clear();
        }
    }
    /* the description: its first sentence on one line, the whole text as a tooltip */
    {
        std::string doc = t->doc;
        float w = ImGui::GetContentRegionAvail().x;
        if (t->readonly) {
            ui::status(ui::Status::Info, "Read only");
            ImGui::SameLine(0, ui::px(8));
            w = ImGui::GetContentRegionAvail().x;
        }
        ImFont* c12 = ui::font(ui::Font::Caption);
        std::string line = doc;
        if (c12->CalcTextSizeA(c12->FontSize, FLT_MAX, 0, line.c_str()).x > w) {
            while (line.size() > 4 && c12->CalcTextSizeA(c12->FontSize, FLT_MAX, 0, (line + TK_ELLIPSIS).c_str()).x > w) {
                line.pop_back();
            }
            line += TK_ELLIPSIS;
        }
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(c12);
        ImGui::TextColored(ui::v4(p.dim), "%s", line.c_str());
        ImGui::PopFont();
        if (line != doc) {
            ui::tooltip(doc.c_str());
        }
    }
    /* filter, edited rows, the column groups */
    {
        ui::input_filter("##rowfilter", composite_ids(t) ? "Filter rows: name or id (3 or 3.1)" : "Filter rows: name or id", v.filter, sizeof(v.filter), ui::px(230));
        ImGui::SameLine(0, ui::px(14));
        ui::checkbox("Edited rows only", &v.edited_only);
        if (t->groups[1] != nullptr) {
            /* the column groups on this one line, in their order; those that do not fit go into a "Columns..." popup (the last
             * groups first), so the toggles never wrap to a line of their own */
            std::vector<size_t> gs;
            for (size_t g = 0; g < v.groups_on.size(); g++) {
                bool any = false;
                for (int fi = 0; fi < t->nf; fi++) {
                    any = any || (t->f[fi].group == g && !is_name_field(t, &t->f[fi]));
                }
                if (any) { /* a group with only the name column has no toggle */
                    gs.push_back(g);
                }
            }
            const float sp = ui::px(10);
            const float box_gap = std::round(ui::px(14)) + ui::px(6);
            const float more_w = ui::button_width("Columns" TK_ELLIPSIS);
            ImFont* cf = ui::font(ui::Font::Caption);
            const float cap_w = cf->CalcTextSizeA(cf->FontSize, FLT_MAX, 0, "Columns").x;
            ImGui::SameLine(0, ui::px(14));
            const float right_edge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            float x = ImGui::GetCursorScreenPos().x + 1.0f + ui::px(12) + cap_w;
            size_t inline_n = 0;
            {
                float total = 0;
                for (size_t k = 0; k < gs.size(); k++) {
                    total += sp + box_gap + ImGui::CalcTextSize(t->groups[gs[k]]).x;
                }
                if (x + total <= right_edge) {
                    inline_n = gs.size();
                } else {
                    float used = 0;
                    for (size_t k = 0; k < gs.size(); k++) {
                        float w = sp + box_gap + ImGui::CalcTextSize(t->groups[gs[k]]).x;
                        if (x + used + w + sp + more_w > right_edge) {
                            break;
                        }
                        used += w;
                        inline_n = k + 1;
                    }
                }
            }
            ImVec2 q = ImGui::GetCursorScreenPos();
            float h = ImGui::GetFrameHeight();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(std::floor(q.x) + 0.5f, q.y + ui::px(3)), ImVec2(std::floor(q.x) + 0.5f, q.y + h - ui::px(3)), p.line, 1.0f);
            ImGui::Dummy(ImVec2(1, h));
            ImGui::SameLine(0, ui::px(12));
            ImGui::AlignTextToFramePadding();
            ImGui::PushFont(cf);
            ImGui::TextColored(ui::v4(p.dim), "Columns");
            ImGui::PopFont();
            for (size_t k = 0; k < inline_n; k++) {
                size_t g = gs[k];
                bool on = v.groups_on[g];
                ImGui::SameLine(0, sp);
                if (ui::checkbox(t->groups[g], &on)) {
                    v.groups_on[g] = on;
                }
            }
            if (inline_n < gs.size()) {
                std::string tip = "More column groups: ";
                for (size_t k = inline_n; k < gs.size(); k++) {
                    tip += std::string(k > inline_n ? ", " : "") + t->groups[gs[k]] + (v.groups_on[gs[k]] ? "" : " (hidden)");
                }
                ImGui::SameLine(0, sp);
                if (ui::button("Columns" TK_ELLIPSIS, 0, nullptr, tip.c_str()) || open_more_cols) {
                    open_more_cols = false;
                    ImGui::OpenPopup("##morecols");
                }
                ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + ui::px(2)));
                if (ImGui::BeginPopup("##morecols")) {
                    if (close_small > 0) {
                        ImGui::CloseCurrentPopup();
                    }
                    for (size_t k = inline_n; k < gs.size(); k++) {
                        size_t g = gs[k];
                        bool on = v.groups_on[g];
                        if (ui::checkbox(t->groups[g], &on)) {
                            v.groups_on[g] = on;
                        }
                    }
                    ImGui::EndPopup();
                }
            }
        }
    }
    /* the columns as shown: grouped (the group row names each group once), in member order within a group */
    std::vector<int> fields = visible_fields(t);
    {
        std::vector<int> first(32, 1 << 20); /* each group where its first shown member is */
        for (size_t k = 0; k < fields.size(); k++) {
            int g = t->f[fields[k]].group;
            if (g < 32) {
                first[(size_t)g] = std::min(first[(size_t)g], (int)k);
            }
        }
        std::stable_sort(fields.begin(), fields.end(), [&](int a, int b) { return first[t->f[a].group & 31] < first[t->f[b].group & 31]; });
    }
    compute_widths(t);
    const int ncols = 2 + (int)fields.size();
    bool grouped = false;
    for (size_t c = 1; c < fields.size(); c++) {
        grouped = grouped || t->f[fields[c]].group != t->f[fields[0]].group;
    }
    float hint_h = ui::font(ui::Font::Caption)->FontSize + ImGui::GetStyle().ItemSpacing.y + ui::px(2);
    float well_h = std::max(ui::px(80), ImGui::GetContentRegionAvail().y - hint_h);
    const float row_h = std::round(ui::font(ui::Font::Body)->FontSize + ui::px(8));
    const float cell_pad = std::round((row_h - ui::font(ui::Font::Body)->FontSize) * 0.5f);
    const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);
    ImFont* hf = ui::font(ui::Font::CaptionBold);
    if (ui::begin_well("##gridwell", ImVec2(0, well_h))) {
        ImGuiTableFlags flags = ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Resizable;
        if (ui::begin_table("##grid", ncols, flags, ImVec2(0, -1))) {
            ImGui::TableSetupScrollFreeze(2, grouped ? 2 : 1);
            ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, id_w);
            ImGui::TableSetupColumn(t->name_text >= 0 ? "Name" : "Row", ImGuiTableColumnFlags_WidthFixed, name_w);
            for (int fi : fields) {
                ImGui::TableSetupColumn(t->f[fi].label, ImGuiTableColumnFlags_WidthFixed, col_w[(size_t)fi]);
            }
            ImGuiTable* tbl = ImGui::GetCurrentTable();
            auto group_start = [&](int c) { return c >= 2 && (c == 2 || t->f[fields[(size_t)c - 2]].group != t->f[fields[(size_t)c - 3]].group); };
            auto vline = [&](int c) {
                if (grouped && group_start(c)) {
                    ImRect r = ImGui::TableGetCellBgRect(tbl, c);
                    ImGui::GetWindowDrawList()->AddLine(ImVec2(std::floor(r.Min.x) + 0.5f, r.Min.y), ImVec2(std::floor(r.Min.x) + 0.5f, r.Max.y), p.line, 1.0f);
                }
            };
            /* the group row: each group's name once over all its columns (no dividers inside a group), the name staying in view while
             * the table scrolls sideways; drawn from the first (frozen, always shown) column, so a group whose first column has scrolled
             * out of view keeps its name */
            if (grouped) {
                ImFont* gf = ui::font(ui::Font::Caption);
                ImGui::TableNextRow(ImGuiTableRowFlags_Headers, std::round(gf->FontSize + ui::px(8)));
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, p.panel);
                if (ImGui::TableSetColumnIndex(0)) {
                    const float frozen_x = tbl->Columns[1].MaxX;
                    const float clip_x1 = tbl->InnerClipRect.Max.x;
                    ImRect row = ImGui::TableGetCellBgRect(tbl, 0);
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    /* the table's column dividers (it is resizable) run through every row: this band covers them, then draws only the
                     * lines between groups (and the frozen columns' edge) */
                    dl->PushClipRect(ImVec2(tbl->WorkRect.Min.x, row.Min.y), ImVec2(clip_x1, row.Max.y), false);
                    dl->AddRectFilled(ImVec2(tbl->WorkRect.Min.x, row.Min.y), ImVec2(clip_x1, row.Max.y), p.panel);
                    dl->AddLine(ImVec2(std::floor(frozen_x) - 0.5f, row.Min.y), ImVec2(std::floor(frozen_x) - 0.5f, row.Max.y), p.line, 1.0f);
                    dl->PopClipRect();
                    dl->PushClipRect(ImVec2(frozen_x, row.Min.y), ImVec2(clip_x1, row.Max.y), false);
                    for (int c = 2; c < ncols; c++) {
                        if (!group_start(c)) {
                            continue;
                        }
                        int last = c;
                        while (last + 1 < ncols && !group_start(last + 1)) {
                            last++;
                        }
                        float gx0 = tbl->Columns[c].MinX, gx1 = tbl->Columns[last].MaxX;
                        float x0 = std::max(gx0, frozen_x), x1 = std::min(gx1, clip_x1);
                        if (x1 - x0 > ui::px(20)) {
                            const char* gname = t->groups[t->f[fields[(size_t)c - 2]].group];
                            std::string shown = ui::fit(gname, x1 - x0 - ui::px(16), ui::Font::Caption);
                            dl->AddText(gf, gf->FontSize, ImVec2(std::round(x0 + ui::px(8)), std::round(row.Min.y + ui::px(4))), p.dim, shown.c_str());
                        }
                        if (gx0 > frozen_x) { /* the line between two groups */
                            dl->AddLine(ImVec2(std::floor(gx0) + 0.5f, row.Min.y), ImVec2(std::floor(gx0) + 0.5f, row.Max.y), p.line, 1.0f);
                        }
                    }
                    dl->AddLine(ImVec2(frozen_x, std::floor(row.Max.y) - 0.5f), ImVec2(clip_x1, std::floor(row.Max.y) - 0.5f), p.line2, 1.0f);
                    dl->PopClipRect();
                }
            }
            /* the column names, wrapped to two lines, with what each member does */
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers, std::round(hf->FontSize * 2.0f + ui::px(10)));
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, p.panel);
            for (int c = 0; c < ncols; c++) {
                if (!ImGui::TableSetColumnIndex(c)) {
                    continue;
                }
                ImRect r = ImGui::TableGetCellBgRect(tbl, c);
                const FkdField* f = c >= 2 ? &t->f[fields[(size_t)c - 2]] : nullptr;
                const char* label = c == 0 ? "Id" : c == 1 ? (t->name_text >= 0 ? "Name" : "Row") : f->label;
                float inner = r.GetWidth() - ui::px(16);
                std::vector<std::string> lines = wrap2(label, inner, hf);
                for (std::string& ln : lines) { /* a column narrowed by hand: an ellipsis, never half a word (the tooltip has the name) */
                    ln = ui::fit(ln, std::max(1.0f, inner), ui::Font::CaptionBold);
                }
                float y = r.Max.y - ui::px(5) - hf->FontSize * (float)lines.size();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                for (const std::string& ln : lines) {
                    float lw = hf->CalcTextSizeA(hf->FontSize, FLT_MAX, 0, ln.c_str()).x;
                    float x = f != nullptr && right_aligned(f) ? r.Max.x - ui::px(8) - lw : r.Min.x + ui::px(8);
                    dl->AddText(hf, hf->FontSize, ImVec2(std::round(x), std::round(y)), p.dim, ln.c_str());
                    y += hf->FontSize;
                }
                vline(c);
                if (f != nullptr) {
                    ImGui::PushID(c);
                    ImGui::InvisibleButton("##hdr", ImVec2(std::max(1.0f, r.GetWidth() - ui::px(16)), std::max(1.0f, r.GetHeight() - ui::px(6))));
                    char range[80];
                    fkd_field_range(f, range, sizeof(range));
                    std::string tip = std::string(f->label) + "\n" + f->doc + "\nRange: " + range + "\nIn edits files: " + f->key;
                    ui::tooltip(tip.c_str());
                    ImGui::PopID();
                }
            }
            if (v.scroll_row >= 0) {
                for (size_t k = 0; k < rows.size(); k++) {
                    if (rows[k] == v.scroll_row) {
                        float target = (float)k * (row_h + ImGui::GetStyle().CellPadding.y * 2.0f);
                        ImGui::SetScrollY(std::max(0.0f, target - ImGui::GetWindowHeight() * 0.4f));
                    }
                }
                v.scroll_row = -1;
            }
            const ImU32 hit_bg = ui::mix(p.sel, p.accent, 0.5f);
            ImGuiListClipper clip;
            clip.Begin((int)rows.size(), row_h + ImGui::GetStyle().CellPadding.y * 2.0f);
            while (clip.Step()) {
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) {
                    int r = rows[(size_t)k];
                    char name[200];
                    ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
                    ImGui::PushID(r);
                    /* id and name: a click selects the row */
                    ImGui::TableSetColumnIndex(0);
                    bool row_sel = v.sel_row == r;
                    if (ImGui::Selectable("##row", row_sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, row_h))) {
                        end_edit(ctx, true);
                        v.sel_row = r;
                        v.sel_field = -1;
                    }
                    ImGui::SameLine(0, 0);
                    ImGui::PushFont(ui::font(ui::Font::Mono));
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy + cell_pad);
                    ImGui::TextUnformatted(row_id_text(t, r).c_str());
                    ImGui::PopFont();
                    ImGui::TableSetColumnIndex(1);
                    fkd_row_name(db, t, r, name, sizeof(name));
                    {
                        bool name_changed = t->name_text >= 0 && fkd_text_changed(db, t->name_text + r);
                        bool hit = find_open && hit_cur >= 0 && hit_cur < (int)hits.size() && hits[(size_t)hit_cur].row == r && hits[(size_t)hit_cur].field == -1;
                        if (name_changed) {
                            ui::edited_cell();
                        }
                        if (hit) {
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, hit_bg);
                        }
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + cell_pad);
                        bool cut = ui::text_fit(name, 0, name_changed ? p.change : p.text, t->name_text < 0);
                        if (t->name_text >= 0) {
                            char tip[400];
                            std::snprintf(tip, sizeof(tip), "%s%sMessage %d (0x%X); edit it in Messages (right click: Go to the message)", cut ? name : "",
                                          cut ? "\n" : "", t->name_text + r, t->name_text + r);
                            ui::tooltip(tip);
                            if (ImGui::BeginPopupContextItem("##namectx")) {
                                if (ImGui::MenuItem("Go to the message")) {
                                    pick_view(ntables());
                                    select_text(t->name_text + r, true);
                                }
                                ImGui::EndPopup();
                            }
                        }
                    }
                    for (int c = 0; c < (int)fields.size(); c++) {
                        int fi = fields[(size_t)c];
                        const FkdField* f = &t->f[fi];
                        bool editing = edit_row == r && edit_field == fi;
                        bool has_cell = f->width != 0 || fkd_field_message(t, r, f) >= 0;
                        ImGui::TableSetColumnIndex(c + 2);
                        vline(c + 2);
                        if (!has_cell) {
                            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + cell_pad);
                            ui::text_dim("-");
                            continue;
                        }
                        bool ch = fkd_changed(db, t, r, f) != 0;
                        bool hit = find_open && hit_cur >= 0 && hit_cur < (int)hits.size() && hits[(size_t)hit_cur].row == r && hits[(size_t)hit_cur].field == fi;
                        if (ch) {
                            ui::edited_cell();
                        }
                        if (hit) {
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, hit_bg);
                        }
                        if (v.scroll_field == fi && v.sel_row == r) {
                            ImGui::SetScrollHereX(0.5f);
                            v.scroll_field = -1;
                        }
                        ImGui::PushID(fi);
                        if (editing) {
                            ImGui::SetNextItemWidth(-1);
                            if (edit_focus) {
                                ImGui::SetKeyboardFocusHere();
                                edit_focus = false;
                            }
                            if (!edit_err.empty()) {
                                ImGui::PushStyleColor(ImGuiCol_FrameBg, p.err_ground);
                                ImGui::PushStyleColor(ImGuiCol_Border, p.err);
                            }
                            if (mono_field(f)) {
                                ImGui::PushFont(ui::font(ui::Font::Mono));
                            }
                            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, std::max(0.0f, std::floor((row_h - ImGui::GetFontSize()) * 0.5f))));
                            bool enter = ImGui::InputText("##edit", edit_buf, sizeof(edit_buf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                            ImGui::PopStyleVar();
                            if (mono_field(f)) {
                                ImGui::PopFont();
                            }
                            if (!edit_err.empty()) {
                                ImGui::PopStyleColor(2);
                                ui::tooltip(edit_err.c_str());
                            }
                            bool active = ImGui::IsItemActive();
                            int move = 0;
                            if (active && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                                edit_row = edit_field = -1;
                                edit_err.clear();
                            } else if (active && ImGui::IsKeyPressed(ImGuiKey_UpArrow, false)) {
                                move = -1;
                            } else if (active && ImGui::IsKeyPressed(ImGuiKey_DownArrow, false)) {
                                move = 1;
                            } else if (active && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
                                move = ImGui::GetIO().KeyShift ? -2 : 2;
                            }
                            if (enter || move != 0) {
                                if (commit_edit(ctx)) {
                                    edit_row = edit_field = -1;
                                    pending_move = move;
                                    if (move != 0) {
                                        /* the next cell: rows and columns as shown */
                                        int nk = k + (move == 1 ? 1 : (move == -1 ? -1 : 0));
                                        int nc = c + (move == 2 ? 1 : (move == -2 ? -1 : 0));
                                        if (nk >= 0 && nk < (int)rows.size() && nc >= 0 && nc < (int)fields.size()) {
                                            begin_edit(t, rows[(size_t)nk], fields[(size_t)nc]);
                                            v.scroll_row = move == 1 || move == -1 ? rows[(size_t)nk] : -1;
                                        }
                                    }
                                } else {
                                    edit_focus = true;
                                }
                            } else if (!active && edit_row == r && edit_field == fi && !edit_focus && ImGui::IsItemDeactivated()) {
                                /* clicked elsewhere: keep the value when it is good */
                                if (commit_edit(ctx)) {
                                    edit_row = edit_field = -1;
                                }
                            }
                        } else {
                            std::string s = cell_text(t, r, f, true);
                            bool sel = v.sel_row == r && v.sel_field == fi;
                            ImVec2 cp = ImGui::GetCursorScreenPos();
                            float cw = ImGui::GetContentRegionAvail().x;
                            if (f->type == FKD_T_RGBA) {
                                /* a swatch of the colour; a click opens a colour picker */
                                uint32_t u = (uint32_t)fkd_get(db, t, r, f, 0);
                                ImVec4 col((float)(u >> 24) / 255.0f, (float)((u >> 16) & 0xFF) / 255.0f, (float)((u >> 8) & 0xFF) / 255.0f,
                                           (float)(u & 0xFF) / 255.0f);
                                float sw = row_h - ui::px(6);
                                ImGui::SetCursorScreenPos(ImVec2(cp.x, cp.y + ui::px(3)));
                                if (ImGui::ColorButton("##swatch", col, ImGuiColorEditFlags_AlphaPreviewHalf, ImVec2(sw, sw)) && !t->readonly) {
                                    end_edit(ctx, true);
                                    picker_rgba[0] = col.x;
                                    picker_rgba[1] = col.y;
                                    picker_rgba[2] = col.z;
                                    picker_rgba[3] = col.w;
                                    ImGui::OpenPopup("##picker");
                                }
                                if (ImGui::BeginPopup("##picker")) {
                                    ImGui::TextUnformatted(f->label);
                                    ImGui::ColorPicker4("##pick", picker_rgba, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_DisplayRGB);
                                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                                        char hex[16];
                                        auto b8 = [](float x) { return (unsigned)std::max(0, std::min(255, (int)(x * 255.0f + 0.5f))); };
                                        std::snprintf(hex, sizeof(hex), "#%02X%02X%02X%02X", b8(picker_rgba[0]), b8(picker_rgba[1]), b8(picker_rgba[2]),
                                                      b8(picker_rgba[3]));
                                        set_cell(ctx, t, r, f, hex, true);
                                    }
                                    ui::text_dim("Changes are kept when you let go of the mouse.");
                                    ImGui::EndPopup();
                                }
                                ImGui::SameLine(0, ui::px(4));
                                cp = ImGui::GetCursorScreenPos();
                                cp.y -= ui::px(3);
                                cw = ImGui::GetContentRegionAvail().x;
                                ImGui::SetCursorScreenPos(cp);
                            }
                            if (ImGui::Selectable("##v", false, ImGuiSelectableFlags_AllowOverlap, ImVec2(cw, row_h))) {
                                end_edit(ctx, true);
                                v.sel_row = r;
                                v.sel_field = fi;
                                if (t->readonly) {
                                    last_refusal = std::string(t->title) + " is read-only";
                                } else if (edit_row < 0) {
                                    begin_edit(t, r, fi);
                                }
                            }
                            bool hovered = ImGui::IsItemHovered();
                            /* the value */
                            ImFont* vf = ui::font(mono_field(f) ? ui::Font::Mono : ch ? ui::Font::BodyBold : ui::Font::Body);
                            ImDrawList* dl = ImGui::GetWindowDrawList();
                            ImGui::PushFont(vf);
                            const std::string shown = ui::fit(s, std::max(1.0f, cw)); /* a long message: an ellipsis, the whole text on hover */
                            ImGui::PopFont();
                            const bool cut = shown != s;
                            float tw = vf->CalcTextSizeA(vf->FontSize, FLT_MAX, 0, shown.c_str()).x;
                            float tx = right_aligned(f) ? cp.x + cw - tw : cp.x;
                            float ty = std::round(cp.y + (row_h - vf->FontSize) * 0.5f + (mono_field(f) ? mono_dy * 0.0f : 0.0f));
                            dl->PushClipRect(ImVec2(cp.x, cp.y), ImVec2(cp.x + cw, cp.y + row_h), true);
                            dl->AddText(vf, vf->FontSize, ImVec2(std::round(std::max(cp.x, tx)), ty), ch ? p.change : p.text, shown.c_str());
                            dl->PopClipRect();
                            if (sel) {
                                ImRect cr = ImGui::TableGetCellBgRect(tbl, c + 2);
                                dl->AddRect(ImVec2(cr.Min.x + 0.5f, cr.Min.y + 0.5f), ImVec2(cr.Max.x - 0.5f, cr.Max.y - 0.5f), p.accent, 0.0f, 0, 1.0f);
                            }
                            if (hovered) {
                                char range[80], en[200];
                                int32_t o = f->width ? fkd_get(db, t, r, f, 1) : 0;
                                fkd_field_range(f, range, sizeof(range));
                                if (f->width == 0) {
                                    int m = fkd_field_message(t, r, f);
                                    FkdBuf ob = {};
                                    int w = 0;
                                    fkd_text_get(db, m, 1, &ob, &w);
                                    std::string orig = buf_str(ob);
                                    ImGui::SetTooltip("%s: %s (message %d)\n%s%s%s%s%s", name, f->label, m, cut ? one_line(s).c_str() : "", cut ? "\n" : "", f->doc,
                                                      ch ? "\nOriginal: " : "", ch ? one_line(orig).c_str() : "");
                                } else {
                                    char key[96];
                                    std::string extra;
                                    fkd_field_key(t, r, f, key, sizeof(key));
                                    fkd_value_name(db, t, r, f, f->width ? fkd_get(db, t, r, f, 0) : 0, en, sizeof(en));
                                    if (f->type == FKD_T_LDESC) {
                                        int is_float = 0;
                                        const char* nm = fkd_ldesc_name(db, t, r, f, &is_float);
                                        extra = std::strcmp(nm, "unused") == 0 ? "\nThis light's type does not read this word."
                                                                               : std::string("\nFor this light: ") + nm + (is_float ? " (a float)" : " (an integer)");
                                    }
                                    if (t->readonly) {
                                        extra += "\nRead-only.";
                                    }
                                    ImGui::SetTooltip("%s: %s (%s)\n%s%s%s\nRange: %s%s%s%s%s", name, f->label, key, cut ? s.c_str() : "", cut ? "\n" : "", f->doc, range,
                                                      en[0] ? "\nMeaning: " : "", en,
                                                      ch ? ("\nOriginal: " + fmt_value(t, r, f, o)).c_str() : "", extra.c_str());
                                }
                            }
                            if (ImGui::BeginPopupContextItem("##cellctx")) {
                                if (ImGui::MenuItem("Revert this value", nullptr, false, ch)) {
                                    push_undo();
                                    fkd_revert(db, t, r, f);
                                    changed(ctx);
                                }
                                if (ImGui::MenuItem("Revert the row")) {
                                    revert_row(ctx, t, r);
                                }
                                if (ImGui::MenuItem("Copy the value")) {
                                    if (!ctx.testing()) {
                                        ImGui::SetClipboardText(cell_text(t, r, f, false).c_str());
                                    }
                                }
                                if (f->width == 0 && ImGui::MenuItem("Go to the message")) {
                                    pick_view(ntables());
                                    select_text(fkd_field_message(t, r, f), true);
                                }
                                ImGui::EndPopup();
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
            }
            clip.End();
            ui::end_table();
        }
    }
    ui::end_well();
    if (edit_row >= 0 && !edit_err.empty()) {
        ui::status(ui::Status::Error, edit_err.c_str());
    } else if (t->readonly) {
        ui::rich("Read only: shown for reference.", 0, ui::Font::Caption, p.dim);
    } else {
        ui::rich("Click a value to edit it: Enter keeps it, Up, Down and Tab move on, Esc cancels. Right click reverts a cell.", 0, ui::Font::Caption, p.dim);
    }
    ui::end_frame();
}

void DataTab::revert_row(Context& ctx, const FkdTable* t, int r)
{
    push_undo();
    for (int fj = 0; fj < t->nf; fj++) {
        if (t->f[fj].width == 0) {
            int m = fkd_field_message(t, r, &t->f[fj]);
            if (m >= 0 && fkd_text_changed(db, m)) {
                fkd_text_revert(db, m);
                text_buf_for = -1;
            }
        } else {
            fkd_revert(db, t, r, &t->f[fj]);
        }
    }
    changed(ctx);
}

/* ---- the centre: the messages --------------------------------------------------------------------------------------------------------- */

void DataTab::draw_text(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    rebuild_text_cache();
    std::string key = std::string(text_filter) + "|" + std::to_string(gen) + (text_edited_only ? "e" : "");
    if (key != text_rows_key) {
        text_rows_key = key;
        text_rows.clear();
        std::string f = lower(trim(text_filter));
        char* end = nullptr;
        long num = f.empty() ? -1 : std::strtol(f.c_str(), &end, 0);
        bool is_num = !f.empty() && end != nullptr && *end == '\0';
        for (int id = 0; id < FKD_TEXT_MESSAGES; id++) {
            if (text_edited_only && !fkd_text_changed(db, id)) {
                continue;
            }
            if (!f.empty()) {
                char role[120];
                fkd_text_role(db, id, role, sizeof(role));
                if (!(is_num && id == num) && lower(text_cache[(size_t)id]).find(f) == std::string::npos && lower(role).find(f) == std::string::npos) {
                    continue;
                }
            }
            text_rows.push_back(id);
        }
    }
    char sub[48];
    if ((int)text_rows.size() == FKD_TEXT_MESSAGES) {
        std::snprintf(sub, sizeof(sub), "%s rows", thousands(FKD_TEXT_MESSAGES).c_str());
    } else {
        std::snprintf(sub, sizeof(sub), "%zu of %s rows", text_rows.size(), thousands(FKD_TEXT_MESSAGES).c_str());
    }
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.height = -1.0f;
    if (!ui::begin_frame("Messages##msgs", fo)) {
        ui::end_frame();
        return;
    }
    if (!import_report.empty()) {
        ui::banner(ui::Status::Warn, "Import", import_report.substr(0, import_report.find('\n')));
        if (ui::link("Dismiss", "Hide this note (the log keeps every line)")) {
            import_report.clear();
        }
    }
    ImGui::AlignTextToFramePadding();
    ui::rich("Every message of the game's text bank. In the list a line break is `[100]`, `[n]` is glyph n and `[[` a bracket.", 0, ui::Font::Caption, p.dim);
    ui::input_filter("##textfilter", "Filter: text, id or what it is", text_filter, sizeof(text_filter), ui::px(260));
    ImGui::SameLine(0, ui::px(14));
    ui::checkbox("Edited rows only", &text_edited_only);

    float editor_h = text_sel >= 0 ? ui::px(200) : ui::px(30);
    float list_h = std::max(ui::px(140), ImGui::GetContentRegionAvail().y - editor_h);
    const ImU32 hit_bg = ui::mix(p.sel, p.accent, 0.5f);
    const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);
    if (ui::begin_well("##textwell", ImVec2(0, list_h))) {
        if (ui::begin_table("##texts", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit, ImVec2(0, -1))) {
            ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, ui::px(110));
            ImGui::TableSetupColumn("What it is", ImGuiTableColumnFlags_WidthFixed, ui::px(220));
            ImGui::TableSetupColumn("Text", ImGuiTableColumnFlags_WidthStretch);
            static const char* const names[3] = { "Id", "What it is", "Text" };
            static const char* const tips[3] = { "The message's number (decimal, then hex)", "The table row that shows the message, when one does",
                                                 "The text in the toolkit's notation" };
            ui::table_headers(names, 3, nullptr, tips);
            const float rh = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().CellPadding.y * 2.0f - ImGui::GetStyle().ItemSpacing.y;
            if (text_scroll >= 0) {
                for (size_t k = 0; k < text_rows.size(); k++) {
                    if (text_rows[k] == text_scroll) {
                        ImGui::SetScrollY(std::max(0.0f, (float)k * rh - list_h * 0.4f));
                    }
                }
                text_scroll = -1;
            }
            ImGuiListClipper clip;
            clip.Begin((int)text_rows.size(), rh);
            while (clip.Step()) {
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) {
                    int id = text_rows[(size_t)k];
                    char lab[48], role[120];
                    bool ch = fkd_text_changed(db, id) != 0;
                    bool hit = find_open && hit_cur >= 0 && hit_cur < (int)hits.size() && hits[(size_t)hit_cur].row == id;
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::PushID(id);
                    if (ui::selectable_row("##m", text_sel == id)) {
                        apply_text_editor(ctx);
                        select_text(id, false);
                    }
                    ImGui::PushFont(ui::font(ui::Font::Mono));
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                    std::snprintf(lab, sizeof(lab), "%d 0x%03X", id, id);
                    ImGui::TextUnformatted(lab);
                    ImGui::PopFont();
                    ImGui::TableSetColumnIndex(1);
                    fkd_text_role(db, id, role, sizeof(role));
                    ui::text_fit(role, 0, p.dim);
                    ImGui::TableSetColumnIndex(2);
                    if (ch) {
                        ui::edited_cell();
                    }
                    if (hit) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, hit_bg);
                    }
                    ui::text_fit(text_cache[(size_t)id], 0, ch ? p.change : p.text);
                    ImGui::PopID();
                }
            }
            clip.End();
            ui::end_table();
        }
    }
    ui::end_well();
    /* the editor and the original, side by side */
    if (text_sel < 0) {
        ui::rich("Select a message to edit it.", 0, ui::Font::Caption, p.dim);
        ui::end_frame();
        return;
    }
    if (text_buf_for != text_sel) {
        FkdBuf b = {};
        int w = 0;
        fkd_text_get(db, text_sel, 0, &b, &w);
        text_buf = buf_str(b);
        text_wide = w != 0;
        text_buf_for = text_sel;
        text_err.clear();
    }
    bool locked = text_sel < FKD_TEXT_FIRST_EDITABLE;
    float half = std::floor((ImGui::GetContentRegionAvail().x - ui::px(12)) * 0.5f);
    float box_h = std::max(ui::px(80), ImGui::GetContentRegionAvail().y - ui::px(74));
    ImFont* c12 = ui::font(ui::Font::Caption);
    float x0 = ImGui::GetCursorPosX();
    ImGui::PushFont(c12);
    ImGui::TextColored(ui::v4(p.dim), "Text");
    ImGui::SameLine(x0 + half + ui::px(12));
    ImGui::TextColored(ui::v4(p.dim), "Original");
    ImGui::PopFont();
    struct Cb {
        static int resize(ImGuiInputTextCallbackData* d)
        {
            if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                std::string* s = (std::string*)d->UserData;
                s->resize((size_t)d->BufTextLen);
                d->Buf = s->data();
            }
            return 0;
        }
    };
    ImGui::BeginDisabled(locked);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, p.well);
    ImGui::InputTextMultiline("##msg", text_buf.data(), text_buf.capacity() + 1, ImVec2(half, box_h), ImGuiInputTextFlags_CallbackResize, Cb::resize, &text_buf);
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    bool deact = ImGui::IsItemDeactivatedAfterEdit();
    bool ctrl_enter = ImGui::IsItemFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    if (!locked && (deact || ctrl_enter)) {
        apply_text_editor(ctx);
    }
    ImGui::SameLine(0, ui::px(12));
    {
        FkdBuf ob = {};
        int ow = 0;
        fkd_text_get(db, text_sel, 1, &ob, &ow);
        std::string orig = buf_str(ob);
        if (ui::begin_well("##orig", ImVec2(half, box_h))) {
            ImGui::SetCursorPos(ImVec2(ui::px(7), ui::px(4)));
            ImGui::PushTextWrapPos(half - ui::px(8));
            ImGui::TextColored(ui::v4(p.dim), "%s", orig.c_str());
            ImGui::PopTextWrapPos();
        }
        ui::end_well();
    }
    /* live check and measures */
    uint16_t codes[FKD_TEXT_MAX_GLYPHS + 64];
    char why[300] = "";
    int n = fkd_text_to_codes(db, text_buf.c_str(), text_wide ? 1 : 0, codes, FKD_TEXT_MAX_GLYPHS + 1, why, sizeof(why));
    if (!text_err.empty()) {
        ui::status(ui::Status::Error, ("Not applied: " + text_err).c_str());
    } else if (n < 0) {
        ui::status(ui::Status::Error, why);
    } else {
        int w = 0, lines = 0;
        char advice[300], m[200];
        uint16_t oc[FKD_TEXT_MAX_GLYPHS + 512];
        int on = fkd_text_codes(db, text_sel, 1, oc, FKD_TEXT_MAX_GLYPHS + 512);
        fkd_text_metrics(db, codes, n, &w, &lines);
        fkd_text_advice(db, text_sel, codes, n, advice, sizeof(advice));
        std::snprintf(m, sizeof(m), "%d glyphs (%d bytes; the original has %d), %d line%s, widest line %d pixels", n, n * 2, on, lines, lines == 1 ? "" : "s", w);
        ui::rich(m, 0, ui::Font::Caption, p.dim);
        if (advice[0] != '\0') {
            ui::status(ui::Status::Warn, advice);
        }
    }
    ui::rich("Edits are kept when you leave the box (or Ctrl+Enter). Plain ASCII; Enter makes a line break; `[n]` writes glyph n; `[[` is a `[`.", 0,
             ui::Font::Caption, p.dim);
    ui::end_frame();
}

/* ---- the right column: the record, what uses it, the changes ---------------------------------------------------------------------- */

void DataTab::draw_inspector(Context& ctx, float height)
{
    const ui::Palette& p = ui::pal();
    ui::FrameOpts fo;
    fo.height = height;
    fo.scroll = true;
    if (text_view()) {
        char sub[24] = "";
        if (text_sel >= 0) {
            std::snprintf(sub, sizeof(sub), "`0x%03X`", text_sel);
        }
        fo.sub = sub;
        fo.sub_color = p.text;
        if (ui::begin_frame("Message##insp", fo)) {
            if (text_sel < 0) {
                ui::empty_state("Nothing selected", "Click a message in the list to edit it and see its original.");
            } else {
                char role[120];
                fkd_text_role(db, text_sel, role, sizeof(role));
                ImGui::PushFont(ui::font(ui::Font::BodyBold));
                ImGui::TextWrapped("%s", role[0] != '\0' ? role : ("Message " + std::to_string(text_sel)).c_str());
                ImGui::PopFont();
                bool locked = text_sel < FKD_TEXT_FIRST_EDITABLE;
                bool ch = fkd_text_changed(db, text_sel) != 0;
                uint16_t codes[FKD_TEXT_MAX_GLYPHS + 512], oc[FKD_TEXT_MAX_GLYPHS + 512];
                int n = fkd_text_codes(db, text_sel, 0, codes, FKD_TEXT_MAX_GLYPHS + 512);
                int on = fkd_text_codes(db, text_sel, 1, oc, FKD_TEXT_MAX_GLYPHS + 512);
                int w = 0, lines = 0;
                fkd_text_metrics(db, codes, n, &w, &lines);
                if (ui::begin_props("##msgp", 84)) {
                    ui::prop_label("Id");
                    ui::rich(std::to_string(text_sel) + ", `0x" + [&] { char b[8]; std::snprintf(b, sizeof(b), "%03X", text_sel); return std::string(b); }() + "`");
                    ui::prop_label("Glyphs");
                    ImGui::TextColored(ui::v4(ch && n != on ? p.change : p.text), "%d", n);
                    if (ch && n != on) {
                        ui::was("%d", on);
                    }
                    ui::prop("Bytes", "%d", n * 2);
                    ui::prop("Lines", "%d, widest %d pixels", lines, w);
                    ui::prop_label("Glyph set");
                    if (ui::checkbox("Full-width", &text_wide, "The game has two ASCII glyph sets: half-width (12 pixels, almost every message) and full-width (24 pixels, some headings)",
                                     !locked)) {
                        apply_text_editor(ctx);
                    }
                    if (locked) {
                        ui::prop_label("");
                        ui::rich("Messages 0 to 3 are the newline, the space and the two glyph sets: they cannot be edited.", 0, ui::Font::Caption, p.dim);
                    }
                    ui::end_props();
                }
                if (ui::button("Revert message", 0, nullptr, "This message back to the disc's text", ch)) {
                    push_undo();
                    fkd_text_revert(db, text_sel);
                    changed(ctx);
                    text_buf_for = -1;
                }
            }
        }
        ui::end_frame();
        return;
    }
    const FkdTable* t = table();
    TableView& v = tv();
    int r = v.sel_row;
    char sub[40] = "";
    if (r >= 0 && r < t->rows) {
        std::snprintf(sub, sizeof(sub), "`%s`", row_id_text(t, r).c_str());
    }
    fo.sub = sub;
    fo.sub_color = p.text;
    fo.scroll = false; /* the values scroll in a child; the raw bytes and the row's buttons stay at the frame's foot */
    std::string title = record_name(t) + "##insp";
    if (ui::begin_frame(title.c_str(), fo)) {
        if (r < 0 || r >= t->rows || !fkd_row_exists(t, r)) {
            ui::empty_state("Nothing selected", "Click a row's id or name, or a value, to see the whole record here.");
        } else {
            char name[200];
            fkd_row_name(db, t, r, name, sizeof(name));
            /* the record's bytes: one row (address and size, the rows on hover), or a heading, the address and rows of 8 */
            auto draw_raw = [&]() {
                uint32_t a0 = 0, a1 = 0;
                if (record_span(t, r, a0, a1) && ui::begin_props("##raw", 96)) {
                    ImFont* mc = ui::font(ui::Font::MonoCaption);
                    const size_t total = (size_t)(a1 - a0);
                    /* every byte of the record as rows of 8, for a tooltip (from byte `from`) */
                    auto rows_text = [&](size_t from) {
                        size_t all = std::min<size_t>(total, 512);
                        const uint8_t* b = fkd_db_cur_at(db, a0, all);
                        std::string s;
                        for (size_t k = from; b != nullptr && k < all; k++) {
                            char h[8];
                            std::snprintf(h, sizeof(h), (k - from) % 8 == 0 ? (k > from ? "\n%02X" : "%02X") : " %02X", b[k]);
                            s += h;
                        }
                        return s;
                    };
                    char b[32];
                    std::snprintf(b, sizeof(b), "0x%08X", a0);
                    if (insp_raw_compact) {
                        /* one row: the address and the size; the bytes in rows of 8 on hover */
                        ui::prop_label("Raw bytes");
                        ImGui::BeginGroup();
                        ui::text_mono("%s", b);
                        ImGui::SameLine(0, ui::px(8));
                        ui::text_dim("%u bytes", (unsigned)total);
                        ImGui::EndGroup();
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                            ImGui::PushFont(mc);
                            ImGui::SetTooltip("%s", rows_text(0).c_str());
                            ImGui::PopFont();
                        }
                    } else {
                        ui::prop_heading("Raw bytes");
                        ui::prop_label("Address");
                        ui::text_mono("%s", b);
                    }
                    ui::end_props();
                    /* four rows of 8 at most, across the frame's width (never cut at its edge); the rest in the last line's tooltip */
                    size_t len = insp_raw_compact ? 0 : std::min<size_t>(total, 32);
                    const uint8_t* cur = len > 0 ? fkd_db_cur_at(db, a0, len) : nullptr;
                    const uint8_t* org = len > 0 ? fkd_db_at(db, a0, len) : nullptr;
                    if (cur != nullptr && org != nullptr) {
                        const float sp = mc->CalcTextSizeA(mc->FontSize, FLT_MAX, 0, " ").x;
                        const float row_w = mc->CalcTextSizeA(mc->FontSize, FLT_MAX, 0, "00 00 00 00 00 00 00 00").x;
                        const float indent = std::max(0.0f, std::min(ui::px(106), ImGui::GetContentRegionAvail().x - row_w));
                        ImGui::PushFont(mc);
                        for (size_t o = 0; o < len; o += 8) {
                            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
                            for (size_t k = o; k < std::min(len, o + 8); k++) {
                                if (k > o) {
                                    ImGui::SameLine(0, sp);
                                }
                                ImGui::TextColored(ui::v4(cur[k] != org[k] ? p.change : p.dim), "%02X", cur[k]);
                            }
                        }
                        ImGui::PopFont();
                        if (total > len) {
                            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
                            ui::text_dim("and %u more bytes", (unsigned)(total - len));
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                                ImGui::PushFont(mc);
                                ImGui::SetTooltip("%s", rows_text(len).c_str());
                                ImGui::PopFont();
                            }
                        }
                    }
                }
            };
            /* insp_raw_compact comes from draw_panel's budget: without room, the record's bytes are on one row (their rows on hover) so
             * its values keep the room */
            if (height > 0) {
                insp_extra = std::max(0.0f, height - ImGui::GetContentRegionAvail().y);
            }
            const float foot = insp_tight ? (insp_foot_h > 0 ? std::min(insp_foot_h, ImGui::GetFrameHeightWithSpacing()) : ImGui::GetFrameHeightWithSpacing())
                               : foot_mode_h[insp_raw_compact ? 0 : 1] > 0 ? foot_mode_h[insp_raw_compact ? 0 : 1]
                               : insp_foot_h > 0                            ? insp_foot_h
                                                                            : ui::px(220);
            const float vals_h = std::max(ui::px(60), std::floor(ImGui::GetContentRegionAvail().y - foot - ImGui::GetStyle().ItemSpacing.y));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::BeginChild("##recvals", ImVec2(0, vals_h), ImGuiChildFlags_NavFlattened);
            ImGui::PopStyleVar();
            ImGui::PushFont(ui::font(ui::Font::BodyBold));
            ImGui::TextWrapped("%s", name);
            ImGui::PopFont();
            if (ui::begin_props("##rec", 96)) {
                /* the groups in the order of their first member, as the table shows them */
                std::vector<int> order;
                for (int fi = 0; fi < t->nf; fi++) {
                    if (!is_name_field(t, &t->f[fi]) && std::find(order.begin(), order.end(), (int)t->f[fi].group) == order.end()) {
                        order.push_back(t->f[fi].group);
                    }
                }
                for (int g : order) {
                    bool head = false;
                    for (int fi = 0; fi < t->nf; fi++) {
                        const FkdField* f = &t->f[fi];
                        if (f->group != g || is_name_field(t, f)) {
                            continue;
                        }
                        if (f->width == 0 && fkd_field_message(t, r, f) < 0) {
                            continue;
                        }
                        if (!head && t->groups[1] != nullptr) {
                            ui::prop_heading(t->groups[g]);
                        }
                        head = true;
                        bool ch = fkd_changed(db, t, r, f) != 0;
                        ui::prop_label(f->label);
                        std::string s = cell_text(t, r, f, true);
                        ImGui::PushFont(ui::font(mono_field(f) ? ui::Font::Mono : ch ? ui::Font::BodyBold : ui::Font::Body));
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(ui::v4(ch ? p.change : p.text), "%s", s.c_str());
                        ImGui::PopTextWrapPos();
                        ImGui::PopFont();
                        if (ch) {
                            if (f->width != 0) {
                                ui::was("%s", fmt_value(t, r, f, fkd_get(db, t, r, f, 1)).c_str());
                            } else {
                                ui::was("edited");
                            }
                        }
                        if (v.sel_field == fi) {
                            ImVec2 a = ImGui::GetItemRectMin();
                            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x - ui::px(8), a.y), ImVec2(a.x - ui::px(6), ImGui::GetItemRectMax().y), p.accent);
                        }
                    }
                }
                ui::end_props();
            }
            if (insp_tight) { /* a short column: the bytes' row scrolls with the values */
                draw_raw();
            }
            vals_nat = std::ceil(ImGui::GetCursorPosY());
            ImGui::EndChild();
            /* the foot: the record's bytes, then Open model and Revert row (always in view) */
            ImGui::BeginGroup();
            if (!insp_tight) {
                draw_raw();
            }
            bool any = false;
            for (int fi = 0; fi < t->nf && !any; fi++) {
                const FkdField* f = &t->f[fi];
                if (f->width == 0) {
                    int m = fkd_field_message(t, r, f);
                    any = m >= 0 && fkd_text_changed(db, m);
                } else {
                    any = fkd_changed(db, t, r, f) != 0;
                }
            }
            bool model = std::strcmp(t->key, "monster") == 0 && ctx.has_disc() && find_entry(ctx.disc().cat, "monster:" + std::to_string(r)) >= 0;
            if (model) {
                if (ui::button("Open model", 0, nullptr, "Show this monster in the Model Viewer", !ctx.engine_busy())) {
                    viewer_show_entry(ctx, find_entry(ctx.disc().cat, "monster:" + std::to_string(r)));
                }
            }
            float rw = ui::button_width("Revert row");
            if (model) {
                ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - rw));
            }
            if (ui::button("Revert row", 0, nullptr, "Every value of this row back to the disc's", any && !t->readonly)) {
                revert_row(ctx, t, r);
            }
            ImGui::EndGroup();
            insp_foot_h = std::ceil(ImGui::GetItemRectSize().y);
            if (!insp_tight) {
                foot_mode_h[insp_raw_compact ? 0 : 1] = insp_foot_h;
            }
        }
    }
    ui::end_frame();
}

void DataTab::draw_used_by(Context& ctx, float cap)
{
    const ui::Palette& p = ui::pal();
    refresh_refs();
    if (refs.empty()) {
        return;
    }
    /* as tall as its content, at most `cap` (then it scrolls): the record above keeps its room */
    ui::FrameOpts fo;
    fo.scroll = true;
    if (used_nat > 0) {
        fo.height = std::min(cap, std::round(ui::font(ui::Font::FrameTitle)->FontSize + used_nat + ui::px(6)));
    }
    char sub[48] = "";
    bool folded = false;
    if (insp_tight) {
        /* a very short column: folded to its title (the count of rows that refer), a chevron on the border opens it */
        if (!open_used_all.empty()) {
            used_tight_open = true;
        }
        folded = !used_tight_open;
        std::snprintf(sub, sizeof(sub), "%zu", refs.size());
        fo.sub = sub;
        fo.header = [this]() {
            if (ui::icon_button("##usedfold", used_tight_open ? ui::Icon::ChevronDown : ui::Icon::ChevronRight,
                                used_tight_open ? "Fold Used by (the record keeps the room)" : "Open Used by")) {
                used_tight_open = !used_tight_open;
            }
        };
        if (folded) {
            fo.height = 0;
            fo.scroll = false;
        }
    }
    if (ui::begin_frame("Used by", fo) && !folded) {
        /* grouped by table: the count and the first rows as links */
        std::vector<std::string> groups;
        for (const Ref& r : refs) {
            if (std::find(groups.begin(), groups.end(), r.group) == groups.end()) {
                groups.push_back(r.group);
            }
        }
        if (used_compact) {
            /* a short column: one link per kind with its count ("Enemy armies 113"), wrapped; each lists every one */
            const float right_edge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            bool first = true;
            for (const std::string& g : groups) {
                int n = 0;
                for (const Ref& r : refs) {
                    n += r.group == g;
                }
                std::string label = g + " " + std::to_string(n);
                if (!first && ImGui::GetItemRectMax().x + ui::px(14) + ImGui::CalcTextSize(label.c_str()).x <= right_edge) {
                    ImGui::SameLine(0, ui::px(14));
                }
                first = false;
                ImGui::PushID(g.c_str());
                std::string tip = "List every one (" + std::to_string(n) + ")";
                if (ui::link(label.c_str(), tip.c_str()) || open_used_all == g) {
                    used_all = g;
                    open_used_all.clear();
                    used_all_at = ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + ui::px(2));
                    used_all_top = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMin().y - ui::px(2));
                    ImGui::OpenPopup("##usedall");
                }
                draw_used_all(ctx);
                ImGui::PopID();
            }
        } else if (ui::begin_props("##used", 84)) {
            for (const std::string& g : groups) {
                ui::prop_label(g.c_str());
                int n = 0, shown = 0, line = 1;
                for (const Ref& r : refs) {
                    n += r.group == g;
                }
                /* at most two lines per kind (one when the column is short): the links that fit, then "and N more" (a link that lists
                 * every one) */
                const int max_lines = used_compact ? 1 : 2;
                const float right_edge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
                const float line_x = ImGui::GetCursorScreenPos().x;
                for (size_t i = 0; i < refs.size(); i++) {
                    const Ref& r = refs[i];
                    if (r.group != g) {
                        continue;
                    }
                    std::string label = used_label(r);
                    float lw = ImGui::CalcTextSize(label.c_str()).x;
                    bool same = shown > 0 && ImGui::GetItemRectMax().x + ui::px(8) + lw <= right_edge;
                    int at_line = shown > 0 && !same ? line + 1 : line;
                    if (at_line > max_lines) {
                        break;
                    }
                    if (at_line == max_lines && n - shown > 1) { /* the last line keeps room for "and N more" */
                        char more[32];
                        std::snprintf(more, sizeof(more), "and %d more", n - shown - 1);
                        float x_end = (same ? ImGui::GetItemRectMax().x + ui::px(8) : line_x) + lw;
                        if (x_end + ui::px(8) + ImGui::CalcTextSize(more).x > right_edge) {
                            break;
                        }
                    }
                    ImGui::PushID((int)i);
                    if (same) {
                        ImGui::SameLine(0, ui::px(8));
                    }
                    line = at_line;
                    if (ui::link(label.c_str(), r.msg >= 0 ? "Open the message" : "Go to the row")) {
                        used_go(ctx, r);
                    }
                    ImGui::PopID();
                    shown++;
                }
                if (shown < n) {
                    char more[32];
                    std::snprintf(more, sizeof(more), shown == 0 ? "all %d" : "and %d more", n - shown);
                    if (shown > 0 && ImGui::GetItemRectMax().x + ui::px(8) + ImGui::CalcTextSize(more).x <= right_edge) {
                        ImGui::SameLine(0, ui::px(8));
                    }
                    ImGui::PushID(g.c_str());
                    if (ui::link(more, "List every one") || open_used_all == g) {
                        used_all = g;
                        open_used_all.clear();
                        used_all_at = ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + ui::px(2));
                        used_all_top = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMin().y - ui::px(2));
                        ImGui::OpenPopup("##usedall");
                    }
                    draw_used_all(ctx);
                    ImGui::PopID();
                }
            }
            ui::end_props();
        }
        (void)p;
        used_nat = ImGui::GetCursorPosY() + ImGui::GetScrollY();
    }
    ui::end_frame();
}

std::string DataTab::used_label(const Ref& r)
{
    char b[32];
    if (r.msg >= 0) {
        std::snprintf(b, sizeof(b), "0x%03X", r.msg);
        return std::string(b) + " " + lower(r.f->label);
    }
    if (text_view()) {
        return row_id_text(r.t, r.row) + " " + lower(r.f->label);
    }
    return row_id_text(r.t, r.row);
}

void DataTab::used_go(Context& ctx, const Ref& r)
{
    if (r.msg >= 0) {
        apply_text_editor(ctx);
        pick_view(ntables());
        select_text(r.msg, true);
    } else {
        go_to_cell(r.t, r.row, (int)(r.f - r.t->f));
    }
}

/* Used by's "and N more": every reference of one kind, as links (a click goes there and closes the list). */
void DataTab::draw_used_all(Context& ctx)
{
    /* under the link, right-aligned with it; above it when there is more room there; never past the window's edges, and it scrolls
     * when the list is longer than the room */
    {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float margin = ui::px(8);
        const float below = vp->WorkPos.y + vp->WorkSize.y - used_all_at.y - margin;
        const float above = used_all_top.y - vp->WorkPos.y - margin;
        const bool up = below < ui::px(240) && above > below;
        const float max_w = std::min(ui::px(520), vp->WorkSize.x - 2 * margin);
        const float max_h = std::max(ui::px(80), std::min(ui::px(420), up ? above : below));
        /* right-aligned with the link, unless that runs past the left edge */
        const bool left = used_all_at.x - max_w < vp->WorkPos.x + margin;
        const float x = left ? std::max(vp->WorkPos.x + margin, used_all_top.x) : used_all_at.x;
        ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(ui::px(260), max_w), 0), ImVec2(max_w, max_h));
        ImGui::SetNextWindowPos(ImVec2(x, up ? used_all_top.y : used_all_at.y), ImGuiCond_Always, ImVec2(left ? 0.0f : 1.0f, up ? 1.0f : 0.0f));
    }
    if (!ImGui::BeginPopup("##usedall")) {
        return;
    }
    if (close_small > 0) {
        ImGui::CloseCurrentPopup();
    }
    int n = 0;
    for (const Ref& r : refs) {
        n += r.group == used_all;
    }
    ImGui::PushFont(ui::font(ui::Font::BodyBold));
    ImGui::Text("%s", used_all.c_str());
    ImGui::PopFont();
    ImGui::SameLine(0, ui::px(8));
    ui::text_dim("%d", n);
    float right_edge = ImGui::GetWindowPos().x + std::min(ui::px(500), ImGui::GetMainViewport()->WorkSize.x - ui::px(40));
    int k = 0;
    for (size_t i = 0; i < refs.size(); i++) {
        const Ref& r = refs[i];
        if (r.group != used_all) {
            continue;
        }
        std::string label = used_label(r);
        if (k > 0 && ImGui::GetItemRectMax().x + ui::px(10) + ImGui::CalcTextSize(label.c_str()).x <= right_edge) {
            ImGui::SameLine(0, ui::px(10));
        }
        ImGui::PushID((int)i);
        if (ui::link(label.c_str(), r.msg >= 0 ? "Open the message" : "Go to the row")) {
            used_go(ctx, r);
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopID();
        k++;
    }
    ImGui::EndPopup();
}

void DataTab::draw_changes_frame(Context& ctx)
{
    char count[64];
    std::snprintf(count, sizeof(count), "%d %s in %d %s", changes_n, changes_n == 1 ? "edit" : "edits", tables_edited, tables_edited == 1 ? "table" : "tables");
    ui::FrameOpts fo;
    if (insp_tight) {
        /* a very short column: the count in the title, Revert all (left) and List changes... on one row */
        fo.sub = changes_n == 0 ? "no edits" : count;
    }
    if (!ui::begin_frame("Changes", fo)) {
        ui::end_frame();
        return;
    }
    const float lw = ui::button_width("List changes" TK_ELLIPSIS);
    if (insp_tight) {
        if (ui::button("Revert all", ui::Button_Danger, nullptr, "Every edit back to the disc's values (Undo brings them back)", changes_n > 0)) {
            revert_all(ctx);
        }
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - lw));
        if (ui::button("List changes" TK_ELLIPSIS, 0, nullptr, "Every change, old and new; a click goes there")) {
            end_edit(ctx, true);
            apply_text_editor(ctx);
            open_changes = true;
        }
        ui::end_frame();
        return;
    }
    if (changes_n == 0) {
        ui::rich("No edits yet: click a value in a table, or a message, to change it.", 0, ui::Font::Caption, ui::pal().dim);
    } else {
        /* the count, then List changes... on the same row when it fits (the record above keeps the room) */
        const char* t = count;
        const bool one_row = ImGui::CalcTextSize(t).x + ui::px(10) + lw <= ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(t);
        if (one_row) {
            ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - lw));
        }
    }
    if (ui::button("List changes" TK_ELLIPSIS, 0, nullptr, "Every change, old and new; a click goes there")) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        open_changes = true;
    }
    if (ui::button("Revert all", ui::Button_Danger, nullptr, "Every edit back to the disc's values (Undo brings them back)", changes_n > 0)) {
        revert_all(ctx);
    }
    ui::end_frame();
}

void DataTab::go_to_change(const FkdChange& c)
{
    if (c.t == nullptr) {
        pick_view(ntables());
        select_text(c.msg, true);
        return;
    }
    go_to_cell(c.t, c.row, (int)(c.f - c.t->f));
}

void DataTab::draw_changes_popup(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    if (open_changes) {
        ImGui::OpenPopup("Changes##data");
        open_changes = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(880), ui::px(500)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Changes##data", nullptr, ImGuiWindowFlags_None)) {
        close_changes = false;
        return;
    }
    if (close_changes) {
        close_changes = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    FkdChange* v = nullptr;
    int n = fkd_changes(db, &v);
    ImGui::Text("%d %s against the disc's main.dol. A click goes there.", n, n == 1 ? "change" : "changes");
    if (ui::begin_well("##chgwell", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - ui::px(4)))) {
        if (n == 0) {
            ui::empty_state("Nothing edited yet", "Values you change in the tables and messages are listed here.");
        } else if (ui::begin_table("##chg", 4, ImGuiTableFlags_Resizable, ImVec2(0, -1))) {
            ImGui::TableSetupColumn("Where", ImGuiTableColumnFlags_WidthFixed, ui::px(340));
            ImGui::TableSetupColumn("Was", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::px(70));
            static const char* const names[4] = { "Where", "Was", "Now", "" };
            ui::table_headers(names, 4);
            int revert = -1;
            for (int k = 0; k < n; k++) {
                std::string where, was, now;
                if (v[k].t != nullptr) {
                    char sec[64], key[96], name[160];
                    fkd_row_section(v[k].t, v[k].row, sec, sizeof(sec));
                    fkd_field_key(v[k].t, v[k].row, v[k].f, key, sizeof(key));
                    fkd_row_name(db, v[k].t, v[k].row, name, sizeof(name));
                    where = std::string("[") + sec + "] " + key + "  " + name;
                    was = fmt_value(v[k].t, v[k].row, v[k].f, v[k].old_v);
                    now = fmt_value(v[k].t, v[k].row, v[k].f, v[k].new_v);
                } else {
                    FkdBuf a = {}, b = {};
                    int w;
                    fkd_text_get(db, v[k].msg, 1, &a, &w);
                    fkd_text_get(db, v[k].msg, 0, &b, &w);
                    where = "message " + std::to_string(v[k].msg);
                    char role[120];
                    fkd_text_role(db, v[k].msg, role, sizeof(role));
                    if (role[0]) {
                        where += std::string("  ") + role;
                    }
                    was = one_line(buf_str(a));
                    now = one_line(buf_str(b));
                }
                ImGui::TableNextRow();
                ImGui::PushID(k);
                ImGui::TableSetColumnIndex(0);
                std::string where_shown = ui::fit(where, ImGui::GetContentRegionAvail().x);
                if (ImGui::Selectable((where_shown + "##w").c_str(), false, ImGuiSelectableFlags_None)) {
                    go_to_change(v[k]);
                    ImGui::CloseCurrentPopup();
                }
                if (where_shown != where) {
                    ui::tooltip(where.c_str());
                }
                ImGui::TableSetColumnIndex(1);
                ui::text_fit(was, 0, p.dim);
                ImGui::TableSetColumnIndex(2);
                ui::text_fit(now, 0, p.change);
                ImGui::TableSetColumnIndex(3);
                if (ui::button("Revert", ui::Button_Small)) {
                    revert = k;
                }
                ImGui::PopID();
            }
            if (revert >= 0) {
                push_undo();
                if (v[revert].t != nullptr) {
                    fkd_revert(db, v[revert].t, v[revert].row, v[revert].f);
                } else {
                    fkd_text_revert(db, v[revert].msg);
                    text_buf_for = -1;
                }
                changed(ctx);
            }
            ui::end_table();
        }
    }
    ui::end_well();
    std::free(v);
    if (ui::button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ---- the body ------------------------------------------------------------------------------------------------------------------- */

void DataTab::draw_panel(Context& ctx)
{
    ctx_ = &ctx;
    if (db == nullptr) {
        if (ui::begin_frame("Text & Data")) {
            ui::empty_state("Nothing to edit", open_error.empty() ? std::string("Open a disc image first.") : open_error);
        }
        ui::end_frame();
        return;
    }
    follow_area(ctx);
    refresh_budget();
    refresh_counts();
    find_keys(ctx);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float gap = ui::px(12), split_w = std::round(ui::px(8));
    float right_w = std::round(std::min(ui::px(300), std::max(ui::px(250), avail.x * 0.2f)));
    if (tree_w <= 0) {
        tree_w = (float)std::atof(ctx.setting("data_tree_w", "0").c_str());
        if (tree_w <= 0) {
            tree_w = ui::px(240);
        }
    }
    float max_left = std::max(ui::px(200), avail.x - right_w - ui::px(360) - split_w - gap);
    tree_w = std::round(std::clamp(tree_w, ui::px(200), max_left));

    /* left: the tables, then the text bank (its height from the last frame) */
    ImGui::BeginChild("##left", ImVec2(tree_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        float sp = ui::px(12);
        float tree_h = std::max(ui::px(160), avail.y - bank_h - sp);
        float y0 = ImGui::GetCursorPosY();
        draw_tree(ctx, tree_h);
        ImGui::SetCursorPosY(y0 + tree_h + sp);
        float y1 = ImGui::GetCursorPosY();
        draw_bank(ctx);
        bank_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - y1 + ImGui::GetScrollY();
    }
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = tree_w;
    if (ui::splitter("##treesplit", &w, ui::px(200), max_left, avail.y)) {
        tree_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("data_tree_w", std::to_string((int)tree_w));
    }
    ImGui::SameLine(0, ui::px(2));
    float cw = std::max(ui::px(300), avail.x - tree_w - split_w - ui::px(4) - gap - right_w);
    ImGui::BeginChild("##centre", ImVec2(cw, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (text_view()) {
        draw_text(ctx);
    } else {
        draw_table(ctx, table());
    }
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    /* right: the record (fills), what uses it and the changes (their heights from the last frame) */
    ImGui::BeginChild("##right", ImVec2(right_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        float sp = ui::px(12);
        refresh_refs();
        /* the budget: the record's values first (about 12 rows, or all of them when fewer), then Used by's second lines, then the
         * raw bytes' rows; what is left goes to the values again */
        float used_est = used_h;
        if (!text_view()) {
            const float row = ImGui::GetTextLineHeightWithSpacing();
            int kinds = 0;
            {
                std::vector<std::string> g;
                for (const Ref& r : refs) {
                    if (std::find(g.begin(), g.end(), r.group) == g.end()) {
                        g.push_back(r.group);
                    }
                }
                kinds = (int)g.size();
            }
            const float frame_extra = insp_extra > 0 ? insp_extra : ui::px(40);
            if (kinds != used_mode_kinds) { /* another record: Used by's heights are measured again */
                used_mode_h[0] = used_mode_h[1] = 0;
                used_mode_kinds = kinds;
            }
            const float u0 = used_mode_h[0] > 0 ? used_mode_h[0] : frame_extra + std::ceil(kinds / 2.0f) * row;
            const float u1 = std::max(u0, used_mode_h[1] > 0 ? used_mode_h[1] : frame_extra + 2 * kinds * row);
            const float f0 = foot_mode_h[0] > 0 ? foot_mode_h[0] : ui::px(64);
            const float f1 = std::max(f0, foot_mode_h[1] > 0 ? foot_mode_h[1] : ui::px(170));
            const float ch = changes_full_h > 0 ? changes_full_h : ui::px(110);
            const float want = std::min(vals_nat > 0 ? vals_nat : ui::px(400), std::round(row * 13.0f));
            float spare = avail.y - (frame_extra + want + f0 + sp + ch + (refs.empty() ? 0.0f : u0 + sp));
            used_compact = true;
            if (!refs.empty() && spare >= u1 - u0) {
                used_compact = false;
                spare -= u1 - u0;
            }
            insp_raw_compact = spare < f1 - f0;
            /* even all of that leaves fewer than about 8 rows of values: fold Used by and shorten Changes (insp_tight) */
            insp_tight = want + spare < std::min(want, row * 8.0f);
            if (insp_tight) {
                insp_raw_compact = true;
            }
            used_est = used_compact ? u0 : std::min(u1, std::max(ui::px(90), std::round(avail.y * 0.24f)));
            if (insp_tight) {
                used_est = used_h; /* folded or open: as measured */
            }
        } else {
            used_compact = false;
            insp_tight = false;
        }
        float lower_h = changes_h + (refs.empty() ? 0.0f : used_est + sp);
        float insp_h = std::max(ui::px(160), avail.y - lower_h - sp);
        float y0 = ImGui::GetCursorPosY();
        draw_inspector(ctx, insp_h);
        float y = y0 + insp_h + sp;
        if (!refs.empty()) {
            ImGui::SetCursorPosY(y);
            draw_used_by(ctx, used_compact ? avail.y : std::max(ui::px(90), std::round(avail.y * 0.24f)));
            used_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - y + ImGui::GetScrollY();
            if (!insp_tight) {
                used_mode_h[used_compact ? 0 : 1] = used_h;
            }
            y += used_h + sp;
        }
        ImGui::SetCursorPosY(y);
        draw_changes_frame(ctx);
        changes_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - y + ImGui::GetScrollY();
        if (!insp_tight) {
            changes_full_h = changes_h;
        }
    }
    ImGui::EndChild();
    draw_changes_popup(ctx);
    if (close_small > 0) {
        close_small--;
    }
}

/* ---- links from other tabs --------------------------------------------------------------------------------------------------------- */

bool DataTab::navigate(Context& ctx, const std::string& target)
{
    size_t c = target.find(':');
    if (db == nullptr || c == std::string::npos || c + 1 >= target.size()) {
        return false;
    }
    std::string kind = target.substr(0, c), num = target.substr(c + 1);
    char* end = nullptr;
    long id = std::strtol(num.c_str(), &end, 0);
    if (end == nullptr || *end != '\0' || id < 0) {
        return false;
    }
    ctx_ = &ctx;
    if (kind == "message") {
        if (id >= FKD_TEXT_MESSAGES) {
            return false;
        }
        apply_text_editor(ctx);
        pick_view(ntables());
        text_filter[0] = '\0';
        text_edited_only = false;
        select_text((int)id, true);
        return true;
    }
    if (kind != "monster" && kind != "marshal" && kind != "skill") {
        return false;
    }
    const FkdTable* t = fkd_table_find(kind.c_str());
    if (t == nullptr || id >= t->rows || !fkd_row_exists(t, (int)id)) {
        return false;
    }
    go_to_cell(t, (int)id, -1);
    return true;
}

/* ---- test hooks ------------------------------------------------------------------------------------------------------------------- */

bool DataTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    if (db == nullptr) {
        ctx.test_fail("data." + verb + ": no database (" + open_error + ")");
        return true;
    }
    auto split2 = [](const std::string& s, char c, std::string& a, std::string& b) {
        size_t p = s.find(c);

        if (p == std::string::npos) {
            return false;
        }
        a = s.substr(0, p);
        b = s.substr(p + 1);
        return true;
    };
    if (verb == "view") {
        for (int i = 0; i <= ntables(); i++) {
            if ((i < ntables() && arg == fkd_table_at(i)->key) || (i == ntables() && arg == "text")) {
                end_edit(ctx, true);
                view = i;
                hits_key.clear();
                return true;
            }
        }
        ctx.test_fail("data.view: no view " + arg);
        return true;
    }
    if (verb == "expectcats") { /* the tree's groups, in order: <name|name|...> (the app's expectcats:) */
        follow_area(ctx);
        std::string have = shown_cats(ctx);
        if (have != arg) {
            ctx.test_fail("data groups are \"" + have + "\", not \"" + arg + "\"");
        } else {
            ctx.log(Level::Info, "[test-ui] ok: data groups %s", have.c_str());
        }
        return true;
    }
    if (verb == "openmodel") { /* openmodel:<row>: Open model under the monsters table's row */
        int e = find_entry(ctx.disc().cat, "monster:" + arg);
        if (view >= ntables() || std::strcmp(fkd_table_at(view)->key, "monster") != 0 || e < 0) {
            ctx.test_fail("data.openmodel: not on the monster table, or no model for row " + arg);
            return true;
        }
        viewer_show_entry(ctx, e);
        return true;
    }
    if (verb == "navigate") { /* navigate:monster:6 | marshal:N | skill:N | message:<id>, as another tab's link */
        if (!navigate(ctx, arg)) {
            ctx.test_fail("data.navigate: not handled: " + arg);
        }
        return true;
    }
    if (verb == "set" || verb == "expectvalue" || verb == "expectorig" || verb == "revert") {
        /* <section>:<key>[=<value>] */
        std::string target, value, sec, key;
        const FkdTable* t;
        const FkdField* f;
        int row;
        std::string why;

        if (verb == "revert") {
            target = arg;
        } else if (!split2(arg, '=', target, value)) {
            ctx.test_fail("data." + verb + ": <section>:<key>=<value> expected");
            return true;
        }
        if (!split2(target, ':', sec, key) || !resolve_target(sec, key, t, row, f, why)) {
            ctx.test_fail("data." + verb + ": " + (why.empty() ? std::string("bad target ") + target : why));
            return true;
        }
        if (verb == "set") {
            set_cell(ctx, t, row, f, value, true);
        } else if (verb == "revert") {
            push_undo();
            fkd_revert(db, t, row, f);
            changed(ctx);
        } else if (f->width == 0) {
            int m = fkd_field_message(t, row, f);
            FkdBuf b = {};
            int w;

            fkd_text_get(db, m, verb == "expectorig" ? 1 : 0, &b, &w);
            std::string have = one_line(buf_str(b));

            if (have != value) {
                ctx.test_fail("data." + verb + ": " + target + " is \"" + have + "\", not \"" + value + "\"");
            }
        } else {
            int64_t want = 0;
            std::string w2;

            if (!parse_value(t, row, f, value, want, w2)) {
                ctx.test_fail("data." + verb + ": " + value + ": " + w2);
                return true;
            }
            int32_t have = fkd_get(db, t, row, f, verb == "expectorig" ? 1 : 0);

            if (f->width == 4 ? (uint32_t)have != (uint32_t)want : have != want) {
                ctx.test_fail("data." + verb + ": " + target + " is " + fmt_value(t, row, f, have) + ", not " + value);
            }
        }
        return true;
    }
    if (verb == "edit") { /* edit:<row>:<field key>=<value>: through the cell editor of the current table */
        const FkdTable* t = table();
        std::string a, value, rs, fk;

        if (t == nullptr || !split2(arg, '=', a, value) || !split2(a, ':', rs, fk)) {
            ctx.test_fail("data.edit: <row>:<field>=<value> in a table view expected");
            return true;
        }
        int fi = fkd_field_find(t, fk.c_str()), row = (int)std::strtol(rs.c_str(), nullptr, 0);

        if (fi < 0 || row < 0 || row >= t->rows) {
            ctx.test_fail("data.edit: no cell " + a);
            return true;
        }
        begin_edit(t, row, fi);
        std::snprintf(edit_buf, sizeof(edit_buf), "%s", value.c_str());
        if (commit_edit(ctx)) {
            edit_row = edit_field = -1;
        }
        return true;
    }
    if (verb == "canceledit") {
        edit_row = edit_field = -1;
        edit_err.clear();
        return true;
    }
    if (verb == "expectediting") {
        if ((edit_row >= 0) != (arg != "0")) {
            ctx.test_fail("data.expectediting:" + arg);
        }
        return true;
    }
    if (verb == "text" || verb == "textwide") { /* text:<id>=<notation> */
        std::string ids, value;
        char why[400];

        if (!split2(arg, '=', ids, value)) {
            ctx.test_fail("data.text: <id>=<text> expected");
            return true;
        }
        int id = (int)std::strtol(ids.c_str(), nullptr, 0);

        push_undo();
        if (!fkd_text_set(db, id, value.c_str(), verb == "textwide", why, sizeof(why))) {
            undo_stack.pop_back();
            last_refusal = why;
            ctx.log(Level::Error, "Text & Data: message %d: %s", id, why);
        } else {
            changed(ctx);
            text_buf_for = -1;
            ctx.log(Level::Info, "Text & Data: message %d = \"%s\"", id, value.c_str());
        }
        return true;
    }
    if (verb == "selecttext") {
        view = ntables();
        apply_text_editor(ctx);
        select_text((int)std::strtol(arg.c_str(), nullptr, 0), true);
        return true;
    }
    if (verb == "edittext" || verb == "edittextwide") { /* the editor of the selected message, then as if the box was left */
        if (text_sel < 0) {
            ctx.test_fail("data.edittext: no message selected");
            return true;
        }
        if (text_buf_for != text_sel) {
            FkdBuf b = {};
            int w = 0;

            fkd_text_get(db, text_sel, 0, &b, &w);
            text_buf = buf_str(b);
            text_wide = w != 0;
            text_buf_for = text_sel;
        }
        std::string v = arg;
        size_t at;

        while ((at = v.find("\\n")) != std::string::npos) {
            v.replace(at, 2, "\n");
        }
        text_buf = v;
        if (verb == "edittextwide") {
            text_wide = true;
        }
        apply_text_editor(ctx);
        return true;
    }
    if (verb == "expecttext") { /* <id>=<notation, line breaks as [100]> */
        std::string ids, value;

        if (!split2(arg, '=', ids, value)) {
            ctx.test_fail("data.expecttext: <id>=<text> expected");
            return true;
        }
        int id = (int)std::strtol(ids.c_str(), nullptr, 0);
        FkdBuf b = {};
        int w;

        fkd_text_get(db, id, 0, &b, &w);
        std::string have = one_line(buf_str(b));

        if (have != value) {
            ctx.test_fail("data.expecttext: message " + ids + " is \"" + have + "\", not \"" + value + "\"");
        }
        return true;
    }
    if (verb == "reverttext") {
        push_undo();
        fkd_text_revert(db, (int)std::strtol(arg.c_str(), nullptr, 0));
        changed(ctx);
        text_buf_for = -1;
        return true;
    }
    if (verb == "revertall") {
        push_undo();
        fkd_revert_all(db);
        changed(ctx);
        text_buf_for = -1;
        return true;
    }
    if (verb == "undo" || verb == "redo") {
        do_undo(ctx, verb == "redo");
        return true;
    }
    if (verb == "addpatch") {
        add_to_patch(ctx);
        return true;
    }
    if (verb == "expectaddrefused") {
        if (add_to_patch(ctx)) {
            ctx.test_fail("data.expectaddrefused: main.dol was added");
        }
        return true;
    }
    if (verb == "export" || verb == "dump") {
        if (!arg.empty()) {
            export_edits(ctx, arg, verb == "dump" ? FKD_EXPORT_ALL : 0);
            return true;
        }
        unsigned fl = verb == "dump" ? FKD_EXPORT_ALL : 0;

        ctx.save_file_dialog(verb == "dump" ? "data_dump" : "data_export", "Export", { { "TOML", "toml" } }, ctx.setting("data_dir"),
                             [this, fl](Context& c, const std::string& p) { export_edits(c, p, fl); });
        return true;
    }
    if (verb == "import") {
        if (!arg.empty()) {
            import_edits(ctx, arg);
            return true;
        }
        ctx.open_file_dialog("data_import", "Import edits", { { "TOML", "toml" } }, ctx.setting("data_dir"),
                             [this](Context& c, const std::string& p) { import_edits(c, p); });
        return true;
    }
    if (verb == "expectchanges") {
        refresh_budget();
        if (changes_n != std::atoi(arg.c_str())) {
            ctx.test_fail("data.expectchanges:" + arg + " but there are " + std::to_string(changes_n));
        }
        return true;
    }
    if (verb == "expectfits") {
        refresh_budget();
        if (budget.fits != std::atoi(arg.c_str())) {
            ctx.test_fail("data.expectfits:" + arg + " but the budget says " + std::to_string(budget.fits));
        }
        return true;
    }
    if (verb == "expectrefused") {
        if (last_refusal.find(arg) == std::string::npos) {
            ctx.test_fail("data.expectrefused: the last refusal \"" + last_refusal + "\" does not contain \"" + arg + "\"");
        }
        last_refusal.clear();
        return true;
    }
    if (verb == "expectstale") {
        bool stale = ctx.patch_state(this, FK_DOL_PATH, -1) == PatchState::OutOfDate;

        if (stale != (arg != "0")) {
            ctx.test_fail("data.expectstale:" + arg);
        }
        return true;
    }
    if (verb == "filter") {
        if (text_view()) {
            std::snprintf(text_filter, sizeof(text_filter), "%s", arg.c_str());
        } else {
            std::snprintf(tv().filter, sizeof(tv().filter), "%s", arg.c_str());
        }
        return true;
    }
    if (verb == "editedonly") {
        if (text_view()) {
            text_edited_only = arg != "0";
        } else {
            tv().edited_only = arg != "0";
        }
        return true;
    }
    if (verb == "expectrows") {
        int have;

        if (text_view()) {
            text_rows_key.clear();
            /* recomputed by the next draw; compute here the same way */
            std::string f = lower(trim(text_filter));
            have = 0;
            rebuild_text_cache();
            for (int id = 0; id < FKD_TEXT_MESSAGES; id++) {
                char role[120];

                if (text_edited_only && !fkd_text_changed(db, id)) {
                    continue;
                }
                fkd_text_role(db, id, role, sizeof(role));
                if (!f.empty() && std::to_string(id) != f && lower(text_cache[(size_t)id]).find(f) == std::string::npos &&
                    lower(role).find(f) == std::string::npos) {
                    continue;
                }
                have++;
            }
        } else {
            have = (int)visible_rows(table()).size();
        }
        if (have != std::atoi(arg.c_str())) {
            ctx.test_fail("data.expectrows:" + arg + " but " + std::to_string(have) + " rows are shown");
        }
        return true;
    }
    if (verb == "columnsmenu") { /* the "Columns..." popup of the groups that do not fit on the line (when there are such) */
        open_more_cols = true;
        return true;
    }
    if (verb == "usedall") { /* usedall:<kind>: Used by's "and N more" list of that kind ("Enemy armies"), when it has more */
        open_used_all = arg;
        return true;
    }
    if (verb == "columns") { /* columns:<group>=1|0 */
        std::string g, on;

        if (table() == nullptr || !split2(arg, '=', g, on)) {
            ctx.test_fail("data.columns: <group>=1|0 in a table view");
            return true;
        }
        for (size_t k = 0; k < tv().groups_on.size(); k++) {
            if (lower(table()->groups[k]) == lower(g)) {
                tv().groups_on[k] = on != "0";
                return true;
            }
        }
        ctx.test_fail("data.columns: no group " + g);
        return true;
    }
    if (verb == "findopen") {
        find_open = true;
        find_focus = true;
        if (!arg.empty()) {
            set_find_query(arg);
        }
        return true;
    }
    if (verb == "findquery") {
        find_open = true;
        set_find_query(arg);
        return true;
    }
    if (verb == "findcase") {
        find_case = arg != "0";
        return true;
    }
    if (verb == "findnext" || verb == "findprev") {
        find_step(ctx, verb == "findnext" ? 1 : -1);
        return true;
    }
    if (verb == "findclose") {
        find_open = false;
        return true;
    }
    if (verb == "expectfind") {
        update_hits();
        std::string c = find_counter(hit_cur, hits.size(), find_q);

        if (c != arg) {
            ctx.test_fail("data.expectfind:" + arg + " but the counter says \"" + c + "\"");
        }
        return true;
    }
    if (verb == "expecthit") { /* <row>:<field key or name> (tables), <id> (text) */
        if (hit_cur < 0 || hit_cur >= (int)hits.size()) {
            ctx.test_fail("data.expecthit: no current match");
            return true;
        }
        const Hit& h = hits[(size_t)hit_cur];
        std::string have = std::to_string(h.row);

        if (!text_view()) {
            have += ":" + std::string(h.field < 0 ? "name" : table()->f[h.field].key);
        }
        if (have != arg) {
            ctx.test_fail("data.expecthit:" + arg + " but the current match is " + have);
        }
        return true;
    }
    if (verb == "expectsel") {
        std::string have = text_view() ? std::to_string(text_sel)
                                       : std::to_string(tv().sel_row) + ":" + (tv().sel_field < 0 ? std::string("name") : std::string(table()->f[tv().sel_field].key));

        if (have != arg) {
            ctx.test_fail("data.expectsel:" + arg + " but the selection is " + have);
        }
        return true;
    }
    if (verb == "opendiff") {
        open_changes = true;
        return true;
    }
    if (verb == "closepopups") {
        open_changes = false;
        close_changes = true;
        close_small = 2; /* the Columns... and "and N more" lists too (they close on their next frame) */
        return true;
    }
    if (verb == "gotochange") { /* the n-th change of the list, as a click in the Changes window */
        FkdChange* v = nullptr;
        int n = fkd_changes(db, &v), k = std::atoi(arg.c_str());

        if (k < 0 || k >= n) {
            ctx.test_fail("data.gotochange: no change " + arg);
        } else {
            go_to_change(v[k]);
        }
        std::free(v);
        return true;
    }
    return false;
}

TK_REGISTER_TAB(DataTab, 50);

} // namespace
} // namespace tk

/*
 * The Falsebound Kingdom Toolkit: the Text & Data tab. Edits the game's static tables (monsters, skill cards, marshals, growth,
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

#include <imgui.h>
#include <imgui_internal.h> /* ImGuiInputTextState: the find bar's query set from outside */

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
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

const ImVec4 kChanged(1.0f, 0.85f, 0.35f, 1.0f);
const ImU32 kChangedBg = IM_COL32(120, 96, 20, 110);
const ImVec4 kError(0.95f, 0.45f, 0.45f, 1.0f);
const ImVec4 kOk(0.55f, 0.9f, 0.6f, 1.0f);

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

class DataTab : public Tab {
public:
    const char* id() const override { return "data"; }
    const char* title() const override { return "Text & Data"; }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void draw_panel(Context& ctx) override;
    void tools_menu(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    /* patch freshness (tk_tab.h): main.dol follows every change of the tables and the text */
    bool patch_version(Context&, const std::string& disc_path, int record, uint64_t& version) override
    {
        if (record >= 0 || db == nullptr || disc_display_name(disc_path, -1).rfind("Game code", 0) != 0) {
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
    unsigned added_gen = 0;   /* gen of the version last added to the patch (0 = none) */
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

    void draw_toolbar(Context& ctx);
    void draw_view_bar(Context& ctx);
    void draw_table(Context& ctx, const FkdTable* t);
    void draw_text(Context& ctx);
    void draw_changes_popup(Context& ctx);
    void draw_find_bar(Context& ctx);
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
    added_gen = 0;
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
            ctx.log(Level::Warn, "Text & Data: %d edit(s) were dropped with the disc (export them first next time)", n);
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

        fkd_enum_name(db, f->en, v, en, sizeof(en));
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
    uint8_t* built = fkd_build(db, &n, why, sizeof(why));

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
    added_gen = gen;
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

void DataTab::find_keys(Context& ctx)
{
    ImGuiIO& io = ImGui::GetIO();

    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ctx.dialog_open()) {
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        find_open = true;
        find_focus = true;
    }
    if (find_open && ImGui::IsKeyPressed(ImGuiKey_F3, true)) {
        find_step(ctx, io.KeyShift ? -1 : 1);
    }
    if (find_open && find_input_active && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        find_open = false;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false) && edit_row < 0 && !ImGui::GetIO().WantTextInput) {
        do_undo(ctx, false);
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false) && edit_row < 0 && !ImGui::GetIO().WantTextInput) {
        do_undo(ctx, true);
    }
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

void DataTab::draw_find_bar(Context& ctx)
{
    if (!find_open) {
        find_input_active = false;
        find_note.clear();
        return;
    }
    update_hits();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Find:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(260.0f);
    if (find_focus) {
        ImGui::SetKeyboardFocusHere();
        find_focus = false;
    }
    if (ImGui::InputTextWithHint("##findq", text_view() ? "text or message id (Enter: next)" : "a name or a value (Enter: next)", find_q, sizeof(find_q),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        find_step(ctx, ImGui::GetIO().KeyShift ? -1 : 1);
        find_focus = true;
    }
    find_input_active = ImGui::IsItemActive();
    find_input_id = ImGui::GetItemID();
    ImGui::SameLine();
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
    ImGui::SameLine();
    std::string counter = find_counter(hit_cur, hits.size(), find_q);

    if (hits.empty() && find_q[0] != '\0') {
        ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.45f, 1), "%-12s", counter.c_str());
    } else {
        ImGui::Text("%-12s", counter.c_str());
    }
    ImGui::SameLine();
    ImGui::Checkbox("Match case", &find_case);
    ImGui::SameLine();
    if (ImGui::Button("x##findclose")) {
        find_open = false;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Close (Esc)");
    }
    if (!find_note.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "%s", find_note.c_str());
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------------------------------------ */

void DataTab::draw_toolbar(Context& ctx)
{
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first_item = true;
    auto place = [&](const char* label) {
        float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;

        if (!first_item && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w < right) {
            ImGui::SameLine();
        }
        first_item = false;
    };

    place("Add to patch");
    if (ImGui::Button("Add to patch")) {
        add_to_patch(ctx);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Build main.dol with every edit and put it in the Patch tab's pending list (written in place into a patched image or an .fkp file)");
    }
    place("Patch tab");
    if (ImGui::Button("Patch tab")) {
        ctx.select_tab("patch");
    }
    place("Export edits...");
    if (ImGui::Button("Export edits...")) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        ctx.save_file_dialog("data_export", "Export the edits", { { "Edits (TOML)", "toml" }, { "All files", "*" } },
                             ctx.setting("data_dir").empty() ? std::string("edits.toml") : ctx.setting("data_dir") + "/edits.toml",
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 export_edits(c, p, 0);
                             });
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Write your edits as a TOML file to share or keep (only the values you changed)");
    }
    place("Import edits...");
    if (ImGui::Button("Import edits...")) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        ctx.open_file_dialog("data_import", "Import edits", { { "Edits (TOML)", "toml" }, { "All files", "*" } }, ctx.setting("data_dir"),
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 import_edits(c, p);
                             });
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Apply an edits file; a file with errors changes nothing");
    }
    char lab[64];

    std::snprintf(lab, sizeof(lab), "Changes (%d)...", changes_n);
    place(lab);
    if (ImGui::Button(lab)) {
        end_edit(ctx, true);
        apply_text_editor(ctx);
        open_changes = true;
    }
    place("Undo");
    ImGui::BeginDisabled(undo_stack.empty());
    if (ImGui::Button("Undo")) {
        do_undo(ctx, false);
    }
    ImGui::EndDisabled();
    place("Redo");
    ImGui::BeginDisabled(redo_stack.empty());
    if (ImGui::Button("Redo")) {
        do_undo(ctx, true);
    }
    ImGui::EndDisabled();
    place("Revert all");
    ImGui::BeginDisabled(changes_n == 0);
    if (ImGui::Button("Revert all")) {
        end_edit(ctx, false);
        push_undo();
        fkd_revert_all(db);
        changed(ctx);
        text_buf_for = -1;
        ctx.log(Level::Info, "Text & Data: every edit reverted (Undo brings them back)");
    }
    ImGui::EndDisabled();
    /* the text budget */
    refresh_budget();
    std::string bud;
    ImVec4 col = kOk;
    const std::string cap = thousands(budget.capacity * 2ull);

    if (budget.fits == 1) {
        bud = "Text bank: " + thousands(budget.used * 2ull) + " of " + cap + " bytes (" + thousands((budget.capacity - budget.used) * 2ull) + " free, " +
              thousands((budget.capacity - budget.shared) * 2ull) + " with repeated text shared)";
    } else if (budget.fits == 2) {
        bud = "Text bank: " + thousands((budget.used - budget.capacity) * 2ull) + " bytes over in order; " + thousands(budget.shared * 2ull) + " of " + cap +
              " with repeated text shared (" + thousands((budget.capacity - budget.shared) * 2ull) + " free)";
        col = ImVec4(1.0f, 0.82f, 0.4f, 1);
    } else {
        bud = "Text bank: " + thousands(budget.shared * 2ull) + " of " + cap + " bytes even with repeated text shared: " +
              thousands((budget.shared - budget.capacity) * 2ull) + " over, shorten the edits";
        col = kError;
    }
    place(bud.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(col, "%s", bud.c_str());
    if (ImGui::IsItemHovered()) {
        static const char* const layouts[4] = { "the edited text cannot be written", "every unedited message stays where it is",
                                                "the messages are repacked in order", "the messages are repacked with repeated text shared" };

        ImGui::SetTooltip("The text bank has a fixed region in main.dol (%s bytes, 2 per glyph), and the game's own messages fill it.\n"
                          "When it can, the toolkit leaves every unedited message where it is and puts an edited one in its own place\n"
                          "or in room that shorter edits freed (the smallest patch). Otherwise it repacks the messages in order, and when\n"
                          "they no longer fit, it stores identical messages and messages that end another one once and shares them.\n"
                          "Text that does not fit even then cannot be added to the patch.\n\nNow: %s.",
                          cap.c_str(), layouts[budget.layout + 1]);
    }
    if (added_gen != 0 && added_gen != gen) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "(the patch has an older version: Add to patch again)");
    }
}

void DataTab::draw_view_bar(Context& ctx)
{
    /* one line per group of tables: the text and the card tables, then the arenas, the stages and the missions */
    auto pick = [&](int i) {
        if (view != i) {
            end_edit(ctx, true);
            apply_text_editor(ctx);
            view = i;
            hits_key.clear();
            ctx.set_setting("data_view", i < ntables() ? fkd_table_at(i)->key : "text");
        }
    };
    std::vector<std::string> cats;

    for (int i = 0; i < ntables(); i++) {
        const char* c = fkd_table_at(i)->category != nullptr ? fkd_table_at(i)->category : "";

        if (std::find(cats.begin(), cats.end(), std::string(c)) == cats.end()) {
            cats.push_back(c);
        }
    }
    const float label_w = ImGui::CalcTextSize("Cards and levels:").x + ImGui::GetStyle().ItemSpacing.x;

    for (size_t ci = 0; ci < cats.size(); ci++) {
        float x0 = ImGui::GetCursorPosX();

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ci == 0 ? "View:" : (cats[ci] + ":").c_str());
        ImGui::SameLine(x0 + label_w);
        if (ci == 0) {
            if (ImGui::RadioButton("Text", text_view())) {
                pick(ntables());
            }
            ImGui::SameLine();
        }
        bool first = true;

        for (int i = 0; i < ntables(); i++) {
            const FkdTable* t = fkd_table_at(i);

            if (cats[ci] != (t->category != nullptr ? t->category : "")) {
                continue;
            }
            if (!first) {
                ImGui::SameLine();
            }
            first = false;
            std::string lab = std::string(t->title) + "##view_" + t->key;

            if (ImGui::RadioButton(lab.c_str(), view == i)) {
                pick(i);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", t->doc);
            }
        }
    }
}

void DataTab::draw_table(Context& ctx, const FkdTable* t)
{
    TableView& v = tv();

    if (t->readonly) {
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "Read-only.");
        ImGui::SameLine();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", t->doc);
    ImGui::PopTextWrapPos();
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##rowfilter", "filter rows: name or id", v.filter, sizeof(v.filter));
    ImGui::SameLine();
    ImGui::Checkbox("Edited rows only", &v.edited_only);
    if (t->groups[1] != nullptr) {
        ImGui::SameLine();
        ImGui::TextUnformatted("  Columns:");
        for (size_t g = 0; g < v.groups_on.size(); g++) {
            bool on = v.groups_on[g], any = false;

            for (int fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];

                any = any || (f->group == g && !(f->width == 0 && t->name_text >= 0 && f->text_base == (uint16_t)t->name_text && f->text_mul == 1));
            }
            if (!any) {
                continue; /* a group with only the name column */
            }
            ImGui::SameLine();
            if (ImGui::Checkbox(t->groups[g], &on)) {
                v.groups_on[g] = on;
            }
        }
    }
    std::vector<int> rows = visible_rows(t), fields = visible_fields(t);
    const bool named = t->name_text >= 0 || t->ndim != 1 || true;
    const int ncols = 2 + (int)fields.size();
    ImGuiTableFlags flags = ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit;

    (void)named;
    if (!ImGui::BeginTable("##grid", ncols, flags, ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - 4))) {
        return;
    }
    ImGui::TableSetupScrollFreeze(2, 1);
    ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 52.0f);
    ImGui::TableSetupColumn(t->name_text >= 0 ? "Name" : "Row", ImGuiTableColumnFlags_WidthFixed,
                            t->name_text >= 0 ? 230.0f : (t->category != nullptr && std::strcmp(t->category, "Cards and levels") != 0 ? 290.0f : 150.0f));
    for (int fi : fields) {
        const FkdField* f = &t->f[fi];
        float w = f->width == 0 ? 260.0f : std::max(62.0f, ImGui::CalcTextSize(f->label).x + 16.0f);

        if (f->en != FKD_EN_NONE && f->width != 0) {
            w = std::max(w, f->en == FKD_EN_TRAIT_KIND || f->en == FKD_EN_LIGHT_FLAGS || f->en == FKD_EN_PLACE_FLAGS
                                ? 250.0f
                                : (f->en == FKD_EN_UNIT_MASK || f->en == FKD_EN_PLACE_FLAGS_F || f->en == FKD_EN_MONSTER ? 200.0f : 130.0f));
        }
        if (f->width == 4) {
            w = std::max(w, f->type == FKD_T_RGBA ? 118.0f : (f->type == FKD_T_HEX ? 96.0f : 84.0f));
        }
        ImGui::TableSetupColumn(f->label, ImGuiTableColumnFlags_WidthFixed, w);
    }
    ImGui::TableHeadersRow();
    /* header tooltips */
    for (int c = 0; c < (int)fields.size(); c++) {
        if (ImGui::TableGetColumnFlags(c + 2) & ImGuiTableColumnFlags_IsHovered) {
            const FkdField* f = &t->f[fields[(size_t)c]];
            char range[80];

            fkd_field_range(f, range, sizeof(range));
            if (ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) || ImGui::TableGetHoveredRow() == 0) {
                ImGui::SetTooltip("%s  (%s)\n%s\nRange: %s", f->label, f->key, f->doc, range);
            }
        }
    }
    const float row_h = ImGui::GetFrameHeight();

    if (v.scroll_row >= 0) {
        for (size_t k = 0; k < rows.size(); k++) {
            if (rows[k] == v.scroll_row) {
                float target = (float)k * (row_h + ImGui::GetStyle().CellPadding.y * 2.0f);

                ImGui::SetScrollY(std::max(0.0f, target - ImGui::GetWindowHeight() * 0.4f));
            }
        }
        v.scroll_row = -1;
    }
    ImGuiListClipper clip;

    clip.Begin((int)rows.size(), row_h + ImGui::GetStyle().CellPadding.y * 2.0f);
    while (clip.Step()) {
        for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) {
            int r = rows[(size_t)k];
            char name[200], idtxt[32];

            ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
            ImGui::PushID(r);
            ImGui::TableNextColumn();
            if (t->ndim == 0) {
                std::snprintf(idtxt, sizeof(idtxt), "%d", r + t->first);
            } else if (composite_ids(t)) {
                std::snprintf(idtxt, sizeof(idtxt), "%s", id_text(t, r).c_str());
            } else if (t->rows > 100) {
                std::snprintf(idtxt, sizeof(idtxt), "0x%02X", r);
            } else {
                std::snprintf(idtxt, sizeof(idtxt), "%d", r);
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(idtxt);
            ImGui::TableNextColumn();
            fkd_row_name(db, t, r, name, sizeof(name));
            {
                bool name_changed = t->name_text >= 0 && fkd_text_changed(db, t->name_text + r);
                bool hit = hit_cur >= 0 && hit_cur < (int)hits.size() && hits[(size_t)hit_cur].row == r && hits[(size_t)hit_cur].field == -1;

                if (name_changed) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, kChangedBg);
                }
                if (hit) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, IM_COL32(60, 90, 160, 160));
                }
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(name);
                if (t->name_text >= 0 && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Message %d (0x%X); edit it in the Text view (right click: Go to the message)", t->name_text + r, t->name_text + r);
                }
                if (t->name_text >= 0 && ImGui::BeginPopupContextItem("##namectx")) {
                    if (ImGui::MenuItem("Go to the message")) {
                        view = ntables();
                        select_text(t->name_text + r, true);
                    }
                    ImGui::EndPopup();
                }
            }
            for (int c = 0; c < (int)fields.size(); c++) {
                int fi = fields[(size_t)c];
                const FkdField* f = &t->f[fi];
                bool editing = edit_row == r && edit_field == fi;
                bool has_cell = f->width != 0 || fkd_field_message(t, r, f) >= 0;

                ImGui::TableNextColumn();
                if (!has_cell) {
                    ImGui::TextDisabled("-");
                    continue;
                }
                bool ch = fkd_changed(db, t, r, f) != 0;
                bool hit = hit_cur >= 0 && hit_cur < (int)hits.size() && hits[(size_t)hit_cur].row == r && hits[(size_t)hit_cur].field == fi;

                if (ch) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, kChangedBg);
                }
                if (hit) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, IM_COL32(60, 90, 160, 160));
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
                        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(110, 30, 30, 255));
                    }
                    bool enter = ImGui::InputText("##edit", edit_buf, sizeof(edit_buf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

                    if (!edit_err.empty()) {
                        ImGui::PopStyleColor();
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", edit_err.c_str());
                        }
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

                    if (f->type == FKD_T_RGBA) {
                        /* a swatch of the colour; a click opens a colour picker */
                        uint32_t u = (uint32_t)fkd_get(db, t, r, f, 0);
                        ImVec4 col((float)(u >> 24) / 255.0f, (float)((u >> 16) & 0xFF) / 255.0f, (float)((u >> 8) & 0xFF) / 255.0f,
                                   (float)(u & 0xFF) / 255.0f);
                        float sw = row_h - 4.0f;

                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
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
                            ImGui::TextDisabled("Changes are kept when you let go of the mouse.");
                            ImGui::EndPopup();
                        }
                        ImGui::SameLine(0, 4.0f);
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
                    }
                    if (ch) {
                        ImGui::PushStyleColor(ImGuiCol_Text, kChanged);
                    }
                    if (ImGui::Selectable(s.empty() ? " " : s.c_str(), sel, ImGuiSelectableFlags_None, ImVec2(0, row_h))) {
                        end_edit(ctx, true);
                        if (t->readonly) {
                            v.sel_row = r;
                            v.sel_field = fi;
                            last_refusal = std::string(t->title) + " is read-only";
                        } else if (edit_row < 0) {
                            begin_edit(t, r, fi);
                        }
                    }
                    if (ch) {
                        ImGui::PopStyleColor();
                    }
                    if (ImGui::IsItemHovered()) {
                        char range[80], en[200];
                        int32_t o = f->width ? fkd_get(db, t, r, f, 1) : 0;

                        fkd_field_range(f, range, sizeof(range));
                        if (f->width == 0) {
                            int m = fkd_field_message(t, r, f);
                            FkdBuf ob = {};
                            int w = 0;

                            fkd_text_get(db, m, 1, &ob, &w);
                            std::string orig = buf_str(ob);

                            ImGui::SetTooltip("%s: %s (message %d)\n%s%s%s", name, f->label, m, f->doc, ch ? "\nOriginal: " : "", ch ? one_line(orig).c_str() : "");
                        } else {
                            char key[96];
                            std::string extra;

                            fkd_field_key(t, r, f, key, sizeof(key));
                            fkd_enum_name(db, f->en, f->width ? fkd_get(db, t, r, f, 0) : 0, en, sizeof(en));
                            if (f->type == FKD_T_LDESC) {
                                int is_float = 0;
                                const char* nm = fkd_ldesc_name(db, t, r, f, &is_float);

                                extra = std::strcmp(nm, "unused") == 0 ? "\nThis light's type does not read this word."
                                                                       : std::string("\nFor this light: ") + nm + (is_float ? " (a float)" : " (an integer)");
                            }
                            if (t->readonly) {
                                extra += "\nRead-only.";
                            }
                            ImGui::SetTooltip("%s: %s (%s)\n%s\nRange: %s%s%s%s%s", name, f->label, key, f->doc, range, en[0] ? "\nMeaning: " : "", en,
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
                            push_undo();
                            for (int fj = 0; fj < t->nf; fj++) {
                                fkd_revert(db, t, r, &t->f[fj]);
                            }
                            changed(ctx);
                        }
                        if (ImGui::MenuItem("Copy the value")) {
                            if (!ctx.testing()) {
                                ImGui::SetClipboardText(cell_text(t, r, f, false).c_str());
                            }
                        }
                        if (f->width == 0 && ImGui::MenuItem("Go to the message")) {
                            view = ntables();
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
    ImGui::EndTable();
    if (edit_row >= 0 && !edit_err.empty()) {
        ImGui::TextColored(kError, "%s", edit_err.c_str());
    } else {
        int all_rows = 0;

        for (int r = 0; r < t->rows; r++) {
            all_rows += fkd_row_exists(t, r);
        }
        if (t->readonly) {
            ImGui::TextDisabled("%zu of %d rows. Read-only: shown for reference.", rows.size(), all_rows);
        } else {
            ImGui::TextDisabled("%zu of %d rows. Click a value to edit it (Enter keeps it, Up/Down/Tab move on, Esc cancels); right click: revert. Ctrl+F finds.%s",
                                rows.size(), all_rows, composite_ids(t) ? " Filter by id: 3 or 3.1." : "");
        }
    }
}

void DataTab::draw_text(Context& ctx)
{
    rebuild_text_cache();
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##textfilter", "filter: text, id or what it is", text_filter, sizeof(text_filter));
    ImGui::SameLine();
    ImGui::Checkbox("Edited only", &text_edited_only);
    ImGui::SameLine();
    ImGui::TextDisabled("  Notation: a line break is [100] in the list, [n] is glyph n, [[ is a bracket.");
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
    float avail = ImGui::GetContentRegionAvail().y;
    float list_h = std::max(140.0f, avail - 250.0f);

    if (ImGui::BeginTable("##texts", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
                          ImVec2(0, list_h))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("What it is", ImGuiTableColumnFlags_WidthFixed, 220.0f);
        ImGui::TableSetupColumn("Text", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        const float rh = ImGui::GetTextLineHeightWithSpacing();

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

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ch) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, kChangedBg);
                }
                std::snprintf(lab, sizeof(lab), "%d (0x%03X)##m%d", id, id, id);
                if (ImGui::Selectable(lab, text_sel == id, ImGuiSelectableFlags_SpanAllColumns)) {
                    apply_text_editor(ctx);
                    select_text(id, false);
                }
                ImGui::TableNextColumn();
                fkd_text_role(db, id, role, sizeof(role));
                ImGui::TextDisabled("%s", role);
                ImGui::TableNextColumn();
                if (ch) {
                    ImGui::TextColored(kChanged, "%s", text_cache[(size_t)id].c_str());
                } else {
                    ImGui::TextUnformatted(text_cache[(size_t)id].c_str());
                }
            }
        }
        clip.End();
        ImGui::EndTable();
    }
    /* the editor */
    if (text_sel < 0) {
        ImGui::TextDisabled("Select a message to edit it.");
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
    char role[120];

    fkd_text_role(db, text_sel, role, sizeof(role));
    ImGui::Text("Message %d (0x%03X)%s%s", text_sel, text_sel, role[0] ? ": " : "", role);
    bool locked = text_sel < FKD_TEXT_FIRST_EDITABLE;

    ImGui::SameLine();
    ImGui::BeginDisabled(locked);
    if (ImGui::Checkbox("Full-width glyphs", &text_wide)) {
        apply_text_editor(ctx);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The game has two ASCII glyph sets: half-width (12 pixels, almost every message) and full-width (24 pixels, some headings)");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!fkd_text_changed(db, text_sel));
    if (ImGui::Button("Revert message")) {
        push_undo();
        fkd_text_revert(db, text_sel);
        changed(ctx);
        text_buf_for = -1;
    }
    ImGui::EndDisabled();
    /* the editor: real line breaks; std::string through a resize callback */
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
    ImGui::InputTextMultiline("##msg", text_buf.data(), text_buf.capacity() + 1, ImVec2(-1, 110.0f), ImGuiInputTextFlags_CallbackResize, Cb::resize,
                              &text_buf);
    ImGui::EndDisabled();
    bool deact = ImGui::IsItemDeactivatedAfterEdit();
    bool ctrl_enter = ImGui::IsItemFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter, false);

    if (!locked && (deact || ctrl_enter)) {
        apply_text_editor(ctx);
    }
    /* live check and measures */
    uint16_t codes[FKD_TEXT_MAX_GLYPHS + 64];
    char why[300] = "";
    int n = fkd_text_to_codes(db, text_buf.c_str(), text_wide ? 1 : 0, codes, FKD_TEXT_MAX_GLYPHS + 1, why, sizeof(why));

    if (!text_err.empty()) {
        ImGui::TextColored(kError, "Not applied: %s", text_err.c_str());
    } else if (n < 0) {
        ImGui::TextColored(kError, "%s", why);
    } else {
        int w = 0, lines = 0;
        char advice[300];
        uint16_t oc[FKD_TEXT_MAX_GLYPHS + 512];
        int on = fkd_text_codes(db, text_sel, 1, oc, FKD_TEXT_MAX_GLYPHS + 512);

        fkd_text_metrics(db, codes, n, &w, &lines);
        fkd_text_advice(db, text_sel, codes, n, advice, sizeof(advice));
        ImGui::Text("%d glyphs (%d bytes; the original has %d), %d line%s, widest line %d pixels", n, n * 2, on, lines, lines == 1 ? "" : "s", w);
        if (advice[0] != '\0') {
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "Note: %s", advice);
        }
    }
    ImGui::TextDisabled("Edits are kept when you leave the box (or Ctrl+Enter). Plain ASCII; Enter makes a line break; [n] writes glyph n; [[ is a '['.");
}

void DataTab::go_to_change(const FkdChange& c)
{
    if (c.t == nullptr) {
        view = ntables();
        select_text(c.msg, true);
        return;
    }
    for (int i = 0; i < ntables(); i++) {
        if (fkd_table_at(i) == c.t) {
            view = i;
        }
    }
    TableView& v = tv();

    v.filter[0] = '\0';
    v.edited_only = false;
    v.sel_row = c.row;
    v.sel_field = (int)(c.f - c.t->f);
    v.scroll_row = c.row;
    v.scroll_field = v.sel_field;
}

void DataTab::draw_changes_popup(Context& ctx)
{
    if (open_changes) {
        ImGui::OpenPopup("Changes##data");
        open_changes = false;
    }
    ImGui::SetNextWindowSize(ImVec2(860, 480), ImGuiCond_Appearing);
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

    ImGui::Text("%d change(s) against the disc's main.dol. A click goes there.", n);
    if (ImGui::BeginTable("##chg", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable,
                          ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.4f))) {
        ImGui::TableSetupColumn("Where", ImGuiTableColumnFlags_WidthFixed, 330.0f);
        ImGui::TableSetupColumn("Was", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableHeadersRow();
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
            ImGui::TableNextColumn();
            if (ImGui::Selectable(where.c_str(), false, ImGuiSelectableFlags_None)) {
                go_to_change(v[k]);
                ImGui::CloseCurrentPopup();
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(was.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(kChanged, "%s", now.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Revert")) {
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
        ImGui::EndTable();
    }
    std::free(v);
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void DataTab::tools_menu(Context& ctx)
{
    if (db == nullptr) {
        return;
    }
    if (ImGui::MenuItem("Text & Data: dump every table and message...")) {
        ctx.save_file_dialog("data_dump", "Dump the game's tables and text (for your own use)", { { "TOML", "toml" }, { "All files", "*" } },
                             ctx.setting("data_dir").empty() ? std::string("game_data.toml") : ctx.setting("data_dir") + "/game_data.toml",
                             [this](Context& c, const std::string& p) {
                                 c.set_setting("data_dir", folder_of(p));
                                 export_edits(c, p, FKD_EXPORT_ALL);
                             });
    }
}

void DataTab::draw_panel(Context& ctx)
{
    if (db == nullptr) {
        ImGui::TextWrapped("%s", open_error.empty() ? "No disc." : open_error.c_str());
        return;
    }
    refresh_budget();
    draw_toolbar(ctx);
    draw_view_bar(ctx);
    find_keys(ctx);
    draw_find_bar(ctx);
    if (!import_report.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.4f, 1), "Import: %s", import_report.substr(0, import_report.find('\n')).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Dismiss")) {
            import_report.clear();
        }
    }
    ImGui::Separator();
    if (text_view()) {
        draw_text(ctx);
    } else {
        draw_table(ctx, table());
    }
    draw_changes_popup(ctx);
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
        bool stale = added_gen != 0 && added_gen != gen;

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

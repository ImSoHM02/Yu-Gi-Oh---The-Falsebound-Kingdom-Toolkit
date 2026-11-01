/*
 * The New arenas tab (data/fka.h): battle arenas a mod folder adds (ids 20 to 49) or takes over (the game's empty arena 19). A list of
 * the mod's arenas on the left and the mods it requires (whose arenas it may use) under it; on the right the checks, the arena (id,
 * donor, like), its scenery placements and its members (fog, lights, battle camera with the cursor mask rule checked live). The
 * primary slot puts the list into the Patch tab's list as one entry, "New arenas", which only the Mod folder output writes
 * (data/arena.toml and arena/<id>/piece<n>.dat). Other tabs ask for the arena view through link_values("arena_view") (the Stages
 * painter's ids, the Scripts checker's engagements) and for the mods it requires through link_values("requires") (the mod folder's
 * mod.ini).
 */
#include "tk_docks.h"
#include "tk_testgame.h"
#include "tk_tab.h"
#include "tk_ui.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "fka.h"
#include "fkd.h"
#include "mv_core.h"
#include "s3d_props.h"

using namespace tk;
namespace fs = std::filesystem;

namespace {

#define ARENAS_PATH "mod:arenas"

bool read_bytes(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(fs::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

std::string file_name_of(const std::string& p)
{
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}

std::string folder_of(const std::string& p)
{
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string() : p.substr(0, s);
}

uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void append32(std::vector<uint8_t>& b, uint32_t v)
{
    b.push_back((uint8_t)(v >> 24));
    b.push_back((uint8_t)(v >> 16));
    b.push_back((uint8_t)(v >> 8));
    b.push_back((uint8_t)v);
}

/* A scenery piece of the mod's own: an HSD archive whose first word is its size. */
bool piece_file_ok(const std::vector<uint8_t>& b, std::string& why)
{
    if (b.size() < 0x20 || be32(b.data()) != b.size()) {
        why = "not a scene archive (an HSD archive whose first word is its size)";
        return false;
    }
    if (b.size() > FKA_SCENE_MAX) {
        char b[96];
        std::snprintf(b, sizeof b, "larger than the arena's scenery room (0x%X bytes)", FKA_SCENE_MAX);
        why = b;
        return false;
    }
    return true;
}

const char* const k_like_what =
    "Where the game treats arenas by number, the arena behaves like this retail arena: the trait terrain of the Adept traits and the base "
    "defence bonus (0 road, 1 forest, 2 and 3 water...), the map's sparks and water rings on its cells, the shore sounds of 2, and the "
    "God-summon tint and camera of 14, 17 and 18 (which also start the battle camera's cursor at column 2). 19: none of these.";

class ArenasTab : public Tab, public s3d::Host {
public:
    ArenasTab()
    {
        ed.set_host(this);
        ed.set_name("arenas");
        pe.changing = [this]() { ed.push_undo(); };
        pe.changed = [this]() {
            bump();
            if (ctx_ != nullptr && !ctx_->engine_busy()) {
                sync_editor(*ctx_);
            }
        };
    }
    ~ArenasTab() override { close(); }
    const char* id() const override { return "arenas"; }
    const char* title() const override { return "New arenas"; }
    bool full_body() const override { return true; }
    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context&) override
    {
        ed.disc_closing();
        ref_arena = -1;
        close();
        fka_set_free(&set);
        files.clear();
        pe.doc.clear();
        req.clear();
        others.clear();
        other_props.clear();
        sel = -1;
        version++;
    }
    void toolbar(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    bool wants_viewport() const override { return true; }
    void draw_viewport_ui(Context& ctx) override { ed.viewport_ui(ctx); }
    void render(Context& ctx, int x, int y, int w, int h) override { ed.render(ctx, x, y, w, h); }
    void frame(Context& ctx) override { ed.frame(ctx); }
    bool idle() const override { return ed.idle(); }
    void edit_menu(Context& ctx) override;
    void tools_menu(Context& ctx) override { test_game_menu(ctx); }
    /* s3d::Host: the 3D view's edits go into the arena's members */
    bool asset_bytes(const s3d::Asset& a, std::vector<uint8_t>& out) override;
    void edited(s3d::Editor& e, bool done) override;
    std::string snapshot() override;
    void restore(s3d::Editor& e, const std::string& s) override;
    void marker_moved(s3d::Editor& e, int index, const float pos[3], bool done) override;
    bool place_asset(s3d::Editor& e, const s3d::Asset& a, int part, const float* at, std::string& why) override;
    bool duplicate(s3d::Editor& e, const std::vector<int>& sel, std::string& why) override;
    bool remove(s3d::Editor& e, const std::vector<int>& sel, std::string& why) override;
    std::string refuse_asset(const s3d::Asset& a, int part) override;
    /* the browser's Mod group: Add glTF (a prop when the Props tool is on), and a picked glTF file's options, Re-import and report */
    void mod_actions(s3d::Editor& e, Context& c) override { pe.mod_actions(c, e, props_mode() ? props_place(true) : nullptr); }
    bool has_mod_actions() const override { return true; }
    void mod_item(s3d::Editor& e, Context& c, const s3d::Asset& a, float w) override { pe.mod_item(c, e, a, w); }
    void mod_item_actions(s3d::Editor& e, Context& c, const s3d::Asset& a) override { pe.mod_item_actions(c, e, a); }
    bool patch_version(Context&, const std::string& p, int, uint64_t& v) override
    {
        if (p != ARENAS_PATH) {
            return false;
        }
        /* the entry carries data/props.toml, which holds the Stages tab's props too (one document) */
        v = (version * 1099511628211ull) ^ pe.doc.fingerprint();
        return true;
    }
    bool patch_rebuild(Context& ctx, const std::string& p, int) override { return p == ARENAS_PATH && add_to_patch(ctx); }
    std::string patch_stale_note(Context&, const std::string&, int) override { return "New arenas has newer changes"; }
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    void link_values(Context& ctx, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override;

private:
    /* a line under Checks and where it is (an arena id, a placement, a prop, a group; -1 when it has none) */
    struct Issue {
        int level = 1; /* 1 warning, 2 error */
        std::string text;
        int arena = -1, place = -1, prop = -1, group = -1;
        Issue(int l, std::string t, int a = -1, int pl = -1, int pr = -1, int g = -1)
            : level(l), text(std::move(t)), arena(a), place(pl), prop(pr), group(g)
        {
        }
    };
    struct Req {
        std::string dir;
        FkaSet s{};
        Req() = default;
        Req(const Req& o) : dir(o.dir) { fka_set_copy(&s, &o.s); }
        Req& operator=(const Req& o)
        {
            if (this != &o) {
                dir = o.dir;
                fka_set_copy(&s, &o.s);
            }
            return *this;
        }
        ~Req() { fka_set_free(&s); }
    };

    FkdDb* db = nullptr;
    FkaSet set{};
    std::map<std::pair<int, int>, std::vector<uint8_t>> files; /* (arena, placement) -> the mod's own piece */
    std::map<std::pair<int, int>, std::string> file_from;
    std::vector<Req> req;      /* the mods this one requires (read from their folders) */
    std::vector<Req> others;   /* other mod folders beside the last one opened (for the hints) */
    struct OtherProps {
        std::string mod;       /* the folder's name */
        s3d::PropsDoc doc;     /* its [props.*] (their own files are not read) */
    };
    std::vector<OtherProps> other_props; /* the props of the mods beside it and of the mods it requires (placement conflicts) */
    void read_other_props(const std::string& dir);
    int sel = -1;
    uint64_t version = 1;
    uint64_t view_version = 0;
    std::unique_ptr<FkaView> view{ new FkaView() };
    int group = 0;
    char filter[64] = "";
    char outl_filter[64] = "";
    bool new_popup = false;
    int new_id = 20;
    std::string edit_id;
    char edit_buf[512] = "";

    /* the 3D view (arena3d.inc) */
    s3d::Editor ed;
    int ref_arena = -1;        /* a retail arena shown read only (0-18), -1: the selected new arena */
    FkaArena ref_tmp{};        /* that arena as an arena entry with it as the donor and no edits */
    uint64_t synced = ~0ull;   /* what the view was last built from */
    bool show_monsters = true, show_camera = true, show_lights = true;
    int cam_kind = 0;          /* 0 the grid of positions (cursor 0), 1 positions B, 2 positions C */
    int cam_col = 3, cam_row = 1, cam_bc = 0;
    bool look = false;         /* look through the battle camera */
    bool frame_after_sync = true;
    Context* ctx_ = nullptr; /* frame the arena once its view is built (a new arena or reference shown) */
    int mon_ids[2][3] = { { -1, -1, -1 }, { -1, -1, -1 } };
    bool fold_sel = true, fold_cam = true, fold_lights = false, fold_fog = false, fold_mon = false, fold_scen = true, fold_mem = false;
    bool fold_arena = true, fold_list = true, fold_req = true;
    /* the layout (tk_docks.h): Scene on the left, the Inspector on the right, Assets under the view */
    ui::Docks docks{ "arenas", "Scene", "Inspector", "Assets" };
    bool docks_loaded = false;
    std::vector<Issue> shown_issues; /* the Checks list as last drawn (Go to) */
    struct Go {
        bool on = false;
        int place = -1, prop = -1, group = -1;
    } go;
    void go_to(int n);
    void apply_go();
    void page_tool(Context& ctx);
    void page_arena(Context& ctx);
    /* props (scene3d/s3d_props.h): [props.arena.<id>] of the mod, on its new arenas and on the game's 0-18 */
    s3d::PropsEdit pe;
    int prop_mode = 0;         /* what the browser places on a new arena: 0 placements, 1 props (the game's arenas: props only) */
    bool fold_props = true;
    s3d::PropsReport prep;     /* the shown place's props, checked (at the last sync) */
    s3d::PropsBase pbase;
    uint64_t pissues_version = 0;
    std::vector<Issue> pissues; /* every place's props, checked */
    int view_id() const { return ref_arena >= 0 ? ref_arena : (sel >= 0 && sel < set.n ? set.v[sel].id : -1); }
    s3d::PropsPlace* props_place(bool make)
    {
        int id = view_id();
        return id < 0 ? nullptr : make ? &pe.doc.get(true, id) : pe.doc.find(true, id);
    }
    bool props_mode() const { return ref_arena >= 0 || prop_mode == 1; }
    void props_base(Context& ctx, const FkaArena* a, s3d::PropsBase& b);
    const std::vector<Issue>& props_issues();
    const FkaArena* view_arena();
    void sync_editor(Context& ctx);
    std::string mtext(const FkaArena* a, const std::string& key);
    int32_t mget(const FkaArena* a, const std::string& key) { return fka_get(db, a, key.c_str()); }
    float mgetf(const FkaArena* a, const std::string& key);
    bool mset_raw(const std::string& key, int32_t raw);
    void mon_place(int side, int slot, float out[3]) const;
    void cam_center(int like, float out[3]) const;
    void battle_eye(const FkaArena* a, float eye[3]);
    void frame_selected(Context& ctx);
    void frame_camera(Context& ctx);
    void frame_lights(Context& ctx);
    void frame_fog(Context& ctx);
    void frame_monsters(Context& ctx);
    void draw_right(Context& ctx, float w, float h);
    bool test_3d(Context& ctx, const std::string& verb, const std::string& arg);

    void close()
    {
        if (db != nullptr) {
            fkd_db_free(db);
            db = nullptr;
        }
    }
    FkaArena* cur() { return sel >= 0 && sel < set.n ? &set.v[sel] : nullptr; }
    void bump() { version++; }
    void sync_view();
    int free_id(int from) const;
    std::string id_note(int id) const;
    std::vector<Issue> issues();
    int errors();
    uint32_t piece_size(const FkaArena& a, int k) const;
    bool add_to_patch(Context& ctx);
    void test_in_game(Context& ctx);
    std::vector<uint8_t> bundle();
    void new_arena(int id, int donor);
    void open_mod(Context& ctx, const std::string& dir);
    bool add_required(Context& ctx, const std::string& dir);
    bool set_piece_file(Context& ctx, int k, const std::string& path);
    bool set_entry(const std::string& key, const std::string& value, std::string& why);
    bool edit_text(const std::string& id, const std::string& value, std::string& out, float w);
    void draw_new_popup(Context& ctx);
    void frame_arena(Context& ctx, FkaArena& a);
    void frame_scenery(Context& ctx, FkaArena& a);
    void frame_members(Context& ctx, FkaArena& a);
    void draw_left(Context& ctx, float w, float h);
};

void ArenasTab::on_disc_opened(Context& ctx)
{
    close();
    FkDisc* d = ctx.disc().iso;
    if (d == nullptr) {
        return;
    }
    std::vector<uint8_t> dol(d->dol_size);
    char err[300];
    if (d->dol_size > 0 && fk_disc_read(d, d->dol_off, dol.data(), dol.size())) {
        db = fkd_db_open(dol.data(), dol.size(), err, sizeof err);
    }
    ed.disc_opened(ctx);
    bump();
}

void ArenasTab::sync_view()
{
    if (view_version == version) {
        return;
    }
    view_version = version;
    std::vector<const FkaSet*> o;
    for (const Req& r : req) {
        o.push_back(&r.s);
    }
    for (const Req& r : others) {
        bool dup = false;
        for (const Req& q : req) {
            dup = dup || std::strcmp(q.s.mod, r.s.mod) == 0;
        }
        if (!dup) {
            o.push_back(&r.s);
        }
    }
    fka_view(db, &set, o.empty() ? nullptr : o.data(), (int)o.size(), view.get());
}

void ArenasTab::link_values(Context&, const std::string& what, std::vector<std::pair<std::string, std::string>>& out)
{
    if (what == "arena_version") {
        out.emplace_back(std::to_string(version), "");
    } else if (what == "arena_view") {
        sync_view();
        for (int id = 0; id < 256; id++) {
            out.emplace_back(std::to_string(id), std::string(view->usable[id] ? "1" : "0") + "|" + view->label[id] + "|" + view->why[id]);
        }
    } else if (what == "requires") {
        for (int i = 0; i < set.nreq; i++) {
            out.emplace_back(set.needs[i], "");
        }
    } else if (what == "requires_dirs") {
        for (const Req& r : req) {
            out.emplace_back(r.dir, r.dir); /* the folders the required mods were read from (Test in game copies them) */
        }
    }
}

int ArenasTab::free_id(int from) const
{
    for (int id = from; id <= FKA_ID_LAST; id++) {
        if (fka_find_c(&set, id) == nullptr) {
            return id;
        }
    }
    return fka_find_c(&set, 19) == nullptr ? 19 : -1;
}

/* Who else defines an arena id (a required mod, another mod folder beside this one); "" when none. */
std::string ArenasTab::id_note(int id) const
{
    for (const Req& r : req) {
        if (fka_find_c(&r.s, id) != nullptr) {
            return "\"" + std::string(r.s.mod) + "\" (required) defines it too";
        }
    }
    for (const Req& r : others) {
        if (fka_find_c(&r.s, id) != nullptr) {
            return "\"" + std::string(r.s.mod) + "\" defines it too";
        }
    }
    return std::string();
}

uint32_t ArenasTab::piece_size(const FkaArena& a, int k) const
{
    const FkaPiece& p = a.piece[k];
    if (p.kind == FKA_PIECE_FILE) {
        auto it = files.find({ a.id, k });
        return it != files.end() ? (uint32_t)it->second.size() : 0;
    }
    if (p.kind != FKA_PIECE_BATTLE && p.kind != FKA_PIECE_LOCAL) {
        return 0;
    }
    return 0; /* filled in by the caller from the catalogue (needs the disc) */
}

std::vector<ArenasTab::Issue> ArenasTab::issues()
{
    std::vector<Issue> v;
    FkdDiag d{};
    fka_check(db, &set, &d);
    for (int i = 0; i < d.n; i++) {
        int id = -1;
        if (std::sscanf(d.v[i].text, "arena %d", &id) != 1) { /* every line of the arena check starts with its id */
            id = -1;
        }
        v.emplace_back(d.v[i].level, d.v[i].text, id);
    }
    fkd_diag_free(&d);
    for (int i = 0; i < set.n; i++) {
        const FkaArena& a = set.v[i];
        for (int k = 0; k < FKA_PLACES; k++) {
            if (a.piece[k].kind == FKA_PIECE_FILE) {
                auto it = files.find({ a.id, k });
                std::string why;
                if (it == files.end()) {
                    v.emplace_back(2, "arena " + std::to_string(a.id) + " placement " + std::to_string(k) + ": the file " + a.piece[k].path +
                                          " was not read", a.id, k);
                } else if (!piece_file_ok(it->second, why)) {
                    v.emplace_back(2, "arena " + std::to_string(a.id) + " placement " + std::to_string(k) + ": " + why, a.id, k);
                }
            }
        }
        std::string note = id_note(a.id);
        if (!note.empty()) {
            v.emplace_back(1, "arena " + std::to_string(a.id) + ": " + note + "; with both installed the later mod in the load order wins", a.id);
        }
    }
    for (const auto& pi : props_issues()) {
        v.push_back(pi);
    }
    for (int r = 0; r < set.nreq; r++) {
        bool found = false;
        for (const Req& q : req) {
            found = found || std::strcmp(q.s.mod, set.needs[r]) == 0;
        }
        if (!found) {
            v.emplace_back(1, std::string("requires \"") + set.needs[r] +
                                  "\": the toolkit has not read that mod's folder, so its arenas are not offered (Add required mod…)");
        }
    }
    return v;
}

int ArenasTab::errors()
{
    int n = 0;
    for (const auto& i : issues()) {
        n += i.level >= 2 ? 1 : 0;
    }
    return n;
}

void ArenasTab::new_arena(int id, int donor)
{
    FkaArena* a = fka_add(&set, id);
    fka_set_donor(db, a, donor);
    sel = set.n - 1;
    ref_arena = -1;
    bump();
}

bool ArenasTab::set_piece_file(Context& ctx, int k, const std::string& path)
{
    FkaArena* a = cur();
    std::vector<uint8_t> b;
    std::string why;
    if (a == nullptr || k < 0 || k >= FKA_PLACES) {
        return false;
    }
    if (!read_bytes(path, b) || !piece_file_ok(b, why)) {
        ctx.log(Level::Error, "New arenas: %s: %s.", file_name_of(path).c_str(), why.empty() ? "cannot be read" : why.c_str());
        return false;
    }
    a->piece[k] = FkaPiece{};
    a->piece[k].kind = FKA_PIECE_FILE;
    std::snprintf(a->piece[k].path, sizeof a->piece[k].path, "arena/%d/piece%d.dat", a->id, k);
    files[{ a->id, k }] = b;
    file_from[{ a->id, k }] = file_name_of(path);
    s3d::Asset fa;
    fa.kind = s3d::Asset::File;
    fa.file = a->piece[k].path;
    ed.forget_model(fa);
    bump();
    ctx.log(Level::Info, "New arenas: arena %d placement %d shows %s (%zu bytes).", a->id, k, file_name_of(path).c_str(), b.size());
    return true;
}

/* id, donor, like, scenery.<n> (a reference or "none"), or a member */
bool ArenasTab::set_entry(const std::string& key, const std::string& value, std::string& why)
{
    FkaArena* a = cur();
    char w[300] = "";
    if (a == nullptr) {
        why = "no arena selected";
        return false;
    }
    if (key == "id") {
        int id = std::atoi(value.c_str());
        if (id < FKA_ID_FIRST || id > FKA_ID_LAST) {
            why = "a new arena's id is 19 or 20 to 49";
            return false;
        }
        if (id != a->id && fka_find_c(&set, id) != nullptr) {
            why = "arena " + std::to_string(id) + " is already in the list";
            return false;
        }
        std::map<std::pair<int, int>, std::vector<uint8_t>> moved;
        for (auto it = files.begin(); it != files.end();) {
            if (it->first.first == a->id) {
                moved[{ id, it->first.second }] = it->second;
                it = files.erase(it);
            } else {
                ++it;
            }
        }
        files.insert(moved.begin(), moved.end());
        for (int k = 0; k < FKA_PLACES; k++) {
            if (a->piece[k].kind == FKA_PIECE_FILE) {
                std::snprintf(a->piece[k].path, sizeof a->piece[k].path, "arena/%d/piece%d.dat", id, k);
            }
        }
        pe.doc.move_place(true, a->id, id); /* its props go with it */
        a->id = id;
        bump();
        return true;
    }
    if (key == "donor") {
        int d = value == "none" ? -1 : std::atoi(value.c_str());
        if (d < -1 || d > FKA_DONOR_LAST) {
            why = "a donor is a retail arena with a camera, 0 to 18 (or none)";
            return false;
        }
        fka_set_donor(db, a, d);
        bump();
        return true;
    }
    if (key == "like") {
        int l = value == "donor" ? -1 : std::atoi(value.c_str());
        if (l < -1 || l > 19) {
            why = "like is a retail arena, 0 to 19 (or donor)";
            return false;
        }
        a->like = l;
        bump();
        return true;
    }
    if (key.rfind("scenery.", 0) == 0) {
        int k = std::atoi(key.c_str() + 8);
        if (k < 0 || k >= FKA_PLACES) {
            why = "placements are 0 to 19";
            return false;
        }
        if (value.empty() || value == "none") {
            a->piece[k] = FkaPiece{};
            files.erase({ a->id, k });
            bump();
            return true;
        }
        FkaPiece p;
        if (!fka_parse_piece(value.c_str(), &p, w, sizeof w)) {
            why = w;
            return false;
        }
        if (p.kind == FKA_PIECE_FILE) {
            why = "choose a file of your own with File…";
            return false;
        }
        a->piece[k] = p;
        files.erase({ a->id, k });
        bump();
        return true;
    }
    const FkdTable* t;
    const FkdField* f;
    int row;
    int64_t v = 0;
    if (!fka_member_find(key.c_str(), &t, &row, &f)) {
        why = "no member " + key + " in an arena";
        return false;
    }
    if (value == "revert") {
        fka_revert(a, key.c_str());
        bump();
        return true;
    }
    if (db == nullptr || !fkd_parse(db, t, row, f, value.c_str(), &v, w, sizeof w) || !fka_set(db, a, key.c_str(), v, w, sizeof w)) {
        why = key + ": " + w;
        return false;
    }
    bump();
    return true;
}

void ArenasTab::open_mod(Context& ctx, const std::string& dir)
{
    FkaSet got{};
    FkdDiag d{};
    char why[300] = "";
    int n = fka_read_mod(db, dir.c_str(), "", &got, &d, why, sizeof why);
    for (int i = 0; i < d.n; i++) {
        ctx.log(d.v[i].level >= 2 ? Level::Error : Level::Warn, "New arenas: %s: line %d: %s.", file_name_of(dir).c_str(), d.v[i].line, d.v[i].text);
    }
    fkd_diag_free(&d);
    for (int i = 0; i < got.n; i++) {
        FkaArena& a = got.v[i];
        a.mod[0] = '\0';
        for (int k = 0; k < FKA_PLACES; k++) {
            if (a.piece[k].kind == FKA_PIECE_FILE) {
                std::vector<uint8_t> b;
                if (read_bytes(dir + "/" + a.piece[k].path, b)) {
                    files[{ a.id, k }] = b;
                    file_from[{ a.id, k }] = a.piece[k].path;
                } else {
                    ctx.log(Level::Error, "New arenas: %s: arena %d placement %d: %s cannot be read.", file_name_of(dir).c_str(), a.id, k, a.piece[k].path);
                }
                std::snprintf(a.piece[k].path, sizeof a.piece[k].path, "arena/%d/piece%d.dat", a.id, k);
            }
        }
        FkaArena* old = fka_find(&set, a.id);
        if (old != nullptr) {
            fka_remove(&set, (int)(old - set.v));
        }
        FkaArena* nw = fka_add(&set, a.id);
        free(nw->edit);
        *nw = a;
        a.edit = nullptr; /* moved */
        a.nedit = a.capedit = 0;
    }
    /* the requires lines, and the folders beside it: the required mods' arenas and the hints */
    for (int r = 0; r < got.nreq; r++) {
        bool have = false;
        for (int q = 0; q < set.nreq; q++) {
            have = have || std::strcmp(set.needs[q], got.needs[r]) == 0;
        }
        if (!have && set.nreq < FKA_REQUIRES_MAX) {
            std::snprintf(set.needs[set.nreq++], 64, "%s", got.needs[r]);
        }
    }
    fka_set_free(&got);
    others.clear();
    FkaSet* sib = nullptr;
    int ns = fka_read_siblings(db, dir.c_str(), &sib);
    for (int i = 0; i < ns; i++) {
        Req r;
        r.dir = folder_of(dir) + "/" + sib[i].mod;
        fka_set_copy(&r.s, &sib[i]);
        fka_set_free(&sib[i]);
        others.push_back(r);
    }
    free(sib);
    for (int q = 0; q < set.nreq; q++) {
        bool loaded = false;
        for (const Req& r : req) {
            loaded = loaded || std::strcmp(r.s.mod, set.needs[q]) == 0;
        }
        for (const Req& r : others) {
            if (!loaded && std::strcmp(r.s.mod, set.needs[q]) == 0) {
                req.push_back(r);
                loaded = true;
            }
        }
    }
    /* the props of the folder ([props.*] of its data/*.toml) and the model files they name */
    std::vector<std::string> problems;
    int np = pe.doc.read_mod(dir, problems);
    for (const std::string& p : problems) {
        ctx.log(Level::Warn, "New arenas: %s: %s.", file_name_of(dir).c_str(), p.c_str());
    }
    for (const std::string& f : pe.doc.used_files()) {
        s3d::Asset fa;
        fa.kind = s3d::Asset::File;
        fa.file = f;
        ed.forget_model(fa);
    }
    /* the props of the folders beside it (and so of the mods it requires that sit there): placement conflicts */
    other_props.clear();
    for (const Req& r : others) {
        read_other_props(r.dir);
    }
    for (const Req& r : req) {
        read_other_props(r.dir);
    }
    sel = set.n > 0 ? 0 : -1;
    bump();
    ctx.log(Level::Info, "New arenas: read %d arena%s and the props of %d place%s from %s%s.", n, n == 1 ? "" : "s", np, np == 1 ? "" : "s",
            file_name_of(dir).c_str(), set.nreq > 0 ? " (with the mods it requires)" : "");
}

/* Another mod folder's props (by its folder name; read again when it is read again). */
void ArenasTab::read_other_props(const std::string& dir)
{
    std::string name = file_name_of(dir);
    other_props.erase(std::remove_if(other_props.begin(), other_props.end(), [&](const OtherProps& o) { return o.mod == name; }), other_props.end());
    OtherProps o;
    o.mod = name;
    std::vector<std::string> problems;
    if (o.doc.read_mod(dir, problems) > 0 && !o.doc.empty()) {
        other_props.push_back(std::move(o));
    }
    bump();
}

bool ArenasTab::add_required(Context& ctx, const std::string& dir)
{
    Req r;
    FkdDiag d{};
    char why[300] = "";
    std::string name = file_name_of(dir);
    fka_read_mod(db, dir.c_str(), name.c_str(), &r.s, &d, why, sizeof why);
    fkd_diag_free(&d);
    r.dir = dir;
    if (set.nreq >= FKA_REQUIRES_MAX) {
        ctx.log(Level::Error, "New arenas: a mod requires at most %d mods.", FKA_REQUIRES_MAX);
        return false;
    }
    read_other_props(dir);
    for (int q = 0; q < set.nreq; q++) {
        if (name == set.needs[q]) {
            req.erase(std::remove_if(req.begin(), req.end(), [&](const Req& o) { return name == o.s.mod; }), req.end());
            req.push_back(r);
            bump();
            return true;
        }
    }
    std::snprintf(set.needs[set.nreq++], 64, "%s", name.c_str());
    req.push_back(r);
    bump();
    ctx.log(Level::Info, "New arenas: the mod requires %s (%d arena%s of its own); the mod folder's mod.ini gets requires = %s.", name.c_str(), r.s.n,
            r.s.n == 1 ? "" : "s", name.c_str());
    return true;
}

std::vector<uint8_t> ArenasTab::bundle()
{
    struct F {
        std::string path;
        const uint8_t* p;
        size_t n;
    };
    FkdBuf tb{};
    fka_toml(db, &set, nullptr, nullptr, &tb);
    std::string toml(tb.p != nullptr ? tb.p : "", tb.n);
    fkd_buf_free(&tb);
    std::vector<F> fl;
    if (set.n > 0) {
        fl.push_back({ FKA_TOML_FILE, (const uint8_t*)toml.data(), toml.size() });
    }
    /* the props: data/props.toml and the model files of the mod's own they name (props/<name>) */
    std::string ptoml = pe.doc.toml();
    if (!ptoml.empty()) {
        fl.push_back({ "data/props.toml", (const uint8_t*)ptoml.data(), ptoml.size() });
        for (const std::string& f : pe.doc.used_files()) {
            const std::vector<uint8_t>& b = pe.doc.files[f];
            fl.push_back({ f, b.data(), b.size() });
        }
    }
    for (int i = 0; i < set.n; i++) {
        const FkaArena& a = set.v[i];
        for (int k = 0; k < FKA_PLACES; k++) {
            auto it = files.find({ a.id, k });
            if (a.piece[k].kind == FKA_PIECE_FILE && it != files.end()) {
                fl.push_back({ a.piece[k].path, it->second.data(), it->second.size() });
            }
        }
    }
    std::vector<uint8_t> b = { 'F', 'K', 'M', 'B' };
    append32(b, (uint32_t)fl.size());
    for (const F& f : fl) {
        b.push_back((uint8_t)(f.path.size() >> 8));
        b.push_back((uint8_t)f.path.size());
        b.insert(b.end(), f.path.begin(), f.path.end());
        append32(b, (uint32_t)f.n);
        b.insert(b.end(), f.p, f.p + f.n);
    }
    return b;
}

bool ArenasTab::add_to_patch(Context& ctx)
{
    int np = pe.doc.count();
    if (set.n == 0 && np == 0) {
        ctx.log(Level::Error, "New arenas: the list is empty and no arena has props.");
        return false;
    }
    int e = errors();
    if (e > 0) {
        ctx.log(Level::Error, "New arenas: not added: %d error%s (see Checks).", e, e == 1 ? "" : "s");
        return false;
    }
    std::vector<uint8_t> b = bundle();
    char src[160];
    std::snprintf(src, sizeof src, "New arenas: %d arena%s, %d prop%s", set.n, set.n == 1 ? "" : "s", np, np == 1 ? "" : "s");
    bool ok = ctx.add_pending(ARENAS_PATH, -1, b.data(), b.size(), src);
    if (ok) {
        ctx.log(Level::Info, "New arenas: %d arena%s and %d prop%s in the patch: write them with the Patch tab's Mod folder output.", set.n,
                set.n == 1 ? "" : "s", np, np == 1 ? "" : "s");
    }
    return ok;
}

/* Test in game (tk_testgame.h): a battle on the arena in view at the 3D view's time of day (the program's --start-battle) */
void ArenasTab::test_in_game(Context& ctx)
{
    static const char* const times[] = { "day", "evening", "night" };
    GameTest t;
    int id = view_id();
    t.place = id >= 0 ? "arena " + std::to_string(id) : std::string("the arena");
    t.start_opt = "--start-battle";
    if (id < 0) {
        t.refusal = "choose an arena first";
    } else {
        t.start_value = std::to_string(id) + ",time=" + times[std::clamp(ed.time, 0, 2)];
    }
    t.errors = errors();
    t.add_to_patch = [this](Context& c) { return add_to_patch(c); };
    test_game_start(ctx, t);
}

bool ArenasTab::edit_text(const std::string& id, const std::string& value, std::string& out, float w)
{
    char tmp[512];
    bool mine = edit_id == id;
    char* buf = mine ? edit_buf : tmp;
    if (!mine) {
        std::snprintf(tmp, sizeof tmp, "%s", value.c_str());
    }
    ImGui::SetNextItemWidth(w);
    ImGui::InputText(id.c_str(), buf, sizeof tmp);
    if (ImGui::IsItemActivated()) {
        edit_id = id;
        std::memcpy(edit_buf, buf, sizeof edit_buf);
    }
    bool done = false;
    if (ImGui::IsItemDeactivated() && edit_id == id) {
        done = ImGui::IsItemDeactivatedAfterEdit();
        out = edit_buf;
        edit_id.clear();
    }
    return done;
}

/* ---- toolbar and status ------------------------------------------------------------------------------------------------------ */

void ArenasTab::toolbar(Context& ctx)
{
    bool dlg = ctx.dialog_open();
    ui::toolbar_cluster("Arenas");
    if (ui::button("New arena" TK_ELLIPSIS, 0, nullptr, "A new arena: pick its id and the retail arena it starts as", db != nullptr && !dlg &&
                                                                                                                       free_id(20) >= 0)) {
        new_popup = true;
    }
    ImGui::SameLine();
    if (ui::button("Duplicate", 0, nullptr, "A copy of the selected arena with the next free id", cur() != nullptr && free_id(20) >= 0)) {
        FkaSet tmp{};
        tmp.n = 0;
        FkaArena* c = fka_add(&tmp, 0);
        free(c->edit);
        *c = *cur();
        FkaSet copy{};
        fka_set_copy(&copy, &tmp);
        tmp.v[0].edit = nullptr; /* shared with cur(): not freed */
        tmp.v[0].nedit = 0;
        fka_set_free(&tmp);
        int id = free_id(20);
        FkaArena* d = fka_add(&set, id);
        free(d->edit);
        *d = copy.v[0];
        copy.v[0].edit = nullptr;
        copy.v[0].nedit = copy.v[0].capedit = 0;
        fka_set_free(&copy);
        for (int k = 0; k < FKA_PLACES; k++) {
            auto it = files.find({ cur()->id, k });
            if (it != files.end()) {
                files[{ id, k }] = it->second;
                std::snprintf(d->piece[k].path, sizeof d->piece[k].path, "arena/%d/piece%d.dat", id, k);
            }
        }
        if (const s3d::PropsPlace* pp = pe.doc.find(true, cur()->id)) {
            s3d::PropsPlace copy = *pp; /* its props too */
            copy.id = id;
            pe.doc.get(true, id) = copy;
        }
        d->id = id;
        sel = set.n - 1;
        bump();
    }
    ImGui::SameLine();
    if (ui::button("Open mod folder" TK_ELLIPSIS, 0, nullptr, "Read the new arenas of a mod folder back (data/*.toml [new_arena] sections, their piece files and "
                                                              "mod.ini's requires)",
                   db != nullptr && !dlg)) {
        ctx.folder_dialog("arenas_open_mod", "Open the new arenas of a mod folder", ctx.setting("arenas_dir"), [this](Context& c, const std::string& p) {
            c.set_setting("arenas_dir", p);
            open_mod(c, p);
        });
    }
    ed.toolbar(ctx);
    ui::toolbar_cluster("View");
    if (ui::checkbox("Battle camera##arlook", &look, "Look through the battle camera position chosen under Battle camera (the game's field of view, its "
                                                      "4:3 picture framed)")) {
        synced = ~0ull;
    }
    ImGui::SameLine();
    if (ui::button("Frame all", 0, "F", "Fit the arena in the view", view_arena() != nullptr)) {
        look = false;
        ed.look_through = false;
        ed.frame_all();
    }
    ui::toolbar_right();
    if (test_game_button(ctx, "Put the arenas in the patch, write the mod to a test folder and start the game program in a battle on this "
                              "arena at the time of day shown (the program is chosen once; Tools has the settings)")) {
        test_in_game(ctx);
    }
    ImGui::SameLine();
    PatchState ps = ctx.patch_state(this, ARENAS_PATH, -1);
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    int e = errors();
    bool any = set.n > 0 || pe.doc.count() > 0;
    std::string tip = !any ? "Make an arena or place props first" : e > 0 ? "Fix the errors under Checks first"
                                                                         : "Put the arenas and props in the Patch tab's list (Mod folder output only)";
    if (ui::primary_slot(slot, tip.c_str(), any && e == 0 && ctx.disc().iso != nullptr)) {
        add_to_patch(ctx);
    }
}

void ArenasTab::edit_menu(Context& ctx)
{
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, ed.can_undo())) {
        ed.undo();
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, ed.can_redo())) {
        ed.redo();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !ed.sel.empty())) {
        ed.duplicate_selected(ctx);
    }
}

void ArenasTab::status(Context&, std::vector<std::string>& parts)
{
    ed.status(parts);
    if (ref_arena >= 0) {
        parts.push_back("**Arena " + std::to_string(ref_arena) + "** (the game's)");
    } else if (FkaArena* a = cur()) {
        parts.push_back("**Arena " + std::to_string(a->id) + "**");
        parts.push_back(a->donor >= 0 ? "a copy of arena " + std::to_string(a->donor) : std::string("empty"));
        parts.push_back("like " + std::to_string(fka_like(a)));
    } else {
        parts.push_back(std::to_string(set.n) + " new arena" + (set.n == 1 ? "" : "s"));
    }
    if (set.nreq > 0) {
        parts.push_back("requires " + std::to_string(set.nreq) + " mod" + (set.nreq == 1 ? "" : "s"));
    }
}

/* ---- the panel --------------------------------------------------------------------------------------------------------------- */

void ArenasTab::draw_new_popup(Context&)
{
    if (new_popup) {
        ImGui::OpenPopup("New arena##na");
        new_popup = false;
        new_id = free_id(20);
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(440), ui::px(470)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New arena##na", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    sync_view();
    if (ui::begin_props("##napr", 60)) {
        ui::prop_label("Id");
        std::string pv = std::to_string(new_id);
        if (ui::begin_combo("##naid", pv.c_str(), ImGui::GetContentRegionAvail().x)) {
            for (int id = FKA_ID_FIRST; id <= FKA_ID_LAST; id++) {
                bool taken = fka_find_c(&set, id) != nullptr;
                std::string note = taken ? "in the list" : id_note(id);
                std::string l = std::to_string(id) + (id == 19 ? "  the game's empty arena" : "") + (note.empty() ? "" : "  " + note);
                if (ImGui::Selectable((l + "##i" + std::to_string(id)).c_str(), id == new_id, taken ? ImGuiSelectableFlags_Disabled : 0)) {
                    new_id = id;
                }
            }
            ImGui::EndCombo();
        }
        ui::end_props();
    }
    ui::text_dim("It starts as a copy of a retail arena: its scenery, the fog and lights of the three times of day and the battle camera.");
    if (ui::begin_well("##nadonors", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.4f))) {
        for (int d = -1; d <= FKA_DONOR_LAST; d++) {
            std::string l = d < 0 ? std::string("Empty (no donor: give it a camera yourself)") : std::string(view->label[d]);
            if (ImGui::Selectable((l + "##d" + std::to_string(d)).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)) {
                if (new_id >= 0) {
                    new_arena(new_id, d);
                }
                ImGui::CloseCurrentPopup();
            }
        }
    }
    ui::end_well();
    if (ui::button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ArenasTab::frame_arena(Context&, FkaArena& a)
{
    sync_view();
    if (begin_fold("Arena", &fold_arena, (std::string("id ") + std::to_string(a.id)).c_str())) {
        if (ui::begin_props("##arprops", 96)) {
            std::string why;
            ui::prop_label("Id");
            std::string pv = std::to_string(a.id);
            if (ui::begin_combo("##arid", pv.c_str(), ui::px(90))) {
                for (int id = FKA_ID_FIRST; id <= FKA_ID_LAST; id++) {
                    bool taken = id != a.id && fka_find_c(&set, id) != nullptr;
                    std::string note = taken ? "in the list" : id_note(id);
                    std::string l = std::to_string(id) + (note.empty() ? "" : "  " + note);
                    if (ImGui::Selectable((l + "##i" + std::to_string(id)).c_str(), id == a.id, taken ? ImGuiSelectableFlags_Disabled : 0)) {
                        set_entry("id", std::to_string(id), why);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ui::text_dim(a.id == 19 ? "takes over the game's empty arena 19" : "a new arena; name it in terrain cells, engagements and duels");
            ui::prop_label("Donor");
            std::string dv = a.donor >= 0 ? std::string(view->label[a.donor]) : std::string("Empty (no donor)");
            if (ui::begin_combo("##ardonor", dv.c_str(), ImGui::GetContentRegionAvail().x)) {
                for (int d = -1; d <= FKA_DONOR_LAST; d++) {
                    std::string l = d < 0 ? std::string("Empty (no donor)") : std::string(view->label[d]);
                    if (ImGui::Selectable((l + "##d" + std::to_string(d)).c_str(), d == a.donor)) {
                        set_entry("donor", std::to_string(d), why);
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The retail arena it starts as (scenery placements, fog, lights, battle camera); picking one also sets the scenery to the "
                            "donor's own pieces. Your edits of members stay.");
            }
            ui::prop_label("Like");
            int lk = fka_like(&a);
            std::string lv = (a.like < 0 ? "Same as the donor: " : "") + std::string(lk <= 18 ? view->label[lk] : "Arena 19 (none of the special cases)");
            if (ui::begin_combo("##arlike", lv.c_str(), ImGui::GetContentRegionAvail().x)) {
                if (ImGui::Selectable("Same as the donor##ld", a.like < 0)) {
                    set_entry("like", "donor", why);
                }
                for (int l = 0; l <= 19; l++) {
                    std::string t = l <= 18 ? std::string(view->label[l]) : std::string("Arena 19 (none of the special cases)");
                    if (ImGui::Selectable((t + "##l" + std::to_string(l)).c_str(), a.like == l)) {
                        set_entry("like", std::to_string(l), why);
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip(k_like_what);
            }
            ui::prop_label("Battles");
            if (view->usable[a.id]) {
                ui::status(ui::Status::Ok, "A battle can use it.");
            } else {
                ui::status(ui::Status::Error, view->why[a.id]);
            }
            ui::end_props();
        }
    }
    end_fold();
}

void ArenasTab::frame_scenery(Context& ctx, FkaArena& a)
{
    uint32_t total = 0;
    std::vector<uint32_t> sizes(FKA_PLACES, 0);
    const MvCatalog* cat = ctx.disc().cat;
    for (int k = 0; k < FKA_PLACES; k++) {
        const FkaPiece& p = a.piece[k];
        if (p.kind == FKA_PIECE_FILE) {
            sizes[k] = piece_size(a, k);
        } else if ((p.kind == FKA_PIECE_BATTLE || p.kind == FKA_PIECE_LOCAL) && cat != nullptr) {
            char path[40];
            std::snprintf(path, sizeof path, p.kind == FKA_PIECE_BATTLE ? "Model/BATTLE%02d.MRG" : "Model/LOCAL%02d.MRG", p.a);
            for (int i = 0; i < cat->n; i++) {
                if (std::strcmp(cat->e[i].path, path) == 0 && cat->e[i].id == p.a * 100 + p.p) {
                    sizes[k] = cat->e[i].size;
                }
            }
        }
        total += (sizes[k] + 31u) & ~31u;
    }
    ui::FrameOpts fo;
    char sub[64];
    std::snprintf(sub, sizeof sub, "0x%X of 0x%X bytes", total, FKA_SCENE_MAX);
    fo.sub = sub;
    fo.sub_color = total > FKA_SCENE_MAX ? ui::status_color(ui::Status::Error) : 0;
    fo.header = [this]() {
        if (ui::icon_button("##fold", fold_scen ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, fold_scen ? "Hide" : "Show", true,
                            ui::Button_Ghost | ui::Button_Small)) {
            fold_scen = !fold_scen;
        }
    };
    if (ui::begin_frame("Scenery", fo) && fold_scen) {
        if (total > FKA_SCENE_MAX) {
            ui::status(ui::Status::Warn, "The pieces pass the scene buffer: the game leaves the pieces past it out.");
        }
        ImGui::PushID("scen");
        /* a narrow Inspector drops the Bytes column first (each piece's bytes stay in its tooltip) */
        const bool bytes_col = ImGui::GetContentRegionAvail().x >= ui::px(440);
        if (ui::begin_table("##scen", bytes_col ? 4 : 3, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Placement", ImGuiTableColumnFlags_WidthFixed, ui::px(bytes_col ? 70 : 34));
            ImGui::TableSetupColumn("Piece");
            if (bytes_col) {
                ImGui::TableSetupColumn("Bytes", ImGuiTableColumnFlags_WidthFixed, ui::px(80));
            }
            ImGui::TableSetupColumn("##b", ImGuiTableColumnFlags_WidthFixed, ui::button_width("File" TK_ELLIPSIS, ui::Button_Small) +
                                                                              ui::button_width("Clear", ui::Button_Small) + ui::px(8));
            static const char* const hd[] = { "Placement", "Piece", "Bytes", "" };
            static const char* const hd3[] = { "#", "Piece", "" };
            static const bool right[] = { false, false, true, false };
            if (bytes_col) {
                ui::table_headers(hd, 4, right);
            } else {
                ui::table_headers(hd3, 3, right);
            }
            for (int k = 0; k < FKA_PLACES; k++) {
                FkaPiece& p = a.piece[k];
                ImGui::PushID(k);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ui::text_mono("%d", k);
                ImGui::TableNextColumn();
                char t[220] = "";
                fka_piece_text(&p, t, sizeof t);
                std::string shown = t;
                if (p.kind == FKA_PIECE_FILE) {
                    auto it = file_from.find({ a.id, k });
                    shown = it != file_from.end() ? it->second : std::string(p.path);
                }
                std::string out;
                {
                    ui::FontScope fs_(ui::Font::Mono);
                    if (edit_text("##pc", shown, out, -FLT_MIN)) {
                        std::string why;
                        if (!set_entry("scenery." + std::to_string(k), out, why)) {
                            ctx.log(Level::Warn, "New arenas: placement %d: %s.", k, why.c_str());
                        }
                    }
                }
                if (ImGui::IsItemHovered()) {
                    std::string tip = "battle:<arena 0-18>:<piece> or local:<stage 0-26>:<piece> (read from the player's disc, nothing copied), a file "
                                      "of your own (File…), or empty for none";
                    if (!bytes_col && sizes[k] > 0) {
                        tip += "; " + ui::thousands(sizes[k]) + " bytes";
                    }
                    ui::tooltip(tip.c_str());
                }
                if (bytes_col) {
                    ImGui::TableNextColumn();
                    ui::cell_right(sizes[k] > 0 ? std::to_string(sizes[k]).c_str() : "", ui::Font::MonoCaption);
                }
                ImGui::TableNextColumn();
                if (ui::button("File" TK_ELLIPSIS, ui::Button_Small, nullptr, "A scenery piece of your own (an HSD scene archive, .dat)", !ctx.dialog_open())) {
                    int kk = k;
                    ctx.open_file_dialog("arenas_piece", "Choose a scenery piece", { { "HSD archive", "dat" } }, ctx.setting("arenas_piece_dir"),
                                         [this, kk](Context& c, const std::string& path) {
                                             c.set_setting("arenas_piece_dir", folder_of(path));
                                             set_piece_file(c, kk, path);
                                         });
                }
                ImGui::SameLine();
                if (ui::button("Clear", ui::Button_Small, nullptr, "No piece: the placement stays empty", p.kind != FKA_PIECE_NONE)) {
                    std::string why;
                    set_entry("scenery." + std::to_string(k), "none", why);
                }
                ImGui::PopID();
            }
            ui::end_table();
        }
        ImGui::PopID();
    }
    ui::end_frame();
}

void ArenasTab::frame_members(Context& ctx, FkaArena& a)
{
    static const char* const groups[] = { "Camera", "Fog", "Lights", "Placements" };
    static const char* const tabs[] = { "arena_camera", "arena_fog", "arena_light", "arena_place" };
    ui::FrameOpts fo;
    fo.header = [&] {
        if (fold_mem) {
            ui::segmented("##grp", &group, groups, 4);
            ImGui::SameLine(0, ui::px(4));
        }
        if (ui::icon_button("##fold", fold_mem ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, fold_mem ? "Hide" : "Show", true,
                            ui::Button_Ghost | ui::Button_Small)) {
            fold_mem = !fold_mem;
        }
    };
    if (ui::begin_frame("Members", fo) && fold_mem) {
        if (group == 0) {
            char why[300];
            uint16_t m[5];
            fka_masks(db, &a, m);
            int start = fka_like(&a) == 14 || fka_like(&a) == 17 || fka_like(&a) == 18 ? 2 : 3;
            if (fka_camera_ok(db, &a, why, sizeof why)) {
                char ok[200];
                std::snprintf(ok, sizeof ok, "The cursor masks let the battle camera start (row 1 has a position 0 to 9, a row has column %d, "
                                             "masks B and C a position 0 to 4).", start);
                ui::status(ui::Status::Ok, ok);
            } else {
                ui::status(ui::Status::Error, why);
            }
        }
        ui::input_filter("##mf", "Filter members", filter, sizeof filter);
        std::string f = filter;
        if (ui::begin_table("##mem", 3, ImGuiTableFlags_SizingStretchProp, ImVec2(0, ui::px(260)))) {
            ImGui::TableSetupColumn("Member");
            ImGui::TableSetupColumn("Value");
            ImGui::TableSetupColumn("Start");
            static const char* const hd[] = { "Member", "Value", "Start" };
            ui::table_headers(hd, 3);
            int n = fka_member_count();
            for (int i = 0; i < n; i++) {
                const FkdTable* t;
                const FkdField* fl;
                int row;
                char key[64];
                fka_member(i, 0, &t, &row, &fl, key, sizeof key);
                if (t == nullptr || std::strcmp(t->key, tabs[group]) != 0 || (!f.empty() && std::strstr(key, f.c_str()) == nullptr)) {
                    continue;
                }
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ui::text_fit(key);
                if (ImGui::IsItemHovered() && fl->doc != nullptr) {
                    ui::tooltip(fl->doc);
                }
                ImGui::TableNextColumn();
                bool edited = fka_edited(&a, key);
                if (edited) {
                    ui::edited_cell();
                }
                char shown[96], base[96];
                fkd_format(db, t, row, fl, fka_get(db, &a, key), shown, sizeof shown);
                fkd_format(db, t, row, fl, fka_base(db, &a, key), base, sizeof base);
                std::string out;
                if (edit_text("##v", shown, out, -FLT_MIN)) {
                    std::string why;
                    if (!set_entry(key, out, why)) {
                        ctx.log(Level::Warn, "New arenas: %s.", why.c_str());
                    }
                }
                ImGui::TableNextColumn();
                ui::text_fit(base, 0, ui::pal().dim);
                ImGui::PopID();
            }
            ui::end_table();
        }
    }
    ui::end_frame();
}

void ArenasTab::draw_left(Context& ctx, float w, float h)
{
    sync_view();
    ui::FrameOpts fo;
    std::string sub = std::to_string(set.n) + " of 31";
    fo.sub = sub.c_str();
    fo.width = w;
    fo.height = fold_list ? std::round(h * 0.34f) : 0.0f;
    fo.scroll = fold_list;
    fo.header = [this]() {
        if (ui::icon_button("##fold", fold_list ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, fold_list ? "Hide" : "Show", true,
                            ui::Button_Ghost | ui::Button_Small)) {
            fold_list = !fold_list;
        }
    };
    if (ui::begin_frame("New arenas", fo) && fold_list) {
        if (set.n == 0) {
            ui::empty_state("No new arenas yet", "**New arena…** makes one from a retail arena; **Open mod folder…** reads the arenas of a mod folder "
                                                 "back. New arenas exist only in a mod folder.");
        }
        for (int i = 0; i < set.n; i++) {
            const FkaArena& a = set.v[i];
            std::string l = "Arena " + std::to_string(a.id) + "  " + (a.donor >= 0 ? "from " + std::to_string(a.donor) : std::string("empty")) +
                            ", like " + std::to_string(fka_like(&a));
            if (ui::selectable_row(("##a" + std::to_string(i)).c_str(), i == sel && ref_arena < 0)) {
                sel = i;
                ref_arena = -1;
            }
            ImGui::SameLine();
            ui::text_fit(l);
        }
        if (cur() != nullptr && ui::button("Remove", ui::Button_Small, nullptr, "Take the selected arena out of the list")) {
            int id = cur()->id;
            for (int k = 0; k < FKA_PLACES; k++) {
                files.erase({ id, k });
            }
            pe.doc.remove_place(true, id);
            fka_remove(&set, sel);
            sel = std::min(sel, set.n - 1);
            bump();
        }
        /* the game's own arenas, shown read only in the view */
        if (ui::begin_props("##arref", 70)) {
            ui::prop_label("The game's");
            std::string rv = ref_arena >= 0 ? std::string(view->label[ref_arena]) : std::string("None (show the selected new arena)");
            if (ui::begin_combo("##arrefc", rv.c_str(), ImGui::GetContentRegionAvail().x)) {
                if (ImGui::Selectable("None (show the selected new arena)", ref_arena < 0)) {
                    ref_arena = -1;
                }
                for (int d = 0; d <= FKA_DONOR_LAST; d++) {
                    if (ImGui::Selectable((std::string(view->label[d]) + "##rf" + std::to_string(d)).c_str(), d == ref_arena)) {
                        ref_arena = d;
                        ed.sel.clear();
                        ed.marker_sel = -1;
                        synced = ~0ull;
                        frame_after_sync = true;
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("Show one of the game's arenas 0 to 18 in the view, read only, for reference");
            }
            ui::end_props();
        }
    }
    ui::end_frame();
    ui::FrameOpts fr;
    std::string rs = std::to_string(set.nreq);
    fr.sub = rs.c_str();
    fr.width = w;
    fr.height = fold_req ? std::round(h * 0.2f) : 0.0f;
    fr.scroll = fold_req;
    fr.header = [this]() {
        if (ui::icon_button("##fold", fold_req ? ui::Icon::ChevronDown : ui::Icon::ChevronRight, fold_req ? "Hide" : "Show", true,
                            ui::Button_Ghost | ui::Button_Small)) {
            fold_req = !fold_req;
        }
    };
    if (ui::begin_frame("Requires", fr) && fold_req) {
        ui::rich("~~Mods whose arenas this mod may use (mod.ini's requires).~~");
        static int rsel = -1;
        for (int q = 0; q < set.nreq; q++) {
            int n = -1;
            for (const Req& r : req) {
                if (std::strcmp(r.s.mod, set.needs[q]) == 0) {
                    n = r.s.n;
                }
            }
            std::string l = std::string(set.needs[q]) + (n < 0 ? "  (folder not read)" : "  " + std::to_string(n) + " arena" + (n == 1 ? "" : "s"));
            if (ui::selectable_row(("##r" + std::to_string(q)).c_str(), q == rsel)) {
                rsel = q;
            }
            ImGui::SameLine();
            ui::text_fit(l);
        }
        if (ui::button("Add required mod" TK_ELLIPSIS, ui::Button_Small, nullptr, "A mod folder whose new arenas this mod uses (its folder name goes into mod.ini)",
                       !ctx.dialog_open() && db != nullptr)) {
            ctx.folder_dialog("arenas_require", "Choose the mod folder this mod requires", ctx.setting("arenas_dir"),
                              [this](Context& c, const std::string& p) { add_required(c, p); });
        }
        ImGui::SameLine();
        if (ui::button("Remove##rq", ui::Button_Small, nullptr, "This mod no longer requires the selected mod", rsel >= 0 && rsel < set.nreq)) {
            std::string name = set.needs[rsel];
            for (int q = rsel; q + 1 < set.nreq; q++) {
                std::memcpy(set.needs[q], set.needs[q + 1], 64);
            }
            set.nreq--;
            req.erase(std::remove_if(req.begin(), req.end(), [&](const Req& o) { return name == o.s.mod; }), req.end());
            rsel = -1;
            bump();
        }
        /* arenas of the mods beside it that it does not require: unavailable, with the hint */
        for (int id = FKA_ID_FIRST; id <= FKA_ID_LAST; id++) {
            if (!view->usable[id] && std::strstr(view->why[id], "add requires") != nullptr) {
                ui::status(ui::Status::Info, (std::to_string(id) + ": " + std::string(std::strstr(view->why[id], "\"") != nullptr ? std::strstr(view->why[id], "; \"") + 2 : "")).c_str());
            }
        }
    }
    ui::end_frame();
    ui::FrameOpts fl;
    const s3d::PropsPlace* opl = props_place(false);
    std::string os = view_arena() != nullptr ? "20 placements" + (opl != nullptr && !opl->props.empty() ? ", " + std::to_string(opl->props.size()) + " props" : std::string())
                                             : "";
    fl.sub = os.c_str();
    fl.width = w;
    fl.height = -1;
    if (ui::begin_frame("Outliner", fl)) {
        if (view_arena() == nullptr) {
            ui::empty_state("Nothing shown", "Make an arena with **New arena…**, pick one in the list, or show one of **The game's** arenas.");
        } else {
            ui::input_filter("##outlf", "Filter", outl_filter, sizeof outl_filter);
            ed.outliner(ctx, ImVec2(0, ImGui::GetContentRegionAvail().y), outl_filter);
        }
    }
    ui::end_frame();
}
void ArenasTab::draw_panel(Context& ctx)
{
    ctx_ = &ctx;
    draw_new_popup(ctx);
    if (db == nullptr) {
        ui::empty_state("New arenas cannot open this disc", "Open a plain disc image of the game.");
        return;
    }
    if (!ctx.engine_busy()) {
        sync_editor(ctx);
        apply_go();
    }
    if (!docks_loaded) {
        static const char* const pages[] = { "Tool", "Selected", "Arena" };
        docks.page_labels = pages;
        docks.page_count = 3;
        docks.load(ctx.setting("arenas_docks"));
        docks.on_goto = [this](int n) { go_to(n); };
        docks_loaded = true;
    }
    shown_issues = issues();
    std::vector<ui::Problem> pr;
    for (const Issue& i : shown_issues) {
        ui::Problem q;
        q.level = i.level >= 2 ? ui::Status::Error : ui::Status::Warn;
        q.text = i.text;
        q.can_go = i.arena >= 0 && (fka_find_c(&set, i.arena) != nullptr || i.arena <= FKA_DONOR_LAST);
        pr.push_back(q);
    }
    docks.follow_picks(ed.picks);
    docks.begin(pr);
    if (docks.left_begin()) {
        ImVec2 a = ImGui::GetContentRegionAvail();
        draw_left(ctx, a.x, a.y);
    }
    docks.left_end();
    docks.bar([&](float) { ed.view_bar(ctx); }, set.n == 0 ? "Nothing yet." : "Battles can use these arenas.", ed.view_bar_width(false));
    ImGui::SetCursorScreenPos(docks.view_pos());
    ed.view(ctx, "##arview", docks.view_size());
    std::vector<ui::Meter> ms;
    ed.budget_meter_item(ms);
    if (view_arena() != nullptr) {
        s3d::PropsEdit::meter_items(prep, ms);
    }
    if (docks.tray_begin(ms)) {
        ed.browser(ctx, ImVec2(0, 0));
    }
    docks.tray_end();
    if (docks.right_begin()) {
        draw_right(ctx, 0, 0);
    }
    docks.right_end();
    docks.end();
    if (docks.take_dirty()) {
        ctx.set_setting("arenas_docks", docks.save());
    }
}

/* Go to: show the problem's arena, then (once its view is built) select and frame its placement, prop or group */
void ArenasTab::go_to(int n)
{
    if (n < 0 || n >= (int)shown_issues.size()) {
        return;
    }
    const Issue& is = shown_issues[(size_t)n];
    if (is.arena >= 0 && is.arena != view_id()) {
        int idx = -1;
        for (int i = 0; i < set.n; i++) {
            idx = set.v[i].id == is.arena ? i : idx;
        }
        if (idx >= 0) {
            sel = idx;
            ref_arena = -1;
        } else if (is.arena <= FKA_DONOR_LAST) {
            ref_arena = is.arena;
        }
        ed.sel.clear();
        ed.marker_sel = -1;
        synced = ~0ull;
        frame_after_sync = true;
    }
    go.on = true;
    go.place = is.place, go.prop = is.prop, go.group = is.group;
    docks.page = is.place >= 0 || is.prop >= 0 || is.group >= 0 ? ui::Docks::PageSelected : ui::Docks::PagePlace;
}

void ArenasTab::apply_go()
{
    if (!go.on) {
        return;
    }
    go.on = false;
    frame_after_sync = false;
    ed.marker_sel = -1;
    ed.sel.clear();
    if (go.prop >= 0) {
        for (int i = 0; i < (int)ed.objs.size(); i++) {
            if (ed.objs[(size_t)i].tag == s3d::kPropTag + go.prop) {
                ed.sel.assign(1, i);
            }
        }
    } else if (go.group >= 0) {
        ed.select_group(go.group);
    } else if (go.place >= 0 && go.place < (int)ed.objs.size()) {
        ed.sel.assign(1, go.place);
    }
    if (!ed.sel.empty()) {
        ed.frame_selection();
    } else {
        ed.frame_all();
    }
}

/* The Inspector's Tool page: what a placed asset becomes, the placements' pieces or the props' groups, the monsters standing */
void ArenasTab::page_tool(Context& ctx)
{
    FkaArena* a = cur();
    if (view_arena() == nullptr) {
        ui::empty_state("No arena shown", "**New arena…** makes one from a retail arena; or show one of **The game's** arenas (under the list on "
                                          "the left) to place props on it.");
        return;
    }
    if (ref_arena >= 0) {
        ui::status(ui::Status::Info, ("The game's arena " + std::to_string(ref_arena) + ": read only; props stay editable.").c_str());
    }
    /* what a placed asset becomes: a placement's piece, or a prop (the game's arenas take props only) */
    if (ui::begin_props("##armodep", 96)) {
        ui::prop_label("Assets become");
        static const char* const modes[] = { "Placements", "Props" };
        int m = props_mode() ? 1 : 0;
        ImGui::BeginDisabled(ref_arena >= 0);
        if (ui::segmented("##armode", &m, modes, 2) && ref_arena < 0) {
            prop_mode = m;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ui::tooltip("What a placed asset becomes: the piece of a placement (whole scenery pieces), or a prop (any model, a single mesh, scaled; "
                        "the game's arenas take props only)");
        }
        ui::end_props();
    }
    if (props_mode()) {
        if (s3d::PropsPlace* pl = props_place(true)) {
            pe.frame(ctx, ed, *pl, pbase, prep, &fold_props, true);
        }
    } else if (a != nullptr) {
        frame_scenery(ctx, *a);
    }
    frame_monsters(ctx);
}

/* The Inspector's Arena page: the arena's identity, its battle camera, lights, fog and every member */
void ArenasTab::page_arena(Context& ctx)
{
    FkaArena* a = cur();
    if (view_arena() == nullptr) {
        ui::empty_state("No arena yet", "**New arena…** in the toolbar makes one from a retail arena; **Open mod folder…** reads the arenas of a "
                                        "mod folder back.");
        return;
    }
    if (ref_arena >= 0) {
        ui::status(ui::Status::Info, ("The game's arena " + std::to_string(ref_arena) + ": read only (New arena… starts one from it).").c_str());
    } else if (a != nullptr) {
        frame_arena(ctx, *a);
    }
    frame_camera(ctx);
    frame_lights(ctx);
    frame_fog(ctx);
    if (ref_arena < 0 && a != nullptr) {
        frame_members(ctx, *a);
    }
}

void ArenasTab::draw_right(Context& ctx, float, float)
{
    if (docks.page == ui::Docks::PageTool) {
        page_tool(ctx);
    } else if (docks.page == ui::Docks::PagePlace) {
        page_arena(ctx);
    } else if (view_arena() == nullptr) {
        ui::empty_state("Nothing selected", "Make or pick an arena first; then click a piece in the view or a placement in the **Outliner**.");
    } else {
        if (ref_arena >= 0) {
            ui::status(ui::Status::Info, "The game's pieces are locked; its props stay editable.");
        }
        frame_selected(ctx);
    }
}

#include "arena3d.inc" /* the 3D view: the host side of the shared editor, the overlays and their panels */

bool ArenasTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("arenas." + verb + ": " + why);
        return true;
    };
    ctx_ = &ctx;
    if (verb == "testgame") {
        test_in_game(ctx);
        return true;
    }
    if (verb.rfind("3d.", 0) == 0) {
        sync_editor(ctx);
        bool r = ed.test_action(ctx, verb.substr(3), arg);
        synced = ~0ull;
        return r;
    }
    {
        std::string msg;
        int r = docks.test_action(verb, arg, msg);
        if (r == -1) {
            return fail(msg);
        }
        if (r == 2) {
            ctx.log(Level::Info, "[test-ui] %s", msg.c_str());
        }
        if (r != 0) {
            return true;
        }
    }
    if (verb == "outlfilter") { /* the outliner's filter */
        std::snprintf(outl_filter, sizeof outl_filter, "%s", arg.c_str());
        return true;
    }
    if (verb == "propmode") { /* propmode:prop|placement (what the browser places on a new arena) */
        prop_mode = arg == "prop" ? 1 : 0;
        return true;
    }
    if (verb.rfind("props.", 0) == 0) {
        sync_editor(ctx);
        s3d::PropsPlace* pl = props_place(true);
        if (pl == nullptr) {
            return fail("no arena shown");
        }
        bool r = pe.test_action(ctx, ed, *pl, pbase, verb.substr(6), arg);
        synced = ~0ull;
        sync_editor(ctx);
        return r;
    }
    if (test_3d(ctx, verb, arg)) {
        return true;
    }
    size_t eq = arg.find('=');
    std::string a = arg.substr(0, eq), b = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
    if (verb == "new") { /* new:<id>,<donor or -1> */
        int id = 0, donor = -1;
        if (std::sscanf(arg.c_str(), "%d,%d", &id, &donor) < 1 || id < FKA_ID_FIRST || id > FKA_ID_LAST || fka_find_c(&set, id) != nullptr) {
            return fail("new:<free id 19-49>,<donor>");
        }
        new_arena(id, donor);
        return true;
    }
    if (verb == "select") {
        for (int i = 0; i < set.n; i++) {
            if (set.v[i].id == std::atoi(arg.c_str())) {
                sel = i;
                ref_arena = -1;
                return true;
            }
        }
        return fail("no arena " + arg);
    }
    if (verb == "set" || verb == "setbad") {
        std::string why;
        bool ok = set_entry(a, b, why);
        return ok == (verb == "set") || fail(ok ? "was taken" : why);
    }
    if (verb == "piecefile") {
        return set_piece_file(ctx, std::atoi(a.c_str()), b) || fail("refused");
    }
    if (verb == "require") {
        return add_required(ctx, arg) || fail("refused");
    }
    if (verb == "openmod") {
        open_mod(ctx, arg);
        return true;
    }
    if (verb == "addpatch") {
        return add_to_patch(ctx) || fail("not added");
    }
    if (verb == "group") {
        group = std::clamp(std::atoi(arg.c_str()), 0, 3);
        return true;
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        int n = 0;
        for (const auto& i : issues()) {
            n += (verb == "expecterrors") == (i.level >= 2) ? 1 : 0;
        }
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "expectusable") { /* expectusable:<id>=0|1 */
        sync_view();
        int id = std::atoi(a.c_str());
        return (id >= 0 && id < 256 && (int)view->usable[id] == std::atoi(b.c_str())) || fail(std::string(view->why[id & 255]));
    }
    if (verb == "expectcount") {
        return set.n == std::atoi(arg.c_str()) || fail(std::to_string(set.n));
    }
    if (verb == "expectissue") { /* a line under Checks holds the text */
        std::string seen;
        for (const auto& i : issues()) {
            if (i.text.find(arg) != std::string::npos) {
                return true;
            }
            seen = i.text;
        }
        return fail(seen.empty() ? std::string("no lines") : "not found; last line: " + seen);
    }
    if (verb == "expectvalue") { /* expectvalue:<member>=<shown value> */
        FkaArena* c = cur();
        const FkdTable* t;
        const FkdField* f;
        int row;
        if (c == nullptr || !fka_member_find(a.c_str(), &t, &row, &f)) {
            return fail("no arena or member");
        }
        char shown[96];
        fkd_format(db, t, row, f, fka_get(db, c, a.c_str()), shown, sizeof shown);
        return b == shown || fail(a + " is " + shown);
    }
    return false;
}

} // namespace

TK_REGISTER_TAB(ArenasTab, 46);

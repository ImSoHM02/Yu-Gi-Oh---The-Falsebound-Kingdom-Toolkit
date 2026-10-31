/*
 * The New monsters tab: monsters added to the game without replacing one (newmon.h). A list of new monsters on the left; on the right
 * the checks, the monster (key, id, donor), its texts, its model and picture, its effects and every member of its monster record. The
 * primary slot puts the whole list into the Patch tab's list as one entry, "New monsters (mod folder only)"; the Patch tab's Mod
 * folder output writes it. Other tabs ask for the new monsters with fixed ids through link_values("new_monsters") (the Scripts tab
 * names them and its checker takes their ids).
 */
#include "tk_tab.h"
#include "tk_ui.h"

#include <imgui.h>

#include <aurora/imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "fkd.h"
#include "mv_texenc.h"
#include "newmon.h"

using namespace tk;
namespace fs = std::filesystem;

namespace {

fs::path from_u8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

bool read_bytes(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(from_u8(path), std::ios::binary);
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

std::string id_text(int v)
{
    return std::to_string(v); /* new monster ids as a mod folder writes them (187 to 9999) */
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

class MonstersTab : public Tab {
public:
    ~MonstersTab() override { close_db(); }
    const char* id() const override { return "monsters"; }
    const char* title() const override { return "New monsters"; }
    bool full_body() const override { return true; }
    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    bool patch_version(Context& ctx, const std::string& disc_path, int record, uint64_t& version) override;
    bool patch_rebuild(Context& ctx, const std::string& disc_path, int record) override;
    std::string patch_stale_note(Context&, const std::string&, int) override { return "New monsters has newer changes"; }
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    bool navigate(Context& ctx, const std::string& target) override;
    void frame(Context& ctx) override
    {
        std::vector<std::pair<std::string, std::string>> v;
        if (Tab* t = ctx.find_tab("skins")) {
            t->link_values(ctx, "effect_skins", v);
        }
        skin_names_.clear();
        for (const auto& kv : v) {
            skin_names_.push_back(kv.first);
        }
    }
    void link_values(Context& ctx, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override;

private:
    FkdDb* db = nullptr;
    std::string open_error;
    std::vector<NewMonster> set;
    int sel = -1;
    uint64_t version = 1;
    float list_w = 0;
    char donor_filter[64] = "";
    bool new_popup = false;
    std::string last_error; /* the last refused value (shown under the checks) */
    std::vector<std::string> skin_names_; /* the Effect skins tab's skins (a monster naming one gets no warning) */

    /* the text field being edited: its id and buffer */
    std::string edit_id;
    char edit_buf[2048] = "";

    /* picture previews (textures by content) */
    std::map<uint64_t, ImTextureID> tex;

    void close_db()
    {
        if (db != nullptr) {
            fkd_db_free(db);
            db = nullptr;
        }
    }
    NewMonster* cur() { return sel >= 0 && sel < (int)set.size() ? &set[(size_t)sel] : nullptr; }
    void bump() { version++; }
    std::string mon_name(const NewMonster& m);
    std::string donor_label(int d);
    bool add_to_patch(Context& ctx);
    void new_monster(Context& ctx, int donor);
    void open_mod(Context& ctx, const std::string& dir);
    bool set_model_file(Context& ctx, const std::string& path);
    bool set_picture_file(Context& ctx, const std::string& path);
    ImTextureID picture_texture(const std::vector<uint8_t>& tpl);
    std::vector<uint8_t> donor_picture(Context& ctx, int donor);
    bool edit_text(const std::string& id, const std::string& value, std::string& out, bool multiline, float w, float h);
    void pick_id(NewMonster& m);

    void draw_list(Context& ctx, ImVec2 size);
    void draw_new_popup(Context& ctx);
    void frame_checks(Context& ctx);
    void frame_monster(Context& ctx, NewMonster& m);
    void frame_texts(Context& ctx, NewMonster& m);
    void frame_art(Context& ctx, NewMonster& m);
    void frame_effects(Context& ctx, NewMonster& m);
    void frame_members(Context& ctx, NewMonster& m);
};

void MonstersTab::on_disc_opened(Context& ctx)
{
    close_db();
    open_error.clear();
    FkDisc* d = ctx.disc().iso;
    if (d == nullptr) {
        open_error = "New monsters needs a plain disc image (.iso or .gcm); this image is compressed.";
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
    }
    list_w = (float)std::atoi(ctx.setting("monsters_list_w", "300").c_str());
}

void MonstersTab::on_disc_closing(Context&)
{
    close_db();
    set.clear();
    sel = -1;
    bump();
}

std::string MonstersTab::mon_name(const NewMonster& m)
{
    const FkdTable* t = nmon_table();
    int i = fkd_field_find(t, "name");
    std::string n = i >= 0 ? nmon_text(db, m, &t->f[i], nullptr) : std::string();
    std::replace(n.begin(), n.end(), '\n', ' ');
    return n;
}

std::string MonstersTab::donor_label(int d)
{
    char n[96] = "";
    if (db != nullptr) {
        fkd_row_name(db, nmon_table(), d, n, sizeof n);
    }
    return std::to_string(d) + "  " + n;
}

void MonstersTab::new_monster(Context& ctx, int donor)
{
    set.push_back(nmon_make(db, donor, set));
    sel = (int)set.size() - 1;
    bump();
    ctx.log(Level::Info, "New monsters: %s added, a copy of %s.", set.back().key.c_str(), donor_label(donor).c_str());
}

std::vector<uint8_t> MonstersTab::donor_picture(Context& ctx, int donor)
{
    std::vector<uint8_t> v;
    size_t n = 0;
    if (ctx.disc().iso == nullptr) {
        return v;
    }
    uint8_t* p = fk_disc_original(ctx.disc().iso, "Texture/PICTURE.MRG", donor, &n);
    if (p != nullptr) {
        v.assign(p, p + n);
        std::free(p);
    }
    return v;
}

ImTextureID MonstersTab::picture_texture(const std::vector<uint8_t>& tpl)
{
    std::string why;
    if (!nmon_picture_ok(tpl, why)) {
        return (ImTextureID)0;
    }
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : tpl) {
        h = (h ^ b) * 1099511628211ull;
    }
    auto it = tex.find(h);
    if (it != tex.end()) {
        return it->second;
    }
    MvImage im{};
    ImTextureID t = (ImTextureID)0;
    if (mv_gx_decode(tpl.data() + 0x40, tpl.size() - 0x40, NMON_PICTURE_SIDE, NMON_PICTURE_SIDE, 14, nullptr, 0, 0, &im)) {
        t = aurora_imgui_add_texture((uint32_t)im.w, (uint32_t)im.h, im.rgba);
        mv_image_free(&im);
    }
    tex[h] = t;
    return t;
}

bool MonstersTab::set_model_file(Context& ctx, const std::string& path)
{
    NewMonster* m = cur();
    std::vector<uint8_t> b;
    std::string why;
    if (m == nullptr) {
        return false;
    }
    if (!read_bytes(path, b)) {
        ctx.log(Level::Error, "New monsters: %s cannot be read.", path.c_str());
        return false;
    }
    if (!nmon_model_ok(b, why)) {
        ctx.log(Level::Error, "New monsters: %s: %s.", file_name_of(path).c_str(), why.c_str());
        return false;
    }
    /* a whole record saved from the disc ends in zeros past the archive: the archive alone is enough (the game pads the record) */
    size_t size = (size_t)b[0] << 24 | (size_t)b[1] << 16 | (size_t)b[2] << 8 | b[3];
    if (size < b.size() && std::all_of(b.begin() + (long)size, b.end(), [](uint8_t c) { return c == 0; })) {
        b.resize(size);
    }
    m->model = std::move(b);
    m->model_from = file_name_of(path);
    bump();
    ctx.log(Level::Info, "New monsters: %s has its own model, %s.", m->key.c_str(), m->model_from.c_str());
    return true;
}

bool MonstersTab::set_picture_file(Context& ctx, const std::string& path)
{
    NewMonster* m = cur();
    std::vector<uint8_t> b;
    std::string why;
    if (m == nullptr) {
        return false;
    }
    if (!read_bytes(path, b)) {
        ctx.log(Level::Error, "New monsters: %s cannot be read.", path.c_str());
        return false;
    }
    if (b.size() >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') {
        MvImage im{};
        char err[200] = "";
        if (!mv_png_read_mem(b.data(), b.size(), &im, err, sizeof err)) {
            ctx.log(Level::Error, "New monsters: %s: %s.", file_name_of(path).c_str(), err);
            return false;
        }
        std::vector<uint8_t> hdr = donor_picture(ctx, m->donor);
        const uint8_t* h = hdr.size() >= 0x40 && nmon_picture_ok(hdr, why) ? hdr.data() : nullptr;
        m->picture = nmon_picture_from_rgba(im.rgba, im.w, im.h, h);
        if (im.w != NMON_PICTURE_SIDE || im.h != NMON_PICTURE_SIDE) {
            ctx.log(Level::Warn, "New monsters: %s is %d x %d; the game's pictures are 96 x 96, so it was scaled.", file_name_of(path).c_str(), im.w, im.h);
        }
        mv_image_free(&im);
    } else if (!nmon_picture_ok(b, why)) {
        ctx.log(Level::Error, "New monsters: %s: %s (a PNG or a 96 x 96 TPL).", file_name_of(path).c_str(), why.c_str());
        return false;
    } else {
        m->picture = std::move(b);
    }
    m->picture_from = file_name_of(path);
    bump();
    ctx.log(Level::Info, "New monsters: %s has its own picture, %s.", m->key.c_str(), m->picture_from.c_str());
    return true;
}

void MonstersTab::open_mod(Context& ctx, const std::string& dir)
{
    std::vector<NewMonster> got;
    std::vector<std::string> notes;
    std::string why;
    if (!nmon_read_mod(db, dir, got, notes, why)) {
        ctx.log(Level::Error, "New monsters: %s: %s.", file_name_of(dir).c_str(), why.c_str());
        return;
    }
    int added = 0, replaced = 0;
    for (NewMonster& g : got) {
        auto it = std::find_if(set.begin(), set.end(), [&](const NewMonster& o) { return o.key == g.key; });
        if (it != set.end()) {
            *it = std::move(g);
            replaced++;
        } else {
            set.push_back(std::move(g));
            added++;
        }
    }
    for (const std::string& n : notes) {
        ctx.log(Level::Info, "New monsters: %s", n.c_str());
    }
    sel = set.empty() ? -1 : std::max(0, (int)set.size() - added - replaced);
    bump();
    ctx.log(Level::Info, "New monsters: read %d new monster%s from %s (%d replaced ones of the same key).", added + replaced, added + replaced == 1 ? "" : "s",
            file_name_of(dir).c_str(), replaced);
}

bool MonstersTab::add_to_patch(Context& ctx)
{
    if (set.empty()) {
        ctx.log(Level::Error, "New monsters: the list is empty.");
        return false;
    }
    int errors = 0;
    for (const NmIssue& i : nmon_check(db, set, &skin_names_)) {
        errors += i.level >= 2 ? 1 : 0;
    }
    if (errors > 0) {
        ctx.log(Level::Error, "New monsters: not added: %d error%s (see Checks).", errors, errors == 1 ? "" : "s");
        return false;
    }
    std::vector<uint8_t> b = nmon_bundle(db, set);
    char src[160];
    std::snprintf(src, sizeof src, "New monsters: %d monster%s", (int)set.size(), set.size() == 1 ? "" : "s");
    bool ok = ctx.add_pending(nmon_patch_path(), -1, b.data(), b.size(), src);
    if (ok) {
        ctx.log(Level::Info, "New monsters: %d monster%s in the patch: write them with the Patch tab's Mod folder output.", (int)set.size(),
                set.size() == 1 ? " is" : "s are");
    }
    return ok;
}

bool MonstersTab::patch_version(Context&, const std::string& disc_path, int, uint64_t& v)
{
    if (disc_path != nmon_patch_path()) {
        return false;
    }
    v = version;
    return true;
}

bool MonstersTab::patch_rebuild(Context& ctx, const std::string& disc_path, int)
{
    return disc_path == nmon_patch_path() && add_to_patch(ctx);
}

bool MonstersTab::navigate(Context& ctx, const std::string& target)
{
    /* "importmodel:<file>|<donor>": the Import tab's result, for a new monster with that donor (or the selected one with it) */
    if (target.rfind("importmodel:", 0) == 0 && db != nullptr) {
        std::string rest = target.substr(12);
        size_t bar = rest.rfind('|');
        int donor = bar == std::string::npos ? 0 : std::atoi(rest.c_str() + bar + 1);
        std::string file = bar == std::string::npos ? rest : rest.substr(0, bar);
        if (cur() == nullptr || cur()->donor != donor || !cur()->model.empty()) {
            new_monster(ctx, std::min(std::max(donor, 0), NMON_DONOR_LAST));
        }
        if (set_model_file(ctx, file)) {
            cur()->model_from = "the Import tab";
        }
        return true;
    }
    return false;
}

void MonstersTab::link_values(Context&, const std::string& what, std::vector<std::pair<std::string, std::string>>& out)
{
    if (what != "new_monsters") {
        return;
    }
    for (const NewMonster& m : set) {
        if (m.id != 0) {
            out.emplace_back(std::to_string(m.id), mon_name(m));
        }
    }
}

/* ---- toolbar and status ------------------------------------------------------------------------------------------------------ */

void MonstersTab::toolbar(Context& ctx)
{
    bool dlg = ctx.dialog_open();
    ui::toolbar_cluster("Monsters");
    if (ui::button("New monster" TK_ELLIPSIS, 0, nullptr, "A new monster, a copy of a roster monster you choose", db != nullptr && !dlg)) {
        new_popup = true;
    }
    ImGui::SameLine();
    if (ui::button("Duplicate", 0, nullptr, "A copy of the selected monster with a key of its own", cur() != nullptr && (int)set.size() < NMON_MAX)) {
        NewMonster c = *cur();
        c.key = nmon_make(db, c.donor, set).key;
        c.id = 0;
        set.push_back(c);
        sel = (int)set.size() - 1;
        bump();
    }
    ImGui::SameLine();
    if (ui::button("Open mod folder" TK_ELLIPSIS, 0, nullptr, "Read the new monsters of a mod folder back (its data/*.toml files and their art)", db != nullptr && !dlg)) {
        ctx.folder_dialog("monsters_open_mod", "Open the new monsters of a mod folder", ctx.setting("monsters_dir"), [this](Context& c, const std::string& p) {
            c.set_setting("monsters_dir", p);
            open_mod(c, p);
        });
    }
    ui::toolbar_right();
    PatchState ps = ctx.patch_state(this, nmon_patch_path(), -1);
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    int errors = 0;
    for (const NmIssue& i : nmon_check(db, set, &skin_names_)) {
        errors += i.level >= 2 ? 1 : 0;
    }
    std::string tip = set.empty() ? "Make a new monster first"
                      : errors > 0 ? "Fix the errors under Checks first"
                                   : "Put the new monsters in the Patch tab's list (for its Mod folder output: new monsters exist only in a mod folder)";
    if (ui::primary_slot(slot, tip.c_str(), !set.empty() && errors == 0 && ctx.disc().iso != nullptr)) {
        add_to_patch(ctx);
    }
    draw_new_popup(ctx);
}

void MonstersTab::status(Context&, std::vector<std::string>& parts)
{
    const NewMonster* m = sel >= 0 && sel < (int)set.size() ? &set[(size_t)sel] : nullptr;
    if (m == nullptr) {
        parts.push_back(std::to_string(set.size()) + " new monster" + (set.size() == 1 ? "" : "s"));
        return;
    }
    std::vector<int> plan = nmon_plan_ids(set);
    parts.push_back("**" + mon_name(*m) + "** `" + m->key + "`");
    parts.push_back(m->id != 0 ? "id `" + id_text(m->id) + "` (fixed)" : plan[(size_t)sel] != 0 ? "id `" + id_text(plan[(size_t)sel]) + "` (automatic)" : "no id");
}

void MonstersTab::draw_new_popup(Context& ctx)
{
    if (new_popup) {
        ImGui::OpenPopup("New monster##nm");
        new_popup = false;
        donor_filter[0] = '\0';
    }
    ImGui::SetNextWindowSize(ImVec2(ui::px(420), ui::px(460)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New monster##nm", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    ui::text_dim("The new monster starts as a copy of this monster: its stats, texts, model, picture, sounds and attack effect.");
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ui::input_filter("##donorf", "Filter: name or id", donor_filter, sizeof donor_filter, -1.0f);
    std::string f = lower(donor_filter);
    if (ui::begin_well("##donors", ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - ui::px(4)))) {
        for (int d = 0; d <= NMON_DONOR_LAST; d++) {
            std::string l = donor_label(d);
            if (!f.empty() && lower(l).find(f) == std::string::npos) {
                continue;
            }
            if (ImGui::Selectable((l + "##d" + std::to_string(d)).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && (int)set.size() < NMON_MAX) {
                new_monster(ctx, d);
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

/* ---- the body -------------------------------------------------------------------------------------------------------------- */

bool MonstersTab::edit_text(const std::string& id, const std::string& value, std::string& out, bool multiline, float w, float h)
{
    char tmp[2048];
    bool mine = edit_id == id;
    char* buf = mine ? edit_buf : tmp;
    if (!mine) {
        std::snprintf(tmp, sizeof tmp, "%s", value.c_str());
    }
    if (multiline) {
        ImGui::InputTextMultiline(id.c_str(), buf, sizeof tmp, ImVec2(w, h));
    } else {
        ImGui::SetNextItemWidth(w);
        ImGui::InputText(id.c_str(), buf, sizeof tmp);
    }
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

/* The id picker: every id 187 to 9999, the reserved ones and those another monster of the list holds shown as unavailable. */
void MonstersTab::pick_id(NewMonster& m)
{
    if (!ui::begin_combo("##idpick", "Pick", ui::px(70))) {
        return;
    }
    std::vector<int> plan = nmon_plan_ids(set);
    std::map<int, std::string> taken;
    for (size_t i = 0; i < set.size(); i++) {
        if (&set[i] != &m && plan[i] != 0) {
            taken[plan[i]] = set[i].key + (set[i].id != 0 ? "" : " (automatic)");
        }
    }
    const int n = NMON_ID_LAST - NMON_ID_FIRST + 1;
    ImGuiListClipper clip;
    clip.Begin(n);
    if (ImGui::IsWindowAppearing()) {
        clip.IncludeItemByIndex(m.id - NMON_ID_FIRST);
    }
    while (clip.Step()) {
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            int id = NMON_ID_FIRST + r;
            auto t = taken.find(id);
            bool reserved = nmon_id_reserved(id);
            std::string l = std::to_string(id);
            if (reserved) {
                l += "  reserved";
            } else if (t != taken.end()) {
                l += "  " + t->second;
            }
            ImGuiSelectableFlags fl = reserved || t != taken.end() ? ImGuiSelectableFlags_Disabled : 0;
            if (ImGui::Selectable((l + "##id" + std::to_string(id)).c_str(), id == m.id, fl)) {
                m.id = id;
                bump();
            }
            if (id == m.id && ImGui::IsWindowAppearing()) {
                ImGui::SetScrollHereY(0.3f);
            }
            if (reserved && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ui::tooltip("The game never defines a monster at 255, 439, 530 or 531");
            }
        }
    }
    ImGui::EndCombo();
}

void MonstersTab::draw_list(Context& ctx, ImVec2 size)
{
    ui::FrameOpts fo;
    std::string sub = std::to_string(set.size()) + " of " + std::to_string(NMON_MAX);
    fo.sub = sub.c_str();
    fo.width = size.x;
    fo.height = size.y;
    if (ui::begin_frame("New monsters", fo)) {
        if (set.empty()) {
            ui::empty_state("No new monsters yet",
                            "**New monster…** makes one from a roster monster; **Open mod folder…** reads the new monsters of a mod folder back. "
                            "New monsters exist only in a mod folder.");
        } else {
            std::vector<int> plan = nmon_plan_ids(set);
            static const char* const heads[] = { "Id", "Name", "Key" };
            if (ui::begin_table("##nmlist", 3, 0, ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing()))) {
                ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, ui::px(48));
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch);
                ui::table_headers(heads, 3);
                for (size_t i = 0; i < set.size(); i++) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID((int)i);
                    if (ui::selectable_row("##row", (int)i == sel)) {
                        sel = (int)i;
                    }
                    ImGui::SameLine();
                    {
                        ui::FontScope fs_(ui::Font::Mono);
                        ImGui::TextUnformatted(plan[i] != 0 ? id_text(plan[i]).c_str() : "-");
                    }
                    if (ImGui::IsItemHovered()) {
                        ui::tooltip(set[i].id != 0 ? "A fixed id" : "Automatic: the id the game gives it when this list is installed alone");
                    }
                    ImGui::TableNextColumn();
                    ui::text_fit(mon_name(set[i]));
                    ImGui::TableNextColumn();
                    {
                        ui::FontScope fs_(ui::Font::Mono);
                        ui::text_fit(set[i].key);
                    }
                    ImGui::PopID();
                }
                ui::end_table();
            }
            if (ui::button("Remove", ui::Button_Small, nullptr, "Take the selected monster out of the list", cur() != nullptr)) {
                set.erase(set.begin() + sel);
                sel = std::min(sel, (int)set.size() - 1);
                bump();
                ctx.log(Level::Info, "New monsters: removed one; %d left.", (int)set.size());
            }
        }
    }
    ui::end_frame();
}

void MonstersTab::frame_checks(Context&)
{
    std::vector<NmIssue> is = nmon_check(db, set, &skin_names_);
    int e = 0, w = 0;
    for (const NmIssue& i : is) {
        (i.level >= 2 ? e : w)++;
    }
    ui::FrameOpts fo;
    char sub[48];
    std::snprintf(sub, sizeof sub, "%d errors, %d warnings", e, w);
    fo.sub = sub;
    if (ui::begin_frame("Checks", fo)) {
        if (is.empty()) {
            ui::status(ui::Status::Ok, "The game can add these monsters.");
        }
        for (const NmIssue& i : is) {
            if (i.mon >= 0 && i.mon != sel && i.level < 2) {
                continue; /* other monsters' warnings stay with them */
            }
            ui::Status s = i.level >= 2 ? ui::Status::Error : ui::Status::Warn;
            ui::icon(s == ui::Status::Error ? ui::Icon::Error : ui::Icon::Warning, ui::status_color(s));
            ImGui::SameLine();
            std::string t = i.mon >= 0 && i.mon != sel ? set[(size_t)i.mon].key + ": " + i.text : i.text;
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
            ImGui::TextWrapped("%s", t.c_str());
            ImGui::PopTextWrapPos();
        }
        if (!last_error.empty()) {
            ui::icon(ui::Icon::Info, ui::status_color(ui::Status::Info));
            ImGui::SameLine();
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
            ImGui::TextWrapped("Not taken: %s", last_error.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ui::end_frame();
}

void MonstersTab::frame_monster(Context& ctx, NewMonster& m)
{
    if (ui::begin_frame("Monster")) {
        if (ui::begin_props("##nmprops", 96)) {
            std::string out;
            ui::prop_label("Key");
            if (edit_text("##key", m.key, out, false, ImGui::GetContentRegionAvail().x, 0)) {
                std::string why;
                if (nmon_set(db, m, "key", out, why)) {
                    bump();
                    last_error.clear();
                } else {
                    last_error = why;
                }
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("What a save remembers the monster by: start it with your mod's name and keep it when you update the mod");
            }
            ui::prop_label("Id");
            int fixed = m.id != 0 ? 1 : 0;
            static const char* const modes[] = { "Automatic", "Fixed" };
            if (ui::segmented("##idmode", &fixed, modes, 2)) {
                std::vector<int> plan = nmon_plan_ids(set);
                m.id = fixed ? (plan[(size_t)sel] != 0 ? plan[(size_t)sel] : NMON_ID_FIRST) : 0;
                bump();
            }
            if (m.id != 0) {
                ImGui::SameLine();
                if (edit_text("##idv", id_text(m.id), out, false, ui::px(70), 0)) {
                    std::string why;
                    if (nmon_set(db, m, "id", out, why)) {
                        bump();
                        last_error.clear();
                    } else {
                        last_error = why;
                    }
                }
                ImGui::SameLine();
                pick_id(m);
            }
            ImGui::SameLine();
            ui::text_dim(m.id != 0 ? "a script can give it by this id" : "the game picks the lowest free id; a script cannot name it");
            ui::prop_label("Donor");
            if (ui::begin_combo("##donor", donor_label(m.donor).c_str(), ImGui::GetContentRegionAvail().x)) {
                if (ImGui::IsWindowAppearing()) {
                    donor_filter[0] = '\0';
                    ImGui::SetKeyboardFocusHere();
                }
                ui::input_filter("##df", "Filter", donor_filter, sizeof donor_filter, -1.0f);
                std::string f = lower(donor_filter);
                for (int d = 0; d <= NMON_DONOR_LAST; d++) {
                    std::string l = donor_label(d);
                    if (!f.empty() && lower(l).find(f) == std::string::npos) {
                        continue;
                    }
                    if (ImGui::Selectable((l + "##dn" + std::to_string(d)).c_str(), d == m.donor)) {
                        std::string why;
                        nmon_set(db, m, "donor", std::to_string(d), why);
                        bump();
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The monster it starts as: every member and text you leave alone, its model and picture (unless it has its own), its "
                            "sounds and its basic-attack effect");
            }
            ui::end_props();
        }
    }
    ui::end_frame();
    (void)ctx;
}

void MonstersTab::frame_texts(Context& ctx, NewMonster& m)
{
    const FkdTable* t = nmon_table();
    if (ui::begin_frame("Texts")) {
        if (ui::begin_props("##nmtexts", 110)) {
            for (int i = 0; i < t->nf; i++) {
                const FkdField* f = &t->f[i];
                if (f->width != 0) {
                    continue;
                }
                bool wide = false;
                std::string v = nmon_text(db, m, f, &wide), out;
                bool edited = m.texts.count(f->key) != 0;
                ui::prop_label(f->label);
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                bool multi = std::strstr(f->key, "desc") != nullptr;
                float w = ImGui::GetContentRegionAvail().x - (edited ? ui::button_width("Revert", ui::Button_Small) + ui::px(4) : 0);
                if (edit_text(std::string("##t") + f->key, v, out, multi, w, multi ? ImGui::GetTextLineHeight() * 3.4f : 0)) {
                    std::string why;
                    if (nmon_set_text(db, m, f, out, wide, why)) {
                        bump();
                        last_error.clear();
                    } else {
                        last_error = std::string(f->key) + ": " + why;
                        ctx.log(Level::Warn, "New monsters: %s: %s.", f->key, why.c_str());
                    }
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip((std::string(f->doc != nullptr ? f->doc : "") + " Key: " + f->key + ".").c_str());
                }
                if (edited) {
                    ui::edited_bar(ImGui::GetWindowDrawList(), p0.x - ui::px(5), p0.y, ImGui::GetItemRectMax().y);
                    ImGui::SameLine(0, ui::px(4));
                    if (ui::button((std::string("Revert##r") + f->key).c_str(), ui::Button_Small, nullptr, "Back to the donor's text")) {
                        m.texts.erase(f->key);
                        bump();
                    }
                }
            }
            ui::end_props();
        }
    }
    ui::end_frame();
}

void MonstersTab::frame_art(Context& ctx, NewMonster& m)
{
    if (ui::begin_frame("Model and picture")) {
        std::vector<uint8_t> dp;
        const std::vector<uint8_t>* pic = &m.picture;
        if (m.picture.empty()) {
            dp = donor_picture(ctx, m.donor);
            pic = &dp;
        }
        ImTextureID t = picture_texture(*pic);
        float side = ui::px(96);
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (t != (ImTextureID)0) {
            ImGui::Image(t, ImVec2(side, side));
        } else {
            ImGui::Dummy(ImVec2(side, side));
        }
        ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + side, p.y + side), ui::pal().line);
        ImGui::SameLine(0, ui::px(12));
        ImGui::BeginGroup();
        if (ui::begin_props("##nmart", 60)) {
            ui::prop_label("Model");
            if (m.model.empty()) {
                ui::text_dim("the donor's");
            } else {
                ui::rich("`" + m.model_from + "` " + ui::thousands(m.model.size()) + " bytes");
            }
            ui::prop_label("");
            bool dlg = ctx.dialog_open();
            if (ui::button("Choose model" TK_ELLIPSIS, ui::Button_Small, nullptr,
                           "A monster model archive (.dat) of at most 512 KB: the Import tab's Save .dat, or its New monster button", !dlg)) {
                ctx.open_file_dialog("monsters_model", "Choose the monster's model", { { "Model archive", "dat" } }, ctx.setting("monsters_art_dir"),
                                     [this](Context& c, const std::string& path) {
                                         c.set_setting("monsters_art_dir", folder_of(path));
                                         set_model_file(c, path);
                                     });
            }
            if (!m.model.empty()) {
                ImGui::SameLine();
                if (ui::button("Use the donor's##model", ui::Button_Small)) {
                    m.model.clear();
                    m.model_from.clear();
                    bump();
                }
            }
            ui::prop_label("Picture");
            if (m.picture.empty()) {
                ui::text_dim("the donor's");
            } else {
                ui::rich("`" + m.picture_from + "`");
            }
            ui::prop_label("");
            if (ui::button("Choose picture" TK_ELLIPSIS, ui::Button_Small, nullptr, "A PNG (scaled to 96 x 96 and converted) or a 96 x 96 TPL", !dlg)) {
                ctx.open_file_dialog("monsters_picture", "Choose the monster's card picture", { { "Picture", "png;tpl" } }, ctx.setting("monsters_art_dir"),
                                     [this](Context& c, const std::string& path) {
                                         c.set_setting("monsters_art_dir", folder_of(path));
                                         set_picture_file(c, path);
                                     });
            }
            if (!m.picture.empty()) {
                ImGui::SameLine();
                if (ui::button("Use the donor's##pic", ui::Button_Small)) {
                    m.picture.clear();
                    m.picture_from.clear();
                    bump();
                }
            }
            ui::end_props();
        }
        ImGui::EndGroup();
        ui::text_dim("A model of its own is placed by the donor's animations and attack effect: pick a donor built the same way.");
    }
    ui::end_frame();
}

void MonstersTab::frame_effects(Context& ctx, NewMonster& m)
{
    if (ui::begin_frame("Effects")) {
        if (ui::begin_props("##nmfx", 110)) {
            std::string out;
            ui::prop_label("Basic attack");
            std::string cur_v = m.basic_effect < 0 ? "donor" : std::to_string(m.basic_effect);
            if (edit_text("##basic", cur_v, out, false, ui::px(80), 0)) {
                std::string why;
                if (nmon_set(db, m, "basic_effect", out, why)) {
                    bump();
                    last_error.clear();
                } else {
                    last_error = why;
                }
            }
            ImGui::SameLine();
            ui::text_dim(m.basic_effect < 0 ? "the donor's module (b%03d)" : "module b%03d", m.basic_effect < 0 ? m.donor : m.basic_effect);
            ui::prop_label("Effect skin");
            if (edit_text("##skin", m.effect_skin, out, false, ImGui::GetContentRegionAvail().x, 0)) {
                std::string why;
                if (nmon_set(db, m, "effect_skin", out, why)) {
                    bump();
                    last_error.clear();
                } else {
                    last_error = why;
                }
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("The name of an effect skin another file of the mod defines ([effect_skin.<name>]); empty for none");
            }
            ui::end_props();
        }
        ui::text_dim("The special attack's module is the member fx_module under Members.");
    }
    ui::end_frame();
    (void)ctx;
}

void MonstersTab::frame_members(Context& ctx, NewMonster& m)
{
    const FkdTable* t = nmon_table();
    std::string sub = std::to_string(m.vals.size()) + " changed";
    ui::FrameOpts fo;
    fo.sub = sub.c_str();
    if (ui::begin_frame("Members", fo)) {
        static const char* const heads[] = { "Member", "Value", "Donor's" };
        static const bool right[] = { false, true, true };
        if (ui::begin_table("##nmmembers", 3, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Member", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, ui::px(150));
            ImGui::TableSetupColumn("Donor's", ImGuiTableColumnFlags_WidthFixed, ui::px(110));
            ui::table_headers(heads, 3, right);
            int group = -1;
            for (int i = 0; i < t->nf; i++) {
                const FkdField* f = &t->f[i];
                if (f->width == 0) {
                    continue;
                }
                if (f->group != group && t->groups != nullptr) {
                    group = f->group;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ui::FontScope fs_(ui::Font::CaptionBold);
                    ImGui::TextUnformatted(t->groups[group]);
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ui::text_fit(f->label);
                if (ImGui::IsItemHovered()) {
                    char r[80];
                    fkd_field_range(f, r, sizeof r);
                    if (std::strcmp(f->key, "book_order") == 0 || std::strcmp(f->key, "alpha_order") == 0) {
                        std::snprintf(r, sizeof r, "0 to %d", NMON_ORDER_LAST);
                    } else if (std::strcmp(f->key, "card_number") == 0 && !m.model.empty()) {
                        std::snprintf(r, sizeof r, "0 to %d, a number no other monster has", NMON_CARD_LAST);
                    }
                    ui::tooltip((std::string(f->doc != nullptr ? f->doc : "") + "\nRange: " + r + ". Key: " + f->key + ".").c_str());
                }
                ImGui::TableNextColumn();
                bool edited = m.vals.count(f->key) != 0;
                if (edited) {
                    ui::edited_cell();
                }
                char shown[96], donor_s[96];
                fkd_format(db, t, m.donor, f, nmon_value(db, m, f), shown, sizeof shown);
                fkd_format(db, t, m.donor, f, nmon_donor_value(db, m, f), donor_s, sizeof donor_s);
                std::string out;
                if (edit_text(std::string("##m") + f->key, shown, out, false, -FLT_MIN, 0)) {
                    int64_t raw = 0;
                    char why[300];
                    std::string w;
                    if (!fkd_parse(db, t, m.donor, f, out.c_str(), &raw, why, sizeof why)) {
                        last_error = std::string(f->key) + ": " + why;
                    } else if (!nmon_set_value(db, m, f, raw, w)) {
                        last_error = w;
                    } else {
                        last_error.clear();
                        bump();
                    }
                    if (!last_error.empty()) {
                        ctx.log(Level::Warn, "New monsters: %s.", last_error.c_str());
                    }
                }
                if (ImGui::IsItemHovered()) {
                    char nm[96];
                    fkd_value_name(db, t, m.donor, f, nmon_value(db, m, f), nm, sizeof nm);
                    if (nm[0] != '\0') {
                        ui::tooltip(nm);
                    }
                }
                ImGui::TableNextColumn();
                ui::cell_right(donor_s, ui::Font::Mono, ui::pal().dim);
            }
            ui::end_table();
        }
    }
    ui::end_frame();
}

void MonstersTab::draw_panel(Context& ctx)
{
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (db == nullptr) {
        ui::empty_state("New monsters cannot open this disc", open_error.empty() ? "Open a plain disc image of the game." : open_error);
        return;
    }
    float split_w = ui::px(8);
    if (list_w <= 0) {
        list_w = ui::px(300);
    }
    float max_left = std::max(ui::px(220), avail.x * 0.5f);
    list_w = std::min(std::max(list_w, ui::px(220)), max_left);
    ImGui::BeginChild("##nmleft", ImVec2(list_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    draw_list(ctx, ImVec2(list_w, avail.y));
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = list_w;
    if (ui::splitter("##nmsplit", &w, ui::px(220), max_left, avail.y)) {
        list_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("monsters_list_w", std::to_string((int)list_w));
    }
    ImGui::SameLine(0, ui::px(2));
    ImGui::BeginChild("##nmright", ImVec2(std::max(ui::px(200), avail.x - list_w - split_w - ui::px(4)), avail.y), ImGuiChildFlags_NavFlattened);
    frame_checks(ctx);
    if (NewMonster* m = cur()) {
        frame_monster(ctx, *m);
        frame_texts(ctx, *m);
        frame_art(ctx, *m);
        frame_effects(ctx, *m);
        frame_members(ctx, *m);
    } else if (!set.empty()) {
        ui::empty_state("No monster selected", "Select one in the list.");
    }
    ImGui::EndChild();
}

/* ---- test hooks ------------------------------------------------------------------------------------------------------------ */

bool MonstersTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("monsters." + verb + ": " + why);
        return true;
    };
    if (verb == "new") {
        if (db == nullptr) {
            return fail("no disc");
        }
        new_monster(ctx, std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "select") {
        for (size_t i = 0; i < set.size(); i++) {
            if (set[i].key == arg) {
                sel = (int)i;
                return true;
            }
        }
        int i = std::atoi(arg.c_str());
        if (i < 0 || i >= (int)set.size()) {
            return fail("no monster " + arg);
        }
        sel = i;
        return true;
    }
    if (verb == "set" || verb == "setbad") {
        size_t eq = arg.find('=');
        std::string why;
        if (cur() == nullptr || eq == std::string::npos) {
            return fail("needs a selected monster and <key>=<value>");
        }
        std::string val = arg.substr(eq + 1);
        for (size_t p = val.find("\\n"); p != std::string::npos; p = val.find("\\n", p + 1)) {
            val.replace(p, 2, "\n"); /* an action is one line: \n in it is a line break of the text */
        }
        bool ok = nmon_set(db, *cur(), arg.substr(0, eq), val, why);
        if (ok) {
            bump();
        }
        ctx.log(ok ? Level::Info : Level::Warn, "New monsters: %s %s%s", arg.c_str(), ok ? "set" : "refused: ", why.c_str());
        if (ok != (verb == "set")) {
            return fail(ok ? "was taken" : why);
        }
        return true;
    }
    if (verb == "model") {
        return set_model_file(ctx, arg) || fail("model refused");
    }
    if (verb == "picture") {
        return set_picture_file(ctx, arg) || fail("picture refused");
    }
    if (verb == "remove") {
        if (cur() == nullptr) {
            return fail("nothing selected");
        }
        set.erase(set.begin() + sel);
        sel = std::min(sel, (int)set.size() - 1);
        bump();
        return true;
    }
    if (verb == "openmod") {
        open_mod(ctx, arg);
        return true;
    }
    if (verb == "addpatch") {
        return add_to_patch(ctx) || fail("not added");
    }
    if (verb == "expectcount") {
        return (int)set.size() == std::atoi(arg.c_str()) || fail("the list has " + std::to_string(set.size()));
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        int n = 0;
        for (const NmIssue& i : nmon_check(db, set, &skin_names_)) {
            n += (verb == "expecterrors") == (i.level >= 2) ? 1 : 0;
        }
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "expectvalue") {
        size_t eq = arg.find('=');
        if (cur() == nullptr || eq == std::string::npos) {
            return fail("needs a selected monster and <key>=<value>");
        }
        std::string k = arg.substr(0, eq), want = arg.substr(eq + 1), got;
        const FkdTable* t = nmon_table();
        int fi = fkd_field_find(t, k.c_str());
        if (k == "key") {
            got = cur()->key;
        } else if (k == "id") {
            std::vector<int> plan = nmon_plan_ids(set);
            got = id_text(plan[(size_t)sel]);
        } else if (k == "model" || k == "picture") {
            got = std::to_string(k == "model" ? cur()->model.size() : cur()->picture.size());
        } else if (fi >= 0 && t->f[fi].width == 0) {
            got = nmon_text(db, *cur(), &t->f[fi], nullptr);
        } else if (fi >= 0) {
            got = std::to_string(nmon_value(db, *cur(), &t->f[fi]));
        }
        return got == want || fail(k + " is " + got);
    }
    return false;
}

} // namespace

TK_REGISTER_TAB(MonstersTab, 48);

/*
 * The Effect skins tab (fxskin.h): skins for the monsters' attack effects (own pictures for the battle effect textures, a tint, a hue
 * turn) and the retail monsters' basic-attack modules and skins. The primary slot puts it all into the Patch tab's list as one entry,
 * "Effect skins (mod folder only)".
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
#include <string>
#include <vector>

#include "fkd.h"
#include "fxskin.h"
#include "mv_texenc.h"
#include "newmon.h"

using namespace tk;
namespace fs = std::filesystem;

namespace {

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

class SkinsTab : public Tab {
public:
    ~SkinsTab() override { close(); }
    const char* id() const override { return "skins"; }
    const char* title() const override { return "Effect skins"; }
    bool full_body() const override { return true; }
    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context&) override
    {
        close();
        set = FxSet();
        sel = -1;
        version++;
    }
    void toolbar(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    bool patch_version(Context&, const std::string& p, int, uint64_t& v) override
    {
        if (p != fxskin_patch_path()) {
            return false;
        }
        v = version;
        return true;
    }
    bool patch_rebuild(Context& ctx, const std::string& p, int) override { return p == fxskin_patch_path() && add_to_patch(ctx); }
    std::string patch_stale_note(Context&, const std::string&, int) override { return "Effect skins has newer changes"; }
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    void link_values(Context&, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override
    {
        if (what == "effect_skins") {
            for (const FxSkin& k : set.skins) {
                out.emplace_back(k.name, std::to_string(k.textures.size()) + " texture(s)");
            }
        }
    }

private:
    FkdDb* db = nullptr;
    FxSet set;
    int sel = -1;
    uint64_t version = 1;
    float list_w = 0;
    MvTpl* orig = nullptr;      /* the battle effect textures of the disc */
    bool orig_tried = false;
    std::vector<ImTextureID> orig_tex;
    std::map<uint64_t, ImTextureID> png_tex;
    char name_buf[64] = "";
    int name_for = -2;

    void close()
    {
        if (db != nullptr) {
            fkd_db_free(db);
            db = nullptr;
        }
        if (orig != nullptr) {
            mv_tpl_free(orig);
            orig = nullptr;
        }
        orig_tried = false;
        orig_tex.clear();
    }
    FxSkin* cur() { return sel >= 0 && sel < (int)set.skins.size() ? &set.skins[(size_t)sel] : nullptr; }
    int errors() const
    {
        int n = 0;
        for (const FxIssue& i : fxskin_check(set)) {
            n += i.level >= 2 ? 1 : 0;
        }
        return n;
    }
    std::string monster_label(int id);
    bool add_to_patch(Context& ctx);
    void new_skin(Context& ctx, const std::string& name);
    bool set_texture(Context& ctx, int n, const std::string& path);
    bool save_original(Context& ctx, int n, const std::string& path);
    void open_mod(Context& ctx, const std::string& dir);
    void load_originals(Context& ctx);
    ImTextureID original_texture(Context& ctx, int n);
    ImTextureID png_texture(const std::vector<uint8_t>& png);
    void frame_checks();
    void frame_skin(Context& ctx, FxSkin& k);
    void frame_monsters(Context& ctx);
};

void SkinsTab::on_disc_opened(Context& ctx)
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
    list_w = (float)std::atoi(ctx.setting("skins_list_w", "280").c_str());
}

std::string SkinsTab::monster_label(int id)
{
    char n[96] = "";
    if (db != nullptr) {
        fkd_row_name(db, nmon_table(), id, n, sizeof n);
    }
    return std::to_string(id) + "  " + n;
}

void SkinsTab::load_originals(Context& ctx)
{
    if (orig_tried || ctx.engine_busy() || ctx.disc().cat == nullptr || ctx.disc().mv == nullptr) {
        return;
    }
    orig_tried = true;
    const MvCatalog* c = ctx.disc().cat;
    for (int i = 0; i < c->n; i++) {
        if (c->e[i].kind == MV_KIND_TPL && std::strcmp(c->e[i].path, "Texture/EFFECT.MRG") == 0) {
            char err[200];
            orig = mv_tpl_load(ctx.disc().mv, &c->e[i], err, sizeof err);
            break;
        }
    }
    orig_tex.assign((size_t)mv_tpl_count(orig), (ImTextureID)0);
}

ImTextureID SkinsTab::original_texture(Context& ctx, int n)
{
    load_originals(ctx);
    if (orig == nullptr || n < 0 || n >= (int)orig_tex.size()) {
        return (ImTextureID)0;
    }
    if (orig_tex[(size_t)n] == (ImTextureID)0) {
        MvImage im{};
        if (mv_tpl_image(orig, n, &im)) {
            orig_tex[(size_t)n] = aurora_imgui_add_texture((uint32_t)im.w, (uint32_t)im.h, im.rgba);
            mv_image_free(&im);
        }
    }
    return orig_tex[(size_t)n];
}

ImTextureID SkinsTab::png_texture(const std::vector<uint8_t>& png)
{
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : png) {
        h = (h ^ b) * 1099511628211ull;
    }
    auto it = png_tex.find(h);
    if (it != png_tex.end()) {
        return it->second;
    }
    MvImage im{};
    char err[200];
    ImTextureID t = (ImTextureID)0;
    if (mv_png_read_mem(png.data(), png.size(), &im, err, sizeof err)) {
        t = aurora_imgui_add_texture((uint32_t)im.w, (uint32_t)im.h, im.rgba);
        mv_image_free(&im);
    }
    png_tex[h] = t;
    return t;
}

void SkinsTab::new_skin(Context& ctx, const std::string& name0)
{
    std::string name = name0;
    for (int n = 1; name.empty(); n++) {
        std::string k = "my_skin_" + std::to_string(n);
        if (std::none_of(set.skins.begin(), set.skins.end(), [&](const FxSkin& s) { return s.name == k; })) {
            name = k;
        }
    }
    set.skins.push_back(FxSkin());
    set.skins.back().name = name;
    sel = (int)set.skins.size() - 1;
    version++;
    ctx.log(Level::Info, "Effect skins: new skin %s.", name.c_str());
}

bool SkinsTab::set_texture(Context& ctx, int n, const std::string& path)
{
    FxSkin* k = cur();
    std::vector<uint8_t> b;
    std::string why;
    int w = 0, h = 0;
    if (k == nullptr || n < 0 || n >= FXSKIN_TEXTURES) {
        return false;
    }
    if (!read_bytes(path, b)) {
        ctx.log(Level::Error, "Effect skins: %s cannot be read.", path.c_str());
        return false;
    }
    if (!fxskin_png_ok(b, &w, &h, why)) {
        ctx.log(Level::Error, "Effect skins: %s: %s.", file_name_of(path).c_str(), why.c_str());
        return false;
    }
    k->textures[n] = std::move(b);
    k->tex_from[n] = file_name_of(path);
    version++;
    ctx.log(Level::Info, "Effect skins: %s replaces texture %d with %s (%d x %d).", k->name.c_str(), n, file_name_of(path).c_str(), w, h);
    return true;
}

bool SkinsTab::save_original(Context& ctx, int n, const std::string& path)
{
    load_originals(ctx);
    MvImage im{};
    if (orig == nullptr || !mv_tpl_image(orig, n, &im)) {
        ctx.log(Level::Error, "Effect skins: texture %d cannot be read from the disc.", n);
        return false;
    }
    int ok = mv_png_write(path.c_str(), im.rgba, im.w, im.h);
    ctx.log(ok ? Level::Info : Level::Error, ok ? "Effect skins: saved texture %d (%d x %d) as %s: a start for a picture of your own; keep it for yourself." :
                                                  "Effect skins: texture %d could not be saved.",
            n, im.w, im.h, path.c_str());
    mv_image_free(&im);
    return ok != 0;
}

void SkinsTab::open_mod(Context& ctx, const std::string& dir)
{
    FxSet got;
    std::string why;
    if (!fxskin_read_mod(dir, got, why)) {
        ctx.log(Level::Error, "Effect skins: %s: %s.", file_name_of(dir).c_str(), why.c_str());
        return;
    }
    for (FxSkin& k : got.skins) {
        auto it = std::find_if(set.skins.begin(), set.skins.end(), [&](const FxSkin& o) { return o.name == k.name; });
        if (it != set.skins.end()) {
            *it = k;
        } else {
            set.skins.push_back(k);
        }
    }
    for (FxMonster& m : got.monsters) {
        auto it = std::find_if(set.monsters.begin(), set.monsters.end(), [&](const FxMonster& o) { return o.monster == m.monster; });
        if (it != set.monsters.end()) {
            *it = m;
        } else {
            set.monsters.push_back(m);
        }
    }
    sel = set.skins.empty() ? -1 : 0;
    version++;
    ctx.log(Level::Info, "Effect skins: read %d skin(s) and %d monster(s) from %s.", (int)got.skins.size(), (int)got.monsters.size(), file_name_of(dir).c_str());
}

bool SkinsTab::add_to_patch(Context& ctx)
{
    if (set.skins.empty() && set.monsters.empty()) {
        ctx.log(Level::Error, "Effect skins: nothing to add.");
        return false;
    }
    if (errors() > 0) {
        ctx.log(Level::Error, "Effect skins: not added: fix the errors under Checks first.");
        return false;
    }
    std::vector<uint8_t> b = fxskin_bundle(db, set);
    char src[120];
    std::snprintf(src, sizeof src, "Effect skins: %d skin(s), %d monster(s)", (int)set.skins.size(), (int)set.monsters.size());
    bool ok = ctx.add_pending(fxskin_patch_path(), -1, b.data(), b.size(), src);
    if (ok) {
        ctx.log(Level::Info, "Effect skins: in the patch: write them with the Patch tab's Mod folder output.");
    }
    return ok;
}

void SkinsTab::toolbar(Context& ctx)
{
    bool dlg = ctx.dialog_open();
    ui::toolbar_cluster("Skins");
    if (ui::button("New skin", 0, nullptr, "A new effect skin", db != nullptr)) {
        new_skin(ctx, "");
    }
    ImGui::SameLine();
    if (ui::button("Open mod folder" TK_ELLIPSIS, 0, nullptr, "Read the effect skins and the monsters' effect choices of a mod folder back", db != nullptr && !dlg)) {
        ctx.folder_dialog("skins_open_mod", "Open the effect skins of a mod folder", ctx.setting("skins_dir"), [this](Context& c, const std::string& p) {
            c.set_setting("skins_dir", p);
            open_mod(c, p);
        });
    }
    ui::toolbar_right();
    PatchState ps = ctx.patch_state(this, fxskin_patch_path(), -1);
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    bool empty = set.skins.empty() && set.monsters.empty();
    int e = errors();
    std::string tip = empty ? "Make a skin or choose a monster's effect first"
                      : e > 0 ? "Fix the errors under Checks first"
                              : "Put the skins and the monsters' effect choices in the Patch tab's list (Mod folder output only)";
    if (ui::primary_slot(slot, tip.c_str(), !empty && e == 0 && ctx.disc().iso != nullptr)) {
        add_to_patch(ctx);
    }
}

void SkinsTab::status(Context&, std::vector<std::string>& parts)
{
    if (FxSkin* k = cur()) {
        parts.push_back("**" + k->name + "**");
        parts.push_back(std::to_string(k->textures.size()) + " texture(s)");
    } else {
        parts.push_back(std::to_string(set.skins.size()) + " skin(s)");
    }
    parts.push_back(std::to_string(set.monsters.size()) + " monster(s) with a choice");
}

void SkinsTab::frame_checks()
{
    std::vector<FxIssue> is = fxskin_check(set);
    int e = 0, w = 0;
    for (const FxIssue& i : is) {
        (i.level >= 2 ? e : w)++;
    }
    ui::FrameOpts fo;
    char sub[48];
    std::snprintf(sub, sizeof sub, "%d errors, %d warnings", e, w);
    fo.sub = sub;
    if (ui::begin_frame("Checks", fo)) {
        if (is.empty()) {
            ui::status(ui::Status::Ok, set.skins.empty() && set.monsters.empty() ? "Nothing yet." : "The game can use these skins.");
        }
        for (const FxIssue& i : is) {
            ui::Status s = i.level >= 2 ? ui::Status::Error : ui::Status::Warn;
            ui::icon(s == ui::Status::Error ? ui::Icon::Error : ui::Icon::Warning, ui::status_color(s));
            ImGui::SameLine();
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
            ImGui::TextWrapped("%s", i.text.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ui::end_frame();
}

void SkinsTab::frame_skin(Context& ctx, FxSkin& k)
{
    if (ui::begin_frame("Skin")) {
        if (ui::begin_props("##skinprops", 110)) {
            ui::prop_label("Name");
            if (name_for != sel) {
                std::snprintf(name_buf, sizeof name_buf, "%s", k.name.c_str());
                name_for = sel;
            }
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (ImGui::InputText("##skinname", name_buf, sizeof name_buf) && name_buf[0] != '\0') {
                k.name = name_buf;
                version++;
            }
            if (ImGui::IsItemHovered()) {
                ui::tooltip("What monsters name the skin by (effect_skin = \"...\"): letters, digits, '_' and '-'; start it with your mod's name");
            }
            ui::prop_label("Tint");
            if (ui::checkbox("##hastint", &k.has_tint, "Multiply the colours the effect draws")) {
                version++;
            }
            ImGui::SameLine();
            float c[4] = { k.tint[0] / 255.0f, k.tint[1] / 255.0f, k.tint[2] / 255.0f, k.tint[3] / 255.0f };
            ImGui::BeginDisabled(!k.has_tint);
            if (ImGui::ColorEdit4("##tint", c, ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_AlphaBar)) {
                for (int i = 0; i < 4; i++) {
                    k.tint[i] = (int)std::lround(c[i] * 255.0f);
                }
                version++;
            }
            ImGui::EndDisabled();
            ui::prop_label("Hue");
            if (ui::slider_float("##hue", &k.hue, -180.0f, 180.0f, "%.0f degrees")) {
                k.hue = std::round(k.hue);
                version++;
            }
            ui::prop_label("Tint also");
            if (ui::checkbox("Screen copies", &k.tint_screen, "Prims that draw a copy of the screen (flashes, distortion bands)")) {
                version++;
            }
            ImGui::SameLine();
            if (ui::checkbox("Model copies", &k.tint_models, "The see-through copies of monster models some effects draw")) {
                version++;
            }
            ui::prop_label("Used for");
            if (ui::checkbox("Basic attack", &k.basic)) {
                version++;
            }
            ImGui::SameLine();
            if (ui::checkbox("Special attack", &k.special)) {
                version++;
            }
            ui::end_props();
        }
    }
    ui::end_frame();

    std::string sub = std::to_string(k.textures.size()) + " of " + std::to_string(FXSKIN_TEXTURES) + " replaced";
    ui::FrameOpts fo;
    fo.sub = sub.c_str();
    if (ui::begin_frame("Battle effect textures", fo)) {
        ui::text_dim("The pictures every attack effect draws with. Replace one with a PNG (sides powers of two, 4 to 1024): it is used while an "
                     "effect of a monster with this skin runs.");
        static const char* const heads[] = { "#", "Disc", "Skin", "" };
        float th = ui::px(40);
        if (ui::begin_table("##skintex", 4, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, ui::px(30));
            ImGui::TableSetupColumn("Disc", ImGuiTableColumnFlags_WidthFixed, th + ui::px(8));
            ImGui::TableSetupColumn("Skin", ImGuiTableColumnFlags_WidthFixed, th + ui::px(8));
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
            ui::table_headers(heads, 4);
            bool dlg = ctx.dialog_open();
            for (int n = 0; n < FXSKIN_TEXTURES; n++) {
                ImGui::PushID(n);
                ImGui::TableNextRow(0, th + ui::px(4));
                ImGui::TableNextColumn();
                ui::text_mono("%d", n);
                ImGui::TableNextColumn();
                ImTextureID o = original_texture(ctx, n);
                if (o != (ImTextureID)0) {
                    ImGui::Image(o, ImVec2(th, th));
                }
                ImGui::TableNextColumn();
                auto it = k.textures.find(n);
                if (it != k.textures.end()) {
                    ui::edited_cell();
                    ImTextureID t = png_texture(it->second);
                    if (t != (ImTextureID)0) {
                        ImGui::Image(t, ImVec2(th, th));
                    }
                }
                ImGui::TableNextColumn();
                if (ui::button("Choose PNG" TK_ELLIPSIS, ui::Button_Small, nullptr, "A picture of your own for this texture", !dlg)) {
                    ctx.open_file_dialog("skins_texture", "Choose a picture for this texture", { { "PNG picture", "png" } }, ctx.setting("skins_png_dir"),
                                         [this, n](Context& c, const std::string& p) {
                                             c.set_setting("skins_png_dir", folder_of(p));
                                             set_texture(c, n, p);
                                         });
                }
                ImGui::SameLine();
                if (ui::button("Save original" TK_ELLIPSIS, ui::Button_Small, nullptr, "The disc's picture as a PNG, to start from (keep it for yourself)", !dlg)) {
                    ctx.save_file_dialog("skins_save_original", "Save the disc's texture as a PNG", { { "PNG picture", "png" } },
                                         ctx.setting("skins_png_dir") + "/texture" + std::to_string(n) + ".png", [this, n](Context& c, const std::string& p) {
                                             c.set_setting("skins_png_dir", folder_of(p));
                                             save_original(c, n, p);
                                         });
                }
                if (it != k.textures.end()) {
                    ImGui::SameLine();
                    ui::text_dim("%s", k.tex_from[n].c_str());
                    ImGui::SameLine();
                    if (ui::button("Use the disc's", ui::Button_Small)) {
                        k.textures.erase(n);
                        k.tex_from.erase(n);
                        version++;
                    }
                }
                ImGui::PopID();
            }
            ui::end_table();
        }
    }
    ui::end_frame();
}

void SkinsTab::frame_monsters(Context& ctx)
{
    std::string sub = std::to_string(set.monsters.size());
    ui::FrameOpts fo;
    fo.sub = sub.c_str();
    if (ui::begin_frame("Monsters", fo)) {
        ui::text_dim("A monster's basic-attack module (the effect it plays) and its skin. New monsters take theirs in the New monsters tab.");
        int remove = -1;
        static const char* const heads[] = { "Monster", "Basic attack", "Skin", "" };
        if (!set.monsters.empty() && ui::begin_table("##fxmons", 4, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Monster", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Basic attack", ImGuiTableColumnFlags_WidthFixed, ui::px(110));
            ImGui::TableSetupColumn("Skin", ImGuiTableColumnFlags_WidthFixed, ui::px(170));
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::px(70));
            ui::table_headers(heads, 4);
            for (size_t i = 0; i < set.monsters.size(); i++) {
                FxMonster& m = set.monsters[i];
                ImGui::PushID((int)i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ui::begin_combo("##mon", monster_label(m.monster).c_str(), ImGui::GetContentRegionAvail().x)) {
                    for (int id = 0; id <= FXSKIN_MONSTER_LAST; id++) {
                        if (ImGui::Selectable(monster_label(id).c_str(), id == m.monster)) {
                            m.monster = id;
                            version++;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                int be = m.basic_effect;
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::InputInt("##be", &be, 0, 0)) {
                    m.basic_effect = std::max(-1, std::min(be, NMON_BASIC_EFFECT_LAST));
                    version++;
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip(m.basic_effect < 0 ? "-1: its own module" : ("module b" + std::to_string(m.basic_effect)).c_str());
                }
                ImGui::TableNextColumn();
                if (ui::begin_combo("##skin", m.skin.empty() ? "none" : m.skin.c_str(), ImGui::GetContentRegionAvail().x)) {
                    if (ImGui::Selectable("none", m.skin.empty())) {
                        m.skin.clear();
                        version++;
                    }
                    for (const FxSkin& k : set.skins) {
                        if (ImGui::Selectable(k.name.c_str(), k.name == m.skin)) {
                            m.skin = k.name;
                            version++;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                if (ui::button("Remove", ui::Button_Small)) {
                    remove = (int)i;
                }
                ImGui::PopID();
            }
            ui::end_table();
        }
        if (remove >= 0) {
            set.monsters.erase(set.monsters.begin() + remove);
            version++;
        }
        if (ui::button("Add a monster", ui::Button_Small, nullptr, "Choose a monster's basic-attack module or skin", db != nullptr)) {
            FxMonster m;
            m.skin = cur() != nullptr ? cur()->name : std::string();
            set.monsters.push_back(m);
            version++;
        }
    }
    ui::end_frame();
}

void SkinsTab::draw_panel(Context& ctx)
{
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (db == nullptr) {
        ui::empty_state("Effect skins cannot open this disc", "Open a plain disc image of the game.");
        return;
    }
    if (list_w <= 0) {
        list_w = ui::px(280);
    }
    float max_left = std::max(ui::px(200), avail.x * 0.45f);
    list_w = std::min(std::max(list_w, ui::px(200)), max_left);
    ImGui::BeginChild("##skleft", ImVec2(list_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    ui::FrameOpts fo;
    std::string sub = std::to_string(set.skins.size());
    fo.sub = sub.c_str();
    fo.height = -1;
    if (ui::begin_frame("Effect skins", fo)) {
        if (set.skins.empty()) {
            ui::empty_state("No skins yet", "**New skin** makes one; **Open mod folder…** reads the skins of a mod folder back.");
        }
        for (size_t i = 0; i < set.skins.size(); i++) {
            std::string l = set.skins[i].name + "##s" + std::to_string(i);
            if (ImGui::Selectable(l.c_str(), (int)i == sel)) {
                sel = (int)i;
            }
        }
        if (cur() != nullptr && ui::button("Remove", ui::Button_Small, nullptr, "Take the selected skin out of the list")) {
            set.skins.erase(set.skins.begin() + sel);
            sel = std::min(sel, (int)set.skins.size() - 1);
            name_for = -2;
            version++;
        }
    }
    ui::end_frame();
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = list_w;
    if (ui::splitter("##sksplit", &w, ui::px(200), max_left, avail.y)) {
        list_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("skins_list_w", std::to_string((int)list_w));
    }
    ImGui::SameLine(0, ui::px(2));
    ImGui::BeginChild("##skright", ImVec2(std::max(ui::px(200), avail.x - list_w - ui::px(12)), avail.y), ImGuiChildFlags_NavFlattened);
    frame_checks();
    frame_monsters(ctx);
    if (FxSkin* k = cur()) {
        frame_skin(ctx, *k);
    }
    ImGui::EndChild();
}

bool SkinsTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("skins." + verb + ": " + why);
        return true;
    };
    size_t eq = arg.find('=');
    std::string a = arg.substr(0, eq), b = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
    if (verb == "new") {
        new_skin(ctx, arg);
        return true;
    }
    if (verb == "select") {
        for (size_t i = 0; i < set.skins.size(); i++) {
            if (set.skins[i].name == arg) {
                sel = (int)i;
                return true;
            }
        }
        return fail("no skin " + arg);
    }
    if (verb == "texture" || verb == "texturebad") {
        bool ok = set_texture(ctx, std::atoi(a.c_str()), b);
        return ok == (verb == "texture") || fail(ok ? "was taken" : "refused");
    }
    if (verb == "saveoriginal") {
        return save_original(ctx, std::atoi(a.c_str()), b) || fail("not saved");
    }
    if (verb == "tint" && cur() != nullptr) {
        int c[4] = { 255, 255, 255, 255 };
        int n = std::sscanf(arg.c_str(), "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]);
        if (n < 3) {
            return fail("tint:r,g,b[,a]");
        }
        cur()->has_tint = true;
        std::copy(c, c + 4, cur()->tint);
        version++;
        return true;
    }
    if (verb == "hue" && cur() != nullptr) {
        cur()->hue = (float)std::atof(arg.c_str());
        version++;
        return true;
    }
    if (verb == "flag" && cur() != nullptr) {
        bool v = b == "1" || b == "true";
        if (a == "tint_screen") {
            cur()->tint_screen = v;
        } else if (a == "tint_models") {
            cur()->tint_models = v;
        } else if (a == "basic") {
            cur()->basic = v;
        } else if (a == "special") {
            cur()->special = v;
        } else {
            return fail("no flag " + a);
        }
        version++;
        return true;
    }
    if (verb == "monster") {
        /* monster:<id>=<basic effect or -1>|<skin> */
        FxMonster m;
        size_t bar = b.find('|');
        m.monster = std::atoi(a.c_str());
        m.basic_effect = std::atoi(b.substr(0, bar).c_str());
        m.skin = bar == std::string::npos ? std::string() : b.substr(bar + 1);
        set.monsters.erase(std::remove_if(set.monsters.begin(), set.monsters.end(), [&](const FxMonster& o) { return o.monster == m.monster; }),
                           set.monsters.end());
        set.monsters.push_back(m);
        version++;
        return true;
    }
    if (verb == "openmod") {
        open_mod(ctx, arg);
        return true;
    }
    if (verb == "addpatch") {
        return add_to_patch(ctx) || fail("not added");
    }
    if (verb == "expecterrors" || verb == "expectwarnings") {
        int n = 0;
        for (const FxIssue& i : fxskin_check(set)) {
            n += (verb == "expecterrors") == (i.level >= 2) ? 1 : 0;
        }
        return n == std::atoi(arg.c_str()) || fail(std::to_string(n));
    }
    if (verb == "expectcount") {
        return (int)set.skins.size() == std::atoi(arg.c_str()) || fail(std::to_string(set.skins.size()));
    }
    return false;
}

} // namespace

TK_REGISTER_TAB(SkinsTab, 49);

/*
 * The Falsebound Kingdom Toolkit: the Import tab. A glTF/glb (as the Model Viewer exports it, edited in Blender) onto a donor
 * monster's skeleton and animations (mv_import.c, IMPORT.md): pick the file and the donor, set the options, Import (an engine job;
 * the importer's messages and refusals are shown here), preview the original and the imported archive side by side in the
 * viewport, save the .dat, add it to the Patch tab's pending list, or show it in the Model Viewer through the --override path.
 */
#include "tk_tab.h"
#include "tk_modelpane.h"
#include "tk_options.h"
#include "tk_ui.h"
#include "tk_viewer.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "mv_import.h"

namespace tk {
namespace {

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

std::filesystem::path u8path(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

/* The importer opens the glTF with fopen (a narrow path, the ANSI code page on Windows): a file whose name the code page cannot hold is
 * copied to a temporary file with a plain name first. Returns the path to give the importer. */
std::string importer_path(const std::string& utf8, std::string& temp_copy)
{
#ifdef _WIN32
    bool ascii = std::all_of(utf8.begin(), utf8.end(), [](char c) { return (unsigned char)c < 0x80; });

    if (ascii) {
        return utf8;
    }
    /* a .gltf names its .bin and images relative to itself: copy the whole folder is too much; refuse with a clear message instead */
    temp_copy.clear();
    return std::string();
#else
    (void)temp_copy;
    return utf8;
#endif
}

struct ImportResult {
    std::vector<uint8_t> bytes;
    MvImportReport rep{};
    std::string error;
    std::string summary;
    std::string loads;
};

class ImportTab : public Tab {
public:
    const char* id() const override { return "import"; }
    const char* title() const override { return "Import"; }
    bool wants_viewport() const override { return true; }
    bool full_body() const override { return true; }
    bool idle() const override { return !mouse.busy(); }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    void draw_viewport_ui(Context& ctx) override;
    void render(Context& ctx, int x, int y, int w, int h) override;
    void frame(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    /* patch freshness (tk_tab.h): the version is the import run; "Update" adds the latest result for the same donor */
    bool patch_version(Context&, const std::string& disc_path, int record, uint64_t& version) override
    {
        if (record < 0 || record != result_donor || disc_path.find("MONSTER.MRG") == std::string::npos || !result) {
            return false;
        }
        version = (uint64_t)(uintptr_t)result.get();
        return true;
    }
    bool patch_rebuild(Context& ctx, const std::string&, int record) override { return record == result_donor && add_to_patch(ctx); }
    std::string patch_stale_note(Context&, const std::string&, int) override { return "Import has a newer result"; }

private:
    std::string gltf;
    int donor = 0;           /* monster id */
    char donor_filter[64] = "";
    int tex_format = -1;     /* -1 auto, 14 CMPR, 5 RGB5A3, 6 RGBA8 */
    bool keep_matanim = false;
    std::shared_ptr<ImportResult> result; /* the last import (bytes empty on failure) */
    int result_donor = -1;
    std::string result_gltf;
    bool show_imported = true;
    bool preview_dirty = false;
    int preview_shown = -2; /* what the pane holds: -1 nothing, 0 original, 1 imported */
    ModelPane pane;
    bool viewer_override = false;
    std::string status_text;
    bool status_error = false;
    /* layout */
    ViewHole hole;
    float list_w = 0;                /* the donor list column (a splitter; setting import_list_w) */
    bool fold_anim = true, fold_view = false, show_messages = false;
    int scroll_donor = 3; /* frames left to scroll the list to the donor */
    MouseScript mouse;               /* test hooks viewdrag / viewwheel */
    float cam_mark[6] = {};

    void draw_side(Context& ctx);

    int donor_index(const Context& ctx) const { return find_entry(ctx.disc().cat, "monster:" + std::to_string(donor)); }
    void pick_gltf(Context& ctx);
    void run_import(Context& ctx);
    void save_dat(Context& ctx);
    bool add_to_patch(Context& ctx);
    void show_in_viewer(Context& ctx);
    void to_new_monster(Context& ctx);
    void remove_override(Context& ctx);
    void refresh_preview(Context& ctx);
    void set_status(Context& ctx, Level lv, const std::string& s)
    {
        status_text = s;
        status_error = lv == Level::Error;
        ctx.log(lv, "%s", s.c_str());
    }
    bool have_result() const { return result && !result->bytes.empty(); }
};

void ImportTab::on_disc_opened(Context& ctx)
{
    Options& o = options();

    if (gltf.empty()) {
        gltf = ctx.setting("import_gltf");
    }
    std::string d = ctx.setting("import_donor");
    if (!d.empty()) {
        donor = std::atoi(d.c_str());
    }
    if (!o.import_donor.empty()) {
        donor = (int)std::strtol(o.import_donor.c_str(), nullptr, 0);
    }
    if (o.tex_format >= 0) {
        tex_format = o.tex_format;
    }
    keep_matanim = keep_matanim || o.keep_matanim;
    preview_dirty = true;
}

void ImportTab::on_disc_closing(Context& ctx)
{
    if (viewer_override) {
        remove_override(ctx);
    }
    pane.clear();
    preview_shown = -2;
    result.reset();
    result_donor = -1;
}

void ImportTab::pick_gltf(Context& ctx)
{
    ctx.open_file_dialog("import_gltf", "glTF model to import", { { "glTF model (*.gltf, *.glb)", "gltf;glb" }, { "All files", "*" } },
                         gltf.empty() ? ctx.setting("import_dir") : folder_of(gltf), [this](Context& c, const std::string& p) {
                             gltf = p;
                             c.set_setting("import_gltf", p);
                             c.set_setting("import_dir", folder_of(p));
                             c.log(Level::Info, "glTF: %s", p.c_str());
                         });
}

void ImportTab::run_import(Context& ctx)
{
    std::string temp;
    std::string path = importer_path(gltf, temp);
    int e = donor_index(ctx);

    if (gltf.empty()) {
        set_status(ctx, Level::Error, "Choose a glTF or glb file first.");
        return;
    }
    if (path.empty()) {
        set_status(ctx, Level::Error, "Import refused: the file's name or folder has characters the importer cannot open; move it to a folder with a plain (ASCII) name.");
        return;
    }
    std::error_code ec;
    if (!std::filesystem::exists(u8path(gltf), ec)) {
        set_status(ctx, Level::Error, "Import refused: " + gltf + " does not exist.");
        return;
    }
    if (e < 0) {
        set_status(ctx, Level::Error, "Choose a donor monster.");
        return;
    }
    if (ctx.engine_busy()) {
        set_status(ctx, Level::Warn, "Busy: wait for the running job.");
        return;
    }
    /* the pane's models are HSD objects: free them before HSD goes to the job's thread (rebuilt afterwards) */
    pane.clear();
    preview_shown = -2;
    ctx.set_setting("import_donor", std::to_string(donor));
    MvDisc* disc = ctx.disc().mv;
    MvEntry entry = ctx.disc().cat->e[e];
    MvImportOptions io{};
    auto res = std::make_shared<ImportResult>();

    io.tex_format = tex_format;
    io.keep_matanim = keep_matanim ? 1 : 0;
    io.pos_s16 = -1;
    io.size_cap = 0x80000;
    status_text = "Importing " + file_name_of(gltf) + " onto " + entry.label + " " TK_ELLIPSIS;
    status_error = false;
    JobSpec s;
    std::string g = path;
    int don = donor;

    s.title = "Importing " + file_name_of(gltf);
    s.engine = true;
    s.work = [=](Job& j) {
        char err[400] = "";
        MvModel* dm = nullptr;
        size_t n = 0;

        j.progress(0.1, "loading the donor");
        {
            /* the disc's own archive (not a viewer override of it) */
            std::vector<uint8_t> raw((size_t)entry.size + 64);
            int64_t got = mv_disc_read(disc, entry.path, entry.offset, raw.data(), entry.size);

            if (got >= 0x20) {
                dm = mv_model_load_bytes(&entry, raw.data(), (size_t)got, err, sizeof(err));
            } else {
                std::snprintf(err, sizeof(err), "cannot read the archive from the disc");
            }
        }
        if (dm == nullptr) {
            res->error = std::string("the donor does not load: ") + err;
            j.log(Level::Error, "import: " + res->error);
            return false;
        }
        j.progress(0.3, "importing");
        uint8_t* arc = mv_import_gltf(dm, g.c_str(), &io, &n, &res->rep, err, sizeof(err));
        {
            /* the importer's warnings, one per line */
            const char* p = res->rep.log;
            while (*p) {
                const char* q = std::strchr(p, '\n');
                std::string line = q ? std::string(p, (size_t)(q - p)) : std::string(p);

                if (!line.empty()) {
                    /* "image N: WxH encoded as CMPR, ..." reports a texture written as asked: a note, not a warning */
                    bool note = line.rfind("image ", 0) == 0 && line.find(" encoded as ") != std::string::npos;
                    j.log(note ? Level::Info : Level::Warn, "import: " + line);
                }
                if (q == nullptr) {
                    break;
                }
                p = q + 1;
            }
        }
        if (arc == nullptr) {
            res->error = err;
            j.log(Level::Error, std::string("import refused: ") + err);
            mv_model_free(dm);
            return false;
        }
        const MvImportReport& rep = res->rep;
        char sum[600];

        std::snprintf(sum, sizeof(sum),
                      "%d meshes, %d primitives, %d vertices, %d triangles -> %d DObjs, %d PObjs, %d envelopes; materials %d reused, %d new; textures %d reused, "
                      "%d new; %d blocks dropped; archive %u -> %u bytes (record 0x80000)",
                      rep.meshes, rep.prims, rep.verts, rep.tris, rep.dobjs, rep.pobjs, rep.envelopes, rep.materials_reused, rep.materials_new, rep.textures_reused,
                      rep.textures_new, rep.dropped_blocks, (unsigned)rep.old_size, (unsigned)rep.new_size);
        res->summary = sum;
        j.log(Level::Info, std::string("import: ") + sum);
        j.progress(0.8, "checking the result with the converter");
        MvModel* chk = mv_model_load_bytes(&entry, arc, n, err, sizeof(err));
        if (chk == nullptr) {
            res->error = std::string("the imported archive does not load: ") + err;
            j.log(Level::Error, "import: " + res->error);
            free(arc);
            mv_model_free(dm);
            return false;
        }
        const MvModelInfo* in = mv_model_info(chk);
        std::snprintf(sum, sizeof(sum), "loads: %d joints, %d DObjs, %d PObjs (%d envelope), %d textures", in->joints, in->dobjs, in->pobjs, in->envelope_pobjs,
                      in->textures);
        res->loads = sum;
        j.log(Level::Info, std::string("import: ") + sum);
        mv_model_free(chk);
        res->bytes.assign(arc, arc + n);
        free(arc);
        mv_model_free(dm);
        (void)don;
        return true;
    };
    s.done = [this, res, don](Context& c, bool ok, bool, const std::vector<std::pair<Level, std::string>>&) {
        result = res;
        result_donor = ok ? don : -1;
        result_gltf = gltf;
        if (ok) {
            set_status(c, Level::Info, "Imported " + file_name_of(result_gltf) + " onto monster " + std::to_string(don) + ": " + res->summary);
            show_imported = true;
        } else {
            set_status(c, Level::Error, "Import failed: " + res->error);
        }
        preview_dirty = true;
    };
    ctx.start_job(std::move(s));
}

void ImportTab::save_dat(Context& ctx)
{
    if (!have_result()) {
        set_status(ctx, Level::Error, "Nothing imported yet.");
        return;
    }
    char name[64];
    std::snprintf(name, sizeof(name), "monster_%03d.dat", result_donor);
    std::string dir = ctx.setting("import_save_dir", folder_of(result_gltf));
    std::string start = dir.empty() ? std::string(name) : dir + "/" + name;
    auto res = result;

    ctx.save_file_dialog("import_save_dat", "Save the imported archive", { { "Model archive (*.dat)", "dat" } }, start,
                         [this, res](Context& c, const std::string& p) {
                             std::ofstream f(u8path(p), std::ios::binary | std::ios::trunc);

                             if (!f || !f.write((const char*)res->bytes.data(), (std::streamsize)res->bytes.size()) || !f.flush()) {
                                 set_status(c, Level::Error, "Cannot write " + p);
                                 return;
                             }
                             c.set_setting("import_save_dir", folder_of(p));
                             set_status(c, Level::Info, "Saved " + p + " (" + std::to_string(res->bytes.size()) + " bytes)");
                         });
}

bool ImportTab::add_to_patch(Context& ctx)
{
    if (!have_result()) {
        set_status(ctx, Level::Error, "Nothing imported yet.");
        return false;
    }
    std::string src = "import of " + file_name_of(result_gltf) + " onto " + std::to_string(result_donor);

    if (ctx.add_pending("Model/MONSTER.MRG", result_donor, result->bytes.data(), result->bytes.size(), src)) {
        set_status(ctx, Level::Info, "Added Model/MONSTER.MRG record " + std::to_string(result_donor) + " to the Patch tab's pending list.");
        return true;
    }
    set_status(ctx, Level::Error, "Not added to the pending list (see the log).");
    return false;
}

/* The result as a new monster's own model: written to a file in the user folder, then handed to the New monsters tab with the donor. */
void ImportTab::to_new_monster(Context& ctx)
{
    Tab* t = ctx.find_tab("monsters");
    if (!have_result() || t == nullptr) {
        return;
    }
    std::string path = ctx.user_dir() + "/import_new_monster.dat";
    {
        std::ofstream f(u8path(path), std::ios::binary | std::ios::trunc);
        f.write((const char*)result->bytes.data(), (std::streamsize)result->bytes.size());
        if (!f) {
            ctx.log(Level::Error, "Import: %s could not be written.", path.c_str());
            return;
        }
    }
    if (t->navigate(ctx, "importmodel:" + path + "|" + std::to_string(result_donor))) {
        ctx.select_tab("monsters");
    }
}

void ImportTab::show_in_viewer(Context& ctx)
{
    if (!have_result() || ctx.engine_busy()) {
        return;
    }
    int e = find_entry(ctx.disc().cat, "monster:" + std::to_string(result_donor));

    if (e < 0) {
        return;
    }
    const MvEntry& en = ctx.disc().cat->e[e];
    mv_model_set_override(en.path, en.offset, result->bytes.data(), result->bytes.size());
    viewer_override = true;
    ctx.log(Level::Info, "the Model Viewer shows the imported archive for %s (override; Import > Remove the viewer override undoes it)", en.label);
    viewer_show_entry(ctx, e);
}

void ImportTab::remove_override(Context& ctx)
{
    if (!viewer_override || result_donor < 0 || !ctx.has_disc()) {
        viewer_override = false;
        return;
    }
    int e = find_entry(ctx.disc().cat, "monster:" + std::to_string(result_donor));

    if (e >= 0) {
        mv_model_set_override(ctx.disc().cat->e[e].path, ctx.disc().cat->e[e].offset, nullptr, 0);
    }
    viewer_override = false;
    ctx.log(Level::Info, "viewer override removed");
}

/* Loads what the preview should show (main thread, engine free). */
void ImportTab::refresh_preview(Context& ctx)
{
    int want = have_result() && show_imported && result_donor == donor ? 1 : 0;

    if (!preview_dirty && want == preview_shown) {
        return;
    }
    preview_dirty = false;
    preview_shown = want;
    int e = donor_index(ctx);
    if (e < 0) {
        pane.clear();
        preview_shown = -1;
        return;
    }
    const MvEntry& en = ctx.disc().cat->e[e];
    char err[200] = "";
    MvModel* m = nullptr;
    float yaw = pane.view.yaw, pitch = pane.view.pitch, dist = pane.view.dist;
    float tgt[3] = { pane.view.target[0], pane.view.target[1], pane.view.target[2] };
    bool keep_cam = pane.model != nullptr && mv_model_entry(pane.model)->id == en.id;

    if (want == 1) {
        m = mv_model_load_bytes(&en, result->bytes.data(), result->bytes.size(), err, sizeof(err));
    } else {
        /* the disc's own archive, also when the viewer has an override for it */
        size_t n = en.size;
        std::vector<uint8_t> raw(n + 64);
        int64_t got = mv_disc_read(ctx.disc().mv, en.path, en.offset, raw.data(), n);

        if (got >= 0x20) {
            m = mv_model_load_bytes(&en, raw.data(), (size_t)got, err, sizeof(err));
        } else {
            std::snprintf(err, sizeof(err), "cannot read the archive from the disc");
        }
    }
    if (m == nullptr) {
        pane.clear();
        ctx.log(Level::Error, "preview of %s: %s", en.label, err);
        return;
    }
    pane.set_model(m);
    if (keep_cam) {
        pane.view.yaw = yaw;
        pane.view.pitch = pitch;
        pane.view.dist = dist;
        for (int k = 0; k < 3; k++) {
            pane.view.target[k] = tgt[k];
        }
    }
}

void ImportTab::frame(Context&)
{
    mouse.step();
}

void ImportTab::toolbar(Context& ctx)
{
    bool busy = ctx.engine_busy(), dlg = ctx.dialog_open();

    ui::toolbar_cluster("glTF");
    if (ui::button("Choose glTF" TK_ELLIPSIS, 0, nullptr, "The glTF or glb file to import", !dlg)) {
        pick_gltf(ctx);
    }
    ui::toolbar_cluster("Import");
    if (ui::button("Import", 0, nullptr, gltf.empty() ? "Choose a glTF file first" : "Import the glTF onto the donor monster (a background job)",
                   !busy && !gltf.empty())) {
        run_import(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Save .dat" TK_ELLIPSIS, 0, nullptr, "Save the imported archive as a file", have_result() && !dlg)) {
        save_dat(ctx);
    }
    ImGui::SameLine();
    if (ui::button("Show in Model Viewer", 0, nullptr, "Show the imported archive in the Model Viewer in place of the disc's", have_result() && !busy)) {
        show_in_viewer(ctx);
    }
    ImGui::SameLine();
    if (ui::button("New monster", 0, nullptr, "Give the imported archive to a new monster with this donor (the New monsters tab), instead of replacing the donor",
                   have_result() && ctx.find_tab("monsters") != nullptr)) {
        to_new_monster(ctx);
    }
    ui::toolbar_right();
    int rec = have_result() ? result_donor : donor;
    PatchState ps = ctx.patch_state(this, "Model/MONSTER.MRG", rec);
    ui::PatchSlot slot = ps == PatchState::InPatch ? ui::PatchSlot::InPatch : ps == PatchState::OutOfDate ? ui::PatchSlot::Update : ui::PatchSlot::Add;
    std::string tip = have_result() ? "Put the imported archive in the Patch tab's list as MONSTER.MRG record " + std::to_string(result_donor)
                                    : std::string("Import a model first");
    if (ui::primary_slot(slot, tip.c_str(), have_result())) {
        add_to_patch(ctx);
    }
}

void ImportTab::status(Context& ctx, std::vector<std::string>& parts)
{
    int e = ctx.has_disc() ? donor_index(ctx) : -1;
    if (e >= 0) {
        parts.push_back(std::string("**") + ctx.disc().cat->e[e].label + "**");
    }
    if (!gltf.empty()) {
        parts.push_back("`" + file_name_of(gltf) + "`");
    }
    if (have_result()) {
        parts.push_back(ui::human_size(result->bytes.size()) + " imported");
    }
}

void ImportTab::draw_side(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    bool busy = ctx.engine_busy(), dlg = ctx.dialog_open();
    float sp = ui::px(4);

    if (ui::begin_frame("glTF model")) {
        if (gltf.empty()) {
            ui::text_dim("None chosen");
        } else {
            ImGui::PushFont(ui::font(ui::Font::Mono));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(gltf.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
        if (ui::button("Choose glTF" TK_ELLIPSIS, 0, nullptr, "The glTF or glb file to import", !dlg)) {
            pick_gltf(ctx);
        }
        ui::rich("Export the donor from the Model Viewer, edit it in Blender and keep the bones `joint_N` (IMPORT.md).", 0, ui::Font::Caption, p.dim);
    }
    ui::end_frame();
    ImGui::Dummy(ImVec2(1, sp));

    if (ui::begin_frame("Options")) {
        if (ui::begin_props("##opt", 64)) {
            static const char* const names[] = { "Automatic: CMPR, RGB5A3 with alpha", "CMPR", "RGB5A3", "RGBA8" };
            static const char* const shown[] = { "Automatic", "CMPR", "RGB5A3", "RGBA8" };
            int cur = tex_format == 14 ? 1 : tex_format == 5 ? 2 : tex_format == 6 ? 3 : 0;
            ui::prop_label("Textures");
            if (ui::begin_combo("##texfmt", shown[cur], ImGui::GetContentRegionAvail().x)) {
                for (int i = 0; i < 4; i++) {
                    if (ImGui::Selectable(names[i], cur == i)) {
                        tex_format = i == 1 ? 14 : i == 2 ? 5 : i == 3 ? 6 : -1;
                    }
                }
                ImGui::EndCombo();
            }
            ui::prop_label("");
            ui::checkbox("Keep material animations", &keep_matanim, "Keep the material animations of replaced meshes");
            ui::end_props();
        }
        ui::set_next_button_width(ImGui::GetContentRegionAvail().x);
        if (ui::button("Import", 0, nullptr, gltf.empty() ? "Choose a glTF file first" : "Import the glTF onto the donor monster (a background job)",
                       !busy && !gltf.empty())) {
            run_import(ctx);
        }
    }
    ui::end_frame();
    ImGui::Dummy(ImVec2(1, sp));

    if (ui::begin_frame("Result")) {
        if (status_text.empty() && !result) {
            ui::empty_state("Nothing imported yet", "Choose a glTF file and a donor, then **Import**. The result shows here and in the view.");
        }
        if (!status_text.empty()) {
            if (status_error) {
                ui::icon(ui::Icon::Error, p.err);
                ImGui::SameLine(0, ui::px(5));
            }
            ui::rich(status_text, 0, ui::Font::Body, status_error ? p.err : p.text);
        }
        if (result && !result->loads.empty()) {
            ui::rich(result->loads, 0, ui::Font::Caption, p.dim);
        }
        if (result && result->rep.log[0] != '\0') {
            if (ui::link(show_messages ? "Hide the importer's messages" : "Show the importer's messages")) {
                show_messages = !show_messages;
            }
            if (show_messages) {
                ui::rich(result->rep.log, 0, ui::Font::Caption, p.dim);
            }
        }
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        ImGui::BeginDisabled(!have_result());
        if (ui::begin_props("##res", 64)) {
            ui::prop_label("Preview");
            static const char* const segs[2] = { "Original", "Imported" };
            int v = show_imported ? 1 : 0;
            if (ui::segmented("##preview", &v, segs, 2)) {
                show_imported = v == 1;
            }
            ui::end_props();
        }
        if (ui::button("Save .dat" TK_ELLIPSIS, 0, nullptr, "Save the imported archive as a file", have_result() && !dlg)) {
            save_dat(ctx);
        }
        ImGui::SameLine(0, ui::px(6));
        if (ui::button("Show in Model Viewer", 0, nullptr, "Show the imported archive in the Model Viewer in place of the disc's", have_result() && !busy)) {
            show_in_viewer(ctx);
        }
        ImGui::EndDisabled();
        if (viewer_override) {
            if (ui::button("Remove the viewer override", 0, nullptr, "The Model Viewer shows the disc's archive again", !busy)) {
                remove_override(ctx);
            }
        }
        if (have_result() && result_donor != donor) {
            ui::rich("The result was made on monster " + std::to_string(result_donor) + "; select it as the donor to preview it.", 0, ui::Font::Caption, p.dim);
        }
    }
    ui::end_frame();
    ImGui::Dummy(ImVec2(1, sp));

    if (pane.model != nullptr) {
        if (begin_fold("Animation", &fold_anim)) {
            pane.anim_ui();
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
        if (begin_fold("View", &fold_view)) {
            pane.view_ui();
        }
        end_fold();
    }
}

void ImportTab::draw_panel(Context& ctx)
{
    const MvCatalog* cat = ctx.disc().cat;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float split_w = std::round(ui::px(8)), gap = ui::px(12);
    float right_w = std::round(std::min(ui::px(340), std::max(ui::px(270), avail.x * 0.25f)));

    if (list_w <= 0) {
        list_w = (float)std::atof(ctx.setting("import_list_w", "0").c_str());
        if (list_w <= 0) {
            list_w = ui::px(300);
        }
    }
    float max_left = std::max(ui::px(200), avail.x - right_w - ui::px(280) - split_w - gap);
    list_w = std::round(std::clamp(list_w, ui::px(200), max_left));

    ImGui::BeginChild("##left", ImVec2(list_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        std::string f = donor_filter;
        std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        char sub[16];
        std::snprintf(sub, sizeof(sub), "%d", catalog_count(cat, 0, f));
        ui::FrameOpts fo;
        fo.sub = sub;
        fo.height = -1.0f;
        if (ui::begin_frame("Donor monster", fo)) {
            ui::input_filter("##donorfilter", "Filter: name or id", donor_filter, sizeof(donor_filter), ImGui::GetContentRegionAvail().x);
            ImGui::BeginDisabled(ctx.engine_busy());
            int sel = donor_index(ctx);
            int scroll = scroll_donor > 0 ? sel : -1;
            scroll_donor = std::max(0, scroll_donor - 1);
            int hit = catalog_list("##donors", cat, 0, f, sel, scroll, ImVec2(0, ImGui::GetContentRegionAvail().y - ui::px(2)));
            if (hit >= 0 && cat->e[hit].id != donor) {
                donor = cat->e[hit].id;
                preview_dirty = true;
            }
            ImGui::EndDisabled();
        }
        ui::end_frame();
    }
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = list_w;
    if (ui::splitter("##listsplit", &w, ui::px(200), max_left, avail.y)) {
        list_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("import_list_w", std::to_string((int)list_w));
    }
    ImGui::SameLine(0, ui::px(2));
    float top = std::round(ui::font(ui::Font::FrameTitle)->FontSize * 0.5f);
    ImVec2 c = ImGui::GetCursorScreenPos();
    float vw = std::max(ui::px(80), avail.x - list_w - split_w - ui::px(4) - gap - right_w);
    ImGui::SetCursorScreenPos(ImVec2(c.x, c.y + top));
    view_hole(ctx, "##view", ImVec2(vw, avail.y - top), hole);
    ImGui::SetCursorScreenPos(ImVec2(c.x + vw + gap, c.y));
    ImGui::BeginChild("##right", ImVec2(right_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_None);
    draw_side(ctx);
    ImGui::EndChild();
}

void ImportTab::draw_viewport_ui(Context& ctx)
{
    if (ctx.engine_busy()) {
        return;
    }
    float x, y, w, h;
    ctx.viewport_rect(x, y, w, h);
    const char* what = preview_shown == 1 ? "Imported archive" : preview_shown == 0 ? "Original, from the disc" : "";
    ImFont* f = ui::font(ui::Font::BodyBold);

    /* on the picture: light text with a shadow, readable on any background colour of the view, in both themes */
    ImVec2 at(std::round(x + ui::px(10)), std::round(y + ui::px(8)));
    ImGui::GetBackgroundDrawList()->AddText(f, f->FontSize, ImVec2(at.x + 1, at.y + 1), IM_COL32(0, 0, 0, 160), what);
    ImGui::GetBackgroundDrawList()->AddText(f, f->FontSize, at, IM_COL32(240, 240, 240, 255), what);
}

void ImportTab::render(Context& ctx, int x, int y, int w, int h)
{
    float vx, vy, vw, vh;

    refresh_preview(ctx);
    ctx.viewport_rect(vx, vy, vw, vh);
    pane.camera_input(vx, vy, vw, vh, hole.mouse());
    pane.tick(ImGui::GetIO().DeltaTime);
    pane.render(x, y, w, h);
}

bool ImportTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    if (verb == "gltf") {
        if (arg.empty()) {
            pick_gltf(ctx);
        } else {
            gltf = arg;
        }
    } else if (verb == "donor") {
        donor = (int)std::strtol(arg.c_str(), nullptr, 0);
        preview_dirty = true;
        scroll_donor = 3;
    } else if (verb == "texfmt") {
        tex_format = arg == "cmpr" ? 14 : arg == "rgb5a3" ? 5 : arg == "rgba8" ? 6 : -1;
    } else if (verb == "keepmatanim") {
        keep_matanim = arg != "0";
    } else if (verb == "run") {
        run_import(ctx);
    } else if (verb == "preview") {
        show_imported = arg != "original";
    } else if (verb == "expectpreview") { /* what the preview pane shows now: original / imported */
        int want = arg == "imported" ? 1 : 0;
        if (preview_shown != want || pane.model == nullptr) {
            ctx.test_fail("import preview shows " + std::to_string(preview_shown) + ", expected " + arg);
        } else {
            const MvModelInfo* in = mv_model_info(pane.model);
            ctx.log(Level::Info, "[test-ui] preview %s: %u bytes, %d PObjs, %d textures", arg.c_str(), in->raw_size, in->pobjs, in->textures);
        }
    } else if (verb == "viewdrag" || verb == "viewwheel") { /* as viewer.viewdrag / viewer.viewwheel */
        float x, y, w, h, dx = 0, dy = 0;
        int b = 0;
        ctx.viewport_rect(x, y, w, h);
        const MvView& v = pane.view;
        float c[6] = { v.yaw, v.pitch, v.dist, v.target[0], v.target[1], v.target[2] };
        std::memcpy(cam_mark, c, sizeof(c));
        ImVec2 mid(x + w * 0.5f, y + h * 0.5f);
        if (verb == "viewwheel") {
            mouse.wheel(mid, (float)std::atof(arg.c_str()));
        } else if (std::sscanf(arg.c_str(), "%f,%f,%d", &dx, &dy, &b) >= 2) {
            mouse.drag(mid, ImVec2(mid.x + dx, mid.y + dy), b);
        } else {
            return false;
        }
    } else if (verb == "expectview") {
        const MvView& v = pane.view;
        float c[6] = { v.yaw, v.pitch, v.dist, v.target[0], v.target[1], v.target[2] };
        bool changed = std::memcmp(c, cam_mark, sizeof(c)) != 0;
        if (changed != (arg != "same")) {
            ctx.test_fail("import.expectview:" + arg + " but the camera " + (changed ? "moved" : "did not move"));
        }
    } else if (verb == "save") {
        save_dat(ctx);
    } else if (verb == "addpatch") {
        add_to_patch(ctx);
    } else if (verb == "showviewer") {
        show_in_viewer(ctx);
    } else if (verb == "newmonster") {
        to_new_monster(ctx);
    } else if (verb == "unoverride") {
        remove_override(ctx);
    } else {
        return false;
    }
    return true;
}

} // namespace

TK_REGISTER_TAB(ImportTab, 20);

} // namespace tk

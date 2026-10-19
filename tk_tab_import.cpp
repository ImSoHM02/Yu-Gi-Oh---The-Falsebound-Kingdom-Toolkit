/*
 * The Falsebound Kingdom Toolkit: the Import tab. A glTF/glb (as the Model Viewer exports it, edited in Blender) onto a donor
 * monster's skeleton and animations (mv_import.c, IMPORT.md): pick the file and the donor, set the options, Import (an engine job;
 * the importer's messages and refusals are shown here), preview the original and the imported archive side by side in the
 * viewport, save the .dat, add it to the Patch tab's pending list, or show it in the Model Viewer through the --override path.
 */
#include "tk_tab.h"
#include "tk_modelpane.h"
#include "tk_options.h"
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

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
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
    std::string status;
    bool status_error = false;

    int donor_index(const Context& ctx) const { return find_entry(ctx.disc().cat, "monster:" + std::to_string(donor)); }
    void pick_gltf(Context& ctx);
    void run_import(Context& ctx);
    void save_dat(Context& ctx);
    bool add_to_patch(Context& ctx);
    void show_in_viewer(Context& ctx);
    void remove_override(Context& ctx);
    void refresh_preview(Context& ctx);
    void set_status(Context& ctx, Level lv, const std::string& s)
    {
        status = s;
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
    status = "Importing " + file_name_of(gltf) + " onto " + entry.label + " ...";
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
                    j.log(Level::Warn, "import: " + line);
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

void ImportTab::frame(Context&) {}

void ImportTab::toolbar(Context& ctx)
{
    bool busy = ctx.engine_busy();

    ImGui::BeginDisabled(ctx.dialog_open());
    if (ImGui::Button("glTF...")) {
        pick_gltf(ctx);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(busy || gltf.empty());
    if (ImGui::Button("Import")) {
        run_import(ctx);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!have_result() || ctx.dialog_open());
    if (ImGui::Button("Save .dat...")) {
        save_dat(ctx);
    }
    ImGui::SameLine();
    if (ImGui::Button("Add to patch")) {
        add_to_patch(ctx);
    }
    ImGui::EndDisabled();
}

void ImportTab::draw_panel(Context& ctx)
{
    const MvCatalog* cat = ctx.disc().cat;
    bool busy = ctx.engine_busy();

    ImGui::SeparatorText("glTF model");
    ImGui::TextWrapped("%s", gltf.empty() ? "(none chosen)" : gltf.c_str());
    ImGui::BeginDisabled(ctx.dialog_open());
    if (ImGui::Button("Choose glTF / glb...")) {
        pick_gltf(ctx);
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Export the donor from the Model Viewer, edit it in Blender, keep the bones joint_N (IMPORT.md).");

    ImGui::SeparatorText("Donor monster (its skeleton and animations)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##donorfilter", "search by name or id", donor_filter, sizeof(donor_filter));
    ImGui::BeginDisabled(busy);
    if (ImGui::BeginChild("##donors", ImVec2(0, 170), ImGuiChildFlags_Borders)) {
        std::string f = donor_filter;
        std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        for (int i = 0; i < cat->n; i++) {
            const MvEntry& e = cat->e[i];

            if (e.group != 0) {
                continue;
            }
            std::string l = e.label;
            std::transform(l.begin(), l.end(), l.begin(), ::tolower);
            if (!f.empty() && l.find(f) == std::string::npos) {
                continue;
            }
            if (ImGui::Selectable(e.label, e.id == donor) && e.id != donor) {
                donor = e.id;
                preview_dirty = true;
            }
            if (e.id == donor && ImGui::IsWindowAppearing()) {
                ImGui::SetScrollHereY();
            }
        }
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
    {
        int e = donor_index(ctx);
        ImGui::Text("Donor: %s", e >= 0 ? cat->e[e].label : "(none)");
    }

    ImGui::SeparatorText("Options");
    {
        const char* names[] = { "Automatic (CMPR, RGB5A3 with alpha)", "CMPR", "RGB5A3", "RGBA8" };
        int cur = tex_format == 14 ? 1 : tex_format == 5 ? 2 : tex_format == 6 ? 3 : 0;

        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##texfmt", &cur, names, 4)) {
            tex_format = cur == 1 ? 14 : cur == 2 ? 5 : cur == 3 ? 6 : -1;
        }
        ImGui::Checkbox("Keep the material animations of replaced meshes", &keep_matanim);
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(busy || gltf.empty());
    if (ImGui::Button("Import", ImVec2(-1, 0))) {
        run_import(ctx);
    }
    ImGui::EndDisabled();
    if (!status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, status_error ? ImVec4(1.0f, 0.45f, 0.4f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::PopStyleColor();
    }
    if (result) {
        if (!result->loads.empty()) {
            ImGui::TextDisabled("%s", result->loads.c_str());
        }
        if (result->rep.log[0] != '\0' && ImGui::TreeNode("Importer messages")) {
            ImGui::TextWrapped("%s", result->rep.log);
            ImGui::TreePop();
        }
    }

    ImGui::SeparatorText("Result");
    ImGui::BeginDisabled(!have_result());
    {
        int v = show_imported ? 1 : 0;

        ImGui::TextUnformatted("Preview:");
        ImGui::SameLine();
        if (ImGui::RadioButton("Original", v == 0)) {
            show_imported = false;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Imported", v == 1)) {
            show_imported = true;
        }
    }
    ImGui::BeginDisabled(ctx.dialog_open());
    if (ImGui::Button("Save .dat...")) {
        save_dat(ctx);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Add to patch")) {
        add_to_patch(ctx);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Show in Model Viewer")) {
        show_in_viewer(ctx);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (viewer_override) {
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Remove the viewer override")) {
            remove_override(ctx);
        }
        ImGui::EndDisabled();
    }
    if (have_result() && result_donor != donor) {
        ImGui::TextDisabled("The result was made on monster %d; select it as the donor to preview it.", result_donor);
    }

    if (pane.model != nullptr) {
        ImGui::SeparatorText("Animation");
        pane.anim_ui();
        if (ImGui::TreeNode("View")) {
            pane.view_ui();
            ImGui::TreePop();
        }
    }
}

void ImportTab::draw_viewport_ui(Context& ctx)
{
    if (ctx.engine_busy()) {
        return;
    }
    float x, y, w, h;
    ctx.viewport_rect(x, y, w, h);
    const char* what = preview_shown == 1 ? "Imported archive" : preview_shown == 0 ? "Original (from the disc)" : "";

    ImGui::GetForegroundDrawList()->AddText(ImVec2(x + 10, y + 8), IM_COL32(230, 230, 230, 255), what);
}

void ImportTab::render(Context& ctx, int x, int y, int w, int h)
{
    float vx, vy, vw, vh;

    refresh_preview(ctx);
    ctx.viewport_rect(vx, vy, vw, vh);
    pane.camera_input(vx, vy, vw, vh);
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
    } else if (verb == "save") {
        save_dat(ctx);
    } else if (verb == "addpatch") {
        add_to_patch(ctx);
    } else if (verb == "showviewer") {
        show_in_viewer(ctx);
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

/*
 * The Falsebound Kingdom Toolkit: the Patch tab (the disc patcher, fk_iso.h; fk_isotool is its command-line twin). Shows the open
 * disc (game id, SHA-1s, the file table), keeps the pending list of replacements (records from the Import tab, or any disc file or
 * archive record replaced by hand), and writes it as a patched copy of the image or an .fkp patch file (the mod-folder output is behind
 * FK_MOD_FOLDER_ENABLED, fk_iso.h: shown disabled for now); applies
 * .fkp files to the pending list or straight to an output; verifies a patched image against the open disc. Every write and check runs
 * as a background job with progress and cancel; the source image is only read.
 */
#include "tk_tab.h"
#include "tk_options.h"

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

namespace tk {
namespace {

using Report = std::vector<std::pair<Level, std::string>>;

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

std::string stem_of(const std::string& p)
{
    std::string n = file_name_of(p);
    size_t d = n.find_last_of('.');
    return d == std::string::npos ? n : n.substr(0, d);
}

std::string human_size(uint64_t n)
{
    char b[64];

    if (n >= 1000000000ull) {
        std::snprintf(b, sizeof(b), "%.2f GB", (double)n / 1e9);
    } else if (n >= 1000000ull) {
        std::snprintf(b, sizeof(b), "%.2f MB", (double)n / 1e6);
    } else if (n >= 10000ull) {
        std::snprintf(b, sizeof(b), "%.1f KB", (double)n / 1e3);
    } else {
        std::snprintf(b, sizeof(b), "%llu bytes", (unsigned long long)n);
    }
    return b;
}

bool same_path(const std::string& a, const std::string& b)
{
    std::string x = a, y = b;

    for (std::string* s : { &x, &y }) {
        for (char& c : *s) {
            c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
        }
    }
    return x == y || fk_same_file(a.c_str(), b.c_str());
}

/* A replacement list shared between a job and its done callback; freed with its data. */
std::shared_ptr<FkJob> make_fkjob()
{
    return std::shared_ptr<FkJob>(new FkJob{}, [](FkJob* j) {
        fk_job_clear(j);
        delete j;
    });
}

/* A job's own reader of the disc (fk_iso.h: one FkDisc per thread). */
struct OwnDisc {
    FkDisc d{};
    bool ok = false;
    OwnDisc(const std::string& path, Job& j) { ok = fk_disc_open(&d, path.c_str(), 1, j.fk_log()) != 0; }
    ~OwnDisc()
    {
        if (ok) {
            fk_disc_close(&d);
        }
    }
};

class PatchTab : public Tab {
public:
    const char* id() const override { return "patch"; }
    const char* title() const override { return "Patch"; }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void tools_menu(Context& ctx) override;
    void draw_panel(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;

private:
    char file_filter[64] = "";
    int sel_file = -1;      /* index into FkDisc::files */
    int sel_record = 0;
    char mod_name[96] = "";
    std::string report_title;
    Report report;
    bool report_ok = true;
    bool report_running = false;
    std::string last_iso_written;

    bool usable(Context& ctx, bool need_pending);
    void set_report(const std::string& title, bool ok, const Report& r)
    {
        report_title = title;
        report_ok = ok;
        report = r;
        report_running = false;
    }
    void start(Context& ctx, const std::string& title, std::function<bool(Job&, FkDisc&)> work, std::function<void(Context&, bool)> after = nullptr);

    void add_file(Context& ctx, const std::string& disc_path, int record);
    void extract(Context& ctx, const std::string& disc_path, int record);
    void write_iso(Context& ctx, const std::string& fkp = std::string());
    void write_iso_to(Context& ctx, const std::string& out, const std::string& fkp);
    void write_mod(Context& ctx, const std::string& fkp = std::string());
    void mod_folder_button(Context& ctx, const char* label, int fkp_target);
    void write_fkp(Context& ctx);
    void apply_fkp(Context& ctx, int target); /* 0 pending list, 1 patched ISO, 2 mod folder */
    void verify(Context& ctx, const std::string& path = std::string());
    std::string default_out_dir(Context& ctx) const
    {
        std::string d = ctx.setting("patch_out_dir");
        return d.empty() ? folder_of(ctx.disc().path) : d;
    }
    std::string mod_label() const { return mod_name[0] != '\0' ? std::string(mod_name) : std::string("imported model"); }
};

void PatchTab::on_disc_opened(Context& ctx)
{
    sel_file = -1;
    sel_record = 0;
    if (mod_name[0] == '\0') {
        std::snprintf(mod_name, sizeof(mod_name), "%s", ctx.setting("patch_mod_name", "My mod").c_str());
    }
}

void PatchTab::on_disc_closing(Context&)
{
    sel_file = -1;
    report.clear();
    report_title.clear();
    last_iso_written.clear();
}

bool PatchTab::usable(Context& ctx, bool need_pending)
{
    if (ctx.disc().iso == nullptr) {
        ctx.log(Level::Error, "patching needs a plain disc image (.iso/.gcm); this one is compressed");
        return false;
    }
    if (need_pending && ctx.pending().n == 0) {
        ctx.log(Level::Error, "the pending list is empty: add replacements first (Import tab, or Replace file / record here)");
        return false;
    }
    return true;
}

/* Runs `work` on a job with its own reader of the disc; the report goes to the tab. */
void PatchTab::start(Context& ctx, const std::string& title, std::function<bool(Job&, FkDisc&)> work, std::function<void(Context&, bool)> after)
{
    JobSpec s;
    std::string path = ctx.disc().path;

    s.title = title;
    s.work = [path, work](Job& j) {
        OwnDisc d(path, j);

        if (!d.ok) {
            return false;
        }
        return work(j, d.d);
    };
    s.done = [this, title, after](Context& c, bool ok, bool cancelled, const Report& r) {
        set_report(title + (ok ? ": done" : cancelled ? ": cancelled" : ": FAILED"), ok, r);
        c.log(ok ? Level::Info : cancelled ? Level::Warn : Level::Error, "%s: %s", title.c_str(), ok ? "done" : cancelled ? "cancelled" : "failed");
        if (after) {
            after(c, ok);
        }
    };
    report_title = title + " ...";
    report.clear();
    report_running = true;
    ctx.start_job(std::move(s));
}

void PatchTab::add_file(Context& ctx, const std::string& disc_path, int record)
{
    if (!usable(ctx, false)) {
        return;
    }
    std::string title = record >= 0 ? "Replacement for " + disc_path + " record " + std::to_string(record) : "Replacement for " + disc_path;
    std::vector<FileFilter> filt;

    if (record >= 0) {
        std::string ext = fk_record_ext(disc_path.c_str());
        filt.push_back({ "Record (*." + ext + ")", ext });
    }
    filt.push_back({ "All files", "*" });
    ctx.open_file_dialog("patch_repl_file", title.c_str(), filt, ctx.setting("patch_in_dir"), [this, disc_path, record](Context& c, const std::string& local) {
        c.set_setting("patch_in_dir", folder_of(local));
        /* reading the file (a movie can be tens of MB) is a job; the bytes join the pending list on the main thread */
        JobSpec s;
        auto data = std::make_shared<std::vector<uint8_t>>();

        s.title = "Reading " + file_name_of(local);
        s.work = [local, data](Job& j) {
            size_t n = 0;
            uint8_t* b = fk_read_local(local.c_str(), &n);

            if (b == nullptr) {
                j.log(Level::Error, "cannot read " + local);
                return false;
            }
            data->assign(b, b + n);
            free(b);
            return true;
        };
        s.done = [disc_path, record, local, data](Context& c2, bool ok, bool, const Report&) {
            if (ok) {
                if (record >= 0 && std::string(fk_record_ext(disc_path.c_str())) == "dat" &&
                    (data->size() < 4 || ((uint32_t)(*data)[0] << 24 | (uint32_t)(*data)[1] << 16 | (uint32_t)(*data)[2] << 8 | (*data)[3]) != data->size())) {
                    c2.log(Level::Warn, "%s is not an archive whose first word is its size (%zu bytes)", local.c_str(), data->size());
                }
                c2.add_pending(disc_path, record, data->data(), data->size(), local);
            }
        };
        c.start_job(std::move(s));
    });
}

void PatchTab::extract(Context& ctx, const std::string& disc_path, int record)
{
    if (!usable(ctx, false)) {
        return;
    }
    std::string name = record >= 0 ? stem_of(disc_path) + "_" + std::to_string(record) + "." + fk_record_ext(disc_path.c_str()) : file_name_of(disc_path);
    std::string dir = ctx.setting("patch_extract_dir");

    ctx.save_file_dialog("patch_extract", "Save the original", { { "All files", "*" } }, dir.empty() ? name : dir + "/" + name,
                         [this, disc_path, record](Context& c, const std::string& out) {
                             c.set_setting("patch_extract_dir", folder_of(out));
                             start(c, "Saving the original " + file_name_of(disc_path), [disc_path, record, out](Job& j, FkDisc& d) {
                                 size_t n = 0;
                                 uint8_t* b = fk_disc_original(&d, disc_path.c_str(), record, &n);

                                 if (b == nullptr) {
                                     j.log(Level::Error, "cannot read " + disc_path);
                                     return false;
                                 }
                                 std::ofstream f(std::filesystem::path(std::u8string(out.begin(), out.end())), std::ios::binary | std::ios::trunc);
                                 bool ok = f && f.write((const char*)b, (std::streamsize)n) && f.flush();
                                 free(b);
                                 j.log(ok ? Level::Info : Level::Error, (ok ? "wrote " : "cannot write ") + out + " (" + std::to_string(n) + " bytes)");
                                 return ok;
                             });
                         });
}

void PatchTab::write_iso_to(Context& ctx, const std::string& out, const std::string& fkp)
{
    const Disc& disc = ctx.disc();

    if (same_path(out, disc.path)) {
        ctx.log(Level::Error, "refused: the patched image must be a new file, never the disc image itself (%s)", out.c_str());
        set_report("Patched image: refused", false, { { Level::Error, "The output is the disc image itself. Choose a new file name." } });
        return;
    }
    int64_t avail = fk_free_space(out.c_str());
    if (avail >= 0 && (uint64_t)avail < disc.size + (64u << 20)) {
        std::string m = "Not enough free space on the output drive: " + human_size((uint64_t)avail) + " free, the image needs " + human_size(disc.size) + ".";
        ctx.log(Level::Error, "%s", m.c_str());
        set_report("Patched image: refused", false, { { Level::Error, m } });
        return;
    }
    ctx.set_setting("patch_out_dir", folder_of(out));
    auto job = make_fkjob();
    if (fkp.empty()) {
        fk_job_copy(job.get(), &ctx.pending());
    }
    std::string disc_path = disc.path;
    start(
        ctx, "Writing patched image " + file_name_of(out),
        [job, fkp, out, disc_path](Job& j, FkDisc& d) {
            if (!fkp.empty() && !fk_load_patch(&d, job.get(), fkp.c_str(), j.fk_log())) {
                return false;
            }
            bool ok = fk_write_patched(&d, job.get(), disc_path.c_str(), out.c_str(), j.fk_progress(), j.fk_log()) != 0;
            fk_job_clear(job.get());
            return ok;
        },
        [this, out](Context&, bool ok) {
            if (ok) {
                last_iso_written = out;
            }
        });
}

void PatchTab::write_iso(Context& ctx, const std::string& fkp)
{
    if (!usable(ctx, fkp.empty())) {
        return;
    }
    std::string start_path = default_out_dir(ctx) + "/" + stem_of(ctx.disc().path) + "_patched.iso";

    ctx.save_file_dialog("patch_out_iso", "Write the patched image (a new file)", { { "GameCube disc image (*.iso)", "iso" } }, start_path,
                         [this, fkp](Context& c, const std::string& out) { write_iso_to(c, out, fkp); });
}

/* A mod-folder button: disabled with "Not available yet" while FK_MOD_FOLDER_ENABLED is 0 (fk_iso.h). fkp_target 2 = apply an .fkp to a
 * mod folder, otherwise the pending list. */
void PatchTab::mod_folder_button(Context& ctx, const char* label, int fkp_target)
{
    ImGui::BeginDisabled(!FK_MOD_FOLDER_ENABLED);
    if (ImGui::Button(label)) {
        if (fkp_target == 2) {
            apply_fkp(ctx, 2);
        } else {
            write_mod(ctx);
        }
    }
    ImGui::EndDisabled();
    if (!FK_MOD_FOLDER_ENABLED && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Not available yet");
    }
}

void PatchTab::write_mod(Context& ctx, const std::string& fkp)
{
    if (!FK_MOD_FOLDER_ENABLED) {
        ctx.log(Level::Warn, "Mod folder: not available yet");
        return;
    }
    if (!usable(ctx, fkp.empty())) {
        return;
    }
    ctx.set_setting("patch_mod_name", mod_name);
    ctx.folder_dialog("patch_mod_dir", "Mod folder", ctx.setting("patch_mod_dir"), [this, fkp](Context& c, const std::string& dir) {
        auto job = make_fkjob();
        std::string name = mod_label();

        c.set_setting("patch_mod_dir", folder_of(dir));
        if (fkp.empty()) {
            fk_job_copy(job.get(), &c.pending());
        }
        start(c, "Writing mod folder " + file_name_of(dir), [job, fkp, dir, name](Job& j, FkDisc& d) {
            if (!fkp.empty() && !fk_load_patch(&d, job.get(), fkp.c_str(), j.fk_log())) {
                return false;
            }
            bool ok = fk_write_mod(job.get(), dir.c_str(), name.c_str(), j.fk_log()) != 0;
            fk_job_clear(job.get());
            return ok;
        });
    });
}

void PatchTab::write_fkp(Context& ctx)
{
    if (!usable(ctx, true)) {
        return;
    }
    std::string name = mod_name[0] != '\0' ? std::string(mod_name) : std::string("mymod");
    for (char& c : name) {
        if (std::strchr("\\/:*?\"<>|", c) != nullptr) {
            c = '_';
        }
    }
    ctx.set_setting("patch_mod_name", mod_name);
    ctx.save_file_dialog("patch_fkp_save", "Write the .fkp patch file", { { "Falsebound Kingdom patch (*.fkp)", "fkp" } }, default_out_dir(ctx) + "/" + name + ".fkp",
                         [this](Context& c, const std::string& out) {
                             auto job = make_fkjob();
                             std::string nm = mod_label();

                             fk_job_copy(job.get(), &c.pending());
                             c.set_setting("patch_out_dir", folder_of(out));
                             start(c, "Writing patch file " + file_name_of(out), [job, out, nm](Job& j, FkDisc& d) {
                                 bool ok = fk_make_patch(&d, job.get(), out.c_str(), nm.c_str(), j.fk_progress(), j.fk_log()) != 0;
                                 fk_job_clear(job.get());
                                 return ok;
                             });
                         });
}

void PatchTab::apply_fkp(Context& ctx, int target)
{
    if (target == 2 && !FK_MOD_FOLDER_ENABLED) {
        ctx.log(Level::Warn, "Mod folder: not available yet");
        return;
    }
    if (!usable(ctx, false)) {
        return;
    }
    ctx.open_file_dialog("patch_fkp_open", "Apply an .fkp patch file", { { "Falsebound Kingdom patch (*.fkp)", "fkp" }, { "All files", "*" } },
                         ctx.setting("patch_fkp_dir"), [this, target](Context& c, const std::string& fkp) {
                             c.set_setting("patch_fkp_dir", folder_of(fkp));
                             if (target == 1) {
                                 write_iso(c, fkp);
                                 return;
                             }
                             if (target == 2) {
                                 write_mod(c, fkp);
                                 return;
                             }
                             /* to the pending list: rebuilt by a job, merged on the main thread */
                             auto job = make_fkjob();
                             start(
                                 c, "Applying " + file_name_of(fkp),
                                 [job, fkp](Job& j, FkDisc& d) { return fk_load_patch(&d, job.get(), fkp.c_str(), j.fk_log()) != 0; },
                                 [job](Context& c2, bool ok) {
                                     if (ok) {
                                         for (int i = 0; i < job->n; i++) {
                                             c2.add_pending(job->r[i].path, job->r[i].record, job->r[i].data, job->r[i].size, job->r[i].source);
                                         }
                                     }
                                     fk_job_clear(job.get());
                                 });
                         });
}

void PatchTab::verify(Context& ctx, const std::string& path)
{
    if (!usable(ctx, false)) {
        return;
    }
    auto run = [this](Context& c, const std::string& patched) {
        if (same_path(patched, c.disc().path)) {
            c.log(Level::Warn, "verifying the disc against itself");
        }
        start(c, "Verifying " + file_name_of(patched), [patched](Job& j, FkDisc& d) {
            FkDisc p{};
            int changed = 0;

            if (!fk_disc_open(&p, patched.c_str(), 2, j.fk_log())) {
                return false;
            }
            bool ok = fk_verify(&d, &p, &changed, j.fk_progress(), j.fk_log()) != 0;
            fk_disc_close(&p);
            return ok;
        });
    };
    if (!path.empty()) {
        run(ctx, path);
        return;
    }
    ctx.open_file_dialog("patch_verify_iso", "Patched image to verify against the open disc", { { "GameCube disc image (*.iso, *.gcm)", "iso;gcm" } },
                         default_out_dir(ctx), [run](Context& c, const std::string& p) { run(c, p); });
}

void PatchTab::toolbar(Context& ctx)
{
    bool plain = ctx.disc().iso != nullptr, any = ctx.pending().n > 0, dlg = ctx.dialog_open();

    ImGui::BeginDisabled(!plain || dlg || !any);
    if (ImGui::Button("Write ISO...")) {
        write_iso(ctx);
    }
    ImGui::SameLine();
    mod_folder_button(ctx, "Write mod folder...", -1);
    ImGui::SameLine();
    if (ImGui::Button("Write .fkp...")) {
        write_fkp(ctx);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!plain || dlg);
    if (ImGui::Button("Apply .fkp...")) {
        apply_fkp(ctx, 0);
    }
    ImGui::SameLine();
    if (ImGui::Button("Verify...")) {
        verify(ctx);
    }
    ImGui::EndDisabled();
}

void PatchTab::tools_menu(Context& ctx)
{
    bool plain = ctx.disc().iso != nullptr, any = ctx.pending().n > 0;

    if (ImGui::MenuItem("Apply .fkp to a new patched image...", nullptr, false, plain)) {
        apply_fkp(ctx, 1);
    }
    if (ImGui::MenuItem("Apply .fkp to a mod folder...", nullptr, false, plain && FK_MOD_FOLDER_ENABLED)) {
        apply_fkp(ctx, 2);
    }
    if (!FK_MOD_FOLDER_ENABLED && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Not available yet");
    }
    if (ImGui::MenuItem("Clear the pending list", nullptr, false, any)) {
        fk_job_clear(&ctx.pending());
        ctx.pending_changed();
    }
    ImGui::Separator();
}

void PatchTab::draw_panel(Context& ctx)
{
    const Disc& disc = ctx.disc();
    const FkDisc* iso = disc.iso;
    bool dlg = ctx.dialog_open();
    float avail_w = ImGui::GetContentRegionAvail().x;
    float left_w = std::max(380.0f, avail_w * 0.45f);

    /* ---- left: the disc ---- */
    ImGui::BeginChild("##disc", ImVec2(left_w, 0), ImGuiChildFlags_None);
    ImGui::SeparatorText("Disc");
    ImGui::Text("%s", disc.name.c_str());
    ImGui::TextDisabled("%s", disc.path.c_str());
    ImGui::Text("Game id %s, %s", disc.game_id.c_str(), disc.retail ? "retail main.dol" : "NOT the retail main.dol");
    ImGui::Text("main.dol SHA-1 %s", disc.dol_sha1.c_str());
    if (!disc.image_sha1.empty()) {
        ImGui::Text("Image SHA-1 %s", disc.image_sha1.c_str());
    } else {
        ImGui::TextDisabled("Image SHA-1: computing in the background...");
    }
    if (iso == nullptr) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1), "Not a plain image (compressed?): patching needs a plain .iso/.gcm.");
        ImGui::EndChild();
        return;
    }
    ImGui::Text("%s, %d files, FST at 0x%X (%u bytes)", human_size(iso->size).c_str(), iso->n_files, iso->fst_off, iso->fst_size);

    ImGui::SeparatorText("Files");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ff", "filter (path)", file_filter, sizeof(file_filter));
    float list_h = std::max(150.0f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 4.5f);
    if (ImGui::BeginTable("##files", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_Resizable,
                          ImVec2(0, list_h))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 90);
        ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, 80);
        ImGui::TableHeadersRow();
        std::string f = file_filter;
        std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        for (int i = 0; i < iso->n_files; i++) {
            const FkDiscFile& df = iso->files[i];

            if (!f.empty()) {
                std::string l = df.path;
                std::transform(l.begin(), l.end(), l.begin(), ::tolower);
                if (l.find(f) == std::string::npos) {
                    continue;
                }
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(df.path, sel_file == i, ImGuiSelectableFlags_SpanAllColumns)) {
                sel_file = i;
                sel_record = 0;
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(human_size(df.size).c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%08X", df.off);
        }
        ImGui::EndTable();
    }
    if (sel_file >= 0 && sel_file < iso->n_files) {
        const FkDiscFile& df = iso->files[sel_file];
        uint32_t st = fk_record_stride(df.path);

        ImGui::Text("%s", df.path);
        ImGui::BeginDisabled(dlg);
        if (ImGui::Button("Replace file...")) {
            add_file(ctx, df.path, -1);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save original...")) {
            extract(ctx, df.path, -1);
        }
        if (st != 0) {
            int nrec = (int)(df.size / st);

            ImGui::SetNextItemWidth(120);
            ImGui::InputInt("##rec", &sel_record);
            sel_record = std::max(0, std::min(nrec - 1, sel_record));
            ImGui::SameLine();
            if (ImGui::Button("Replace record...")) {
                add_file(ctx, df.path, sel_record);
            }
            ImGui::SameLine();
            if (ImGui::Button("Save record...")) {
                extract(ctx, df.path, sel_record);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%d records of 0x%X", nrec, st);
        }
        ImGui::EndDisabled();
    } else {
        ImGui::TextDisabled("Select a file to replace it (or one record of MONSTER.MRG, PICTURE.MRG...).");
    }
    ImGui::EndChild();

    ImGui::SameLine();
    /* ---- right: pending list, outputs, report ---- */
    ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_None);
    ImGui::PushTextWrapPos(0.0f);
    FkJob& pj = ctx.pending();
    ImGui::SeparatorText("Pending replacements");
    if (pj.n == 0) {
        ImGui::TextDisabled("Nothing yet. Add records from the Import tab (\"Add to patch\"), replace files on the left, or apply an .fkp.");
    } else if (ImGui::BeginTable("##pending", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY,
                                 ImVec2(0, std::min(220.0f, ImGui::GetFrameHeightWithSpacing() * (float)(pj.n + 1) + 8)))) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 22);
        ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 80);
        ImGui::TableSetupColumn("From", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 96);
        ImGui::TableHeadersRow();
        int act = -1, act_i = -1;
        for (int i = 0; i < pj.n; i++) {
            const FkRepl& r = pj.r[i];

            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", i + 1);
            ImGui::TableNextColumn();
            if (r.record >= 0) {
                ImGui::Text("%s : %d", r.path, r.record);
            } else {
                ImGui::TextUnformatted(r.path);
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(human_size(r.size).c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", file_name_of(r.source).c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", r.source);
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("^") && i > 0) {
                act = 0;
                act_i = i;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("v") && i + 1 < pj.n) {
                act = 1;
                act_i = i;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                act = 2;
                act_i = i;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (act == 0) {
            fk_job_move(&pj, act_i, act_i - 1);
        } else if (act == 1) {
            fk_job_move(&pj, act_i, act_i + 1);
        } else if (act == 2) {
            ctx.log(Level::Info, "removed %s%s from the pending list", pj.r[act_i].path,
                    pj.r[act_i].record >= 0 ? (" record " + std::to_string(pj.r[act_i].record)).c_str() : "");
            fk_job_remove(&pj, act_i);
        }
        if (act >= 0) {
            ctx.pending_changed();
        }
    }
    if (pj.n > 0 && ImGui::SmallButton("Clear the list")) {
        fk_job_clear(&pj);
        ctx.pending_changed();
    }
    ImGui::TextDisabled("A later replacement of the same file or record replaces the earlier one; order only matters for files moved to the free area.");

    ImGui::SeparatorText("Outputs");
    ImGui::SetNextItemWidth(260);
    if (ImGui::InputText("mod name", mod_name, sizeof(mod_name))) {
        ctx.set_setting("patch_mod_name", mod_name);
    }
    ImGui::BeginDisabled(dlg || pj.n == 0);
    if (ImGui::Button("Patched ISO...")) {
        write_iso(ctx);
    }
    ImGui::SameLine();
    mod_folder_button(ctx, "Mod folder...", -1);
    ImGui::SameLine();
    if (ImGui::Button(".fkp patch file...")) {
        write_fkp(ctx);
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("The patched ISO is a new file (never the open image) of about %s; keep it private.", human_size(iso->size).c_str());

    ImGui::SeparatorText(".fkp patch files and checks");
    ImGui::BeginDisabled(dlg);
    if (ImGui::Button("Apply .fkp to the list...")) {
        apply_fkp(ctx, 0);
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply .fkp to a new ISO...")) {
        apply_fkp(ctx, 1);
    }
    ImGui::SameLine();
    mod_folder_button(ctx, "... to a mod folder...", 2);
    if (ImGui::Button("Verify a patched image...")) {
        verify(ctx);
    }
    if (!last_iso_written.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Verify the image just written")) {
            verify(ctx, last_iso_written);
        }
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Report");
    if (!report_title.empty()) {
        ImVec4 col = report_running ? ImVec4(0.8f, 0.8f, 0.8f, 1) : report_ok ? ImVec4(0.5f, 0.9f, 0.5f, 1) : ImVec4(1.0f, 0.45f, 0.4f, 1);
        ImGui::TextColored(col, "%s", report_title.c_str());
    }
    if (ImGui::BeginChild("##report", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        for (auto& l : report) {
            ImVec4 col = l.first == Level::Error ? ImVec4(1.0f, 0.45f, 0.4f, 1) : l.first == Level::Warn ? ImVec4(1.0f, 0.8f, 0.3f, 1) : ImVec4(0.85f, 0.85f, 0.85f, 1);
            ImGui::TextColored(col, "%s", l.second.c_str());
        }
    }
    ImGui::EndChild();
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

bool PatchTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    if (verb == "addfile") { /* patch.addfile:<disc path> (answer: TK_TEST_PICK_PATCH_REPL_FILE) */
        add_file(ctx, arg, -1);
    } else if (verb == "addrecord") { /* patch.addrecord:<disc path>:<index> */
        size_t c = arg.rfind(':');
        if (c == std::string::npos) {
            return false;
        }
        add_file(ctx, arg.substr(0, c), std::atoi(arg.c_str() + c + 1));
    } else if (verb == "extract") { /* patch.extract:<disc path>[:<index>] */
        size_t c = arg.rfind(':');
        if (c != std::string::npos && std::isdigit((unsigned char)arg[c + 1])) {
            extract(ctx, arg.substr(0, c), std::atoi(arg.c_str() + c + 1));
        } else {
            extract(ctx, arg, -1);
        }
    } else if (verb == "remove") {
        fk_job_remove(&ctx.pending(), std::atoi(arg.c_str()));
        ctx.pending_changed();
    } else if (verb == "up" || verb == "down") {
        int i = std::atoi(arg.c_str());
        fk_job_move(&ctx.pending(), i, verb == "up" ? i - 1 : i + 1);
        ctx.pending_changed();
    } else if (verb == "clear") {
        fk_job_clear(&ctx.pending());
        ctx.pending_changed();
    } else if (verb == "expectpending") { /* patch.expectpending:<count> */
        if (ctx.pending().n != std::atoi(arg.c_str())) {
            ctx.test_fail("pending list has " + std::to_string(ctx.pending().n) + " entries, expected " + arg);
        } else {
            for (int i = 0; i < ctx.pending().n; i++) {
                ctx.log(Level::Info, "[test-ui] pending %d: %s record %d, %zu bytes, from %s", i, ctx.pending().r[i].path, ctx.pending().r[i].record,
                        ctx.pending().r[i].size, ctx.pending().r[i].source);
            }
        }
    } else if (verb == "name") {
        std::snprintf(mod_name, sizeof(mod_name), "%s", arg.c_str());
    } else if (verb == "writeiso") {
        write_iso(ctx);
    } else if (verb == "writemod") {
        write_mod(ctx);
    } else if (verb == "writefkp") {
        write_fkp(ctx);
    } else if (verb == "applyfkp") { /* to the list */
        apply_fkp(ctx, 0);
    } else if (verb == "applyfkpiso") {
        apply_fkp(ctx, 1);
    } else if (verb == "applyfkpmod") {
        apply_fkp(ctx, 2);
    } else if (verb == "verify") {
        verify(ctx, arg);
    } else if (verb == "verifylast") {
        if (last_iso_written.empty()) {
            return false;
        }
        verify(ctx, last_iso_written);
    } else if (verb == "expectok") { /* the last job of this tab succeeded (1) or failed (0) */
        bool want = arg != "0";
        if (report_ok != want || report_running) {
            ctx.test_fail("patch report \"" + report_title + "\" is " + (report_ok ? "ok" : "failed") + ", expected " + (want ? "ok" : "failed"));
        }
    } else {
        return false;
    }
    return true;
}

} // namespace

TK_REGISTER_TAB(PatchTab, 30);

} // namespace tk

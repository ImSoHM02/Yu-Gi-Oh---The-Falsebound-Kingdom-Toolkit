/*
 * The Falsebound Kingdom Toolkit: the Patch tab (the disc patcher, fk_iso.h; fk_isotool is its command-line twin). Shows the open
 * disc (game id, SHA-1s, the file table), keeps the pending list of replacements (built by the other tabs' "Add to patch", or any disc
 * file or archive record replaced by hand), and writes it as a patched copy of the image, an .fkp patch file or a mod folder (fk_mod.h:
 * files and records under files/, main.dol's table, text and cut-scene edits under data/); applies .fkp files to the pending list or
 * straight to an output;
 * verifies a patched image against the open disc. Entries built from a tab whose content changed since are out of date ("Update all"
 * rebuilds them through the tabs, tk_tab.h "patch freshness"); entries a later one replaced stay listed, struck through. Every write and
 * check runs as a background job with progress and cancel; the source image is only read. Layout: the Patch board of the design
 * (tk_ui.h).
 */
#include "tk_tab.h"
#include "tk_options.h"
#include "tk_ui.h"

#include "isotool/fk_mod.h"
#include "monsters/newmon.h"
#include "mv_texenc.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace tk {
namespace {

/* The card pictures (Texture/PICTURE.MRG): a record can also be replaced from a PNG, converted to the game's picture format. */
bool is_picture_archive(const std::string& p)
{
    std::string l = p;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return l == "texture/picture.mrg";
}

/* The list holds an entry only a mod folder can carry (a new map stage): the .fkp and the patched image refuse the whole list. */
bool has_modonly(const FkJob& j)
{
    for (int i = 0; i < j.n; i++) {
        if (fk_is_modonly(j.r[i].path)) {
            return true;
        }
    }
    return false;
}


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
    return ui::human_size(n);
}

std::string clock_text(long long t)
{
    if (t <= 0) {
        return "";
    }
    std::time_t tt = (std::time_t)t;
    std::tm a{};
#ifdef _WIN32
    localtime_s(&a, &tt);
#else
    localtime_r(&tt, &a);
#endif
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d", a.tm_hour, a.tm_min);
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

bool is_dol(const std::string& path)
{
    std::string l = path;
    for (char& c : l) {
        c = (char)std::tolower((unsigned char)c);
    }
    return l == "&&systemdata/main.dol" || l == "main.dol";
}

/* Markup for a report line: decimal numbers of 3+ digits get thousands separators and go in the code face. */
std::string mono_numbers(const std::string& s)
{
    std::string o;
    size_t i = 0;

    while (i < s.size()) {
        bool start = std::isdigit((unsigned char)s[i]) && (i == 0 || (!std::isalnum((unsigned char)s[i - 1]) && s[i - 1] != '.' && s[i - 1] != '_'));
        if (start) {
            size_t j = i;
            while (j < s.size() && std::isdigit((unsigned char)s[j])) {
                j++;
            }
            bool word = j < s.size() && (std::isalpha((unsigned char)s[j]) || s[j] == '_');
            if (!word && j - i >= 3) {
                o += "`" + ui::thousands(std::strtoull(s.substr(i, j - i).c_str(), nullptr, 10)) + "`";
                i = j;
                continue;
            }
            o.append(s, i, j - i);
            i = j;
            continue;
        }
        if (s[i] == '`' || s[i] == '*' || s[i] == '~') {
            o += ' ';
        } else {
            o += s[i];
        }
        i++;
    }
    return o;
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
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;
    bool navigate(Context& ctx, const std::string& target) override;

private:
    char file_filter[64] = "";
    int folder = 0;          /* 0 = all folders, else 1 + index into folders */
    std::vector<std::string> folders;
    int sel_file = -1;       /* index into FkDisc::files; n_files = main.dol */
    int sel_record = 0;
    int sel_pending = -1;    /* >= 0 an entry; <= -2 a superseded one, -(k + 2) */
    char mod_name[96] = "";
    std::string report_title;
    Report report;
    bool report_ok = true;
    bool report_running = false;
    long long report_time = 0;
    std::string last_iso_written;
    /* the .fkp estimate, per pending list */
    unsigned est_gen = ~0u;
    int est_n = -1;
    uint64_t est_bytes = 0;
    bool est_exact = true;
    /* last frame's heights of the right column's lower frames (the pending list fills what is left) */
    float outputs_h = 260, report_h = 160;

    bool usable(Context& ctx, bool need_pending);
    void set_report(const std::string& title, bool ok, const Report& r)
    {
        report_title = title;
        report_ok = ok;
        report = r;
        report_running = false;
        report_time = (long long)std::time(nullptr);
    }
    void start(Context& ctx, const std::string& title, std::function<bool(Job&, FkDisc&)> work, std::function<void(Context&, bool)> after = nullptr);

    void add_file(Context& ctx, const std::string& disc_path, int record);
    void extract(Context& ctx, const std::string& disc_path, int record);
    void write_iso(Context& ctx, const std::string& fkp = std::string());
    void write_iso_to(Context& ctx, const std::string& out, const std::string& fkp);
    void write_mod(Context& ctx, const std::string& fkp = std::string());
    void write_fkp(Context& ctx);
    bool refuse_new_missions(Context& ctx, const char* what);
    void apply_fkp(Context& ctx, int target); /* 0 pending list, 1 patched ISO, 2 mod folder */
    void apply_fkp_file(Context& ctx, const std::string& fkp, int target);
    void verify(Context& ctx, const std::string& path = std::string());
    void remove_selected(Context& ctx);
    void move_selected(Context& ctx, int dir);
    std::string default_out_dir(Context& ctx) const
    {
        std::string d = ctx.setting("patch_out_dir");
        return d.empty() ? folder_of(ctx.disc().path) : d;
    }
    /* The pending entries as they went into the last output written (path -> a hash of the bytes): link_values("written") tells a
     * tab whether its edits are kept in a written file (no "lost when the disc closed" warning for those). */
    std::map<std::string, uint64_t> written;
    static uint64_t bytes_hash(const uint8_t* p, size_t n)
    {
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < n; i++) {
            h = (h ^ p[i]) * 1099511628211ull;
        }
        return h;
    }
    void note_written(Context& ctx)
    {
        for (int i = 0; i < ctx.pending().n; i++) {
            const FkRepl& r = ctx.pending().r[i];
            written[std::string(r.path) + "#" + std::to_string(r.record)] = bytes_hash(r.data, r.size);
        }
    }
public:
    void link_values(Context& ctx, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) override
    {
        if (what == "mod_name") {
            out.emplace_back(mod_name, "");
            return;
        }
        if (what != "written") {
            return;
        }
        /* the pending entries whose bytes are those of the last output written */
        for (int i = 0; i < ctx.pending().n; i++) {
            const FkRepl& r = ctx.pending().r[i];
            auto it = written.find(std::string(r.path) + "#" + std::to_string(r.record));
            if (it != written.end() && it->second == bytes_hash(r.data, r.size)) {
                out.emplace_back(r.path, std::to_string(r.record));
            }
        }
    }
private:
    /* mod.ini's requires: the mods whose arenas the New arenas tab says this one uses */
    std::string mod_requires(Context& ctx)
    {
        std::vector<std::pair<std::string, std::string>> v;
        std::string r;
        if (Tab* t = ctx.find_tab("arenas")) {
            t->link_values(ctx, "requires", v);
        }
        for (const auto& kv : v) {
            r += (r.empty() ? "" : ", ") + kv.first;
        }
        return r;
    }
    std::string mod_label() const { return mod_name[0] != '\0' ? std::string(mod_name) : std::string("imported model"); }

    /* drawing */
    void draw_disc(Context& ctx);
    void draw_files(Context& ctx);
    void draw_pending(Context& ctx, float height);
    void draw_outputs(Context& ctx);
    void draw_report(Context& ctx);
    void update_estimate(Context& ctx);
    std::string fit_text(Context& ctx, const PendingInfo& pi, size_t size, bool superseded, ui::Status* st, std::string* st_text);
    const FkDiscFile* selected_file(Context& ctx) const;
};

void PatchTab::on_disc_opened(Context& ctx)
{
    sel_file = -1;
    sel_record = 0;
    sel_pending = -1;
    folder = 0;
    folders.clear();
    if (ctx.disc().iso != nullptr) {
        std::set<std::string> f;
        for (int i = 0; i < ctx.disc().iso->n_files; i++) {
            std::string p = ctx.disc().iso->files[i].path;
            size_t s = p.find('/');
            f.insert(s == std::string::npos ? std::string("(top level)") : p.substr(0, s));
        }
        folders.assign(f.begin(), f.end());
    }
    if (mod_name[0] == '\0') {
        std::snprintf(mod_name, sizeof(mod_name), "%s", ctx.setting("patch_mod_name", "My mod").c_str());
    }
}

void PatchTab::on_disc_closing(Context&)
{
    sel_file = -1;
    sel_pending = -1;
    report.clear();
    report_title.clear();
    last_iso_written.clear();
    est_gen = ~0u;
}

bool PatchTab::usable(Context& ctx, bool need_pending)
{
    if (ctx.disc().iso == nullptr) {
        ctx.log(Level::Error, "patching needs a plain disc image (.iso/.gcm); this one is compressed");
        return false;
    }
    if (need_pending && ctx.pending().n == 0) {
        ctx.log(Level::Error, "the pending list is empty: add replacements first (Add to patch in a tab, or Replace file / record here)");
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
    report_title = title + TK_ELLIPSIS;
    report.clear();
    report_running = true;
    report_time = (long long)std::time(nullptr);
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
        if (is_picture_archive(disc_path)) {
            filt.push_back({ "Picture (*.png)", "png" });
        }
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
            if (ok && record >= 0 && is_picture_archive(disc_path) && data->size() >= 8 && (*data)[0] == 0x89 && (*data)[1] == 'P') {
                /* a PNG for a card picture: scaled to 96 x 96 and encoded as the game's pictures are, with the record's own header */
                MvImage im{};
                char err[200] = "";
                if (!mv_png_read_mem(data->data(), data->size(), &im, err, sizeof err)) {
                    c2.log(Level::Error, "%s: %s", local.c_str(), err);
                    return;
                }
                size_t on = 0;
                uint8_t* orig = c2.disc().iso != nullptr ? fk_disc_original(c2.disc().iso, disc_path.c_str(), record, &on) : nullptr;
                std::string why;
                std::vector<uint8_t> o(orig != nullptr ? orig : (uint8_t*)nullptr, orig != nullptr ? orig + on : (uint8_t*)nullptr);
                std::vector<uint8_t> pic = tk::nmon_picture_from_rgba(im.rgba, im.w, im.h, tk::nmon_picture_ok(o, why) ? o.data() : nullptr);
                if (im.w != NMON_PICTURE_SIDE || im.h != NMON_PICTURE_SIDE) {
                    c2.log(Level::Warn, "%s is %d x %d; card pictures are 96 x 96, so it was scaled", local.c_str(), im.w, im.h);
                }
                mv_image_free(&im);
                std::free(orig);
                c2.add_pending(disc_path, record, pic.data(), pic.size(), local + " (converted)");
                return;
            }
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
        note_written(ctx);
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

/* The .fkp and the patched image cannot carry a new mission (the game on a disc has no room for one): refused before any dialog. */
bool PatchTab::refuse_new_missions(Context& ctx, const char* what)
{
    char why[400];

    if (fk_job_newmissions(&ctx.pending(), why, sizeof(why)) == 0) {
        return false;
    }
    ctx.log(Level::Error, "%s refused: %s", what, why);
    set_report(std::string(what) + ": refused", false, { { Level::Error, std::string(why) + "." } });
    return true;
}

void PatchTab::write_iso(Context& ctx, const std::string& fkp)
{
    if (!usable(ctx, fkp.empty())) {
        return;
    }
    if (fkp.empty() && refuse_new_missions(ctx, "Patched image")) {
        return;
    }
    std::string start_path = default_out_dir(ctx) + "/" + stem_of(ctx.disc().path) + "_patched.iso";

    ctx.save_file_dialog("patch_out_iso", "Write the patched image (a new file)", { { "GameCube disc image (*.iso)", "iso" } }, start_path,
                         [this, fkp](Context& c, const std::string& out) { write_iso_to(c, out, fkp); });
}

void PatchTab::write_mod(Context& ctx, const std::string& fkp)
{
    if (!FK_MOD_FOLDER_ENABLED || !usable(ctx, fkp.empty())) {
        return;
    }
    ctx.set_setting("patch_mod_name", mod_name);
    ctx.folder_dialog("patch_mod_dir", "Mod folder", ctx.setting("patch_mod_dir"), [this, fkp](Context& c, const std::string& dir) {
        auto job = make_fkjob();
        std::string name = mod_label();
        std::string req_line = mod_requires(c);

        c.set_setting("patch_mod_dir", folder_of(dir));
        if (fkp.empty()) {
            fk_job_copy(job.get(), &c.pending());
            note_written(c);
        }
        start(c, "Writing mod folder " + file_name_of(dir), [job, fkp, dir, name, req_line](Job& j, FkDisc& d) {
            if (!fkp.empty() && !fk_load_patch(&d, job.get(), fkp.c_str(), j.fk_log())) {
                return false;
            }
            bool ok = fk_mod_write_ex(&d, job.get(), dir.c_str(), name.c_str(), req_line.c_str(), j.fk_log()) != 0;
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
    if (refuse_new_missions(ctx, "Patch file")) {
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
                             note_written(c);
                             c.set_setting("patch_out_dir", folder_of(out));
                             start(c, "Writing patch file " + file_name_of(out), [job, out, nm](Job& j, FkDisc& d) {
                                 bool ok = fk_make_patch(&d, job.get(), out.c_str(), nm.c_str(), j.fk_progress(), j.fk_log()) != 0;
                                 /* check what was written: every entry must rebuild from this disc with the same bytes */
                                 if (ok) {
                                     FkJob back{};
                                     std::string first_error;
                                     FkLog quiet{};
                                     quiet.fn = [](void* ctx2, int level, const char* line) {
                                         if (level >= FK_ERROR && ((std::string*)ctx2)->empty()) {
                                             *(std::string*)ctx2 = line;
                                         }
                                     };
                                     quiet.ctx = &first_error;
                                     int same = 0;
                                     if (fk_load_patch(&d, &back, out.c_str(), &quiet)) {
                                         for (int i = 0; i < job->n; i++) {
                                             for (int k = 0; k < back.n; k++) {
                                                 if (back.r[k].record == job->r[i].record && same_path(back.r[k].path, job->r[i].path) &&
                                                     back.r[k].size == job->r[i].size && std::memcmp(back.r[k].data, job->r[i].data, job->r[i].size) == 0) {
                                                     same++;
                                                     break;
                                                 }
                                             }
                                         }
                                     }
                                     fk_job_clear(&back);
                                     if (same == job->n) {
                                         j.log(Level::Info, "Verified on a copy of this disc: all " + std::to_string(job->n) + " entries rebuild with matching SHA-1.");
                                     } else {
                                         j.log(Level::Error, "the written patch does not rebuild every entry (" + std::to_string(same) + " of " +
                                                                 std::to_string(job->n) + ")" + (first_error.empty() ? "" : ": " + first_error));
                                         ok = false;
                                     }
                                 }
                                 fk_job_clear(job.get());
                                 return ok;
                             });
                         });
}

void PatchTab::apply_fkp_file(Context& ctx, const std::string& fkp, int target)
{
    if (target == 1) {
        write_iso(ctx, fkp);
        return;
    }
    if (target == 2) {
        write_mod(ctx, fkp);
        return;
    }
    /* to the pending list: rebuilt by a job, merged on the main thread */
    auto job = make_fkjob();
    start(
        ctx, "Applying " + file_name_of(fkp), [job, fkp](Job& j, FkDisc& d) { return fk_load_patch(&d, job.get(), fkp.c_str(), j.fk_log()) != 0; },
        [job](Context& c2, bool ok) {
            if (ok) {
                for (int i = 0; i < job->n; i++) {
                    c2.add_pending(job->r[i].path, job->r[i].record, job->r[i].data, job->r[i].size, job->r[i].source);
                }
            }
            fk_job_clear(job.get());
        });
}

void PatchTab::apply_fkp(Context& ctx, int target)
{
    if (target == 2 && !FK_MOD_FOLDER_ENABLED) {
        return;
    }
    if (!usable(ctx, false)) {
        return;
    }
    ctx.open_file_dialog("patch_fkp_open", "Apply an .fkp patch file", { { "Falsebound Kingdom patch (*.fkp)", "fkp" }, { "All files", "*" } },
                         ctx.setting("patch_fkp_dir"), [this, target](Context& c, const std::string& fkp) {
                             c.set_setting("patch_fkp_dir", folder_of(fkp));
                             apply_fkp_file(c, fkp, target);
                         });
}

bool PatchTab::navigate(Context& ctx, const std::string& target)
{
    if (target.rfind("fkp:", 0) == 0) { /* the start screen's "Apply someone's .fkp patch...": to the pending list */
        if (!usable(ctx, false)) {
            return false;
        }
        apply_fkp_file(ctx, target.substr(4), 0);
        return true;
    }
    return false;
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

void PatchTab::remove_selected(Context& ctx)
{
    FkJob& pj = ctx.pending();

    if (sel_pending >= 0 && sel_pending < pj.n) {
        ctx.log(Level::Info, "removed %s from the pending list", disc_display_name(pj.r[sel_pending].path, pj.r[sel_pending].record).c_str());
        fk_job_remove(&pj, sel_pending);
        ctx.pending_changed();
        sel_pending = std::min(sel_pending, pj.n - 1);
    } else if (sel_pending <= -2) {
        ctx.remove_superseded(-sel_pending - 2);
        sel_pending = -1;
    }
}

void PatchTab::move_selected(Context& ctx, int dir)
{
    FkJob& pj = ctx.pending();
    int to = sel_pending + dir;

    if (sel_pending >= 0 && sel_pending < pj.n && to >= 0 && to < pj.n) {
        fk_job_move(&pj, sel_pending, to);
        ctx.pending_changed();
        sel_pending = to;
    }
}

/* ---- drawing -------------------------------------------------------------------------------------------------------------------- */

const FkDiscFile* PatchTab::selected_file(Context& ctx) const
{
    const FkDisc* iso = ctx.disc().iso;
    if (iso == nullptr || sel_file < 0) {
        return nullptr;
    }
    if (sel_file < iso->n_files) {
        return &iso->files[sel_file];
    }
    return sel_file == iso->n_files ? &iso->dol_file : nullptr;
}

void PatchTab::toolbar(Context& ctx)
{
    bool plain = ctx.disc().iso != nullptr, any = ctx.pending().n > 0, dlg = ctx.dialog_open();
    static const char* const items[] = { "Apply to the list", "Apply to a new patched ISO" TK_ELLIPSIS, "Apply to a mod folder" TK_ELLIPSIS };
    static const bool dis[] = { false, false, !FK_MOD_FOLDER_ENABLED };
    static const char* const hints[] = { "The patch's entries join the pending list (default)", "Straight to a new image, the list stays as it is",
                                         "Straight to a mod folder, the list stays as it is" };

    ui::toolbar_cluster("Patch");
    int r = ui::split_button("Apply a .fkp patch" TK_ELLIPSIS, items, 3, "Apply to the list (default) or straight to a new ISO", plain && !dlg, dis, hints);
    if (r == 0 || r == 1) {
        apply_fkp(ctx, 0);
    } else if (r == 2) {
        apply_fkp(ctx, 1);
    } else if (r == 3) {
        apply_fkp(ctx, 2);
    }
    ui::toolbar_cluster("Check");
    if (ui::button("Verify a patched image" TK_ELLIPSIS, 0, nullptr, "Compare a patched image with this disc: file tables, every file's SHA-1, placement and overlaps",
                   plain && !dlg)) {
        verify(ctx);
    }
    if (!last_iso_written.empty()) {
        ImGui::SameLine();
        if (ui::button("Verify the image just written", 0, nullptr, last_iso_written.c_str(), plain && !dlg)) {
            verify(ctx, last_iso_written);
        }
    }
    ui::toolbar_right();
    int stale = ctx.pending_out_of_date();
    if (stale > 0) {
        char l[48];
        std::snprintf(l, sizeof(l), "Update all (%d)", stale);
        if (ui::button(l, ui::Button_Primary, nullptr, "Rebuild every out-of-date entry from its tab", !dlg)) {
            ctx.rebuild_out_of_date();
        }
    } else if (FK_MOD_FOLDER_ENABLED && (has_modonly(ctx.pending()) || fk_job_newmissions(&ctx.pending(), nullptr, 0) > 0)) {
        /* a new mission or a new map stage goes into a mod folder only, so that is the one thing to do next */
        if (ui::button("Mod folder" TK_ELLIPSIS, ui::Button_Primary, nullptr, "The list has a new mission or a new map stage: only a mod folder carries it",
                       plain && !dlg)) {
            write_mod(ctx);
        }
    } else if (ui::button("Write .fkp patch" TK_ELLIPSIS, ui::Button_Primary, nullptr, any ? "Only your changes, to share" : "Nothing pending yet", plain && any && !dlg)) {
        write_fkp(ctx);
    }
}

void PatchTab::tools_menu(Context& ctx)
{
    bool plain = ctx.disc().iso != nullptr, any = ctx.pending().n > 0;

    if (ImGui::MenuItem("Apply .fkp to a new patched image" TK_ELLIPSIS, nullptr, false, plain)) {
        apply_fkp(ctx, 1);
    }
    if (FK_MOD_FOLDER_ENABLED && ImGui::MenuItem("Apply .fkp to a mod folder" TK_ELLIPSIS, nullptr, false, plain)) {
        apply_fkp(ctx, 2);
    }
    if (ImGui::MenuItem("Clear the pending list", nullptr, false, any)) {
        fk_job_clear(&ctx.pending());
        ctx.pending_changed();
    }
    ImGui::Separator();
}

void PatchTab::status(Context& ctx, std::vector<std::string>& parts)
{
    const FkDiscFile* df = selected_file(ctx);
    if (df == nullptr) {
        return;
    }
    char off[32];
    std::snprintf(off, sizeof(off), "0x%08X", df->entry < 0 ? ctx.disc().iso->dol_off : df->off);
    parts.push_back("**" + (df->entry < 0 ? std::string("main.dol") : file_name_of(df->path)) + "**");
    parts.push_back(std::string("offset `") + off + "`");
    parts.push_back(human_size(df->size));
}

void PatchTab::draw_panel(Context& ctx)
{
    const FkDisc* iso = ctx.disc().iso;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float gap = ui::px(12);
    float left_w = std::round(std::min(ui::px(620), std::max(ui::px(380), avail.x * 0.40f)));

    if (avail.x < ui::px(900)) {
        left_w = std::round(avail.x * 0.45f);
    }
    ImGui::BeginChild("##left", ImVec2(left_w, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_disc(ctx);
    if (iso != nullptr) {
        ImGui::Dummy(ImVec2(1, ui::px(2)));
        draw_files(ctx);
    }
    ImGui::EndChild();
    if (iso == nullptr) {
        return;
    }
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    /* the pending list fills what the outputs and the report (last frame's heights) leave */
    float sp = ui::px(12);
    float top = ImGui::GetCursorPosY();
    float pend_h = std::round(std::max(ui::px(180), ImGui::GetContentRegionAvail().y - outputs_h - report_h - sp * 2.0f));
    draw_pending(ctx, pend_h);
    float y0 = top + pend_h + sp;
    ImGui::SetCursorPosY(y0);
    draw_outputs(ctx);
    outputs_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - y0 + ImGui::GetScrollY();
    y0 += outputs_h + sp;
    ImGui::SetCursorPosY(y0);
    draw_report(ctx);
    report_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - y0 + ImGui::GetScrollY();
    ImGui::EndChild();
}

void PatchTab::draw_disc(Context& ctx)
{
    const Disc& disc = ctx.disc();
    const FkDisc* iso = disc.iso;
    ui::FrameOpts fo;
    fo.sub = "read only, never changed";

    if (ui::begin_frame("Disc", fo)) {
        if (ui::begin_props("##disc", 96)) {
            ui::prop_label("Image");
            ImGui::TextUnformatted(disc.name.c_str());
            ui::tooltip(disc.path.c_str());
            ui::prop_label("Game");
            {
                std::string g = disc.game_id;
                char region = g.size() >= 4 ? g[3] : '?';
                const char* rn = region == 'E' ? "USA" : region == 'P' ? "Europe" : region == 'J' ? "Japan" : "";
                ImGui::Text("%s%s%s", g.c_str(), rn[0] ? ", " : "", rn);
            }
            ui::prop_label("Game code");
            ui::status(disc.retail ? ui::Status::Ok : ui::Status::Warn, disc.retail ? "Retail" : "Not the retail game code");
            if (!disc.dol_sha1.empty()) {
                std::string h = disc.dol_sha1;
                std::string s = h.size() == 40 ? h.substr(0, 8) + "\xE2\x80\xA6" + h.substr(30) : h;
                /* beside the status, or under it when the column is narrow (a large text size) */
                ImFont* mf = ui::font(ui::Font::Mono);
                const float hw = mf->CalcTextSizeA(mf->FontSize, FLT_MAX, 0, ("main.dol " + s).c_str()).x;
                ImGui::SameLine(0, ui::px(6));
                if (ImGui::GetContentRegionAvail().x < hw) {
                    ImGui::NewLine();
                }
                ui::rich("~~`main.dol " + s + "`~~", -1.0f);
                ui::tooltip(("main.dol SHA-1 " + h).c_str());
            }
            ui::prop_label("Image SHA-1");
            if (!disc.image_sha1.empty()) {
                const std::string& h = disc.image_sha1;
                ui::rich("~~`" + h.substr(0, 8) + "\xE2\x80\xA6" + h.substr(23) + "`~~", -1.0f);
                ui::tooltip(h.c_str());
            } else if (iso != nullptr) {
                ui::text_dim("computing in the background" TK_ELLIPSIS);
            } else {
                ui::text_dim("not computed (compressed image)");
            }
            ui::prop_label("Size");
            if (iso != nullptr) {
                ImGui::Text("%s, %d files", human_size(iso->size).c_str(), iso->n_files);
            } else {
                ImGui::TextUnformatted(human_size(disc.size).c_str());
            }
            ui::end_props();
        }
        if (iso == nullptr) {
            ui::banner(ui::Status::Warn, "Not a plain image", "Patching needs a plain `.iso` or `.gcm` image; this one is compressed and opens for viewing only.");
        }
    }
    ui::end_frame();
}

void PatchTab::draw_files(Context& ctx)
{
    const FkDisc* iso = ctx.disc().iso;
    const ui::Palette& p = ui::pal();
    bool dlg = ctx.dialog_open();
    ui::FrameOpts fo;
    fo.height = -1.0f;

    if (!ui::begin_frame("Files on the disc", fo)) {
        ui::end_frame();
        return;
    }
    /* filter and folder */
    {
        std::string fl = folder == 0 || folder > (int)folders.size() ? std::string("All folders") : folders[(size_t)folder - 1];
        float cw = std::max(ui::px(120), ImGui::CalcTextSize(fl.c_str()).x + ui::px(44));
        ui::input_filter("##ff", "Filter by path", file_filter, sizeof(file_filter), ImGui::GetContentRegionAvail().x - cw - ui::px(6));
        ImGui::SameLine(0, ui::px(6));
        if (ui::begin_combo("##folder", fl.c_str(), cw)) {
            if (ImGui::Selectable("All folders", folder == 0)) {
                folder = 0;
            }
            for (size_t i = 0; i < folders.size(); i++) {
                if (ImGui::Selectable(folders[i].c_str(), folder == (int)i + 1)) {
                    folder = (int)i + 1;
                }
            }
            ImGui::EndCombo();
        }
    }
    /* what the pending list replaces, per file */
    std::vector<int> whole((size_t)iso->n_files + 1, 0), recs((size_t)iso->n_files + 1, 0);
    {
        const FkJob& pj = ctx.pending();
        for (int i = 0; i < pj.n; i++) {
            const FkDiscFile* df = fk_disc_find(iso, pj.r[i].path);
            if (df == nullptr) {
                continue;
            }
            size_t k = df->entry < 0 ? (size_t)iso->n_files : (size_t)(df - iso->files);
            if (k > (size_t)iso->n_files) {
                continue;
            }
            (pj.r[i].record >= 0 ? recs : whole)[k]++;
        }
    }
    float bar_h = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    float well_h = std::max(ui::px(80), ImGui::GetContentRegionAvail().y - bar_h - ui::px(2));
    if (ui::begin_well("##fileswell", ImVec2(0, well_h))) {
        /* a narrow column (a large text size) drops Size, then Offset, before the path gets too short (the row's tooltip has them) */
        const float pad = std::round(ui::px(8)) * 2.0f;
        const float tw = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize - pad;
        const float w_size = ui::px(76), w_off = ui::px(96), w_in = ui::px(88), path_min = ui::px(120);
        const bool show_size = tw - (w_size + w_off + w_in + 3.0f * pad) >= path_min;
        const bool show_off = show_size || tw - (w_off + w_in + 2.0f * pad) >= path_min;
        const int ncol = 2 + (show_size ? 1 : 0) + (show_off ? 1 : 0);
        const int c_size = show_size ? 1 : -1, c_off = show_off ? (show_size ? 2 : 1) : -1, c_in = ncol - 1;
        if (ui::begin_table(ncol == 4 ? "##files" : ncol == 3 ? "##files3" : "##files2", ncol, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable,
                            ImVec2(0, -1))) {
            ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
            if (show_size) {
                ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, w_size);
            }
            if (show_off) {
                ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, w_off);
            }
            ImGui::TableSetupColumn("In the patch", ImGuiTableColumnFlags_WidthFixed, w_in);
            static const char* const all_names[] = { "Path", "Size", "Offset", "In the patch" };
            static const bool all_right[] = { false, true, true, false };
            const char* names[4];
            bool right[4];
            int nn = 0;
            for (int c = 0; c < 4; c++) {
                if ((c == 1 && !show_size) || (c == 2 && !show_off)) {
                    continue;
                }
                names[nn] = all_names[c];
                right[nn++] = all_right[c];
            }
            ui::table_headers(names, nn, right);
            std::string f = file_filter;
            std::transform(f.begin(), f.end(), f.begin(), ::tolower);
            std::vector<int> rows;
            for (int i = 0; i <= iso->n_files; i++) {
                bool dol = i == iso->n_files;
                std::string path = dol ? std::string("Game code (main.dol)") : std::string(iso->files[i].path);
                if (folder > 0 && folder <= (int)folders.size()) {
                    std::string top = dol ? std::string() : (path.find('/') == std::string::npos ? std::string("(top level)") : path.substr(0, path.find('/')));
                    if (top != folders[(size_t)folder - 1]) {
                        continue;
                    }
                }
                if (!f.empty()) {
                    std::string l = path + (dol ? " main.dol &&systemdata" : "");
                    std::transform(l.begin(), l.end(), l.begin(), ::tolower);
                    if (l.find(f) == std::string::npos) {
                        continue;
                    }
                }
                rows.push_back(i);
            }
            const float mono_dy = std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Mono)->Ascent);
            ImGuiListClipper clip;
            clip.Begin((int)rows.size());
            while (clip.Step()) {
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                    int i = rows[(size_t)r];
                    bool dol = i == iso->n_files;
                    const FkDiscFile& df = dol ? iso->dol_file : iso->files[i];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::PushID(i);
                    if (ui::selectable_row("##sel", sel_file == i)) {
                        sel_file = i;
                        sel_record = 0;
                    }
                    if (!show_size || !show_off) {
                        /* the columns the narrow table leaves out */
                        char t[64];
                        std::snprintf(t, sizeof(t), "%s at 0x%08X", human_size(dol ? iso->dol_size : df.size).c_str(), dol ? iso->dol_off : df.off);
                        ui::tooltip(t);
                    }
                    if (dol) {
                        if (!ui::text_fit("Game code (main.dol)")) {
                            ui::tooltip(FK_DOL_PATH);
                        }
                    } else {
                        ImGui::PushFont(ui::font(ui::Font::Mono));
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ui::text_fit(df.path);
                        ImGui::PopFont();
                    }
                    if (c_size >= 0) {
                        ImGui::TableSetColumnIndex(c_size);
                        ui::cell_right(human_size(dol ? iso->dol_size : df.size).c_str());
                    }
                    if (c_off >= 0) {
                        ImGui::TableSetColumnIndex(c_off);
                        char off[24];
                        std::snprintf(off, sizeof(off), "0x%08X", dol ? iso->dol_off : df.off);
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + mono_dy);
                        ui::cell_right(off, ui::Font::Mono);
                    }
                    ImGui::TableSetColumnIndex(c_in);
                    if (whole[(size_t)i] > 0) {
                        ImGui::TextUnformatted("Replaced");
                    } else if (recs[(size_t)i] > 0) {
                        ImGui::Text("%d record%s", recs[(size_t)i], recs[(size_t)i] == 1 ? "" : "s");
                    }
                    ImGui::PopID();
                }
            }
            ui::end_table();
        }
    }
    ui::end_well();
    /* actions on the selection */
    const FkDiscFile* df = selected_file(ctx);
    uint32_t stride = df != nullptr && df->entry >= 0 ? fk_record_stride(df->path) : 0;
    std::string repl_tip = df != nullptr ? "Replace " + disc_display_name(df->path, -1) + " with a file of yours" : std::string("Select a file first");
    if (ui::button("Replace file" TK_ELLIPSIS, 0, nullptr, repl_tip.c_str(), df != nullptr && !dlg)) {
        add_file(ctx, df->path, -1);
    }
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Replace record" TK_ELLIPSIS, 0, nullptr,
                   stride != 0 ? "Replace or save one record of this archive" : "Select one of the record archives (MONSTER.MRG, PICTURE.MRG, ...)", stride != 0 && !dlg)) {
        ImGui::OpenPopup("##record");
    }
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Save original" TK_ELLIPSIS, 0, nullptr, "Save the disc's own file (a new file of yours; the disc is not changed)", df != nullptr && !dlg)) {
        extract(ctx, df->path, -1);
    }
    float hw = ImGui::GetContentRegionAvail().x - ui::px(12) - (ImGui::GetItemRectMax().x - ImGui::GetCursorScreenPos().x);
    if (hw > ui::px(230)) { /* the hint only where it fits in two lines */
        ImGui::SameLine(0, ui::px(12));
        ui::rich("Acts on the selected file, or one record of the record archives.", ImGui::GetContentRegionAvail().x, ui::Font::Caption, p.dim);
    }
    if (ImGui::BeginPopup("##record")) {
        if (df != nullptr && stride != 0) {
            int nrec = (int)(df->size / stride);
            char sb[16];
            std::snprintf(sb, sizeof(sb), "%X", stride);
            ui::rich("**" + file_name_of(df->path) + "**: " + std::to_string(nrec) + " records of `0x" + sb + "` bytes");
            ImGui::SetNextItemWidth(ui::px(120));
            ImGui::InputInt("Record", &sel_record);
            sel_record = std::max(0, std::min(nrec - 1, sel_record));
            if (ui::button("Replace it with a file" TK_ELLIPSIS)) {
                add_file(ctx, df->path, sel_record);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ui::button("Save the original record" TK_ELLIPSIS)) {
                extract(ctx, df->path, sel_record);
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ui::end_frame();
}

std::string PatchTab::fit_text(Context& ctx, const PendingInfo& pi, size_t size, bool superseded, ui::Status* st, std::string* st_text)
{
    const FkDisc* iso = ctx.disc().iso;
    const FkDiscFile* df = iso != nullptr ? fk_disc_find(iso, pi.path.c_str()) : nullptr;
    std::string t;

    *st = ui::Status::Ok;
    if (fk_is_modonly(pi.path.c_str())) {
        /* a new map stage: files the disc does not have; only the mod folder writes them */
        *st_text = superseded ? "Superseded" : pi.out_of_date ? "Out of date" : "Mod folder only";
        *st = superseded ? ui::Status::Superseded : pi.out_of_date ? ui::Status::Warn : ui::Status::Info;
        return human_size(size) + " of new files; a patched image or .fkp cannot carry it";
    }
    if (df == nullptr && fk_is_newmission(pi.path.c_str())) {
        *st_text = "Mod folder only";
        *st = ui::Status::Info;
        return "script, table entry and lines";
    }
    if (df == nullptr) {
        *st_text = "Unknown file";
        *st = ui::Status::Error;
        return "";
    }
    if (pi.record >= 0) {
        uint32_t stride = fk_record_stride(df->path);
        t = human_size(size) + " of its " + human_size(stride) + " slot";
        *st_text = "Fits its slot";
    } else if (df->entry < 0) {
        t = size == df->size ? std::string("Same size, written in place") : ui::thousands(df->size) + " to " + ui::thousands(size) + " bytes, written in place";
        *st_text = "Fits in place";
    } else if (size <= df->size) {
        t = ui::thousands(df->size) + " to " + ui::thousands(size) + " bytes, fits in place";
        *st_text = "Fits in place";
    } else {
        t = ui::thousands(df->size) + " to " + ui::thousands(size) + " bytes, moves to free space";
        *st_text = "Moves to free space";
        *st = ui::Status::Info;
    }
    if (superseded) {
        *st = ui::Status::Superseded;
        *st_text = "Superseded";
        if (pi.record < 0 && df->entry >= 0) {
            t = ui::thousands(df->size) + " to " + ui::thousands(size) + " bytes";
        }
    } else if (pi.out_of_date) {
        *st = ui::Status::Warn;
        *st_text = "Out of date";
    }
    return t;
}

void PatchTab::draw_pending(Context& ctx, float height)
{
    const ui::Palette& p = ui::pal();
    FkJob& pj = ctx.pending();
    const std::vector<PendingInfo>& sup = ctx.superseded();
    char sub[24];
    std::snprintf(sub, sizeof(sub), "%d", pj.n);
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.height = height;

    if (sel_pending >= pj.n || (sel_pending <= -2 && -sel_pending - 2 >= (int)sup.size())) {
        sel_pending = -1;
    }
    if (!ui::begin_frame("Pending replacements", fo)) {
        ui::end_frame();
        return;
    }
    float bar_h = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    float well_h = std::max(ui::px(60), ImGui::GetContentRegionAvail().y - bar_h - ui::px(2));
    int update_i = -1;
    if (ui::begin_well("##pendwell", ImVec2(0, well_h))) {
        if (pj.n == 0 && sup.empty()) {
            ui::empty_state("Nothing pending yet",
                            "Use **Add to patch** in Scripts, Cut-scenes, Text & Data or Import; replace a file on the left; or apply someone's "
                            ".fkp patch. Everything you add is listed here, then written with Outputs.");
        }
        ImFont* body = ui::font(ui::Font::Body);
        ImFont* bold = ui::font(ui::Font::BodyBold);
        ImFont* mono = ui::font(ui::Font::Mono);
        ImFont* monob = ui::font(ui::Font::MonoBold);
        ImFont* cap = ui::font(ui::Font::Caption);
        float row_h = std::round(body->FontSize + cap->FontSize + ui::px(10));
        float rw = ImGui::GetContentRegionAvail().x;
        float c_ord = ui::px(30), c_fit = ui::px(230), c_st = ui::px(150);
        if (rw < ui::px(640)) {
            c_fit = ui::px(170);
        }
        /* a narrow list (a large text size): the size and fit text goes into the status's tooltip, the name and source keep the room */
        const bool show_fit = rw - c_ord - c_fit - c_st - ui::px(30) >= ui::px(200);
        if (!show_fit) {
            c_fit = 0;
        }
        int total = pj.n + (int)sup.size();
        for (int k = 0; k < total; k++) {
            bool old = k >= pj.n;
            int si = k - pj.n;
            PendingInfo pi = old ? sup[(size_t)si] : *ctx.pending_info(k);
            size_t size = old ? pi.size : pj.r[k].size;
            int sel_id = old ? -(si + 2) : k;
            ImGui::PushID(k);
            ImVec2 rp = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##row", sel_pending == sel_id, ImGuiSelectableFlags_AllowOverlap, ImVec2(rw, row_h))) {
                sel_pending = sel_id;
            }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float ly = std::floor(rp.y + row_h) + 0.5f;
            dl->AddLine(ImVec2(rp.x, ly), ImVec2(rp.x + rw, ly), p.line2, 1.0f);
            float y1 = rp.y + ui::px(5), y2 = y1 + body->FontSize;
            /* index */
            std::string ord = old ? "old" : std::to_string(k + 1);
            float ow = cap->CalcTextSizeA(cap->FontSize, FLT_MAX, 0, ord.c_str()).x;
            dl->AddText(cap, cap->FontSize, ImVec2(rp.x + ui::px(4) + c_ord - ui::px(8) - ow, std::round(rp.y + (row_h - cap->FontSize) * 0.5f)), p.dim, ord.c_str());
            /* what */
            float wx = rp.x + c_ord + ui::px(8);
            std::string name = disc_display_name(pi.path, pi.record);
            bool dol = is_dol(pi.path);
            ImFont* nf = dol ? (old ? body : bold) : (old ? mono : monob);
            ImU32 nc = old ? p.dim : p.text;
            std::string shown_full = name + (old && pi.built != 0 ? ", built " + clock_text(pi.built) : "");
            float name_max = std::max(ui::px(60), rw - c_ord - c_fit - c_st - ui::px(30));
            ImGui::PushFont(nf);
            std::string shown = ui::fit(shown_full, name_max);
            ImGui::PopFont();
            float ny = y1 + std::round(body->Ascent - nf->Ascent);
            float nw = nf->CalcTextSizeA(nf->FontSize, FLT_MAX, 0, shown.c_str()).x;
            dl->AddText(nf, nf->FontSize, ImVec2(wx, ny), nc, shown.c_str());
            if (old) {
                float sy = std::round(y1 + body->FontSize * 0.55f) + 0.5f;
                dl->AddLine(ImVec2(wx, sy), ImVec2(wx + nw, sy), p.dim, 1.0f);
            }
            if (dol || shown != shown_full) {
                ImGui::SetCursorScreenPos(ImVec2(wx, y1));
                ImGui::InvisibleButton("##dolname", ImVec2(std::max(1.0f, nw), body->FontSize));
                ui::tooltip(dol ? (shown_full + "\n" FK_DOL_PATH).c_str() : shown_full.c_str());
            }
            /* from */
            std::string from;
            if (old) {
                int by = -1;
                for (int i = 0; i < pj.n; i++) {
                    if (pj.r[i].record == pi.record && same_path(pj.r[i].path, pi.path)) {
                        by = i;
                    }
                }
                from = by >= 0 ? "Replaced by entry " + std::to_string(by + 1) : std::string("Replaced");
            } else if (!pi.tab.empty()) {
                from = "From " + pi.tab_title + ", built " + clock_text(pi.built);
                if (pi.out_of_date) {
                    from += ". " + pi.stale_note + ":";
                }
            } else {
                const std::string& s = pi.source;
                from = s.rfind("patch ", 0) == 0 ? "From " + s : "From your file " + file_name_of(s);
            }
            float max_from = std::max(ui::px(40), rw - c_ord - c_fit - c_st - ui::px(30) - (pi.out_of_date ? ui::px(50) : 0.0f));
            std::string from_full = from;
            from = ui::fit(from, max_from, ui::Font::Caption); /* shortened, the whole line in the tooltip */
            float fw = std::min(max_from, cap->CalcTextSizeA(cap->FontSize, FLT_MAX, 0, from.c_str()).x);
            dl->AddText(cap, cap->FontSize, ImVec2(wx, y2 + ui::px(1)), p.dim, from.c_str());
            if (from != from_full) {
                pi.source = from_full + "\n" + pi.source;
            }
            if (!old && !pi.source.empty()) {
                ImGui::SetCursorScreenPos(ImVec2(wx, y2));
                ImGui::InvisibleButton("##from", ImVec2(std::max(1.0f, fw), cap->FontSize + ui::px(2)));
                ui::tooltip(pi.source.c_str());
                if (pi.out_of_date) {
                    ImGui::SetCursorScreenPos(ImVec2(wx + fw + ui::px(4), y2 + ui::px(1)));
                    ImGui::PushFont(cap);
                    if (ui::link("Update", "Rebuild this entry from its tab")) {
                        update_i = k;
                    }
                    ImGui::PopFont();
                }
            }
            /* fit and status */
            ui::Status st;
            std::string st_text;
            std::string fit = fit_text(ctx, pi, size, old, &st, &st_text);
            float fitx = rp.x + rw - c_st - c_fit;
            if (show_fit) {
                std::string fit_shown = ui::fit(fit, c_fit - ui::px(8), ui::Font::Caption);
                float fy = std::round(rp.y + (row_h - cap->FontSize) * 0.5f);
                dl->AddText(cap, cap->FontSize, ImVec2(fitx, fy), p.dim, fit_shown.c_str());
                if (fit_shown != fit) {
                    ImGui::SetCursorScreenPos(ImVec2(fitx, fy));
                    ImGui::InvisibleButton("##fit", ImVec2(std::max(1.0f, c_fit - ui::px(8)), cap->FontSize));
                    ui::tooltip(fit.c_str());
                }
            }
            ImGui::SetCursorScreenPos(ImVec2(rp.x + rw - c_st, std::round(rp.y + (row_h - body->FontSize) * 0.5f)));
            ui::status(st, st_text.c_str());
            if (!show_fit && !fit.empty()) {
                ui::tooltip(fit.c_str());
            }
            ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + row_h + 1.0f));
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(1, 1));
    }
    ui::end_well();
    if (update_i >= 0) {
        ctx.rebuild_pending(update_i);
    }
    /* list actions */
    bool any = pj.n > 0 || !sup.empty();
    if (ui::button("Clear list", ui::Button_Danger, nullptr, "Empty the pending list (the tabs keep their edits)", any)) {
        fk_job_clear(&pj);
        ctx.pending_changed();
        sel_pending = -1;
    }
    ImGui::SameLine(0, ui::px(12));
    {
        ImVec2 q = ImGui::GetCursorScreenPos();
        float h = ImGui::GetFrameHeight();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(std::floor(q.x) + 0.5f, q.y + ui::px(3)), ImVec2(std::floor(q.x) + 0.5f, q.y + h - ui::px(3)), p.line, 1.0f);
        ImGui::Dummy(ImVec2(1, h));
    }
    ImGui::SameLine(0, ui::px(12));
    bool cur_sel = sel_pending >= 0 && sel_pending < pj.n;
    if (ui::button("Move up", 0, nullptr, nullptr, cur_sel && sel_pending > 0)) {
        move_selected(ctx, -1);
    }
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Move down", 0, nullptr, nullptr, cur_sel && sel_pending + 1 < pj.n)) {
        move_selected(ctx, 1);
    }
    ImGui::SameLine(0, ui::px(6));
    if (ui::button("Remove", 0, nullptr, sel_pending <= -2 ? "Remove the struck-through entry from the list" : "Remove the selected entry",
                   cur_sel || sel_pending <= -2)) {
        remove_selected(ctx);
    }
    ImGui::SameLine(0, ui::px(12));
    float hw = ImGui::GetContentRegionAvail().x;
    if (hw > ui::px(120)) {
        ImGui::AlignTextToFramePadding();
        ui::rich("Order only matters for files that grow and move to free space.", hw, ui::Font::Caption, p.dim);
    }
    ui::end_frame();
}

void PatchTab::update_estimate(Context& ctx)
{
    FkJob& pj = ctx.pending();
    FkDisc* iso = ctx.disc().iso;
    unsigned gen = 0;
    /* a cheap fingerprint of the list: count, sizes, sources and a sample byte */
    for (int i = 0; i < pj.n; i++) {
        gen = gen * 131u + (unsigned)pj.r[i].size + (unsigned)pj.r[i].record * 7u + (unsigned)std::strlen(pj.r[i].source);
        if (pj.r[i].size > 0) {
            gen += pj.r[i].data[pj.r[i].size / 2];
        }
    }
    if (gen == est_gen && pj.n == est_n) {
        return;
    }
    est_gen = gen;
    est_n = pj.n;
    est_bytes = 8;
    est_exact = true;
    for (int i = 0; i < pj.n && iso != nullptr; i++) {
        const FkRepl& r = pj.r[i];
        size_t on = 0;
        est_bytes += 2 + std::strlen(r.path) + 4 + 20 + 4 + 20 + 4;
        uint8_t* o = r.size <= (8u << 20) ? fk_disc_original(iso, r.path, r.record, &on) : nullptr;
        if (o == nullptr) {
            est_bytes += r.size;
            est_exact = false;
            continue;
        }
        size_t n = std::min(on, r.size), diff = 0;
        for (size_t k = 0; k < n; k++) {
            diff += o[k] != r.data[k] ? 1 : 0;
        }
        diff += r.size > n ? r.size - n : 0;
        est_bytes += diff + diff / 8 + 16;
        free(o);
    }
}

void PatchTab::draw_outputs(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    const FkJob& pj = ctx.pending();
    bool plain = ctx.disc().iso != nullptr, dlg = ctx.dialog_open(), any = pj.n > 0;

    if (ui::begin_frame("Outputs")) {
        int stale = ctx.pending_out_of_date();
        if (stale > 0) {
            std::string first, note;
            for (int i = 0; i < pj.n; i++) {
                const PendingInfo* pi = ctx.pending_info(i);
                if (pi != nullptr && pi->out_of_date) {
                    first = disc_display_name(pi->path, pi->record);
                    note = pi->stale_note;
                    break;
                }
            }
            std::string title = stale == 1 ? "1 entry is out of date" : std::to_string(stale) + " entries are out of date";
            std::string text = stale == 1 ? (is_dol(first) ? first : "`" + first + "`") + ": " + note + ". Writing now uses the older build."
                                          : std::string("Their tabs have newer changes. Writing now uses the older builds; Update all rebuilds them.");
            ui::banner(ui::Status::Warn, title.c_str(), text);
        }
        if (ui::begin_props("##mod", 96)) {
            ui::prop_label("Mod name");
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().FramePadding.y);
            ImGui::SetNextItemWidth(std::min(ui::px(340), ImGui::GetContentRegionAvail().x));
            if (ImGui::InputText("##modname", mod_name, sizeof(mod_name))) {
                ctx.set_setting("patch_mod_name", mod_name);
            }
            ui::tooltip("Stored in the .fkp file and shown to whoever applies it; a new mod folder's mod.ini gets it too");
            ui::end_props();
        }
        update_estimate(ctx);
        float bw = ui::px(190);
        auto row = [&](const char* label, bool enabled, const std::string& text, bool hint, bool last) {
            ImVec2 rp = ImGui::GetCursorScreenPos();
            float rwid = ImGui::GetContentRegionAvail().x;
            float fw = std::max(bw, ui::button_width(label));
            ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + ui::px(3)));
            ui::set_next_button_width(bw);
            bool clicked = ui::button(label, 0, nullptr, nullptr, enabled);
            ImGui::SameLine(0, std::max(ui::px(10), bw - fw + ui::px(10)));
            ui::rich(text, rwid - bw - ui::px(12), ui::Font::Body, hint ? p.dim : 0);
            float y = ImGui::GetCursorScreenPos().y;
            if (!last) {
                float ly = std::floor(y) + 0.5f;
                ImGui::GetWindowDrawList()->AddLine(ImVec2(rp.x, ly), ImVec2(rp.x + rwid, ly), p.line2, 1.0f);
                ImGui::Dummy(ImVec2(1, ui::px(1)));
            }
            return clicked;
        };
        bool modonly = has_modonly(ctx.pending());
        std::string fkp_text = any ? "Only your changes, " + std::string(est_exact ? "about " : "at most ") + human_size(est_bytes) + ". Share this file."
                                   : std::string("Only your changes. Share this file.");
        std::string iso_text = "A new " + human_size(ctx.disc().size) + " image to play. Keep it private: it contains the game.";
        const int new_missions = fk_job_newmissions(&ctx.pending(), nullptr, 0);
        const bool blocked = new_missions > 0 || modonly;

        if (new_missions > 0) {
            /* the game on a disc has no room for more missions: these outputs refuse the list (the reason is on the row) */
            fkp_text = iso_text = "Not with a new mission in the list: the game on a disc has no room for more missions. Only the mod folder carries one.";
        } else if (modonly) {
            fkp_text = iso_text = "Not with a new map stage, new monsters, new arenas, effect skins, enemy routes or units for a mod folder in the list: the game on a disc has no room for them. Only the mod folder carries them.";
        }
        if (row("Write .fkp patch" TK_ELLIPSIS, plain && any && !dlg && !blocked, fkp_text, blocked, false)) {
            write_fkp(ctx);
        }
        if (row("Write patched ISO" TK_ELLIPSIS, plain && any && !dlg && !blocked, iso_text, blocked, false)) {
            write_iso(ctx);
        }
        if (FK_MOD_FOLDER_ENABLED &&
            row("Mod folder" TK_ELLIPSIS, plain && any && !dlg,
                "The same changes as a mod folder: mod.ini, files/ for files and archive records, data/ for the tables, text and cut-scenes "
                "of the game code, missions/ and data/mission.toml for new missions, data/routes.toml for enemy routes, and the folders of new "
                "stages, new monsters and effect skins. It holds whole files (an edited script, for one): keep it for yourself; share the .fkp "
                "where the list allows one, or only the files you made yourself (new missions, stages, monsters, skins and routes exist only in "
                "a mod folder).",
                false, true)) {
            write_mod(ctx);
        }
    }
    ui::end_frame();
}

void PatchTab::draw_report(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    std::string t = clock_text(report_time);
    ui::FrameOpts fo;
    fo.sub = t.empty() ? nullptr : t.c_str();
    (void)ctx;

    if (ui::begin_frame("Report", fo)) {
        if (report_title.empty()) {
            ui::rich("Nothing written or checked yet. Each write and check reports here: what went into the file, and the check of it.", 0,
                     ui::Font::Caption, p.dim);
        } else {
            /* the lines, in a well that grows up to about a quarter of the window */
            float max_h = std::max(ui::px(90), ImGui::GetIO().DisplaySize.y * 0.28f);
            ImGuiStorage* st = ImGui::GetStateStorage();
            ImGuiID hid = ImGui::GetID("##reph");
            float want = std::min(max_h, st->GetFloat(hid, ui::px(80)));
            if (ui::begin_well("##reportwell", ImVec2(0, want))) {
                ImGui::SetCursorPos(ImVec2(ui::px(12), ui::px(9)));
                ImGui::BeginGroup();
                float wrap = ImGui::GetContentRegionAvail().x - ui::px(12);
                /* the job's lines, in plain words: per entry what was copied and what is new; "wrote <file>" becomes the title */
                std::vector<std::pair<std::string, std::string>> kv;
                std::vector<std::pair<Level, std::string>> plain;
                std::string verified, title = report_title;
                auto target_name = [](const std::string& head) {
                    size_t rp = head.find(" record ");
                    return rp != std::string::npos ? disc_display_name(head.substr(0, rp), std::atoi(head.c_str() + rp + 8)) : disc_display_name(head, -1);
                };
                for (const auto& l : report) {
                    const std::string& s = l.second;
                    if (s.rfind("Verified on a copy", 0) == 0) {
                        verified = s;
                        continue;
                    }
                    unsigned long long total = 0, fresh = 0, ops = 0, wrote = 0;
                    if (l.first == Level::Info && s.rfind("wrote the mod folder ", 0) == 0 && report_ok && !report_running) {
                        /* fk_mod: "wrote the mod folder <dir> (N entries)" */
                        size_t op = s.rfind(" (");
                        std::string f = s.substr(21, op != std::string::npos ? op - 21 : std::string::npos);
                        title = "Wrote the mod folder `" + file_name_of(f) + "`" + (op != std::string::npos ? ": " + s.substr(op + 2, s.size() - op - 3) : "");
                        continue;
                    }
                    if (l.first == Level::Info && s.rfind("wrote ", 0) == 0 && s.size() > 7 && s.back() == ')') {
                        size_t op = s.rfind(" (");
                        if (op != std::string::npos && std::sscanf(s.c_str() + op, " (%llu bytes)", &wrote) == 1 && report_ok && !report_running) {
                            std::string f = s.substr(6, op - 6);
                            title = "Wrote `" + file_name_of(f) + "`: " + std::to_string(kv.size()) + " entr" + (kv.size() == 1 ? "y" : "ies") + ", " +
                                    ui::thousands(wrote) + " bytes";
                            continue;
                        }
                    }
                    size_t c = s.find(": ");
                    std::string head = c == std::string::npos ? std::string() : s.substr(0, c);
                    if (l.first == Level::Info && c != std::string::npos &&
                        std::sscanf(s.c_str() + c + 2, "%llu bytes, %llu ops, %llu new bytes", &total, &ops, &fresh) == 3) {
                        std::string v = fresh >= total ? "New: `" + ui::thousands(fresh) + "` bytes."
                                                       : "Copied from your disc: `" + ui::thousands(total - fresh) + "` bytes. New: `" + ui::thousands(fresh) +
                                                             "` bytes.";
                        kv.emplace_back(target_name(head), v);
                        continue;
                    }
                    if (l.first == Level::Info && s.rfind("patch ", 0) == 0 && s.find(" rebuilt from the disc") != std::string::npos && c != std::string::npos) {
                        std::string rest = s.substr(c + 2);
                        size_t op = rest.rfind(" (");
                        unsigned long long n = 0;
                        if (op != std::string::npos && std::sscanf(rest.c_str() + op, " (%llu bytes)", &n) == 1) {
                            kv.emplace_back(target_name(rest.substr(0, op)), "Rebuilt from your disc: `" + ui::thousands(n) + "` bytes, SHA-1 checked.");
                            continue;
                        }
                    }
                    plain.emplace_back(l.first, s);
                }
                if (report_running) {
                    ImGui::AlignTextToFramePadding();
                    ui::icon(ui::Icon::Info, p.dim);
                    ImGui::SameLine(0, ui::px(5));
                    ui::rich(title, -1.0f, ui::Font::BodyBold, p.dim);
                } else {
                    ui::Status st = report_ok ? ui::Status::Ok : ui::Status::Error;
                    ui::icon(report_ok ? ui::Icon::Check : ui::Icon::Error, ui::status_color(st));
                    ImGui::SameLine(0, ui::px(5));
                    ui::rich(title, -1.0f, ui::Font::BodyBold, ui::status_color(st));
                }
                ImGui::Dummy(ImVec2(1, ui::px(1)));
                for (const auto& l : plain) {
                    ImU32 col = l.first == Level::Error ? p.err : l.first == Level::Warn ? p.warn : p.text;
                    ui::rich(mono_numbers(l.second), wrap, ui::Font::Body, col);
                }
                if (!kv.empty() && ui::begin_props("##kv", 150)) {
                    for (const auto& e : kv) {
                        bool dol = e.first.rfind("Game code", 0) == 0;
                        ui::prop_label(e.first.c_str(), dol ? ui::Font::Caption : ui::Font::MonoCaption);
                        ui::rich(mono_numbers(e.second));
                    }
                    ui::end_props();
                }
                if (!verified.empty()) {
                    ui::rich(verified, wrap, ui::Font::Caption, p.dim);
                    ui::tooltip("Copied bytes come from the receiver's own disc, so only the new bytes are in the file.");
                }
                ImGui::EndGroup();
                st->SetFloat(hid, ImGui::GetItemRectSize().y + ui::px(20));
            }
            ui::end_well();
        }
    }
    ui::end_frame();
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
    } else if (verb == "expectstale") { /* patch.expectstale:<entries out of date> */
        if (ctx.pending_out_of_date() != std::atoi(arg.c_str())) {
            ctx.test_fail(std::to_string(ctx.pending_out_of_date()) + " entries out of date, expected " + arg);
        } else {
            ctx.log(Level::Info, "[test-ui] ok: %d out of date", ctx.pending_out_of_date());
        }
    } else if (verb == "expectsuperseded") { /* patch.expectsuperseded:<n> */
        if ((int)ctx.superseded().size() != std::atoi(arg.c_str())) {
            ctx.test_fail(std::to_string(ctx.superseded().size()) + " superseded entries, expected " + arg);
        }
    } else if (verb == "expectorigin") { /* patch.expectorigin:<index>:<tab id or empty>: the tab that built the entry */
        size_t c = arg.find(':');
        int i = std::atoi(arg.c_str());
        const PendingInfo* pi = ctx.pending_info(i);
        std::string want = c == std::string::npos ? std::string() : arg.substr(c + 1);
        if (pi == nullptr || pi->tab != want) {
            ctx.test_fail("entry " + std::to_string(i) + " built by \"" + (pi != nullptr ? pi->tab : std::string("(none)")) + "\", expected \"" + want + "\"");
        }
    } else if (verb == "updateall") {
        ctx.rebuild_out_of_date();
    } else if (verb == "update") { /* patch.update:<index> (the row's Update link) */
        ctx.rebuild_pending(std::atoi(arg.c_str()));
    } else if (verb == "select") { /* patch.select:<index> | old<k> */
        sel_pending = arg.rfind("old", 0) == 0 ? -(std::atoi(arg.c_str() + 3) + 2) : std::atoi(arg.c_str());
    } else if (verb == "selectfile") { /* patch.selectfile:<disc path> */
        const FkDisc* iso = ctx.disc().iso;
        const FkDiscFile* df = iso != nullptr ? fk_disc_find(iso, arg.c_str()) : nullptr;
        if (df == nullptr) {
            return false;
        }
        sel_file = df->entry < 0 ? iso->n_files : (int)(df - iso->files);
    } else if (verb == "filter") {
        std::snprintf(file_filter, sizeof(file_filter), "%s", arg.c_str());
    } else if (verb == "name") {
        std::snprintf(mod_name, sizeof(mod_name), "%s", arg.c_str());
        ctx.set_setting("patch_mod_name", mod_name); /* as the field does */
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

TK_REGISTER_TAB(PatchTab, 90);

} // namespace tk

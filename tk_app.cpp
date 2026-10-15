/*
 * The Falsebound Kingdom Toolkit: the application (tk_tab.h's Context). The window and frame loop, the menu bar, the toolbar
 * row, the tab bar, the status bar and log, the start screen, the open disc (loaded in the background), the settings file
 * (fk_toolkit.ini in the user dir), background jobs, native file dialogs through SDL3 and their test answers, the Patch tab's
 * pending list, and the --test-ui runner. README.md describes the program; the tabs live in tk_tab_*.cpp.
 */
#include "tk_app.h"

#include <imgui.h>

#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/imgui.h>

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "tk_options.h"
#include "port_screenshot.h"

namespace tk {

/* ---- registry ---------------------------------------------------------------------------------------------------------- */

std::vector<TabEntry>& tab_registry()
{
    static std::vector<TabEntry> r;
    return r;
}

TabRegistrar::TabRegistrar(TabFactory factory, int order)
{
    tab_registry().push_back({ factory, order });
}

Options& options()
{
    static Options o;
    return o;
}

namespace {

namespace fs = std::filesystem;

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

fs::path u8path(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

void open_in_shell(const std::string& path)
{
#ifdef _WIN32
    int wn = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)std::max(wn, 1), L'\0');

    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w.data(), wn);
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    (void)path;
#endif
}

/* ---- settings ---------------------------------------------------------------------------------------------------------- */

struct Settings {
    std::string file;
    std::vector<std::pair<std::string, std::string>> kv;

    const std::string* find(const std::string& k) const
    {
        for (const auto& p : kv) {
            if (p.first == k) {
                return &p.second;
            }
        }
        return nullptr;
    }
    void set(const std::string& k, const std::string& v)
    {
        for (auto& p : kv) {
            if (p.first == k) {
                p.second = v;
                return;
            }
        }
        kv.emplace_back(k, v);
    }
    static bool read(const fs::path& path, std::vector<std::pair<std::string, std::string>>& out)
    {
        std::ifstream f(path);
        std::string line;

        if (!f) {
            return false;
        }
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty() || line[0] == '#') {
                continue;
            }
            size_t eq = line.find('=');
            if (eq != std::string::npos) {
                out.emplace_back(line.substr(0, eq), line.substr(eq + 1));
            }
        }
        return true;
    }
    /* fk_toolkit.ini in the user dir; on the first run the former viewer's fk_modelview.ini (same folder with --user-dir, else the
     * viewer's own per-user folder next to this one) is taken over. The old file is left as it is. */
    void load(const std::string& user_dir, bool default_user_dir, std::string& note)
    {
        fs::path dir = u8path(user_dir);

        {
            auto u8 = (dir / "fk_toolkit.ini").u8string();
            file.assign(u8.begin(), u8.end());
        }
        if (read(dir / "fk_toolkit.ini", kv)) {
            return;
        }
        std::vector<fs::path> old = { dir / "fk_modelview.ini" };
        if (default_user_dir) {
            fs::path base = dir.has_filename() ? dir : dir.parent_path(); /* SDL's pref path ends with a separator */

            old.push_back(base.parent_path() / "fk_modelview" / "fk_modelview.ini"); /* <prefs>/fk_toolkit -> <prefs>/fk_modelview */
        }
        for (const fs::path& p : old) {
            std::vector<std::pair<std::string, std::string>> o;

            if (read(p, o)) {
                kv = o;
                auto u8 = p.u8string();
                note = "settings taken over from " + std::string(u8.begin(), u8.end());
                save();
                return;
            }
        }
    }
    void save() const
    {
        if (file.empty()) {
            return;
        }
        std::ofstream f(u8path(file), std::ios::trunc);

        f << "# Falsebound Kingdom Toolkit settings (fk_toolkit only)\n";
        for (const auto& p : kv) {
            f << p.first << "=" << p.second << "\n";
        }
    }
};

/* ---- jobs -------------------------------------------------------------------------------------------------------------- */

struct LogLine {
    Level level;
    std::string text;
};

struct JobImpl;

struct Incoming {
    std::mutex m;
    std::vector<LogLine> lines;
} g_incoming;

struct JobImpl : public Job {
    JobSpec spec;
    std::thread th;
    std::atomic<bool> finished{ false };
    std::atomic<bool> cancel{ false };
    std::atomic<double> frac{ 0.0 };
    bool ok = false;
    std::mutex m;
    std::string text;
    std::vector<std::pair<Level, std::string>> report;
    FkProgress fkp{};
    FkLog fkl{};

    JobImpl()
    {
        fkp.fn = [](void* ctx, uint64_t done, uint64_t total) {
            JobImpl* j = (JobImpl*)ctx;

            j->frac = total != 0 ? (double)done / (double)total : 0.0;
            j->fkp.cancel = j->cancel ? 1 : 0;
        };
        fkp.ctx = this;
        fkl.fn = [](void* ctx, int level, const char* line) {
            ((JobImpl*)ctx)->log(level >= FK_ERROR ? Level::Error : level == FK_WARN ? Level::Warn : Level::Info, line);
        };
        fkl.ctx = this;
    }
    void progress(double fraction, const std::string& t) override
    {
        frac = fraction;
        if (!t.empty()) {
            std::lock_guard<std::mutex> lock(m);
            text = t;
        }
    }
    bool cancelled() const override { return cancel; }
    void log(Level level, const std::string& line) override
    {
        {
            std::lock_guard<std::mutex> lock(m);
            report.emplace_back(level, line);
        }
        std::lock_guard<std::mutex> lock(g_incoming.m);
        g_incoming.lines.push_back({ level, line });
    }
    FkProgress* fk_progress() override
    {
        fkp.cancel = cancel ? 1 : 0;
        return &fkp;
    }
    const FkLog* fk_log() override { return &fkl; }
};

/* ---- dialogs ----------------------------------------------------------------------------------------------------------- */

struct DialogAnswer {
    std::mutex m;
    bool ready = false;
    bool ok = false;
    std::string path, error;
} g_dlg;

void SDLCALL on_dialog(void*, const char* const* list, int)
{
    std::lock_guard<std::mutex> lock(g_dlg.m);

    g_dlg.ready = true;
    g_dlg.ok = false;
    g_dlg.path.clear();
    g_dlg.error.clear();
    if (list == nullptr) {
        g_dlg.error = SDL_GetError();
    } else if (list[0] != nullptr) {
        g_dlg.ok = true;
        g_dlg.path = list[0];
    }
}

/* ---- the loaded disc (built by the load job) ---------------------------------------------------------------------------- */

struct Loaded {
    Disc d;
    std::string error;
    std::string warning;
};

void free_disc(Disc& d)
{
    if (d.cat != nullptr) {
        mv_catalog_free(d.cat);
    }
    if (d.mv != nullptr) {
        mv_disc_close(d.mv);
    }
    if (d.iso != nullptr) {
        fk_disc_close(d.iso);
        delete d.iso;
    }
    d = Disc();
}

} // namespace

/* ======================================================================================================================== */

struct App::Impl : public Context {
    Options& opt = options();
    std::vector<std::unique_ptr<Tab>> tabs;
    int current = 0;
    int select_req = -1; /* a tab selected by code (applied with ImGuiTabItemFlags_SetSelected) */

    Disc disc_;
    bool disc_open = false;
    bool loading = false;
    std::string loading_path;
    std::shared_ptr<Loaded> pending_install;
    bool closing = false;
    std::string open_error; /* shown on the start screen */
    bool show_error_popup = false;
    unsigned installs = 0, popup_installs = 0; /* discs installed so far / when the error popup opened */

    Settings settings;
    std::string user_dir_;

    std::deque<LogLine> log_lines;
    size_t log_total = 0;     /* lines ever logged (the test runner's expect cursor counts these) */
    std::vector<std::string> test_log; /* every line, for expect: */
    bool show_log = false;
    bool show_about = false, show_docs = false;
    bool show_metrics = false;

    std::vector<std::unique_ptr<JobImpl>> jobs;
    JobImpl* engine_job = nullptr;

    /* dialogs */
    bool dlg_open = false;
    std::string dlg_id;
    std::function<void(Context&, const std::string&)> dlg_cb;
    std::vector<std::string> dlg_filter_store;
    std::vector<SDL_DialogFileFilter> dlg_filters;
    std::string dlg_start;
    std::map<std::string, int> test_pick_used;

    FkJob pending_{};
    unsigned pending_gen = 0;

    /* layout of the current frame (window pixels) */
    float vp_x = 0, vp_y = 0, vp_w = 0, vp_h = 0;
    float panel_w = 380.0f;

    /* test runner */
    std::vector<std::string> test_acts;
    size_t test_pos = 0;
    int test_wait = 20;
    int test_failures = 0;
    int cancel_countdown = 0;
    size_t expect_cursor = 0;
    bool testing_ = false;

    bool exiting = false;
    int exit_code = 0;
    std::string title_shown;
    std::map<std::string, std::pair<bool, std::chrono::steady_clock::time_point>> exists_cache; /* recent images on the start screen */

    /* ---- Context ---- */
    bool has_disc() const override { return disc_open; }
    const Disc& disc() const override { return disc_; }
    Disc& disc_mut() override { return disc_; }

    void open_iso(const std::string& path) override;
    void open_iso_dialog() override;
    void close_iso() override;

    std::string setting(const std::string& key, const std::string& def = std::string()) const override
    {
        const std::string* v = settings.find(key);
        return v != nullptr ? *v : def;
    }
    void set_setting(const std::string& key, const std::string& value) override
    {
        const std::string* v = settings.find(key);
        if (v != nullptr && *v == value) {
            return;
        }
        settings.set(key, value);
        settings.save();
    }
    const std::string& user_dir() const override { return user_dir_; }

    void log(Level level, const char* fmt, ...) override
    {
        char line[2048];
        va_list ap;

        va_start(ap, fmt);
        std::vsnprintf(line, sizeof(line), fmt, ap);
        va_end(ap);
        add_log(level, line);
    }
    void add_log(Level level, const std::string& text)
    {
        std::printf("%s%s\n", level == Level::Error ? "error: " : level == Level::Warn ? "warning: " : "", text.c_str());
        log_lines.push_back({ level, text });
        while (log_lines.size() > 4000) {
            log_lines.pop_front();
        }
        log_total++;
        if (testing_) {
            test_log.push_back(text);
        }
    }

    bool start_job(JobSpec spec) override;
    bool job_running() const override { return !jobs.empty(); }
    bool engine_busy() const override { return engine_job != nullptr; }

    void open_file_dialog(const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                          std::function<void(Context&, const std::string&)> on_pick) override
    {
        show_dialog(0, id, title, filters, start, std::move(on_pick));
    }
    void save_file_dialog(const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                          std::function<void(Context&, const std::string&)> on_pick) override
    {
        show_dialog(1, id, title, filters, start, std::move(on_pick));
    }
    void folder_dialog(const char* id, const char* title, const std::string& start, std::function<void(Context&, const std::string&)> on_pick) override
    {
        show_dialog(2, id, title, {}, start, std::move(on_pick));
    }
    bool dialog_open() const override { return dlg_open; }
    void show_dialog(int kind, const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                     std::function<void(Context&, const std::string&)> on_pick);
    void poll_dialog();

    FkJob& pending() override { return pending_; }
    bool add_pending(const std::string& disc_path, int record, const uint8_t* data, size_t size, const std::string& source) override;
    void pending_changed() override { pending_gen++; }

    void select_tab(const char* id) override
    {
        for (size_t i = 0; i < tabs.size(); i++) {
            if (std::strcmp(tabs[i]->id(), id) == 0) {
                select_req = (int)i;
                current = (int)i;
            }
        }
    }
    Tab* find_tab(const char* id) override
    {
        for (auto& t : tabs) {
            if (std::strcmp(t->id(), id) == 0) {
                return t.get();
            }
        }
        return nullptr;
    }
    void viewport_rect(float& x, float& y, float& w, float& h) const override
    {
        x = vp_x;
        y = vp_y;
        w = vp_w;
        h = vp_h;
    }
    void test_fail(const std::string& why) override
    {
        test_failures++;
        add_log(Level::Error, "[test-ui] FAIL: " + why);
    }
    bool testing() const override { return testing_; }
    void request_exit(int code) override
    {
        exit_code = code;
        exiting = true;
    }

    /* ---- app ---- */
    void init_settings(const char* aurora_user_path);
    void install_disc(std::shared_ptr<Loaded> ld);
    void do_close();
    void poll_jobs();
    void cancel_all_jobs();
    void remember_recent(const std::string& path);
    std::vector<std::string> recent() const;

    void draw_menu();
    void draw_top(float y0, float& height);
    void draw_status(float& height);
    void draw_start_screen(float x, float y, float w, float h);
    void draw_log_window();
    void draw_about();
    void draw_error_popup();
    void update_title();

    void test_step();
    bool run_test_action(const std::string& action);
    bool test_ready();

    int run_loop();
};

/* ---- disc --------------------------------------------------------------------------------------------------------------- */

/* Opens the disc and builds everything a tab may need (no HSD: safe on a worker thread). A plain image (the GameCube disc magic at 0x1C)
 * is checked by fk_iso first: game id, the bounds of main.dol and the file system table, the SHA-1 of main.dol; only then nod reads it
 * (nod aborts the process on some malformed images). Anything else (RVZ, other compressed formats, junk) goes to nod directly. */
static std::shared_ptr<Loaded> load_disc(const std::string& path, bool verify, Job* job)
{
    static const uint8_t magic[4] = { 0xC2, 0x33, 0x9F, 0x3D };
    auto ld = std::make_shared<Loaded>();
    char err[400] = "";
    Disc& d = ld->d;

    d.path = path;
    d.name = file_name_of(path);
    if (job != nullptr) {
        job->progress(0.1, "checking the disc header and main.dol");
    }
    {
        FkDisc* fk = new FkDisc();
        std::string why;
        FkLog first_error{};

        first_error.fn = [](void* ctx, int level, const char* line) {
            if (level >= FK_ERROR && ((std::string*)ctx)->empty()) {
                *(std::string*)ctx = line;
            }
        };
        first_error.ctx = &why;
        uint8_t head[0x20] = {};
        {
            std::ifstream f(u8path(path), std::ios::binary);

            if (!f) {
                ld->error = "cannot open the file";
                delete fk;
                return ld;
            }
            f.read((char*)head, sizeof(head));
        }
        if (std::memcmp(head + 0x1C, magic, 4) == 0) {
            if (!fk_disc_open(fk, path.c_str(), verify ? 1 : 0, &first_error)) {
                std::string w = why;
                size_t c = w.find(": "); /* fk_iso starts its messages with the path */
                ld->error = c != std::string::npos && w.compare(0, c, path) == 0 ? w.substr(c + 2) : w;
                if (ld->error.empty()) {
                    ld->error = "not a readable GameCube image";
                }
                delete fk;
                return ld;
            }
            d.iso = fk;
            d.game_id = fk->game_id;
            d.dol_sha1 = fk->dol_sha1;
            d.size = fk->size;
            d.retail = fk->is_retail != 0;
        } else {
            delete fk; /* a compressed image (RVZ...) that nod reads but the patcher cannot */
        }
    }
    if (job != nullptr) {
        job->progress(0.3, "opening the disc");
    }
    d.mv = mv_disc_open(path.c_str(), verify ? 1 : 0, err, sizeof(err));
    if (d.mv == nullptr) {
        ld->error = err[0] != '\0' ? err : "cannot open the disc image";
        free_disc(d);
        return ld;
    }
    if (err[0] != '\0') {
        ld->warning = err;
    }
    if (d.iso == nullptr) {
        d.game_id = verify ? "GYFEA4" : "?";
        d.dol_sha1 = verify ? FK_DOL_SHA1 : "";
        d.retail = verify;
        std::error_code ec;
        d.size = (uint64_t)fs::file_size(u8path(path), ec);
    }
    if (job != nullptr) {
        job->progress(0.6, "listing the model archives and texture files");
    }
    d.cat = mv_catalog_build(d.mv);
    if (d.cat == nullptr || d.cat->n == 0) {
        ld->error = "the disc has none of the archives of Yu-Gi-Oh! The Falsebound Kingdom";
        free_disc(d);
        return ld;
    }
    if (job != nullptr) {
        job->progress(1.0, "done");
    }
    return ld;
}

void App::Impl::open_iso(const std::string& path)
{
    if (loading) {
        log(Level::Warn, "a disc is being opened already");
        return;
    }
    loading = true;
    loading_path = path;
    open_error.clear();
    log(Level::Info, "opening %s", path.c_str());
    JobSpec s;
    auto result = std::make_shared<std::shared_ptr<Loaded>>();
    bool verify = opt.verify;

    s.title = "Opening " + file_name_of(path);
    s.work = [path, verify, result](Job& j) {
        *result = load_disc(path, verify, &j);
        return (*result)->error.empty();
    };
    s.done = [this, result, path](Context&, bool ok, bool, const std::vector<std::pair<Level, std::string>>&) {
        loading = false;
        if (!ok || !*result) {
            open_error = "Cannot open " + file_name_of(path) + ": " + (*result ? (*result)->error : std::string("cancelled"));
            add_log(Level::Error, open_error);
            show_error_popup = true;
            return;
        }
        if (!(*result)->warning.empty()) {
            add_log(Level::Warn, (*result)->warning);
        }
        pending_install = *result;
        if (disc_open) {
            cancel_all_jobs(); /* the swap waits for them */
        }
    };
    start_job(std::move(s));
}

void App::Impl::open_iso_dialog()
{
    std::string start = setting("last_iso");

    open_file_dialog("open_iso", "Open the Yu-Gi-Oh! The Falsebound Kingdom disc image",
                     { { "GameCube disc image (*.iso, *.gcm)", "iso;gcm" }, { "All files", "*" } }, start.empty() ? std::string() : folder_of(start),
                     [](Context& c, const std::string& p) { c.open_iso(p); });
}

void App::Impl::close_iso()
{
    if (!disc_open || closing) {
        return;
    }
    closing = true;
    cancel_all_jobs();
}

void App::Impl::do_close()
{
    for (auto& t : tabs) {
        t->on_disc_closing(*this);
    }
    fk_job_clear(&pending_);
    pending_changed();
    log(Level::Info, "closed %s", disc_.name.c_str());
    free_disc(disc_);
    disc_open = false;
    closing = false;
}

void App::Impl::install_disc(std::shared_ptr<Loaded> ld)
{
    if (disc_open) {
        do_close();
    }
    disc_ = ld->d;
    ld->d = Disc(); /* ownership moved */
    disc_open = true;
    installs++;
    remember_recent(disc_.path);
    log(Level::Info, "opened %s: %s, main.dol %s%s, %d catalogue entries%s", disc_.name.c_str(), disc_.game_id.c_str(),
        disc_.dol_sha1.empty() ? "(not read)" : disc_.dol_sha1.c_str(), disc_.retail ? " (retail)" : " (NOT the retail one)", disc_.cat->n,
        disc_.iso != nullptr ? "" : "; not a plain image: patching is not available");
    for (auto& t : tabs) {
        t->on_disc_opened(*this);
    }
    /* the image SHA-1 (about 1.4 GB read) in the background */
    if (disc_.iso != nullptr) {
        JobSpec s;
        auto hex = std::make_shared<std::string>();
        std::string path = disc_.path;

        s.title = "Image SHA-1";
        s.work = [path, hex](Job& j) {
            FkDisc d;
            char h[41];

            if (!fk_disc_open(&d, path.c_str(), 0, j.fk_log())) {
                return false;
            }
            bool ok = fk_disc_image_sha1(&d, h, j.fk_progress(), j.fk_log()) != 0;
            fk_disc_close(&d);
            if (ok) {
                *hex = h;
            }
            return ok;
        };
        s.done = [this, hex, path](Context&, bool ok, bool, const std::vector<std::pair<Level, std::string>>&) {
            if (ok && disc_open && disc_.path == path) {
                disc_.image_sha1 = *hex;
                log(Level::Info, "image SHA-1 %s%s", hex->c_str(), *hex == FK_REF_ISO_SHA1 ? " (the decomp's reference dump)" : "");
            }
        };
        start_job(std::move(s));
    }
}

void App::Impl::remember_recent(const std::string& path)
{
    std::vector<std::string> r = recent();
    std::string joined;

    r.erase(std::remove(r.begin(), r.end(), path), r.end());
    r.insert(r.begin(), path);
    if (r.size() > 8) {
        r.resize(8);
    }
    for (size_t i = 0; i < r.size(); i++) {
        joined += (i ? "|" : "") + r[i];
    }
    set_setting("recent_isos", joined);
    set_setting("last_iso", path);
}

std::vector<std::string> App::Impl::recent() const
{
    std::vector<std::string> r;
    std::string s = setting("recent_isos");
    size_t p = 0;

    while (p < s.size()) {
        size_t q = s.find('|', p);
        if (q == std::string::npos) {
            q = s.size();
        }
        if (q > p) {
            r.push_back(s.substr(p, q - p));
        }
        p = q + 1;
    }
    return r;
}

/* ---- jobs --------------------------------------------------------------------------------------------------------------- */

bool App::Impl::start_job(JobSpec spec)
{
    if (spec.engine && engine_job != nullptr) {
        log(Level::Warn, "\"%s\" waits: \"%s\" is still running", spec.title.c_str(), engine_job->spec.title.c_str());
        return false;
    }
    auto j = std::make_unique<JobImpl>();
    JobImpl* raw = j.get();

    j->spec = std::move(spec);
    if (raw->spec.engine) {
        engine_job = raw;
    }
    raw->th = std::thread([raw]() {
        raw->ok = raw->spec.work ? raw->spec.work(*raw) : true;
        raw->finished = true;
    });
    jobs.push_back(std::move(j));
    return true;
}

void App::Impl::cancel_all_jobs()
{
    for (auto& j : jobs) {
        j->cancel = true;
        j->fkp.cancel = 1;
    }
}

void App::Impl::poll_jobs()
{
    {
        std::vector<LogLine> in;
        {
            std::lock_guard<std::mutex> lock(g_incoming.m);
            in.swap(g_incoming.lines);
        }
        for (auto& l : in) {
            add_log(l.level, l.text);
        }
    }
    for (size_t i = 0; i < jobs.size();) {
        JobImpl* j = jobs[i].get();

        if (!j->finished) {
            i++;
            continue;
        }
        j->th.join();
        if (engine_job == j) {
            engine_job = nullptr;
        }
        std::unique_ptr<JobImpl> owned = std::move(jobs[i]);
        jobs.erase(jobs.begin() + (long)i);
        if (owned->spec.done) {
            std::vector<std::pair<Level, std::string>> rep;
            {
                std::lock_guard<std::mutex> lock(owned->m);
                rep = owned->report;
            }
            owned->spec.done(*this, owned->ok, owned->cancel.load(), rep);
        }
        if (!owned->ok && owned->cancel && !owned->spec.done) {
            log(Level::Warn, "%s: cancelled", owned->spec.title.c_str());
        }
    }
    if (pending_install && jobs.empty()) {
        std::shared_ptr<Loaded> ld = std::move(pending_install);
        install_disc(ld);
    }
    if (closing && jobs.empty()) {
        do_close();
    }
}

/* ---- dialogs ------------------------------------------------------------------------------------------------------------ */

void App::Impl::show_dialog(int kind, const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                            std::function<void(Context&, const std::string&)> on_pick)
{
    if (dlg_open) {
        log(Level::Warn, "a file dialog is open already");
        return;
    }
    dlg_open = true;
    dlg_id = id;
    dlg_cb = std::move(on_pick);
    {
        std::lock_guard<std::mutex> lock(g_dlg.m);
        g_dlg.ready = false;
    }
    /* test answers: TK_TEST_PICK_<ID> (MV_TEST_PICK for the export folder, the former viewer's hook) */
    std::string env = "TK_TEST_PICK_";
    for (const char* p = id; *p; p++) {
        env += (char)std::toupper((unsigned char)*p);
    }
    const char* answer = std::getenv(env.c_str());
    if (answer == nullptr && std::strcmp(id, "export_dir") == 0) {
        answer = std::getenv("MV_TEST_PICK");
    }
    if (answer != nullptr || testing_) {
        std::string all = answer != nullptr ? answer : "cancel", one;
        int n = test_pick_used[id]++;
        size_t p = 0;

        for (int k = 0; k <= n; k++) {
            size_t q = all.find('|', p);
            one = all.substr(p, q == std::string::npos ? std::string::npos : q - p);
            if (q == std::string::npos) {
                break; /* the last answer repeats */
            }
            p = q + 1;
        }
        if (answer == nullptr) {
            log(Level::Warn, "[test-ui] dialog %s has no %s: cancelled (a test run never opens a native dialog)", id, env.c_str());
        } else {
            log(Level::Info, "[test-ui] dialog %s answered: %s", id, one.c_str());
        }
        std::thread([one]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            const char* list[2] = { one.c_str(), nullptr };
            const char* none[1] = { nullptr };

            on_dialog(nullptr, one == "cancel" ? none : list, 0);
        }).detach();
        return;
    }
    dlg_filter_store.clear();
    dlg_filters.clear();
    for (const FileFilter& f : filters) {
        dlg_filter_store.push_back(f.name);
        dlg_filter_store.push_back(f.pattern);
    }
    for (size_t i = 0; i < filters.size(); i++) {
        dlg_filters.push_back({ dlg_filter_store[i * 2].c_str(), dlg_filter_store[i * 2 + 1].c_str() });
    }
    dlg_start = start;
    /* SDL_ShowOpenFileDialog / SDL_ShowSaveFileDialog / SDL_ShowOpenFolderDialog with a title: the same call through its properties.
     * Parented to the toolkit's window; SDL copies the properties, the filters stay alive in dlg_filters until the answer. */
    SDL_PropertiesID props = SDL_CreateProperties();

    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, aurora_get_window());
    if (!dlg_filters.empty()) {
        SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, dlg_filters.data());
        SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, (Sint64)dlg_filters.size());
    }
    if (!dlg_start.empty()) {
        SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, dlg_start.c_str());
    }
    SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
    if (title != nullptr && title[0] != '\0') {
        SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title);
    }
    SDL_ShowFileDialogWithProperties(kind == 0 ? SDL_FILEDIALOG_OPENFILE : kind == 1 ? SDL_FILEDIALOG_SAVEFILE : SDL_FILEDIALOG_OPENFOLDER, on_dialog,
                                     nullptr, props);
    SDL_DestroyProperties(props);
}

void App::Impl::poll_dialog()
{
    bool ready, ok;
    std::string path, error;

    {
        std::lock_guard<std::mutex> lock(g_dlg.m);
        ready = g_dlg.ready;
        ok = g_dlg.ok;
        path = g_dlg.path;
        error = g_dlg.error;
        g_dlg.ready = false;
    }
    if (!ready || !dlg_open) {
        return;
    }
    dlg_open = false;
    auto cb = std::move(dlg_cb);
    dlg_cb = nullptr;
    if (!ok) {
        if (!error.empty()) {
            log(Level::Error, "the file dialog failed: %s", error.c_str());
        } else {
            log(Level::Info, "nothing chosen (%s)", dlg_id.c_str());
        }
        return;
    }
    if (cb) {
        cb(*this, path);
    }
}

/* ---- pending list ------------------------------------------------------------------------------------------------------- */

bool App::Impl::add_pending(const std::string& disc_path, int record, const uint8_t* data, size_t size, const std::string& source)
{
    char why[400];

    if (!disc_open || disc_.iso == nullptr) {
        log(Level::Error, "the pending list needs a plain disc image (.iso/.gcm) open");
        return false;
    }
    if (!fk_repl_check(disc_.iso, disc_path.c_str(), record, size, why, sizeof(why))) {
        log(Level::Error, "not added: %s", why);
        return false;
    }
    const FkDiscFile* df = fk_disc_find(disc_.iso, disc_path.c_str());
    uint8_t* copy = (uint8_t*)std::malloc(size + 1);

    std::memcpy(copy, data, size);
    fk_job_add(&pending_, df->path, record, copy, size, source.c_str());
    pending_changed();
    if (record >= 0) {
        log(Level::Info, "pending: %s record %d (%zu bytes) from %s", df->path, record, size, source.c_str());
    } else {
        log(Level::Info, "pending: %s (%zu bytes) from %s", df->path, size, source.c_str());
    }
    return true;
}

/* ---- settings ----------------------------------------------------------------------------------------------------------- */

void App::Impl::init_settings(const char* aurora_user_path)
{
    std::string note;

    user_dir_ = aurora_user_path != nullptr ? aurora_user_path : "";
    if (user_dir_.empty()) {
        return;
    }
    settings.load(user_dir_, opt.user_dir.empty(), note);
    if (!note.empty()) {
        log(Level::Info, "%s", note.c_str());
    }
    std::string pw = setting("panel_width");
    if (!pw.empty()) {
        panel_w = std::max(260.0f, std::min(900.0f, (float)std::atof(pw.c_str())));
    }
}

/* ---- UI ----------------------------------------------------------------------------------------------------------------- */

void App::Impl::update_title()
{
    std::string t = "Falsebound Kingdom Toolkit";

    if (disc_open) {
        t += " - " + disc_.name;
    }
    if (t != title_shown) {
        SDL_SetWindowTitle(aurora_get_window(), t.c_str());
        title_shown = t;
    }
}

void App::Impl::draw_menu()
{
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    Tab* cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();

    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open ISO...", "Ctrl+O", false, !loading && !dlg_open)) {
            open_iso_dialog();
        }
        if (ImGui::BeginMenu("Recent", !recent().empty() && !loading)) {
            for (const std::string& r : recent()) {
                if (ImGui::MenuItem(r.c_str())) {
                    open_iso(r);
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear the list")) {
                set_setting("recent_isos", "");
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Close ISO", nullptr, false, disc_open && !closing)) {
            close_iso();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit")) {
            exiting = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Log", nullptr, &show_log);
        ImGui::SetNextItemWidth(160);
        if (ImGui::SliderFloat("##panelw", &panel_w, 260.0f, 900.0f, "panel width %.0f")) {
            set_setting("panel_width", std::to_string((int)panel_w));
        }
        if (cur != nullptr) {
            ImGui::Separator();
            cur->view_menu(*this);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        for (size_t i = 0; i < tabs.size(); i++) {
            if (ImGui::MenuItem(tabs[i]->title(), nullptr, (int)i == current)) {
                select_tab(tabs[i]->id());
            }
        }
        ImGui::Separator();
        if (cur != nullptr) {
            cur->tools_menu(*this);
        }
        if (ImGui::MenuItem("Open the settings folder", nullptr, false, !user_dir_.empty())) {
            open_in_shell(user_dir_);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("About")) {
            show_about = true;
        }
        if (ImGui::MenuItem("Where the documentation is")) {
            show_docs = true;
        }
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false) && !loading && !dlg_open) {
        open_iso_dialog();
    }
}

void App::Impl::draw_top(float y0, float& height)
{
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(0, y0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, 0));
    ImGui::Begin("##top", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    /* toolbar: the app's actions, then the current tab's */
    ImGui::BeginDisabled(loading || dlg_open);
    if (ImGui::Button("Open ISO...")) {
        open_iso_dialog();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!disc_open || closing);
    if (ImGui::Button("Close ISO")) {
        close_iso();
    }
    ImGui::EndDisabled();
    if (!tabs.empty() && (disc_open || !tabs[(size_t)current]->needs_disc())) {
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        tabs[(size_t)current]->toolbar(*this);
    }
    /* tabs */
    if (ImGui::BeginTabBar("##tabs")) {
        for (size_t i = 0; i < tabs.size(); i++) {
            ImGuiTabItemFlags fl = select_req == (int)i ? ImGuiTabItemFlags_SetSelected : 0;

            if (ImGui::BeginTabItem(tabs[i]->title(), nullptr, fl)) {
                if (select_req < 0 || select_req == (int)i) {
                    current = (int)i;
                }
                ImGui::EndTabItem();
            }
        }
        select_req = -1;
        ImGui::EndTabBar();
    }
    height = ImGui::GetWindowHeight();
    ImGui::End();
}

void App::Impl::draw_status(float& height)
{
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiStyle& st = ImGui::GetStyle();
    float h = ImGui::GetFrameHeight() + st.WindowPadding.y * 2.0f;

    height = h;
    ImGui::SetNextWindowPos(ImVec2(0, io.DisplaySize.y - h));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, h));
    ImGui::Begin("##status", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    for (auto& j : jobs) {
        std::string t;
        {
            std::lock_guard<std::mutex> lock(j->m);
            t = j->text;
        }
        ImGui::PushID(j.get());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(j->spec.title.c_str());
        ImGui::SameLine();
        ImGui::ProgressBar((float)j->frac.load(), ImVec2(160, 0), t.empty() ? nullptr : t.c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(j->cancel);
        if (ImGui::SmallButton("Cancel")) {
            j->cancel = true;
            j->fkp.cancel = 1;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::PopID();
    }
    if (!log_lines.empty()) {
        const LogLine& l = log_lines.back();
        ImVec4 col = l.level == Level::Error ? ImVec4(1.0f, 0.45f, 0.4f, 1) : l.level == Level::Warn ? ImVec4(1.0f, 0.8f, 0.3f, 1) : ImVec4(0.75f, 0.75f, 0.75f, 1);

        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(col, "%s", l.text.c_str());
        if (ImGui::IsItemClicked()) {
            show_log = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Click for the log");
        }
    }
    ImGui::End();
}

void App::Impl::draw_start_screen(float x, float y, float w, float h)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::Begin("##start", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
    float col_w = std::min(640.0f, w - 40.0f);
    ImGui::SetCursorPos(ImVec2(std::max(20.0f, (w - col_w) * 0.5f), 40.0f));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col_w);
    ImGui::SetWindowFontScale(1.4f);
    ImGui::TextUnformatted("Falsebound Kingdom Toolkit");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextDisabled("Models, imports and disc patches for Yu-Gi-Oh! The Falsebound Kingdom (GameCube, USA, GYFEA4).");
    ImGui::Spacing();
    ImGui::TextWrapped("Open your own disc image to start. The toolkit only reads it: patched copies, mod folders and patch files are always new files.");
    ImGui::Spacing();
    if (loading) {
        ImGui::Text("Opening %s ...", file_name_of(loading_path).c_str());
        for (auto& j : jobs) {
            if (j->spec.title.rfind("Opening", 0) == 0) {
                std::string t;
                {
                    std::lock_guard<std::mutex> lock(j->m);
                    t = j->text;
                }
                ImGui::ProgressBar((float)j->frac.load(), ImVec2(col_w, 0), t.c_str());
            }
        }
    } else {
        ImGui::BeginDisabled(dlg_open);
        if (ImGui::Button("Open ISO...", ImVec2(200, 36))) {
            open_iso_dialog();
        }
        ImGui::EndDisabled();
    }
    if (!open_error.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1), "%s", open_error.c_str());
    }
    std::vector<std::string> rec = recent();
    if (!rec.empty()) {
        ImGui::Spacing();
        ImGui::SeparatorText("Recent");
        ImGui::BeginDisabled(loading);
        for (size_t i = 0; i < rec.size(); i++) {
            std::error_code ec;
            bool there;
            {
                /* looked up at most every 3 s (a recent image on a slow or missing drive must not stall the frame) */
                auto now = std::chrono::steady_clock::now();
                auto it = exists_cache.find(rec[i]);

                if (it == exists_cache.end() || now - it->second.second > std::chrono::seconds(3)) {
                    exists_cache[rec[i]] = { fs::exists(u8path(rec[i]), ec), now };
                }
                there = exists_cache[rec[i]].first;
            }

            ImGui::PushID((int)i);
            if (ImGui::Selectable(file_name_of(rec[i]).c_str(), false, there ? 0 : ImGuiSelectableFlags_Disabled)) {
                open_iso(rec[i]);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s%s", folder_of(rec[i]).c_str(), there ? "" : "  (missing)");
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        bool reopen = setting("reopen_last", "1") == "1";
        if (ImGui::Checkbox("Reopen the last ISO when the toolkit starts", &reopen)) {
            set_setting("reopen_last", reopen ? "1" : "0");
        }
    }
    ImGui::Spacing();
    ImGui::SeparatorText("Tabs");
    for (auto& t : tabs) {
        ImGui::BulletText("%s", t->title());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::End();
}

void App::Impl::draw_log_window()
{
    if (!show_log) {
        return;
    }
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.6f, io.DisplaySize.y * 0.4f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.2f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Log", &show_log)) {
        if (ImGui::SmallButton("Clear")) {
            log_lines.clear();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy")) {
            std::string all;
            for (auto& l : log_lines) {
                all += l.text + "\n";
            }
            ImGui::SetClipboardText(all.c_str());
        }
        ImGui::BeginChild("##lines", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        for (auto& l : log_lines) {
            ImVec4 col = l.level == Level::Error ? ImVec4(1.0f, 0.45f, 0.4f, 1) : l.level == Level::Warn ? ImVec4(1.0f, 0.8f, 0.3f, 1) : ImVec4(0.85f, 0.85f, 0.85f, 1);
            ImGui::TextColored(col, "%s", l.text.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void App::Impl::draw_about()
{
    ImGuiIO& io = ImGui::GetIO();

    if (show_about) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(560, 0));
        if (ImGui::Begin("About the Falsebound Kingdom Toolkit", &show_about, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextWrapped("Falsebound Kingdom Toolkit (fk_toolkit): a model viewer and extractor, a model importer and a disc patcher for "
                               "Yu-Gi-Oh! The Falsebound Kingdom (GameCube, USA, GYFEA4), built on the game's decompilation and its PC port "
                               "(the game's own HSD library draws the models, through Aurora).");
            ImGui::Spacing();
            ImGui::TextWrapped("It reads your own disc image and never writes to it. Exports, imported archives and patched images contain the "
                               "game's data: keep them private. Share .fkp patch files, which carry only your own changes.");
            ImGui::Spacing();
            ImGui::TextDisabled("Tabs: ");
            for (auto& t : tabs) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", t->title());
            }
            ImGui::TextDisabled("Command-line twin of the Patch tab: fk_isotool. Dear ImGui %s.", ImGui::GetVersion());
        }
        ImGui::End();
    }
    if (show_docs) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(620, 0));
        if (ImGui::Begin("Documentation", &show_docs, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextWrapped("The documentation is in the toolkit's repository (port/toolkit in the PC port's checkout):");
            ImGui::BulletText("README.md: what the toolkit is, how to start it, every tab, the command-line options and test hooks");
            ImGui::BulletText("IMPORT.md: importing a model from Blender (glTF), the archive writer, disc patches and .fkp files");
            ImGui::BulletText("isotool/fk_iso.h: the patcher library; fk_isotool: the command-line twin of the Patch tab");
            ImGui::BulletText("tk_tab.h: writing a new tab");
            ImGui::TextWrapped("The PC port's mod folders are described in port/docs/mods.md of the port.");
            ImGui::Spacing();
            ImGui::TextDisabled("Settings file: %s", settings.file.empty() ? "(none)" : settings.file.c_str());
        }
        ImGui::End();
    }
}

void App::Impl::draw_error_popup()
{
    if (show_error_popup) {
        ImGui::OpenPopup("Cannot open the disc");
        popup_installs = installs;
        show_error_popup = false;
    }
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520, 0));
    if (ImGui::BeginPopupModal("Cannot open the disc", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextWrapped("%s", open_error.c_str());
        ImGui::Spacing();
        ImGui::TextWrapped("The toolkit needs Yu-Gi-Oh! The Falsebound Kingdom for the GameCube, USA version (game id GYFEA4), as a plain "
                           ".iso/.gcm image made from your own disc (patching needs a plain image; viewing also reads RVZ).");
        if (ImGui::Button("OK", ImVec2(120, 0)) || installs != popup_installs) { /* a disc opened since: the message is old */
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

/* ---- the test runner (--test-ui) ----------------------------------------------------------------------------------------- */

bool App::Impl::test_ready()
{
    if (!jobs.empty() || dlg_open || loading || closing || pending_install) {
        return false;
    }
    for (auto& t : tabs) {
        if (!t->idle()) {
            return false;
        }
    }
    return true;
}

bool App::Impl::run_test_action(const std::string& action)
{
    std::string verb = action, arg;
    size_t c = action.find(':');

    if (c != std::string::npos) {
        verb = action.substr(0, c);
        arg = action.substr(c + 1);
    }
    log(Level::Info, "[test-ui] action %s", action.c_str());
    if (verb == "open") {
        if (arg.empty()) {
            open_iso_dialog();
        } else {
            open_iso(arg);
        }
        return true;
    }
    if (verb == "recent") {
        std::vector<std::string> r = recent();
        int i = arg.empty() ? 0 : std::atoi(arg.c_str());

        if (i < 0 || i >= (int)r.size()) {
            return false;
        }
        open_iso(r[(size_t)i]);
        return true;
    }
    if (verb == "close") {
        close_iso();
        return true;
    }
    if (verb == "tab") {
        if (find_tab(arg.c_str()) == nullptr) {
            return false;
        }
        select_tab(arg.c_str());
        return true;
    }
    if (verb == "wait") {
        test_wait = std::max(1, std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "shot") {
        if (!port_screenshot_png(arg.c_str())) {
            test_fail("window capture to " + arg + " failed");
        }
        return true;
    }
    if (verb == "expect" || verb == "expectnot") {
        /* expect: a log line since the cursor contains `arg`; the cursor moves past it (consecutive expects match in order).
         * expectnot: no line since the cursor contains it; the cursor moves to the end. */
        bool found = false;
        size_t at = test_log.size();

        for (size_t i = expect_cursor; i < test_log.size(); i++) {
            if (test_log[i].rfind("[test-ui] ", 0) == 0) {
                continue; /* the runner's own lines (this action's echo among them) */
            }
            if (test_log[i].find(arg) != std::string::npos) {
                found = true;
                at = i + 1;
                break;
            }
        }
        expect_cursor = verb == "expect" && found ? at : test_log.size();
        if (found != (verb == "expect")) {
            test_fail(verb + " \"" + arg + "\"");
        } else {
            log(Level::Info, "[test-ui] ok: %s \"%s\"", verb.c_str(), arg.c_str());
        }
        return true;
    }
    if (verb == "cancelsoon") { /* the next action's jobs are cancelled after <frames> frames of running */
        cancel_countdown = std::max(1, std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "mark") {
        expect_cursor = test_log.size();
        return true;
    }
    if (verb == "log") {
        show_log = arg != "0";
        return true;
    }
    if (verb == "window") { /* window:max | window:restore | window:full | window:windowed | window:WxH (through SDL, no OS input) */
        SDL_Window* w = aurora_get_window();
        int ww = 0, wh = 0;

        if (arg == "max") {
            SDL_MaximizeWindow(w);
        } else if (arg == "restore") {
            SDL_RestoreWindow(w);
        } else if (arg == "full") {
            SDL_SetWindowFullscreen(w, true);
        } else if (arg == "windowed") {
            SDL_SetWindowFullscreen(w, false);
        } else if (std::sscanf(arg.c_str(), "%dx%d", &ww, &wh) == 2 && ww > 0 && wh > 0) {
            SDL_RestoreWindow(w);
            SDL_SetWindowSize(w, ww, wh);
        } else {
            return false;
        }
        test_wait = 30; /* let the resize reach the swap chain */
        return true;
    }
    if (verb == "windowsize") { /* logs the window and framebuffer sizes and the viewport (for expect:) */
        AuroraWindowSize ws = aurora_get_window_size();
        ImGuiIO& io = ImGui::GetIO();

        log(Level::Info, "[size] window %ux%u, framebuffer %ux%u (native %ux%u, scale %.2f), imgui %.0fx%.0f, viewport %.0f,%.0f %.0fx%.0f", ws.width, ws.height, ws.fb_width, ws.fb_height, ws.native_fb_width, ws.native_fb_height, ws.scale, io.DisplaySize.x, io.DisplaySize.y, vp_x, vp_y, vp_w, vp_h);
        return true;
    }
    if (verb == "about") {
        show_about = arg != "0";
        return true;
    }
    if (verb == "exit") {
        exiting = true;
        return true;
    }
    /* the former viewer's actions */
    if (verb == "model" || verb == "modeltex" || verb == "tpl" || verb == "allmonsters" || verb == "alltextures" || verb == "browse") {
        Tab* v = find_tab("viewer");
        return v != nullptr && v->test_action(*this, verb, arg);
    }
    size_t dot = verb.find('.');
    if (dot != std::string::npos) {
        Tab* t = find_tab(verb.substr(0, dot).c_str());

        return t != nullptr && t->test_action(*this, verb.substr(dot + 1), arg);
    }
    return false;
}

void App::Impl::test_step()
{
    if (!testing_) {
        return;
    }
    if (!test_ready()) {
        test_wait = std::max(test_wait, 5);
        if (cancel_countdown > 0 && !jobs.empty() && --cancel_countdown == 0) {
            log(Level::Info, "[test-ui] cancelling the running jobs");
            cancel_all_jobs();
        }
        return;
    }
    if (test_wait > 0) {
        test_wait--;
        return;
    }
    if (test_pos < test_acts.size()) {
        std::string a = test_acts[test_pos++];

        if (!run_test_action(a)) {
            test_fail("unknown or impossible action " + a);
        }
        test_wait = 20;
        return;
    }
    log(Level::Info, "[test-ui] done: %zu actions, %d failures", test_acts.size(), test_failures);
    exit_code = test_failures != 0 ? 1 : exit_code;
    exiting = true;
}

/* ---- frame loop --------------------------------------------------------------------------------------------------------- */

int App::Impl::run_loop()
{
    bool paused = false;

    while (!exiting) {
        const AuroraEvent* event = aurora_update();
        for (; event != nullptr && event->type != AURORA_NONE; ++event) {
            if (event->type == AURORA_EXIT) {
                exiting = true;
            } else if (event->type == AURORA_PAUSED) {
                paused = true;
            } else if (event->type == AURORA_UNPAUSED) {
                paused = false;
            }
        }
        if (exiting || paused || !aurora_begin_frame()) {
            continue;
        }
        AuroraWindowSize ws = aurora_get_window_size();
        ImGuiIO& io = ImGui::GetIO();
        float sx = io.DisplaySize.x > 0 ? (float)ws.fb_width / io.DisplaySize.x : 1.0f;
        float sy = io.DisplaySize.y > 0 ? (float)ws.fb_height / io.DisplaySize.y : 1.0f;

        poll_dialog();
        poll_jobs();
        test_step();
        for (auto& t : tabs) {
            t->frame(*this);
        }
        update_title();

        Tab* cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
        bool hide = cur != nullptr && cur->hide_ui();
        bool can_show = cur != nullptr && (disc_open || !cur->needs_disc());

        if (hide) {
            vp_x = vp_y = 0;
            vp_w = io.DisplaySize.x;
            vp_h = io.DisplaySize.y;
        } else {
            draw_menu();
            float top_h = 0, status_h = 0;
            float y0 = ImGui::GetFrameHeight(); /* the main menu bar */

            draw_top(y0, top_h);
            draw_status(status_h);
            cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
            can_show = cur != nullptr && (disc_open || !cur->needs_disc());
            float body_y = y0 + top_h, body_h = std::max(10.0f, io.DisplaySize.y - body_y - status_h);

            if (!can_show) {
                draw_start_screen(0, body_y, io.DisplaySize.x, body_h);
                vp_w = vp_h = 0;
            } else {
                bool vp = cur->wants_viewport();
                float pw = vp ? std::min(panel_w, io.DisplaySize.x - 100.0f) : io.DisplaySize.x;

                ImGui::SetNextWindowPos(ImVec2(0, body_y));
                ImGui::SetNextWindowSize(ImVec2(pw, body_h));
                ImGui::Begin("##panel", nullptr,
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoSavedSettings);
                ImGui::PushID(cur->id());
                cur->draw_panel(*this);
                ImGui::PopID();
                ImGui::End();
                vp_x = vp ? pw : 0;
                vp_y = body_y;
                vp_w = vp ? io.DisplaySize.x - pw : 0;
                vp_h = vp ? body_h : 0;
                if (vp) {
                    cur->draw_viewport_ui(*this);
                    if (engine_busy()) {
                        ImDrawList* dl = ImGui::GetForegroundDrawList();
                        std::string t = "Working: " + engine_job->spec.title + " (the view returns when it is done)";
                        ImVec2 ts = ImGui::CalcTextSize(t.c_str());

                        dl->AddText(ImVec2(vp_x + (vp_w - ts.x) * 0.5f, vp_y + vp_h * 0.5f), IM_COL32(230, 230, 230, 255), t.c_str());
                    }
                }
            }
            draw_log_window();
            draw_about();
            draw_error_popup();
        }

        /* the viewport */
        {
            MvView clear{};
            clear.bg[0] = 0.16f;
            clear.bg[1] = 0.17f;
            clear.bg[2] = 0.20f;
            mv_draw_clear(&clear);
        }
        if (can_show && cur->wants_viewport() && vp_w > 0 && vp_h > 0 && !engine_busy()) {
            cur->render(*this, (int)(vp_x * sx), (int)(vp_y * sy), (int)(vp_w * sx), (int)(vp_h * sy));
        }
        aurora_end_frame();
    }
    /* leaving: stop the jobs (they check `cancel` between blocks), then close the disc */
    cancel_all_jobs();
    for (auto& j : jobs) {
        if (j->th.joinable()) {
            j->th.join();
        }
    }
    jobs.clear();
    engine_job = nullptr;
    if (disc_open) {
        for (auto& t : tabs) {
            t->on_disc_closing(*this);
        }
        free_disc(disc_);
        disc_open = false;
    }
    fk_job_clear(&pending_);
    tabs.clear();
    return exit_code;
}

/* ======================================================================================================================== */

App::App() : impl(new Impl()) {}
App::~App() = default;

Context& App::context()
{
    return *impl;
}

int App::run(const char* aurora_user_path, std::shared_ptr<void> preloaded)
{
    Impl& a = *impl;
    Options& o = a.opt;

    a.testing_ = !o.test_ui.empty() || !o.test_ui_file.empty();
    a.init_settings(aurora_user_path);
    /* tabs, in registration order */
    std::vector<TabEntry> reg = tab_registry();
    std::stable_sort(reg.begin(), reg.end(), [](const TabEntry& x, const TabEntry& y) { return x.order < y.order; });
    for (const TabEntry& e : reg) {
        a.tabs.push_back(e.factory());
    }
    /* test actions */
    {
        std::string all = o.test_ui;
        if (!o.test_ui_file.empty()) {
            std::ifstream f(u8path(o.test_ui_file));
            std::string line;

            while (std::getline(f, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                size_t s = line.find_first_not_of(" \t");
                if (s == std::string::npos || line[s] == '#') {
                    continue;
                }
                a.test_acts.push_back(line.substr(s));
            }
        }
        size_t p = 0;
        while (p < all.size()) {
            size_t q = all.find(',', p);
            std::string t = all.substr(p, q == std::string::npos ? std::string::npos : q - p);
            if (!t.empty()) {
                a.test_acts.push_back(t);
            }
            p = q == std::string::npos ? all.size() : q + 1;
        }
    }
    /* the disc: opened by main (--disc, synchronously, for the command-line modes), or the last one in the background */
    if (preloaded) {
        auto ld = std::static_pointer_cast<Loaded>(preloaded);
        a.install_disc(ld);
    } else if (!o.no_reopen && a.setting("reopen_last", "1") == "1" && !a.setting("last_iso").empty()) {
        std::error_code ec;
        if (fs::exists(u8path(a.setting("last_iso")), ec)) {
            a.open_iso(a.setting("last_iso"));
        }
    }
    return a.run_loop();
}

std::shared_ptr<void> App::load_disc_now(const std::string& path, bool verify, std::string& error, std::string& warning)
{
    std::shared_ptr<Loaded> ld = load_disc(path, verify, nullptr);

    error = ld->error;
    warning = ld->warning;
    if (!ld->error.empty()) {
        return nullptr;
    }
    return ld;
}

MvDisc* App::preloaded_mv(const std::shared_ptr<void>& p)
{
    return p ? std::static_pointer_cast<Loaded>(p)->d.mv : nullptr;
}

MvCatalog* App::preloaded_cat(const std::shared_ptr<void>& p)
{
    return p ? std::static_pointer_cast<Loaded>(p)->d.cat : nullptr;
}

} // namespace tk

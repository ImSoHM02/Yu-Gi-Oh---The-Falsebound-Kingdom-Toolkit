/*
 * The Falsebound Kingdom Toolkit: the application (tk_tab.h's Context). The window and frame loop, the menu bar, the toolbar
 * row, the tab bar, the status bar and log, the start screen, the open disc (loaded in the background), the settings file
 * (fk_toolkit.ini in the user dir), background jobs, native file dialogs through SDL3 and their test answers, the Patch tab's
 * pending list, and the --test-ui runner. MANUAL.md describes the program; the tabs live in tk_tab_*.cpp.
 */
#include "tk_app.h"

#include <imgui.h>
#include <imgui_internal.h>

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
#include <cfloat>
#include <chrono>
#include <cstdarg>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <thread>

#include "tk_areas.h"
#include "tk_options.h"
#include "tk_ui.h"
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

std::string disc_display_name(const std::string& disc_path, int record)
{
    std::string p = disc_path;
    for (char& c : p) {
        c = c == '\\' ? '/' : c;
    }
    std::string lower = p;
    for (char& c : lower) {
        c = (char)std::tolower((unsigned char)c);
    }
    if (lower == "&&systemdata/main.dol" || lower == "main.dol") {
        return "Game code (main.dol)";
    }
    if (fk_is_modonly(p.c_str())) {
        char nm[96];
        fk_modonly_name(p.c_str(), nm, sizeof(nm));
        return std::string(nm) + " (mod folder only)";
    }
    if (fk_is_newmission(p.c_str())) { /* "New mission y23" */
        std::string f = p.substr(std::strlen(FK_NEWMISSION_DIR));
        return "New mission " + f.substr(0, f.find('.'));
    }
    if (record >= 0) {
        size_t s = p.find_last_of('/');
        return (s == std::string::npos ? p : p.substr(s + 1)) + " record " + std::to_string(record);
    }
    return p;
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
    Tab* source = nullptr; /* the tab whose code (or job) logged it; null: the app */
    size_t serial = 0;     /* its number among every line ever logged (View > Log finds it by this) */
};

struct JobImpl;

struct Incoming {
    std::mutex m;
    std::vector<LogLine> lines;
} g_incoming;

struct JobImpl : public Job {
    JobSpec spec;
    Tab* owner = nullptr; /* the tab that started it (its log lines are that tab's) */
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
        g_incoming.lines.push_back({ level, line, owner });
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
    /* the area (tk_areas.h): the tabs shown; area_tab: the tab last current in each area */
    Area area_ = Area::All;
    int area_tab[kAreaCount] = { -1, -1, -1, -1, -1 };
    /* the start screen's question "What do you want to work on?" (setting ui_area_ask; never in a test or --area run): `cards` shows the
     * cards on the start screen; `asking` keeps the start screen up while the last image reopens at start, until a card, a tab or the
     * switcher is picked (reopen_hold: that image) */
    bool cards = false;
    bool asking = false;
    std::string reopen_hold;
    bool tab_shown(size_t i) const { return i < tabs.size() && area_has_tab(area_, tabs[i]->id()); }
    void show_current()
    {
        if (tab_shown((size_t)current)) {
            return;
        }
        for (size_t i = 0; i < tabs.size(); i++) {
            if (tab_shown(i)) {
                current = select_req = (int)i;
                focus_body = true;
                return;
            }
        }
    }
    /* the switcher (View > Area, the tab row's control, a start-screen card, the area: test action); saved as ui_area */
    void switch_area(Area a, bool save)
    {
        area_tab[(int)area_] = current;
        area_ = a;
        asking = false;
        if (save) {
            set_setting("ui_area", area_id(a));
        }
        int t = area_tab[(int)a];
        if (t >= 0 && tab_shown((size_t)t) && t != current) {
            current = select_req = t;
            focus_body = true;
        }
        show_current();
    }
    Area area() const override { return area_; }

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
    bool show_log = false;    /* View > Log: the log strip above the status bar */
    bool show_about = false, show_docs = false;
    bool show_metrics = false;
    bool show_gallery = false; /* uigallery: test action: every component of tk_ui.h */
    /* the status bar's message (at its right, for 12 s): the last warning or error of any tab, or the current tab's last note that
     * has a plain sentence (plain_message); notice_plain is what it shows, "<Tab>: <sentence>" */
    LogLine notice{ Level::Info, "" }; /* the last warning or error */
    std::string notice_plain;
    std::chrono::steady_clock::time_point notice_t{};
    LogLine note{ Level::Info, "" };   /* the last note of a tab that has a plain sentence */
    std::string note_plain;
    std::chrono::steady_clock::time_point note_t{};
    /* what the status bar shows now: a fresh warning or error first, else this tab's fresh note (null: nothing) */
    const LogLine* shown_message(std::string& plain)
    {
        auto now = std::chrono::steady_clock::now();
        Tab* cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
        bool w = !notice.text.empty() && now - notice_t < std::chrono::seconds(12);
        bool n = !note.text.empty() && now - note_t < std::chrono::seconds(12) && disc_open && note.source != nullptr && note.source == cur;
        if (w) {
            plain = notice_plain;
            return &notice;
        }
        if (n) {
            plain = note_plain;
            return &note;
        }
        return nullptr;
    }
    /* View > Log opened from the status bar's message: that line, highlighted and scrolled to */
    size_t log_focus = (size_t)-1;
    bool log_focus_scroll = false;
    std::chrono::steady_clock::time_point log_focus_t{};
    /* warnings that edits were lost when the disc closed: the start screen's banner until a disc opens again */
    std::vector<std::string> dropped_notes;

    /* patch freshness (tk_tab.h "patch freshness") */
    struct Meta {
        PendingInfo info;
        std::map<std::string, uint64_t> contrib; /* tab id -> its patch_version when the entry was built */
    };
    std::map<std::string, Meta> metas;         /* key: upper-case disc path + "#" + record */
    std::vector<PendingInfo> superseded_;
    Tab* acting_tab = nullptr;                 /* the tab whose code runs now (add_pending's origin) */
    int out_of_date_n = 0;

    /* the start screen's "Apply someone's .fkp patch...": the .fkp waits for the disc */
    std::string fkp_after_open;

    /* navkey: test action: keys through ImGui's input queue (press one frame, release the next) */
    struct NavKey {
        ImGuiKey key;
        bool shift;
    };
    std::deque<NavKey> navkeys;
    int navkey_phase = 0;
    /* a tab just selected: its body takes the keyboard focus, so Tab / Shift+Tab walk its controls (else they stay on the tab strip,
     * which has none, and the focus ring never shows) */
    bool focus_body = false;
    void take_body_focus()
    {
        /* the body window is shared by every tab: forget the item the last tab had focused, so the first Tab starts at this tab's
         * first control */
        ImGuiWindow* w = ImGui::GetCurrentWindow();
        for (ImGuiID& id : w->NavLastIds) {
            id = 0;
        }
        ImGui::FocusWindow(w);
        if (GImGui->ActiveId != 0 && GImGui->ActiveIdWindow != nullptr && GImGui->ActiveIdWindow->RootWindow == w) {
            ImGui::ClearActiveID(); /* a text field of the last tab that was still being edited */
        }
        GImGui->NavId = 0; /* also when the body already had the focus (the window stays the same from tab to tab) */
        GImGui->NavFocusScopeId = w->ID; /* tabbing only walks the items of the focused scope: the window's own (its flattened children share it) */
        GImGui->NavLayer = ImGuiNavLayer_Main;
        GImGui->NavCursorVisible = false; /* so the next Tab is a "tab init": the first control (with the ring shown and no item, Tab finds none) */
        focus_body = false;
    }
    bool test_mouse = false; /* mouse: test action */
    float test_mouse_x = 0, test_mouse_y = 0;
    void step_navkeys()
    {
        if (navkeys.empty()) {
            return;
        }
        ImGuiIO& io = ImGui::GetIO();
        NavKey k = navkeys.front();
        if (navkey_phase == 0) {
            io.AddKeyEvent(ImGuiMod_Shift, k.shift);
            io.AddKeyEvent(k.key, true);
            navkey_phase = 1;
        } else {
            io.AddKeyEvent(k.key, false);
            io.AddKeyEvent(ImGuiMod_Shift, false);
            navkey_phase = 0;
            navkeys.pop_front();
        }
    }

    /* the body of a full_body() tab: the viewport it placed this frame */
    bool vp_placed = false;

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
    bool panel_dragging = false;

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
    void add_log(Level level, const std::string& text) { add_log_from(level, text, acting_tab); }
    void add_log_from(Level level, const std::string& text, Tab* source)
    {
        std::printf("%s%s\n", level == Level::Error ? "error: " : level == Level::Warn ? "warning: " : "", text.c_str());
        log_lines.push_back({ level, text, source, log_total });
        while (log_lines.size() > 4000) {
            log_lines.pop_front();
        }
        log_total++;
        if (testing_) {
            test_log.push_back(text);
        }
        if (text.rfind("[test-ui]", 0) == 0 || text.rfind("[size]", 0) == 0) {
            return;
        }
        bool curated = false;
        std::string plain = plain_message(text, source, curated);
        /* a warning or an error (every tab shows it); a note only when it has a plain sentence and comes from a tab (that tab shows it) */
        if (level != Level::Info) {
            notice = log_lines.back();
            notice_plain = plain;
            notice_t = std::chrono::steady_clock::now();
        } else if (curated && source != nullptr) {
            note = log_lines.back();
            note_plain = plain;
            note_t = std::chrono::steady_clock::now();
        }
    }
    std::string plain_message(const std::string& raw, Tab* source, bool& curated);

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
    void pending_changed() override
    {
        pending_gen++;
        if (pending_.n == 0) {
            metas.clear();
            superseded_.clear();
        }
    }
    PatchState patch_state(const Tab* tab, const std::string& disc_path, int record) override;
    const PendingInfo* pending_info(int index) override;
    const std::vector<PendingInfo>& superseded() const override { return superseded_; }
    void remove_superseded(int i) override
    {
        if (i >= 0 && i < (int)superseded_.size()) {
            superseded_.erase(superseded_.begin() + i);
        }
    }
    int pending_out_of_date() const override { return out_of_date_n; }
    bool rebuild_pending(int index) override;
    int rebuild_out_of_date() override;
    void update_freshness();
    static std::string meta_key(const std::string& path, int record)
    {
        std::string k = path;
        for (char& c : k) {
            c = c == '\\' ? '/' : (char)std::toupper((unsigned char)c);
        }
        return k + "#" + std::to_string(record);
    }
    /* runs `f` with `t` as the acting tab (add_pending's origin) */
    template <class F> auto as_tab(Tab* t, F&& f)
    {
        Tab* prev = acting_tab;
        acting_tab = t;
        struct Restore {
            Tab*& a;
            Tab* p;
            ~Restore() { a = p; }
        } restore{ acting_tab, prev };
        return f();
    }

    /* a start-screen card: the area, and the start screen gives way to the tabs when a disc is open */
    void pick_card(Area a)
    {
        switch_area(a, true);
        log(Level::Info, "area: %s", area_title(a));
    }
    void select_tab(const char* id) override
    {
        asking = false;
        for (size_t i = 0; i < tabs.size(); i++) {
            if (std::strcmp(tabs[i]->id(), id) == 0) {
                if (!tab_shown(i)) {
                    /* a link into a tab this area hides: the narrowest area that has it, and a note on the status bar */
                    Area to = area_for_tab(id, area_);
                    switch_area(to, true);
                    std::string msg = std::string("Switched to ") + area_title(to) + " to open " + tabs[i]->title() + ".";
                    add_log_from(Level::Info, "area: " + msg, tabs[i].get());
                    note = log_lines.back();
                    note_plain = msg;
                    note_t = std::chrono::steady_clock::now();
                }
                select_req = (int)i;
                current = (int)i;
                focus_body = true;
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
    void place_viewport(float x, float y, float w, float h) override
    {
        vp_placed = w > 0 && h > 0;
        vp_x = x;
        vp_y = y;
        vp_w = std::max(0.0f, w);
        vp_h = std::max(0.0f, h);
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

    std::vector<long long> recent_times() const;

    void draw_menu(float& height);
    void draw_tab_strip(float y0, float& height);
    void draw_toolbar_row(float y0, float& height);
    void draw_status(float& height);
    void draw_log_strip(float y_bottom, float& height);
    void draw_start_screen(float x, float y, float w, float h);
    void draw_area_cards(float col_w);
    void draw_about();
    void draw_error_popup();
    void update_title();
    void apply_fkp_after_open();
    void open_guide(int i);
    void start_apply_fkp();
    std::string pending_summary() const;
    void set_text_size(int pct);
    void set_ui_theme(ui::Theme t);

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
            fkp_after_open.clear();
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
    const size_t mark = log_total;
    for (auto& t : tabs) {
        as_tab(t.get(), [&] { t->on_disc_closing(*this); });
    }
    /* a tab's warning while it closes is edits that are lost: the start screen keeps it in a banner (the status bar's 12 s are too
     * short to be sure it was read) */
    dropped_notes.clear();
    for (const LogLine& l : log_lines) {
        if (l.serial >= mark && l.level == Level::Warn && l.source != nullptr) {
            bool c = false;
            dropped_notes.push_back(plain_message(l.text, l.source, c));
        }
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
    dropped_notes.clear();
    installs++;
    if (asking && disc_.path != reopen_hold) {
        asking = false;
    }
    reopen_hold.clear();
    if (!asking) {
        cards = false;
    }
    remember_recent(disc_.path);
    log(Level::Info, "opened %s: %s, main.dol %s%s, %d catalogue entries%s", disc_.name.c_str(), disc_.game_id.c_str(),
        disc_.dol_sha1.empty() ? "(not read)" : disc_.dol_sha1.c_str(), disc_.retail ? " (retail)" : " (NOT the retail one)", disc_.cat->n,
        disc_.iso != nullptr ? "" : "; not a plain image: patching is not available");
    for (auto& t : tabs) {
        as_tab(t.get(), [&] { t->on_disc_opened(*this); });
    }
    if (!fkp_after_open.empty()) {
        apply_fkp_after_open();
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
                log(Level::Info, "image SHA-1 %s", hex->c_str());
            }
        };
        start_job(std::move(s));
    }
}

void App::Impl::remember_recent(const std::string& path)
{
    std::vector<std::string> r = recent();
    std::vector<long long> t = recent_times();
    std::string joined, times;

    t.resize(r.size(), 0);
    for (size_t i = r.size(); i-- > 0;) {
        if (r[i] == path) {
            r.erase(r.begin() + (long)i);
            t.erase(t.begin() + (long)i);
        }
    }
    r.insert(r.begin(), path);
    t.insert(t.begin(), (long long)std::time(nullptr));
    if (r.size() > 8) {
        r.resize(8);
        t.resize(8);
    }
    for (size_t i = 0; i < r.size(); i++) {
        joined += (i ? "|" : "") + r[i];
        times += (i ? "|" : "") + std::to_string(t[i]);
    }
    set_setting("recent_isos", joined);
    set_setting("recent_times", times);
    set_setting("last_iso", path);
}

std::vector<long long> App::Impl::recent_times() const
{
    std::vector<long long> r;
    std::string s = setting("recent_times");
    size_t p = 0;

    while (p < s.size()) {
        size_t q = s.find('|', p);
        if (q == std::string::npos) {
            q = s.size();
        }
        r.push_back(std::atoll(s.substr(p, q - p).c_str()));
        p = q + 1;
    }
    return r;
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
    j->owner = acting_tab;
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
            add_log_from(l.level, l.text, l.source);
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
            if (owned->owner != nullptr) { /* its messages are the tab's */
                as_tab(owned->owner, [&] { owned->spec.done(*this, owned->ok, owned->cancel.load(), rep); });
            } else {
                owned->spec.done(*this, owned->ok, owned->cancel.load(), rep);
            }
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
        if (dlg_id == "open_iso") {
            fkp_after_open.clear(); /* the start screen's .fkp waited for this disc */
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
    const FkDiscFile* found = fk_disc_find(disc_.iso, disc_path.c_str());
    FkDiscFile nm_file{}; /* a new mission is no disc file (fk_iso.h FK_NEWMISSION_DIR): its path stands as given */
    const FkDiscFile* df = found;

    if (df == nullptr) {
        std::snprintf(nm_file.path, sizeof(nm_file.path), "%s", disc_path.c_str());
        nm_file.entry = -2;
        df = &nm_file;
    }
    const char* dpath = df->path; /* a mod-only entry (fk_is_modonly) or a new mission has no disc file */
    uint8_t* copy = (uint8_t*)std::malloc(size + 1);

    std::memcpy(copy, data, size);
    fk_job_add(&pending_, dpath, record, copy, size, source.c_str());
    /* freshness: who built it (the acting tab; the Patch tab's own replacements and .fkp entries have none) */
    {
        std::string key = meta_key(dpath, record);
        Tab* origin = acting_tab != nullptr && std::strcmp(acting_tab->id(), "patch") != 0 ? acting_tab : nullptr;
        Meta m;
        auto old = metas.find(key);

        m.info.path = dpath;
        m.info.record = record;
        m.info.size = size;
        m.info.source = source;
        m.info.built = (long long)std::time(nullptr);
        if (old != metas.end()) {
            PendingInfo s = old->second.info;
            s.replaced_by = disc_display_name(dpath, record);
            s.out_of_date = false;
            s.stale_note.clear();
            superseded_.insert(superseded_.begin(), s);
            if (superseded_.size() > 40) {
                superseded_.resize(40);
            }
            if (origin != nullptr) {
                m.contrib = old->second.contrib; /* main.dol: the other tabs' parts go into the new build too */
            }
        }
        if (origin != nullptr) {
            uint64_t v = 0;
            m.info.tab = origin->id();
            m.info.tab_title = origin->title();
            if (origin->patch_version(*this, dpath, record, v)) {
                m.contrib[origin->id()] = v;
            } else {
                m.contrib.erase(origin->id());
            }
        }
        metas[key] = m;
    }
    pending_changed();
    if (record >= 0) {
        log(Level::Info, "pending: %s record %d (%zu bytes) from %s", dpath, record, size, source.c_str());
    } else {
        log(Level::Info, "pending: %s (%zu bytes) from %s", dpath, size, source.c_str());
    }
    return true;
}

/* ---- patch freshness ---------------------------------------------------------------------------------------------------- */

void App::Impl::update_freshness()
{
    int n = 0;

    /* notes of entries that left the list go */
    if (metas.size() > (size_t)pending_.n) {
        std::map<std::string, Meta> keep;
        for (int i = 0; i < pending_.n; i++) {
            std::string k = meta_key(pending_.r[i].path, pending_.r[i].record);
            auto it = metas.find(k);
            if (it != metas.end()) {
                keep[k] = it->second;
            }
        }
        metas.swap(keep);
    }
    for (auto& [key, m] : metas) {
        m.info.out_of_date = false;
        m.info.stale_note.clear();
        if (!disc_open) {
            continue;
        }
        for (auto& [tid, v] : m.contrib) {
            Tab* t = find_tab(tid.c_str());
            uint64_t now = 0;

            if (t == nullptr || !as_tab(t, [&] { return t->patch_version(*this, m.info.path, m.info.record, now); }) || now == v) {
                continue;
            }
            m.info.out_of_date = true;
            std::string note = as_tab(t, [&] { return t->patch_stale_note(*this, m.info.path, m.info.record); });
            if (note.empty()) {
                note = std::string(t->title()) + " has newer changes";
            }
            m.info.stale_note += (m.info.stale_note.empty() ? "" : "; ") + note;
        }
        n += m.info.out_of_date ? 1 : 0;
    }
    out_of_date_n = n;
}

PatchState App::Impl::patch_state(const Tab* tab, const std::string& disc_path, int record)
{
    if (!disc_open || disc_.iso == nullptr || tab == nullptr) {
        return PatchState::NotIn;
    }
    const FkDiscFile* df = fk_disc_find(disc_.iso, disc_path.c_str());
    auto it = metas.find(meta_key(df != nullptr ? df->path : disc_path, record));

    if (it == metas.end()) {
        return PatchState::NotIn;
    }
    auto c = it->second.contrib.find(tab->id());
    if (c == it->second.contrib.end()) {
        return PatchState::NotIn;
    }
    uint64_t now = 0;
    Tab* t = const_cast<Tab*>(tab);
    if (as_tab(t, [&] { return t->patch_version(*this, it->second.info.path, record, now); }) && now != c->second) {
        return PatchState::OutOfDate;
    }
    return PatchState::InPatch;
}

const PendingInfo* App::Impl::pending_info(int index)
{
    if (index < 0 || index >= pending_.n) {
        return nullptr;
    }
    static PendingInfo tmp;
    const FkRepl& r = pending_.r[index];
    auto it = metas.find(meta_key(r.path, r.record));

    if (it != metas.end()) {
        return &it->second.info;
    }
    tmp = PendingInfo();
    tmp.path = r.path;
    tmp.record = r.record;
    tmp.size = r.size;
    tmp.source = r.source;
    return &tmp;
}

bool App::Impl::rebuild_pending(int index)
{
    if (index < 0 || index >= pending_.n) {
        return false;
    }
    const FkRepl& r = pending_.r[index];
    std::string path = r.path, key = meta_key(r.path, r.record);
    int record = r.record;
    auto it = metas.find(key);

    if (it == metas.end() || it->second.contrib.empty()) {
        log(Level::Warn, "%s was replaced by hand or from an .fkp: nothing to rebuild", disc_display_name(path, record).c_str());
        return false;
    }
    /* the stale tabs, in tab order (main.dol: each one builds on what the list holds) */
    std::vector<Tab*> stale;
    for (auto& t : tabs) {
        auto c = it->second.contrib.find(t->id());
        uint64_t now = 0;
        if (c != it->second.contrib.end() && as_tab(t.get(), [&] { return t->patch_version(*this, path, record, now); }) && now != c->second) {
            stale.push_back(t.get());
        }
    }
    bool ok = true;
    for (Tab* t : stale) {
        bool done = as_tab(t, [&] { return t->patch_rebuild(*this, path, record); });
        if (!done) {
            log(Level::Error, "%s: %s could not rebuild it (open the tab to see why)", disc_display_name(path, record).c_str(), t->title());
            ok = false;
        }
    }
    update_freshness();
    return ok;
}

int App::Impl::rebuild_out_of_date()
{
    update_freshness();
    std::vector<std::pair<std::string, int>> targets;
    for (int i = 0; i < pending_.n; i++) {
        auto it = metas.find(meta_key(pending_.r[i].path, pending_.r[i].record));
        if (it != metas.end() && it->second.info.out_of_date) {
            targets.emplace_back(pending_.r[i].path, pending_.r[i].record);
        }
    }
    int done = 0;
    for (auto& [p, rec] : targets) {
        for (int i = 0; i < pending_.n; i++) {
            if (meta_key(pending_.r[i].path, pending_.r[i].record) == meta_key(p, rec)) {
                done += rebuild_pending(i) ? 1 : 0;
                break;
            }
        }
    }
    log(done == (int)targets.size() ? Level::Info : Level::Warn, "updated %d of %zu out-of-date entries", done, targets.size());
    return done;
}

std::string App::Impl::pending_summary() const
{
    if (pending_.n == 0) {
        return "Patch: nothing pending";
    }
    std::string s = "Patch: " + std::to_string(pending_.n) + " pending";
    if (out_of_date_n > 0) {
        s += ", " + std::to_string(out_of_date_n) + " out of date";
    }
    return s;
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

void App::Impl::set_text_size(int pct)
{
    pct = std::max(75, std::min(200, pct));
    ui::set_scale((float)pct / 100.0f);
    set_setting("ui_text_size", std::to_string(pct));
}

void App::Impl::set_ui_theme(ui::Theme t)
{
    ui::set_theme(t);
    set_setting("ui_theme", t == ui::Theme::Light ? "light" : "dark");
}

/* ---- UI ----------------------------------------------------------------------------------------------------------------- */

namespace {

const char* const k_guides[][3] = {
    { "Getting started", "Opening a disc, the tabs, patches.", "MANUAL.md" },
    { "Editing mission scripts", "Commands, the checker, a worked example.", "SCRIPTS.md" },
    { "Editing cut-scenes", "Cut-scene commands and new scenes.", "EVENTS.md" },
    { "Editing text and data", "Tables, the text bank and its space.", "DATA.md" },
    { "Importing models", "glTF onto a monster's skeleton.", "IMPORT.md" },
    { "Making map stages", "Terrain, bases and scenery of a new stage.", "STAGES.md" },
};

/* What each tab does (the start screen), by tab id. */
const char* tab_blurb(const char* id)
{
    static const char* const t[][2] = {
        { "viewer", "Browse every monster, scene and stage model; export to glTF and PNG." },
        { "scene", "Pose monsters on an arena or stage and capture stills or animations." },
        { "import", "Put your own model onto a monster's skeleton." },
        { "scripts", "Edit mission scripts, checked the way the game reads them." },
        { "events", "Edit the story cut-scenes and add new ones." },
        { "data", "Edit names, messages, stats, missions and armies." },
        { "stages", "Paint a new map stage: terrain, heights, bases and scenery, for a mod folder." },
        { "monsters", "Add monsters from a donor, with their own stats, texts, model and picture, for a mod folder." },
        { "skins", "Recolour attack effects and give them pictures of your own, for a mod folder." },
        { "patch", "Collect your changes and write a .fkp patch to share, or a patched copy to play." },
    };
    for (const auto& e : t) {
        if (std::strcmp(e[0], id) == 0) {
            return e[1];
        }
    }
    return "";
}

std::string when_text(long long t)
{
    if (t <= 0) {
        return "";
    }
    std::time_t now = std::time(nullptr), tt = (std::time_t)t;
    std::tm a{}, b{};
#ifdef _WIN32
    localtime_s(&a, &tt);
    localtime_s(&b, &now);
#else
    localtime_r(&tt, &a);
    localtime_r(&now, &b);
#endif
    char hm[16];
    std::snprintf(hm, sizeof(hm), "%02d:%02d", a.tm_hour, a.tm_min);
    std::tm a0 = a, b0 = b;
    a0.tm_hour = a0.tm_min = a0.tm_sec = 0;
    b0.tm_hour = b0.tm_min = b0.tm_sec = 0;
    long days = (long)std::lround(std::difftime(std::mktime(&b0), std::mktime(&a0)) / 86400.0);
    if (days <= 0) {
        return std::string("Today, ") + hm;
    }
    if (days == 1) {
        return std::string("Yesterday, ") + hm;
    }
    if (days < 7) {
        return std::to_string(days) + " days ago";
    }
    static const char* const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    char d[32];
    std::snprintf(d, sizeof(d), "%d %s %d", a.tm_mday, mon[a.tm_mon % 12], a.tm_year + 1900);
    return d;
}

std::string exe_dir()
{
#ifdef _WIN32
    wchar_t w[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, w, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        auto u8 = fs::path(w).parent_path().u8string();
        return std::string(u8.begin(), u8.end());
    }
#endif
    return ".";
}

/* the shell's fixed windows: no title, no border, no saved settings, no padding of their own unless pushed */
const ImGuiWindowFlags k_fixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse;

} // namespace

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

void App::Impl::draw_menu(float& height)
{
    const ui::Palette& p = ui::pal();
    Tab* cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
    bool can_tab = cur != nullptr && (disc_open || !cur->needs_disc());

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui::px(7), std::max(1.0f, std::round((ui::px(28) - ImGui::GetFontSize()) * 0.5f))));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_MenuBarBg, p.bg);
    bool open = ImGui::BeginMainMenuBar();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        height = ImGui::GetFrameHeight();
        return;
    }
    height = ImGui::GetWindowHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::px(8), ui::px(7)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(6), ui::px(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui::px(8), ui::px(4)));
    ImGui::SetCursorPosX(ui::px(7));
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open disc image" TK_ELLIPSIS, "Ctrl+O", false, !loading && !dlg_open)) {
            open_iso_dialog();
        }
        if (ImGui::MenuItem("Apply someone's .fkp patch" TK_ELLIPSIS, nullptr, false, !loading && !dlg_open)) {
            start_apply_fkp();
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
                set_setting("recent_times", "");
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Close disc image", nullptr, false, disc_open && !closing)) {
            close_iso();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit")) {
            exiting = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        float y = ImGui::GetCursorPosY();
        if (can_tab) {
            as_tab(cur, [&] { cur->edit_menu(*this); });
        }
        if (ImGui::GetCursorPosY() == y) {
            ImGui::MenuItem("Nothing to edit in this tab", nullptr, false, false);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::BeginMenu("Area")) {
            for (int a = 0; a < kAreaCount; a++) {
                if (ImGui::MenuItem(area_title((Area)a), nullptr, area_ == (Area)a)) {
                    switch_area((Area)a, true);
                }
            }
            ImGui::Separator();
            bool ask = setting("ui_area_ask", "1") == "1";
            if (ImGui::MenuItem("Ask at start", nullptr, ask)) {
                set_setting("ui_area_ask", ask ? "0" : "1");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Theme")) {
            if (ImGui::MenuItem("Dark", nullptr, ui::theme() == ui::Theme::Dark)) {
                set_ui_theme(ui::Theme::Dark);
            }
            if (ImGui::MenuItem("Light", nullptr, ui::theme() == ui::Theme::Light)) {
                set_ui_theme(ui::Theme::Light);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Text size")) {
            static const int sizes[] = { 90, 100, 110, 125, 150 };
            int now = (int)std::lround(ui::scale() * 100.0f);
            for (int s : sizes) {
                char l[32];
                std::snprintf(l, sizeof(l), "%d %%%s", s, s == 100 ? " (normal)" : "");
                if (ImGui::MenuItem(l, nullptr, now == s)) {
                    set_text_size(s);
                }
            }
            ImGui::EndMenu();
        }
        ImGui::MenuItem("Log", nullptr, &show_log);
        if (can_tab) {
            ImGui::Separator();
            as_tab(cur, [&] { cur->view_menu(*this); });
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        for (size_t i = 0; i < tabs.size(); i++) {
            if (!tab_shown(i)) {
                continue;
            }
            if (ImGui::MenuItem(tabs[i]->title(), nullptr, (int)i == current, disc_open || !tabs[i]->needs_disc())) {
                select_tab(tabs[i]->id());
            }
        }
        ImGui::Separator();
        if (can_tab) {
            as_tab(cur, [&] { cur->tools_menu(*this); });
        }
        if (ImGui::MenuItem("Open the settings folder", nullptr, false, !user_dir_.empty())) {
            open_in_shell(user_dir_);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::BeginMenu("Guides")) {
            for (int i = 0; i < (int)(sizeof(k_guides) / sizeof(k_guides[0])); i++) {
                if (ImGui::MenuItem(k_guides[i][0], k_guides[i][2])) {
                    open_guide(i);
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Where the documentation is")) {
            show_docs = true;
        }
        if (ImGui::MenuItem("About")) {
            show_about = true;
        }
        ImGui::EndMenu();
    }
    ImGui::PopStyleVar(3);
    /* the open disc at the right */
    if (disc_open) {
        std::string d = disc_.name + "  \xC2\xB7  " + disc_.game_id + "  \xC2\xB7  " + (disc_.retail ? "retail" : "not the retail game code");
        ImFont* c = ui::font(ui::Font::Caption);
        float w = c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, d.c_str()).x;
        float x = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - w - ui::px(14);
        if (x > ImGui::GetCursorScreenPos().x + ui::px(20)) {
            float y = ImGui::GetWindowPos().y + std::round((height - c->FontSize) * 0.5f);
            ImGui::GetWindowDrawList()->AddText(c, c->FontSize, ImVec2(x, y), p.dim, d.c_str());
            if (ImGui::IsMouseHoveringRect(ImVec2(x, y), ImVec2(x + w, y + c->FontSize)) && ImGui::IsWindowHovered()) {
                ImGui::SetTooltip("%s", disc_.path.c_str());
            }
        }
    }
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float y = std::floor(height) - 0.5f;
        dl->AddLine(ImVec2(0, y), ImVec2(ImGui::GetWindowWidth(), y), p.line2, 1.0f);
    }
    ImGui::EndMainMenuBar();
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false) && !loading && !dlg_open) {
        open_iso_dialog();
    }
}

void App::Impl::draw_tab_strip(float y0, float& height)
{
    const ui::Palette& p = ui::pal();
    ImGuiIO& io = ImGui::GetIO();

    height = std::round(ui::px(38));
    ImGui::SetNextWindowPos(ImVec2(0, y0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.bg);
    ImGui::Begin("##tabstrip", nullptr, k_fixed);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float bottom = y0 + height;
    float line_y = std::floor(bottom) - 0.5f;

    dl->AddLine(ImVec2(0, line_y), ImVec2(io.DisplaySize.x, line_y), p.line, 1.0f);
    ImFont* fb = ui::font(ui::Font::BodyBold);
    ImFont* fr = ui::font(ui::Font::Body);
    ImFont* fbadge = ui::font(ui::Font::CaptionBold);
    float x = ui::px(10);
    float tab_h = std::round(ui::px(34));
    float top = bottom - tab_h;
    int clicked = -1;

    /* the area switcher: what to work on, at the left end */
    {
        float tw = 0;
        for (int a = 0; a < kAreaCount; a++) {
            tw = std::max(tw, ImGui::CalcTextSize(area_title((Area)a)).x);
        }
        float cw = std::round(tw + ui::px(40));
        float fh = ImGui::GetFrameHeight();
        int pick = -1;
        ImGui::SetCursorScreenPos(ImVec2(x, std::round(top + (tab_h - fh) * 0.5f)));
        if (ui::begin_combo("##area", area_title(area_), cw)) {
            for (int a = 0; a < kAreaCount; a++) {
                if (ImGui::Selectable(area_title((Area)a), area_ == (Area)a)) {
                    pick = a;
                }
            }
            ImGui::EndCombo();
        }
        ui::tooltip("What you work on: the tabs shown (also View > Area)");
        if (pick >= 0) {
            switch_area((Area)pick, true);
        }
        x += cw + ui::px(12);
    }

    for (size_t i = 0; i < tabs.size(); i++) {
        if (!tab_shown(i)) {
            continue;
        }
        Tab* t = tabs[i].get();
        bool active = (int)i == current && (disc_open || !t->needs_disc()) && !asking;
        bool enabled = disc_open || !t->needs_disc();
        int badge = std::strcmp(t->id(), "patch") == 0 && disc_open ? pending_.n : 0;
        float tw = fb->CalcTextSizeA(fb->FontSize, FLT_MAX, 0, t->title()).x;
        std::string bs = std::to_string(badge);
        float bw = badge > 0 ? std::round(fbadge->CalcTextSizeA(fbadge->FontSize, FLT_MAX, 0, bs.c_str()).x + ui::px(10)) : 0.0f;
        float w = std::round(tw + ui::px(32) + (badge > 0 ? ui::px(7) + bw : 0.0f));
        ImRect bb(ImVec2(x, top), ImVec2(x + w, bottom));
        ImGuiID id = ImGui::GetID(t->id());

        ImGui::SetCursorScreenPos(bb.Min);
        ImGui::ItemSize(bb.GetSize());
        if (!enabled) {
            ImGui::BeginDisabled();
        }
        bool hovered = false, held = false;
        if (ImGui::ItemAdd(bb, id)) {
            if (ImGui::ButtonBehavior(bb, id, &hovered, &held) && enabled) {
                clicked = (int)i;
            }
            float r = ui::px(5);
            if (active) {
                dl->AddRectFilled(ImVec2(bb.Min.x, bb.Min.y), ImVec2(bb.Max.x, bottom + 1), p.panel, r, ImDrawFlags_RoundCornersTop);
                float x0 = std::floor(bb.Min.x) + 0.5f, x1 = std::floor(bb.Max.x) - 0.5f, y = std::floor(bb.Min.y) + 0.5f;
                dl->PathLineTo(ImVec2(x0, bottom));
                dl->PathArcTo(ImVec2(x0 + r, y + r), r, IM_PI, IM_PI * 1.5f, 6);
                dl->PathArcTo(ImVec2(x1 - r, y + r), r, IM_PI * 1.5f, IM_PI * 2.0f, 6);
                dl->PathLineTo(ImVec2(x1, bottom));
                dl->PathStroke(p.line, ImDrawFlags_None, 1.0f);
            } else if (hovered && enabled) {
                dl->AddRectFilled(ImVec2(bb.Min.x, bb.Min.y + ui::px(2)), ImVec2(bb.Max.x, bottom - 1), ui::mix(p.bg, p.panel, 0.6f), r, ImDrawFlags_RoundCornersTop);
            }
            ImFont* f = active ? fb : fr;
            ImU32 tc = active ? p.text : (hovered && enabled) ? p.text : p.dim;
            if (!enabled) {
                tc = ui::with_alpha(p.dim, 0.55f);
            }
            float ty = std::round(bb.Min.y + (tab_h - f->FontSize) * 0.5f);
            dl->AddText(f, f->FontSize, ImVec2(bb.Min.x + ui::px(16), ty), tc, t->title());
            if (badge > 0) {
                float bx = bb.Min.x + ui::px(16) + tw + ui::px(7), bh = std::round(fbadge->FontSize + ui::px(2));
                float by = std::round(bb.Min.y + (tab_h - bh) * 0.5f);
                dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), p.well, ui::px(3));
                dl->AddRect(ImVec2(bx + 0.5f, by + 0.5f), ImVec2(bx + bw - 0.5f, by + bh - 0.5f), p.line, ui::px(3), 0, 1.0f);
                dl->AddText(fbadge, fbadge->FontSize, ImVec2(bx + ui::px(5), by + std::round((bh - fbadge->FontSize) * 0.5f)), p.text, bs.c_str());
            }
            ImGui::RenderNavCursor(bb, id);
        }
        if (badge > 0) {
            ui::tooltip(out_of_date_n > 0 ? (std::to_string(badge) + " pending, " + std::to_string(out_of_date_n) + " out of date").c_str()
                                          : (std::to_string(badge) + " pending").c_str());
        }
        if (!enabled) {
            ImGui::EndDisabled();
        }
        x += w + ui::px(2);
    }
    if (!disc_open) {
        const char* why = loading ? "Opening the disc image" TK_ELLIPSIS : "Open a disc image to use the tabs.";
        ImFont* c = ui::font(ui::Font::Caption);
        float w = c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, why).x;
        if (io.DisplaySize.x - w - ui::px(10) >= x + ui::px(16)) {
            dl->AddText(c, c->FontSize, ImVec2(io.DisplaySize.x - w - ui::px(10), std::round(y0 + (height - c->FontSize) * 0.5f)), p.dim, why);
        }
    }
    ImGui::End();
    if (clicked >= 0) {
        select_tab(tabs[(size_t)clicked]->id());
    }
    /* Ctrl+Tab / Ctrl+Shift+Tab: the next or previous tab */
    if (disc_open && io.KeyCtrl && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !tabs.empty()) {
        int n = (int)tabs.size(), i = current;
        for (int k = 0; k < n; k++) {
            i = (i + (io.KeyShift ? n - 1 : 1)) % n;
            if (tab_shown((size_t)i) && (disc_open || !tabs[(size_t)i]->needs_disc())) {
                break;
            }
        }
        select_tab(tabs[(size_t)i]->id());
    }
}

void App::Impl::draw_toolbar_row(float y0, float& height)
{
    ImGuiIO& io = ImGui::GetIO();
    Tab* cur = tabs[(size_t)current].get();

    height = std::round(ui::px(12) + ImGui::GetFrameHeight() + ui::px(2));
    ImGui::SetNextWindowPos(ImVec2(0, y0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(12), ui::px(12)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##toolbar", nullptr, k_fixed);
    ImGui::PopStyleVar(3);
    ImGui::PushID(cur->id());
    ui::toolbar_begin();
    as_tab(cur, [&] { cur->toolbar(*this); });
    ui::toolbar_end();
    ImGui::PopID();
    ImGui::End();
}

/* A log line as the status bar says it: "<Tab>: <sentence>". The log keeps the raw line (the test runner's expect: reads it); this
 * drops the tab's own prefix ("Scripts: ", "[scene] ", "import: "), rewrites the common internal messages in plain words, makes
 * "1 edit(s)" a plural that agrees and starts with a capital. `curated` says the sentence is one written for people (a note is only
 * shown when it is). */
std::string App::Impl::plain_message(const std::string& raw, Tab* source, bool& curated)
{
    static const struct {
        const char* prefix;
        const char* tab;
        bool curated; /* a tab's note with this prefix is already a sentence for people */
    } k_prefixes[] = { { "Scripts: ", "scripts", true },     { "Cut-scenes: ", "events", true }, { "Text & Data: ", "data", true },
                       { "[scene] ", "scene", false },       { "import refused: ", "import", false }, { "import: ", "import", false },
                       { "glTF: ", "viewer", false },        { "Stages: ", "stages", true },    { "New monsters: ", "monsters", true },
                       { "Effect skins: ", "skins", true } };
    static const struct {
        std::regex re;
        const char* to;
    } k_rules[] = {
        { std::regex(R"(^removed the meshes of (\d+) joints?; \d+ DObjs?, (\d+) PObjs? as rigid pieces on their joints$)"),
          "$1 joints had no mesh; $2 parts imported as rigid pieces." },
        { std::regex(R"(^removed the meshes of (\d+) joints?; \d+ DObjs?, (\d+) PObjs?, \d+ envelopes? on joint_(\d+)$)"),
          "$1 joints had no mesh; $2 parts imported, skinned to joint $3." },
        { std::regex(R"(^(\d+) meshes, \d+ primitives, \d+ vertices, (\d+) triangles -> .*archive (\d+) -> (\d+) bytes.*$)"),
          "Imported $1 meshes ($2 triangles); the model file is now $4 bytes (it was $3)." },
        { std::regex(R"(^loads: (\d+) joints, \d+ DObjs, (\d+) PObjs \(\d+ envelope\), (\d+) textures$)"),
          "The imported model loads: $1 joints, $2 parts, $3 textures." },
        { std::regex(R"(^pending: (.+?) record (\d+) \(\d+ bytes\) from .*$)"), "Added $1 record $2 to the patch." },
        { std::regex(R"(^pending: (.+?) \(\d+ bytes\) from .*$)"), "Added $1 to the patch." },
        { std::regex(R"(^removed (.+) from the pending list$)"), "Removed $1 from the patch." },
        { std::regex(R"(^updated (\d+) of (\d+) out-of-date entries$)"), "Updated $1 of $2 out-of-date patch entries." },
        { std::regex(R"(^not added: (.*)$)"), "Not added to the patch: $1" },
        { std::regex(R"(^(.*): NOT built$)"), "$1 was not built." },
        { std::regex(R"(^saved (.+)$)"), "Saved $1" },
        { std::regex(R"(^opened (.+) \(\d+ objects\)$)"), "Opened $1" },
        { std::regex(R"(^added (.+)$)"), "Added $1 to the scene." },
    };
    std::string body = raw;
    std::string who = source != nullptr ? source->title() : "";
    bool prefix_curated = false, refused = false;

    curated = false;
    for (const auto& p : k_prefixes) {
        if (body.rfind(p.prefix, 0) == 0) {
            body = body.substr(std::strlen(p.prefix));
            prefix_curated = p.curated;
            refused = std::strcmp(p.prefix, "import refused: ") == 0;
            if (who.empty()) {
                Tab* t = find_tab(p.tab);
                who = t != nullptr ? t->title() : "";
            }
            break;
        }
    }
    curated = prefix_curated;
    /* a sentence that names its tab again ("New monsters: New monsters: ...", a tab's text passed on through another's log line) */
    while (!who.empty() && body.rfind(who + ": ", 0) == 0) {
        body = body.substr(who.size() + 2);
    }
    for (const auto& r : k_rules) {
        if (std::regex_match(body, r.re)) {
            body = std::regex_replace(body, r.re, r.to);
            curated = true;
            break;
        }
    }
    if (refused) {
        body = "Not imported: " + body;
        curated = true;
    }
    /* "1 edit(s)" -> "1 edit", "3 edit(s)" -> "3 edits"; a leftover "(s)" -> "s" */
    {
        static const std::regex plural(R"((\b\d+) ([A-Za-z-]+)\(s\))");
        std::string out;
        std::sregex_iterator it(body.begin(), body.end(), plural), end;
        size_t last = 0;
        for (; it != end; ++it) {
            const std::smatch& m = *it;
            out += body.substr(last, (size_t)m.position(0) - last);
            out += m[1].str() + " " + m[2].str() + (m[1].str() == "1" ? "" : "s");
            last = (size_t)(m.position(0) + m.length(0));
        }
        out += body.substr(last);
        body.clear();
        for (size_t i = 0; i < out.size(); i++) {
            if (out.compare(i, 3, "(s)") == 0) {
                body += 's';
                i += 2;
            } else {
                body += out[i];
            }
        }
    }
    /* a capital for a first word made of letters only (never a file name or an id: "y01.lsc", "main.dol") */
    size_t w_end = body.find_first_of(" :;,", 0);
    std::string first = body.substr(0, w_end);
    if (!first.empty() && first[0] >= 'a' && first[0] <= 'z' &&
        std::all_of(first.begin(), first.end(), [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '\'' || ch == '-'; })) {
        body[0] = (char)(body[0] - 'a' + 'A');
    }
    return who.empty() ? body : who + ": " + body;
}

void App::Impl::draw_status(float& height)
{
    ImGuiIO& io = ImGui::GetIO();
    const ui::Palette& p = ui::pal();

    height = std::round(ui::px(26));
    ImGui::SetNextWindowPos(ImVec2(0, io.DisplaySize.y - height));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(12), 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::px(18), 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.bg);
    ImGui::Begin("##status", nullptr, k_fixed);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float top = io.DisplaySize.y - height;
    dl->AddLine(ImVec2(0, std::floor(top) + 0.5f), ImVec2(io.DisplaySize.x, std::floor(top) + 0.5f), p.line, 1.0f);

    std::vector<std::string> parts;
    Tab* cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
    if (!disc_open) {
        parts.push_back(loading ? "Opening " + file_name_of(loading_path) + TK_ELLIPSIS : std::string("No disc open"));
    } else {
        if (cur != nullptr && !asking) {
            as_tab(cur, [&] { cur->status(*this, parts); });
        }
        parts.push_back(pending_summary());
    }
    float ty = std::round((height - ui::font(ui::Font::Caption)->FontSize) * 0.5f);
    ImGui::SetCursorPos(ImVec2(ui::px(12), ty));
    for (size_t i = 0; i < parts.size(); i++) {
        if (i > 0) {
            ImGui::SameLine();
        }
        ui::rich(parts[i], -1.0f, ui::Font::Caption, p.dim);
    }
    /* the right end: running jobs, then the last warning or error for a while */
    float right = io.DisplaySize.x - ui::px(12);
    float fh = std::round(height - ui::px(8));
    std::vector<JobImpl*> shown;
    for (auto& j : jobs) {
        shown.push_back(j.get());
    }
    for (size_t k = shown.size(); k-- > 0;) {
        JobImpl* j = shown[k];
        std::string t;
        {
            std::lock_guard<std::mutex> lock(j->m);
            t = j->text;
        }
        ImGui::PushID(j);
        float cw = ui::button_width("Cancel", ui::Button_Small);
        float bar = ui::px(150);
        ImFont* c = ui::font(ui::Font::Caption);
        float tw = c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, j->spec.title.c_str()).x;
        float x = right - cw - ui::px(8) - bar - ui::px(8) - tw;
        if (x < ui::px(200)) {
            ImGui::PopID();
            break;
        }
        ImGui::SetCursorScreenPos(ImVec2(x, top + ty));
        ui::rich(j->spec.title, -1.0f, ui::Font::Caption, p.text);
        ImGui::SetCursorScreenPos(ImVec2(x + tw + ui::px(8), top + std::round((height - ui::px(6)) * 0.5f)));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui::px(3));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, p.line2);
        ImGui::ProgressBar((float)j->frac.load(), ImVec2(bar, ui::px(6)), "");
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        ui::tooltip(t.empty() ? j->spec.title.c_str() : t.c_str());
        ImGui::SetCursorScreenPos(ImVec2(right - cw, top + std::round((height - fh) * 0.5f)));
        ImGui::BeginDisabled(j->cancel.load());
        if (ui::button("Cancel", ui::Button_Small)) {
            j->cancel = true;
            j->fkp.cancel = 1;
        }
        ImGui::EndDisabled();
        right = x - ui::px(18);
        ImGui::PopID();
    }
    /* the message: a warning or an error of any tab, or a note of this tab (12 s); cut at a word with the whole sentence in a tooltip;
     * a click opens View > Log at its line */
    std::string msg_plain;
    const LogLine* msg = shown_message(msg_plain);
    if (msg != nullptr) {
        ImFont* c = ui::font(ui::Font::Caption);
        float is = ui::px(12);
        float left_end = ImGui::GetCursorScreenPos().x;
        float maxw = std::min(ui::px(640), right - std::max(left_end + ui::px(40), right - ui::px(640)));
        std::string t = ui::fit(msg_plain, std::max(ui::px(60), maxw - is - ui::px(6)), ui::Font::Caption, true);
        float tw = c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, t.c_str()).x;
        float x = right - tw - is - ui::px(6);
        if (x > left_end + ui::px(20)) {
            ImU32 col = msg->level == Level::Error ? p.err : msg->level == Level::Warn ? p.warn : p.dim;
            ImRect bb(ImVec2(x, top), ImVec2(right, top + height));
            ImGui::SetCursorScreenPos(bb.Min);
            ImGui::InvisibleButton("##notice", bb.GetSize());
            if (ImGui::IsItemClicked()) {
                show_log = true;
                log_focus = msg->serial;
                log_focus_scroll = true;
                log_focus_t = std::chrono::steady_clock::now();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            ui::tooltip((msg_plain + "\n\nClick to see it in the log (View > Log).").c_str());
            ui::Icon ic = msg->level == Level::Error ? ui::Icon::Error : msg->level == Level::Warn ? ui::Icon::Warning : ui::Icon::Info;
            ui::draw_icon(dl, ic, ImVec2(x, std::round(top + (height - is) * 0.5f)), is, col);
            dl->AddText(c, c->FontSize, ImVec2(x + is + ui::px(6), top + ty), col, t.c_str());
        }
    }
    ImGui::End();
}

void App::Impl::draw_log_strip(float y_bottom, float& height)
{
    ImGuiIO& io = ImGui::GetIO();

    height = std::round(std::min(ui::px(200), io.DisplaySize.y * 0.3f));
    ImGui::SetNextWindowPos(ImVec2(0, y_bottom - height));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(12), ui::px(4)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##logstrip", nullptr, k_fixed);
    ImGui::PopStyleVar(3);
    ui::FrameOpts fo;
    fo.height = -ui::px(6);
    char sub[48];
    std::snprintf(sub, sizeof(sub), "%zu lines", log_lines.size());
    fo.sub = sub;
    fo.header = [this]() {
        if (ui::button("Copy", ui::Button_Small)) {
            std::string all;
            for (auto& l : log_lines) {
                all += l.text + "\n";
            }
            if (!testing_) {
                ImGui::SetClipboardText(all.c_str());
            }
        }
        ImGui::SameLine();
        if (ui::button("Clear", ui::Button_Small)) {
            log_lines.clear();
        }
        ImGui::SameLine();
        if (ui::icon_button("##closelog", ui::Icon::Close, "Hide the log (View > Log)", true, ui::Button_Ghost)) {
            show_log = false;
        }
    };
    if (ui::begin_frame("Log", fo)) {
        if (ui::begin_well("##lines", ImVec2(0, 0), ImGuiWindowFlags_HorizontalScrollbar)) {
            const ui::Palette& p = ui::pal();
            ImGui::PushFont(ui::font(ui::Font::MonoCaption));
            ImGui::Indent(ui::px(6));
            const bool focus_on = log_focus != (size_t)-1 && std::chrono::steady_clock::now() - log_focus_t < std::chrono::seconds(8);
            bool scrolled = false;
            for (auto& l : log_lines) {
                if (focus_on && l.serial == log_focus) { /* the status bar's message: highlighted, scrolled into view once */
                    ImVec2 a = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(ImGui::GetWindowPos().x, a.y), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), a.y + ImGui::GetTextLineHeight()),
                                                              p.sel);
                    if (log_focus_scroll) {
                        ImGui::SetScrollHereY(0.5f);
                        log_focus_scroll = false;
                        scrolled = true;
                    }
                }
                ImGui::PushStyleColor(ImGuiCol_Text, l.level == Level::Error ? p.err : l.level == Level::Warn ? p.warn : p.text);
                ImGui::TextUnformatted(l.text.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::Unindent(ui::px(6));
            ImGui::PopFont();
            if (!scrolled && !focus_on && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ui::end_well();
    }
    ui::end_frame();
    ImGui::End();
}

void App::Impl::open_guide(int i)
{
    if (i < 0 || i >= (int)(sizeof(k_guides) / sizeof(k_guides[0]))) {
        return;
    }
    fs::path p = u8path(exe_dir()) / "guides" / k_guides[i][2];
    auto u8 = p.u8string();
    std::string s(u8.begin(), u8.end());
    std::error_code ec;

    if (!fs::exists(p, ec)) {
        log(Level::Warn, "the guide %s is not next to the program (%s)", k_guides[i][2], s.c_str());
        return;
    }
    if (testing_) {
        log(Level::Info, "guide: %s (a test run opens nothing)", s.c_str());
        return;
    }
#ifdef _WIN32
    std::wstring w = p.wstring();
    HINSTANCE h = ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)h <= 32) { /* no program for .md files: Notepad shows it */
        ShellExecuteW(nullptr, L"open", L"notepad.exe", w.c_str(), nullptr, SW_SHOWNORMAL);
    }
#endif
    log(Level::Info, "opened the guide %s", s.c_str());
}

void App::Impl::start_apply_fkp()
{
    open_file_dialog("start_fkp", "Choose the .fkp patch to apply", { { "Falsebound Kingdom patch (*.fkp)", "fkp" }, { "All files", "*" } },
                     setting("patch_fkp_dir"), [this](Context&, const std::string& fkp) {
                         set_setting("patch_fkp_dir", folder_of(fkp));
                         fkp_after_open = fkp;
                         if (disc_open) {
                             apply_fkp_after_open();
                         } else {
                             log(Level::Info, "%s waits for your disc image", file_name_of(fkp).c_str());
                             std::string start = setting("last_iso");
                             open_file_dialog("open_iso", "Choose your disc image (the patch is applied to a copy of its files)",
                                              { { "GameCube disc image (*.iso, *.gcm)", "iso;gcm" }, { "All files", "*" } },
                                              start.empty() ? std::string() : folder_of(start), [](Context& c, const std::string& p) { c.open_iso(p); });
                         }
                     });
}

void App::Impl::apply_fkp_after_open()
{
    std::string fkp = fkp_after_open;
    Tab* p = find_tab("patch");

    fkp_after_open.clear();
    if (p == nullptr) {
        return;
    }
    select_tab("patch");
    as_tab(p, [&] { return p->navigate(*this, "fkp:" + fkp); });
}

/* "What do you want to work on?": the five areas, each naming its tabs; the current one selected */
void App::Impl::draw_area_cards(float col_w)
{
    const ui::Palette& p = ui::pal();
    ui::FrameOpts fo;
    fo.width = col_w;
    if (ui::begin_frame("What do you want to work on?", fo)) {
        ImFont* fb = ui::font(ui::Font::BodyBold);
        ImFont* fc = ui::font(ui::Font::Caption);
        float row_h = std::round(fb->FontSize + fc->FontSize + ui::px(18));
        if (ui::begin_well("##areas", ImVec2(0, row_h * (float)kAreaCount + 2.0f), ImGuiWindowFlags_NoScrollbar)) {
            float rw = ImGui::GetContentRegionAvail().x;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            for (int a = 0; a < kAreaCount; a++) {
                ImGui::PushID(a);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (ImGui::Selectable("##card", area_ == (Area)a, ImGuiSelectableFlags_None, ImVec2(rw, row_h))) {
                    pick_card((Area)a);
                }
                if (a + 1 < kAreaCount) {
                    float ly = std::floor(rp.y + row_h) - 0.5f;
                    dl->AddLine(ImVec2(rp.x, ly), ImVec2(rp.x + rw, ly), p.line2, 1.0f);
                }
                float ty = std::round(rp.y + ui::px(8));
                float tx = rp.x + ui::px(12), tw = rw - ui::px(24);
                std::string t = ui::fit(area_title((Area)a), tw, ui::Font::BodyBold);
                std::string b = ui::fit(area_blurb((Area)a), tw, ui::Font::Caption);
                dl->AddText(fb, fb->FontSize, ImVec2(tx, ty), p.text, t.c_str());
                dl->AddText(fc, fc->FontSize, ImVec2(tx, std::round(ty + fb->FontSize + ui::px(3))), p.dim, b.c_str());
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
        }
        ui::end_well();
        bool ask = setting("ui_area_ask", "1") == "1";
        if (ui::checkbox("Ask at start", &ask, "Show this question when the toolkit starts (also View > Area)")) {
            set_setting("ui_area_ask", ask ? "1" : "0");
        }
        ui::rich("Patch is in every area. Switch any time at the left of the tabs.", 0, ui::Font::Caption, p.dim);
    }
    ui::end_frame();
}

void App::Impl::draw_start_screen(float x, float y, float w, float h)
{
    const ui::Palette& p = ui::pal();

    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(24), ui::px(24)));
    ImGui::Begin("##start", nullptr, k_fixed & ~(ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse));
    ImGui::PopStyleVar(3);

    float main_w = std::min(ui::px(1180), w - ui::px(48));
    bool two = main_w >= ui::px(860);
    float gap = ui::px(28);
    float col_w = two ? std::floor((main_w - gap) * 0.5f) : main_w;
    ImGuiStorage* st = ImGui::GetStateStorage();
    ImGuiID hid = ImGui::GetID("##starth");
    float content_h = st->GetFloat(hid, ui::px(520));
    float top = std::max(ui::px(24), std::min(ui::px(96), (h - content_h) * 0.35f));
    float x0 = std::max(ui::px(24), std::round((w - main_w) * 0.5f));
    float y_start = ImGui::GetCursorPosY();

    /* left column */
    ImGui::SetCursorPos(ImVec2(x0, top));
    ImGui::BeginGroup();
    {
        ImGui::PushFont(ui::font(ui::Font::Title));
        ImGui::TextUnformatted("Falsebound Kingdom Toolkit");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(1, ui::px(0)));
        ui::rich("Edit models, scripts, cut-scenes, text and game data for Yu-Gi-Oh! The Falsebound Kingdom, and share the result as a "
                 "small patch.",
                 col_w, ui::Font::Body, p.dim);
        ImGui::Dummy(ImVec2(1, ui::px(10)));
        if (loading) {
            ui::rich("Opening **" + file_name_of(loading_path) + "**" TK_ELLIPSIS, col_w);
            for (auto& j : jobs) {
                if (j->spec.title.rfind("Opening", 0) == 0) {
                    std::string t;
                    {
                        std::lock_guard<std::mutex> lock(j->m);
                        t = j->text;
                    }
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, p.line2);
                    ImGui::ProgressBar((float)j->frac.load(), ImVec2(col_w, ui::px(8)), "");
                    ImGui::PopStyleColor();
                    ui::rich(t, col_w, ui::Font::Caption, p.dim);
                }
            }
        } else {
            if (disc_open) {
                ui::rich("**" + disc_.name + "** is open: pick what to work on.", col_w);
            }
            if (ui::button("Open disc image" TK_ELLIPSIS, ui::Button_Primary | ui::Button_Large, nullptr, "Choose your .iso or .gcm image (Ctrl+O)", !dlg_open)) {
                open_iso_dialog();
            }
            ImGui::SameLine(0, ui::px(8));
            if (ui::button("Apply someone's .fkp patch" TK_ELLIPSIS, ui::Button_Large, nullptr,
                           "Choose the .fkp file, then your disc image: its changes open in the Patch tab, ready to write a patched copy", !dlg_open)) {
                start_apply_fkp();
            }
        }
        ImGui::Dummy(ImVec2(1, ui::px(1)));
        ui::rich("Use your own GameCube disc image (USA, GYFEA4). The toolkit only reads it; everything it writes is a new file. Compressed "
                 "images (.rvz, .ciso) open for viewing only.",
                 col_w, ui::Font::Caption, p.dim);
        if (!open_error.empty()) {
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            ImGui::PushItemWidth(col_w);
            ImGui::BeginChild("##err", ImVec2(col_w, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
            ui::banner(ui::Status::Error, "Cannot open the disc", open_error.substr(open_error.find(':') == std::string::npos ? 0 : open_error.find(':') + 2));
            ImGui::EndChild();
            ImGui::PopItemWidth();
        }
        if (!dropped_notes.empty() && !loading) {
            /* edits lost when the disc closed: in full, until a disc opens again or it is dismissed */
            std::string all;
            for (const std::string& n : dropped_notes) {
                all += (all.empty() ? "" : " ") + n;
            }
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            ImGui::BeginChild("##dropped", ImVec2(col_w, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
            ui::banner(ui::Status::Warn, "Edits were not kept", all);
            ImGui::EndChild();
            if (ui::link("Dismiss", "Hide this warning (the log keeps it)")) {
                dropped_notes.clear();
            }
        }
        ImGui::Dummy(ImVec2(1, ui::px(6)));
        if (cards && !two) {
            draw_area_cards(col_w);
            ImGui::Dummy(ImVec2(1, ui::px(4)));
        }

        /* Recent */
        std::vector<std::string> rec = recent();
        std::vector<long long> times = recent_times();
        ui::FrameOpts fo;
        fo.width = col_w;
        if (ui::begin_frame("Recent", fo)) {
            if (rec.empty()) {
                ui::empty_state("No disc images opened yet", "Open your disc image to start; it is listed here next time.");
            } else {
                float row_h = std::round(ui::font(ui::Font::Body)->FontSize + ui::px(14));
                float well_h = row_h * (float)rec.size() + 2.0f;
                if (ui::begin_well("##recent", ImVec2(0, well_h), ImGuiWindowFlags_NoScrollbar)) {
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
                        ImVec2 rp = ImGui::GetCursorScreenPos();
                        float rw = ImGui::GetContentRegionAvail().x;
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        if (i + 1 < rec.size()) {
                            float ly = std::floor(rp.y + row_h) - 0.5f;
                            dl->AddLine(ImVec2(rp.x, ly), ImVec2(rp.x + rw, ly), p.line2, 1.0f);
                        }
                        float link_w = ImGui::CalcTextSize("Open").x;
                        float time_w = ui::px(96);
                        float path_w = rw - ui::px(20) - time_w - ui::px(10) - link_w - ui::px(10);
                        float ty = rp.y + std::round((row_h - ImGui::GetFontSize()) * 0.5f);
                        /* the path, shortened with an ellipsis at the end when it does not fit */
                        {
                            ImFont* m = ui::font(ui::Font::Mono);
                            std::string s = rec[i];
                            float my = rp.y + std::round((row_h - m->FontSize) * 0.5f);
                            ImGui::PushFont(m);
                            ImGui::RenderTextEllipsis(dl, ImVec2(rp.x + ui::px(10), my), ImVec2(rp.x + ui::px(10) + path_w, my + m->FontSize),
                                                      rp.x + ui::px(10) + path_w, rp.x + ui::px(10) + path_w, s.c_str(), nullptr, nullptr);
                            ImGui::PopFont();
                        }
                        ImGui::SetCursorScreenPos(ImVec2(rp.x + ui::px(10), rp.y));
                        ImGui::InvisibleButton("##path", ImVec2(path_w, row_h));
                        ui::tooltip(rec[i].c_str());
                        std::string when = there ? when_text(i < times.size() ? times[i] : 0) : std::string("Missing");
                        ImGui::SetCursorScreenPos(ImVec2(rp.x + ui::px(10) + path_w + ui::px(10), ty + 1.0f));
                        ImGui::PushFont(ui::font(ui::Font::Caption));
                        ImGui::PushStyleColor(ImGuiCol_Text, there ? p.dim : p.warn);
                        ImGui::TextUnformatted(when.c_str());
                        ImGui::PopStyleColor();
                        ImGui::PopFont();
                        ImGui::SetCursorScreenPos(ImVec2(rp.x + rw - ui::px(10) - link_w, ty));
                        ImGui::BeginDisabled(!there);
                        if (ui::link("Open", there ? nullptr : "The file is not there any more")) {
                            open_iso(rec[i]);
                        }
                        ImGui::EndDisabled();
                        ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + row_h));
                        ImGui::PopID();
                    }
                    ImGui::EndDisabled();
                }
                ui::end_well();
            }
            bool reopen = setting("reopen_last", "1") == "1";
            if (ui::checkbox("Reopen the last disc image when the toolkit starts", &reopen)) {
                set_setting("reopen_last", reopen ? "1" : "0");
            }
        }
        ui::end_frame();
        ImGui::Dummy(ImVec2(1, ui::px(4)));

        /* Guides */
        if (ui::begin_frame("Guides", fo)) {
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0, ui::px(3)));
            if (ImGui::BeginTable("##guides", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX)) {
                ImGui::TableSetupColumn("g", ImGuiTableColumnFlags_WidthFixed, ui::px(164));
                ImGui::TableSetupColumn("h", ImGuiTableColumnFlags_WidthStretch);
                for (int i = 0; i < (int)(sizeof(k_guides) / sizeof(k_guides[0])); i++) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::PushID(i);
                    if (ui::link(k_guides[i][0], k_guides[i][2])) {
                        open_guide(i);
                    }
                    ImGui::PopID();
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushFont(ui::font(ui::Font::Caption));
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(ui::font(ui::Font::Body)->Ascent - ui::font(ui::Font::Caption)->Ascent));
                    ImGui::PushStyleColor(ImGuiCol_Text, p.dim);
                    ImGui::TextUnformatted(k_guides[i][1]);
                    ImGui::PopStyleColor();
                    ImGui::PopFont();
                }
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        }
        ui::end_frame();
    }
    ImGui::EndGroup();
    float left_h = ImGui::GetItemRectSize().y;

    /* right column: what each tab does */
    float rx = two ? x0 + col_w + gap : x0;
    float ry = two ? top : ImGui::GetCursorPosY() + ui::px(12);
    ImGui::SetCursorPos(ImVec2(rx, ry + (two ? ui::px(8) : 0.0f)));
    ImGui::BeginGroup();
    {
        ui::FrameOpts fo;
        fo.width = col_w;
        if (cards) {
            if (two) {
                draw_area_cards(col_w);
            }
        } else if (ui::begin_frame("What each tab does", fo)) {
            if (ui::begin_props("##tabs", 104, ui::PropsLook::Strong)) {
                for (auto& t : tabs) {
                    if (!area_has_tab(area_, t->id())) {
                        continue;
                    }
                    ui::prop_label(t->title());
                    ui::rich(tab_blurb(t->id()));
                }
                ui::end_props();
            }
            ImVec2 lp = ImGui::GetCursorScreenPos();
            float lw = ImGui::GetContentRegionAvail().x;
            ImGui::GetWindowDrawList()->AddLine(ImVec2(lp.x, std::floor(lp.y) + 0.5f), ImVec2(lp.x + lw, std::floor(lp.y) + 0.5f), p.line2, 1.0f);
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            ui::rich("Every tab ends the same way: Add to patch, then write the .fkp file in Patch. To play someone else's mod, apply their "
                     ".fkp to your disc and write a patched copy.",
                     0, ui::Font::Caption, p.dim);
        }
        ui::end_frame();
    }
    ImGui::EndGroup();
    float right_h = ImGui::GetItemRectSize().y;
    st->SetFloat(hid, two ? std::max(left_h, right_h) : left_h + right_h + ui::px(12));
    (void)y_start;
    ImGui::End();
}

void App::Impl::draw_about()
{
    ImGuiIO& io = ImGui::GetIO();

    if (show_about) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ui::px(580), 0));
        if (ImGui::Begin("About the Falsebound Kingdom Toolkit", &show_about, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
            ui::rich("**Falsebound Kingdom Toolkit** (`fk_toolkit`): models, model imports, mission scripts, cut-scenes, text and game "
                     "data, scenes and disc patches for Yu-Gi-Oh! The Falsebound Kingdom (GameCube, USA, GYFEA4). The models are drawn with "
                     "the game's own model library (HSD) through Aurora.");
            ImGui::Spacing();
            ui::rich("It reads your own disc image and never writes to it. Exports, imported archives and patched images contain the "
                     "game's data: keep them private. Share .fkp patch files, which carry only your own changes.");
            ImGui::Spacing();
            std::string tl;
            for (auto& t : tabs) {
                tl += (tl.empty() ? "" : ", ") + std::string(t->title());
            }
            ui::rich("~~Tabs: " + tl + ". Command-line twins: fk_isotool, fk_script, fk_event, fk_data.~~", 0, ui::Font::Caption);
            ui::rich(std::string("~~Type: ") + ui::ui_face_name() + "; code in " + ui::mono_face_name() +
                         " (SIL Open Font License 1.1, in fonts/ next to the program). Dear ImGui " + ImGui::GetVersion() + ".~~",
                     0, ui::Font::Caption);
        }
        ImGui::End();
    }
    if (show_docs) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ui::px(640), 0));
        if (ImGui::Begin("Documentation", &show_docs, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
            ui::rich("The guides come with the toolkit, in `guides/` next to the program (Help > Guides opens them):");
            ImGui::Spacing();
            if (ui::begin_props("##docs", 110)) {
                ui::prop_rich("MANUAL.md", "Opening a disc, every tab, making a mod and the command-line options.");
                ui::prop_rich("SCRIPTS.md", "Mission scripts: commands, the checker, a worked example (`fk_script`).");
                ui::prop_rich("EVENTS.md", "Cut-scenes and new cut-scene numbers (`fk_event`).");
                ui::prop_rich("DATA.md", "The game's tables and the text bank (`fk_data`).");
                ui::prop_rich("IMPORT.md", "Importing a model from Blender (glTF), disc patches and .fkp files (`fk_isotool`).");
                ui::prop_rich("STAGES.md", "New map stages: painting the terrain, the bases, the scenery, the mod folder (`fk_stage`).");
                ui::end_props();
            }
            ImGui::Spacing();
            ui::rich("~~Settings file: `" + (settings.file.empty() ? std::string("(none)") : settings.file) + "`~~", 0, ui::Font::Caption);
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
    ImGui::SetNextWindowSize(ImVec2(ui::px(540), 0));
    if (ImGui::BeginPopupModal("Cannot open the disc", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ui::status(ui::Status::Error, open_error.c_str());
        ImGui::Spacing();
        ui::rich("The toolkit needs Yu-Gi-Oh! The Falsebound Kingdom for the GameCube, USA version (game id `GYFEA4`), as a plain "
                 ".iso/.gcm image made from your own disc (patching needs a plain image; viewing also reads RVZ).",
                 0, ui::Font::Body, ui::pal().dim);
        ImGui::Spacing();
        if (ui::button("OK", ui::Button_Primary) || installs != popup_installs) { /* a disc opened since: the message is old */
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

/* ---- the test runner (--test-ui) ----------------------------------------------------------------------------------------- */

bool App::Impl::test_ready()
{
    if (!jobs.empty() || dlg_open || loading || closing || pending_install || !navkeys.empty()) {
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
    if (verb == "area") { /* area:<id>: as the switcher */
        Area ar;
        if (!area_from_id(arg.c_str(), &ar)) {
            test_fail("area: no area " + arg);
            return true;
        }
        switch_area(ar, true);
        return true;
    }
    if (verb == "startcard") { /* startcard:<id>: a start-screen card */
        Area ar;
        if (!area_from_id(arg.c_str(), &ar)) {
            test_fail("startcard: no area " + arg);
            return true;
        }
        pick_card(ar);
        return true;
    }
    if (verb == "startcards") { /* startcards:1|0: the start screen's question shown, as at a start with ui_area_ask */
        cards = asking = arg != "0";
        return true;
    }
    if (verb == "expectarea") {
        if (arg != area_id(area_)) {
            test_fail(std::string("area is ") + area_id(area_) + ", not " + arg);
        } else {
            log(Level::Info, "[test-ui] ok: area %s", arg.c_str());
        }
        return true;
    }
    if (verb == "expecttabs") { /* the tabs the strip shows, in order: <id,id,...> */
        std::string have;
        for (size_t i = 0; i < tabs.size(); i++) {
            if (tab_shown(i)) {
                have += (have.empty() ? "" : ",") + std::string(tabs[i]->id());
            }
        }
        if (!tab_shown((size_t)current)) {
            test_fail(std::string("the current tab ") + tabs[(size_t)current]->id() + " is not shown");
        } else if (have != arg) {
            test_fail("tabs are " + have + ", not " + arg);
        } else {
            log(Level::Info, "[test-ui] ok: tabs %s", have.c_str());
        }
        return true;
    }
    if (verb == "expectcats") { /* Text & Data's groups in its tree: <name|name|...> */
        Tab* d = find_tab("data");
        return d != nullptr && as_tab(d, [&] { return d->test_action(*this, verb, arg); });
    }
    if (verb == "wait") {
        test_wait = std::max(1, std::atoi(arg.c_str()));
        return true;
    }
    if (verb == "scroll") {
        /* scroll:<part of a panel's name>,<pixels|end|top>: scrolls the first panel (window or child) whose ImGui name contains the
         * part ("##arright", "##placeside"); the next frame shows it (put a wait:1 before a shot) */
        size_t comma = arg.rfind(',');
        std::string part = comma == std::string::npos ? arg : arg.substr(0, comma), amount = comma == std::string::npos ? "end" : arg.substr(comma + 1);
        ImGuiContext& g = *ImGui::GetCurrentContext();
        for (ImGuiWindow* w : g.Windows) {
            if (w != nullptr && (w->Active || w->WasActive) && std::strstr(w->Name, part.c_str()) != nullptr && w->ScrollMax.y > 0.0f) {
                float y = amount == "end" ? w->ScrollMax.y : amount == "top" ? 0.0f : (float)std::atof(amount.c_str());
                ImGui::SetScrollY(w, y);
                log(Level::Info, "[test-ui] scrolled %s to %.0f of %.0f", w->Name, y, w->ScrollMax.y);
                test_wait = std::max(test_wait, 2);
                return true;
            }
        }
        std::string seen;
        for (ImGuiWindow* w : g.Windows) {
            if (w != nullptr && std::strstr(w->Name, part.c_str()) != nullptr) {
                seen += std::string(" ") + w->Name + " (scroll max " + std::to_string((int)w->ScrollMax.y) + ")";
            }
        }
        test_fail("scroll: no scrollable panel named like " + part + (seen.empty() ? std::string() : ":" + seen));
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
    if (verb == "noticeclick") { /* a click on the status bar's message: View > Log at its line */
        std::string plain;
        const LogLine* m = shown_message(plain);
        if (m == nullptr) {
            test_fail("noticeclick: the status bar shows no message");
            return true;
        }
        show_log = true;
        log_focus = m->serial;
        log_focus_scroll = true;
        log_focus_t = std::chrono::steady_clock::now();
        (m == &notice ? notice_t : note_t) = std::chrono::steady_clock::now(); /* keep it shown for the capture */
        return true;
    }
    if (verb == "expectnotice") { /* the status bar's message (its plain sentence) contains `arg` */
        std::string plain;
        shown_message(plain);
        if (plain.find(arg) == std::string::npos) {
            test_fail("status bar message \"" + plain + "\" has no \"" + arg + "\"");
        } else {
            log(Level::Info, "[test-ui] ok: notice %s", plain.c_str());
        }
        return true;
    }
    if (verb == "expectdropped") { /* the start screen's "Edits were not kept" banner contains `arg` */
        std::string all;
        for (const std::string& n : dropped_notes) {
            all += n + " ";
        }
        if (all.find(arg) == std::string::npos) {
            test_fail("start banner \"" + all + "\" has no \"" + arg + "\"");
        } else {
            log(Level::Info, "[test-ui] ok: dropped %s", all.c_str());
        }
        return true;
    }
    if (verb == "navinfo") { /* logs where the keyboard focus is (the window, the item, whether the ring shows) */
        ImGuiContext& g = *GImGui;
        log(Level::Info, "[nav] window %s, item %08X, ring %d, active %08X", g.NavWindow != nullptr ? g.NavWindow->Name : "(none)", g.NavId, g.NavCursorVisible ? 1 : 0,
            g.ActiveId);
        return true;
    }
    if (verb == "mouse") { /* mouse:<x>,<y> moves the pointer there (window pixels) and keeps it there; mouse:off lets it go */
        float mx = 0, my = 0;
        if (arg == "off") {
            test_mouse = false;
            return true;
        }
        if (std::sscanf(arg.c_str(), "%f,%f", &mx, &my) != 2) {
            return false;
        }
        test_mouse = true;
        test_mouse_x = mx;
        test_mouse_y = my;
        /* also as a move event: ImGui then sees the pointer move (after keyboard navigation it shows hover again only after a move) */
        ImGui::GetIO().AddMousePosEvent(mx, my);
        return true;
    }
    if (verb == "mousedown") { /* mousedown:1 holds the left button down at the mouse: point (pressed states in captures); mousedown:0
                                  lets it go (move the pointer off the item first, or the release is a click) */
        ImGuiIO& io = ImGui::GetIO();
        if (test_mouse) {
            io.AddMousePosEvent(test_mouse_x, test_mouse_y);
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, arg == "1");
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
    if (verb == "uigallery") { /* uigallery:1|0: the design system's components in one window */
        show_gallery = arg != "0";
        return true;
    }
    if (verb == "exit") {
        exiting = true;
        return true;
    }
    if (verb == "theme") { /* theme:dark|light (View > Theme, saved) */
        if (arg != "dark" && arg != "light") {
            return false;
        }
        set_ui_theme(arg == "light" ? ui::Theme::Light : ui::Theme::Dark);
        return true;
    }
    if (verb == "textsize") { /* textsize:<percent> (View > Text size, saved) */
        int pct = std::atoi(arg.c_str());
        if (pct < 75 || pct > 200) {
            return false;
        }
        set_text_size(pct);
        return true;
    }
    if (verb == "navkey") { /* navkey:<tab|shift+tab|space|enter|esc|up|down|left|right>[*<n>]: keyboard navigation as typed */
        std::string k = arg;
        int n = 1;
        size_t star = k.find('*');
        if (star != std::string::npos) {
            n = std::max(1, std::atoi(k.c_str() + star + 1));
            k = k.substr(0, star);
        }
        bool shift = k.rfind("shift+", 0) == 0;
        if (shift) {
            k = k.substr(6);
        }
        static const std::pair<const char*, ImGuiKey> keys[] = { { "tab", ImGuiKey_Tab },     { "space", ImGuiKey_Space }, { "enter", ImGuiKey_Enter },
                                                                 { "esc", ImGuiKey_Escape },  { "up", ImGuiKey_UpArrow },  { "down", ImGuiKey_DownArrow },
                                                                 { "left", ImGuiKey_LeftArrow }, { "right", ImGuiKey_RightArrow } };
        for (const auto& e : keys) {
            if (k == e.first) {
                for (int i = 0; i < n; i++) {
                    navkeys.push_back({ e.second, shift });
                }
                return true;
            }
        }
        return false;
    }
    if (verb == "start.applyfkp") { /* the start screen's "Apply someone's .fkp patch...": dialogs start_fkp, then open_iso */
        start_apply_fkp();
        return true;
    }
    if (verb == "start.guide") { /* start.guide:<0..5>: MANUAL, SCRIPTS, EVENTS, DATA, IMPORT, STAGES (a test run only logs the path) */
        int i = std::atoi(arg.c_str());
        if (i < 0 || i >= (int)(sizeof(k_guides) / sizeof(k_guides[0]))) {
            return false;
        }
        open_guide(i);
        return true;
    }
    if (verb == "start.reopen") {
        set_setting("reopen_last", arg != "0" ? "1" : "0");
        return true;
    }
    if (verb == "expectpatchsummary") { /* the status bar's patch text contains `arg` */
        std::string s = pending_summary();
        if (s.find(arg) == std::string::npos) {
            test_fail("patch summary \"" + s + "\" has no \"" + arg + "\"");
        } else {
            log(Level::Info, "[test-ui] ok: %s", s.c_str());
        }
        return true;
    }
    /* the former viewer's actions */
    if (verb == "model" || verb == "modeltex" || verb == "tpl" || verb == "allmonsters" || verb == "alltextures" || verb == "browse") {
        Tab* v = find_tab("viewer");
        return v != nullptr && as_tab(v, [&] { return v->test_action(*this, verb, arg); });
    }
    size_t dot = verb.find('.');
    if (dot != std::string::npos) {
        Tab* t = find_tab(verb.substr(0, dot).c_str());

        return t != nullptr && as_tab(t, [&] { return t->test_action(*this, verb.substr(dot + 1), arg); });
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
        if (!exiting && !paused) {
            ui::before_frame(); /* fonts rebuilt here when the text size or the display density changed */
        }
        if (exiting || paused || !aurora_begin_frame()) {
            continue;
        }
        AuroraWindowSize ws = aurora_get_window_size();
        ImGuiIO& io = ImGui::GetIO();
        float sx = io.DisplaySize.x > 0 ? (float)ws.fb_width / io.DisplaySize.x : 1.0f;
        float sy = io.DisplaySize.y > 0 ? (float)ws.fb_height / io.DisplaySize.y : 1.0f;
        const ui::Palette& pal = ui::pal();

        poll_dialog();
        poll_jobs();
        update_freshness();
        step_navkeys();
        if (test_mouse) {
            /* mouse: test action: the pointer held at a point (hover states in captures). Set after NewFrame, because the SDL backend
             * feeds the real pointer's position every frame while the window has the focus; the hovered window follows it. */
            io.MousePos = ImVec2(test_mouse_x, test_mouse_y);
            ImGui::UpdateHoveredWindowAndCaptureFlags();
        }
        test_step();
        for (auto& t : tabs) {
            as_tab(t.get(), [&] { t->frame(*this); });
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
            float menu_h = 0, strip_h = 0, status_h = 0, log_h = 0, tool_h = 0;
            const float W = io.DisplaySize.x, H = io.DisplaySize.y;

            draw_menu(menu_h);
            draw_tab_strip(menu_h, strip_h);
            draw_status(status_h);
            if (show_log) {
                draw_log_strip(H - status_h, log_h);
            }
            cur = tabs.empty() ? nullptr : tabs[(size_t)current].get();
            can_show = cur != nullptr && (disc_open || !cur->needs_disc());
            float top = menu_h + strip_h;

            if (!can_show || asking) {
                draw_start_screen(0, top, W, std::max(10.0f, H - top - status_h - log_h));
                vp_w = vp_h = 0;
            } else {
                draw_toolbar_row(top, tool_h);
                float body_y = top + tool_h, body_h = std::max(10.0f, H - body_y - status_h - log_h);
                bool vp = cur->wants_viewport();
                const ImGuiWindowFlags panel_flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                                                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                                     ImGuiWindowFlags_NoBringToFrontOnFocus;

                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::px(12), ui::px(10)));
                if (cur->full_body()) {
                    /* the tab lays out the whole body; the ground is painted around the viewport it places */
                    vp_placed = false;
                    vp_w = vp_h = 0;
                    ImGui::SetNextWindowPos(ImVec2(0, body_y));
                    ImGui::SetNextWindowSize(ImVec2(W, body_h));
                    ImGui::Begin("##body", nullptr, panel_flags | ImGuiWindowFlags_NoBackground);
                    ImGui::PopStyleVar(3);
                    if (focus_body) {
                        take_body_focus();
                    }
                    ImGui::PushID(cur->id());
                    as_tab(cur, [&] { cur->draw_panel(*this); });
                    ImGui::PopID();
                    ImGui::End();
                    ImDrawList* bg = ImGui::GetBackgroundDrawList();
                    if (vp && vp_placed) {
                        float x0 = vp_x, y0 = vp_y, x1 = vp_x + vp_w, y1 = vp_y + vp_h;
                        bg->AddRectFilled(ImVec2(0, body_y), ImVec2(W, y0), pal.panel);
                        bg->AddRectFilled(ImVec2(0, y1), ImVec2(W, body_y + body_h), pal.panel);
                        bg->AddRectFilled(ImVec2(0, y0), ImVec2(x0, y1), pal.panel);
                        bg->AddRectFilled(ImVec2(x1, y0), ImVec2(W, y1), pal.panel);
                        as_tab(cur, [&] { cur->draw_viewport_ui(*this); });
                    } else {
                        bg->AddRectFilled(ImVec2(0, body_y), ImVec2(W, body_y + body_h), pal.panel);
                        vp_w = vp_h = 0;
                    }
                } else {
                    float split_w = std::round(ui::px(8));
                    float pw = vp ? std::round(std::max(ui::px(220), std::min(panel_w, W - ui::px(200)))) : W;

                    ImGui::SetNextWindowPos(ImVec2(0, body_y));
                    ImGui::SetNextWindowSize(ImVec2(pw, body_h));
                    ImGui::Begin("##panel", nullptr, panel_flags);
                    ImGui::PopStyleVar(3);
                    if (focus_body) {
                        take_body_focus();
                    }
                    ImGui::PushID(cur->id());
                    as_tab(cur, [&] { cur->draw_panel(*this); });
                    ImGui::PopID();
                    ImGui::End();
                    vp_x = vp ? pw + split_w : 0;
                    vp_y = body_y;
                    vp_w = vp ? W - pw - split_w : 0;
                    vp_h = vp ? body_h : 0;
                    if (vp) {
                        /* the divider between the panel and the view (drag; saved when let go) */
                        ImGui::SetNextWindowPos(ImVec2(pw, body_y));
                        ImGui::SetNextWindowSize(ImVec2(split_w, body_h));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
                        ImGui::Begin("##split", nullptr, panel_flags | ImGuiWindowFlags_NoScrollbar);
                        ImGui::PopStyleVar(3);
                        float w = pw;
                        if (ui::splitter("##panelsplit", &w, ui::px(220), W - ui::px(200), body_h)) {
                            panel_w = w;
                        }
                        if (ImGui::IsItemActive()) {
                            panel_dragging = true;
                        } else if (panel_dragging) {
                            panel_dragging = false;
                            set_setting("panel_width", std::to_string((int)panel_w));
                        }
                        ImGui::End();
                        as_tab(cur, [&] { cur->draw_viewport_ui(*this); });
                    }
                }
                if (vp && vp_w > 0 && engine_busy()) {
                    ImDrawList* dl = ImGui::GetForegroundDrawList();
                    std::string t = "Working: " + engine_job->spec.title + " (the view returns when it is done)";
                    ImVec2 ts = ImGui::CalcTextSize(t.c_str());

                    dl->AddText(ImVec2(std::round(vp_x + (vp_w - ts.x) * 0.5f), std::round(vp_y + vp_h * 0.5f)), pal.dim, t.c_str());
                }
            }
            draw_about();
            draw_error_popup();
            ui::gallery(&show_gallery);
        }

        /* the viewport */
        {
            MvView clear{};
            ImVec4 c = ui::v4(pal.panel);
            clear.bg[0] = c.x;
            clear.bg[1] = c.y;
            clear.bg[2] = c.z;
            mv_draw_clear(&clear);
        }
        if (can_show && cur->wants_viewport() && vp_w > 0 && vp_h > 0 && !engine_busy()) {
            as_tab(cur, [&] { cur->render(*this, (int)(vp_x * sx), (int)(vp_y * sy), (int)(vp_w * sx), (int)(vp_h * sy)); });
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
            as_tab(t.get(), [&] { t->on_disc_closing(*this); });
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
    /* the design system: theme and text size from the settings, the code face next to the program */
    ui::set_theme(a.setting("ui_theme", "dark") == "light" ? ui::Theme::Light : ui::Theme::Dark);
    ui::set_scale((float)std::max(75, std::min(200, std::atoi(a.setting("ui_text_size", "100").c_str()))) / 100.0f);
    ui::init(exe_dir());
    a.log(Level::Info, "type: %s; code: %s", ui::ui_face_name(), ui::mono_face_name());
    /* tabs, in registration order */
    std::vector<TabEntry> reg = tab_registry();
    std::stable_sort(reg.begin(), reg.end(), [](const TabEntry& x, const TabEntry& y) { return x.order < y.order; });
    for (const TabEntry& e : reg) {
        a.tabs.push_back(e.factory());
    }
    /* the area: --area, else the saved one (All tools for test runs and --disc runs) */
    {
        bool cli = !o.area.empty();
        std::string want = cli ? o.area : (!a.testing_ && o.disc.empty()) ? a.setting("ui_area", "all") : std::string("all");
        Area ar = Area::All;
        if (!area_from_id(want.c_str(), &ar)) {
            a.log(Level::Info, "area: unknown \"%s\", using All tools", want.c_str());
            ar = Area::All;
        }
        a.area_ = ar;
        a.cards = a.asking = !cli && !a.testing_ && o.disc.empty() && a.setting("ui_area_ask", "1") == "1";
        a.show_current();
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
            a.reopen_hold = a.asking ? a.setting("last_iso") : std::string();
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

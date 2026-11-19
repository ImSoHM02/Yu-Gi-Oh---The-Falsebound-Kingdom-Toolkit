/*
 * The Falsebound Kingdom Toolkit: the tab framework. Every tool of fk_toolkit is a tab: a class derived from tk::Tab, registered
 * with one TK_REGISTER_TAB line in its own .cpp file. The app (tk_app.cpp) owns the window, the menu bar, the toolbar row, the
 * status bar and log, the open disc, the settings file, background jobs, file dialogs and the Patch tab's pending list; a tab
 * reaches all of them through tk::Context. DEVELOPING.md "Writing a tab" walks through a minimal tab.
 *
 * Adding a tab:
 *   1. one file `<folder>/<name>_tab.cpp` (any folder directly under port/toolkit; CMake globs `*_tab.cpp` there, and a folder
 *      may add more sources or libraries with a `tk_tab.cmake` file that CMake includes),
 *   2. in it a class derived from tk::Tab and the line `TK_REGISTER_TAB(MyTab, 40);` (the number orders the tabs: Model Viewer 10,
 *      Scene 15, Import 20, Scripts 40, Cut-scenes 45, Text & Data 50, Patch 90 (last)).
 *   3. draw it with the design system, tk_ui.h (tokens, frames, wells, tables, property sheets, toolbar clusters, the primary slot).
 *
 * Threads: every Tab method and every Context method runs on the main thread (the frame loop), except JobSpec::work, which runs
 * on a worker thread and may only use the tk::Job it is given (progress, cancel, log) and data it owns. Nothing may block the
 * frame loop: long work goes into a job.
 *
 * The engine: the game's HSD library (models, drawing) and the disc reader MvDisc (nod) are not thread-safe. A job that uses
 * them sets JobSpec::engine; while it runs, Context::engine_busy() is true and the main thread does not touch HSD or MvDisc
 * (tabs skip drawing models and loading entries; the viewport shows a "busy" note). One engine job runs at a time.
 */
#ifndef TK_TAB_H
#define TK_TAB_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "mv_core.h"
#include "tk_areas.h"
#include "isotool/fk_iso.h"

namespace tk {

enum class Level { Info, Warn, Error };

class Context;

/* The open disc. Valid from Tab::on_disc_opened until Tab::on_disc_closing returns. */
struct Disc {
    std::string path;          /* UTF-8, as opened */
    std::string name;          /* file name only */
    MvDisc* mv = nullptr;      /* nod reader: models, TPLs, DOL tables, text bank (engine rules above) */
    MvCatalog* cat = nullptr;  /* every model archive and TPL file the viewer knows (mv_catalog_build) */
    FkDisc* iso = nullptr;     /* plain-image reader (fk_iso.h) for patching; NULL for compressed images (RVZ...). Main thread only:
                                  a job opens its own FkDisc on `path` */
    std::string game_id;       /* "GYFEA4" */
    std::string dol_sha1;      /* SHA-1 of main.dol */
    bool retail = false;       /* GYFEA4 with the retail main.dol (always true unless --no-verify) */
    uint64_t size = 0;         /* image bytes */
    std::string image_sha1;    /* SHA-1 of the whole image, filled in by a background job after loading ("" until then) */
};

/* A background job, as its worker sees it. */
class Job {
public:
    virtual ~Job() = default;
    /* 0..1, and an optional line shown next to the bar ("record 3 of 7"). */
    virtual void progress(double fraction, const std::string& text = std::string()) = 0;
    virtual bool cancelled() const = 0;
    /* One line to the job's report (and the log window and stdout). */
    virtual void log(Level level, const std::string& line) = 0;
    /* Bound to this job, for fk_iso.h calls: progress and cancel / log lines. */
    virtual FkProgress* fk_progress() = 0;
    virtual const FkLog* fk_log() = 0;
};

struct JobSpec {
    std::string title;                   /* "Writing patched image" (status bar, log) */
    bool engine = false;                 /* uses HSD or MvDisc (see above) */
    std::function<bool(Job&)> work;      /* worker thread; returns success */
    /* main thread, after work returned: ok = what work returned, cancelled = Job::cancelled(), report = the job's log lines */
    std::function<void(Context&, bool ok, bool cancelled, const std::vector<std::pair<Level, std::string>>& report)> done;
};

/* File dialog filters: name "glTF model", pattern "gltf;glb" (SDL_DialogFileFilter). */
struct FileFilter {
    std::string name, pattern;
};

/* Where a tab's content stands in the pending list (Context::patch_state): not in it, in it as built, or in it from an older build
 * (the tab's content changed since). The tab's primary slot shows "Add to patch" / "In the patch" / "Update patch". */
enum class PatchState { NotIn, InPatch, OutOfDate };

/* The app's notes on a pending entry (Context::pending_info) or on a superseded one (Context::superseded). */
struct PendingInfo {
    std::string path;          /* the disc path as the disc spells it (FK_DOL_PATH for main.dol) */
    int record = -1;
    size_t size = 0;
    std::string source;        /* FkRepl::source */
    std::string tab;           /* id of the tab that built it ("" = replaced by hand, or from an .fkp) */
    std::string tab_title;     /* "Scripts" */
    long long built = 0;       /* when it was added (time()) */
    bool out_of_date = false;  /* a tab it was built from has changed content since */
    std::string stale_note;    /* "Scripts has 2 newer changed lines" (empty when current) */
    std::string replaced_by;   /* superseded entries: the display name of the entry that replaced it */
};

/* "Game code (main.dol)" for main.dol, "MONSTER.MRG record 42" for a record, else the disc path. */
std::string disc_display_name(const std::string& disc_path, int record);

class Tab;

class Context {
public:
    virtual ~Context() = default;

    /* ---- disc ---- */
    virtual bool has_disc() const = 0;
    virtual const Disc& disc() const = 0;
    virtual Disc& disc_mut() = 0;           /* main thread: e.g. a tab that computed image_sha1 */
    virtual void open_iso(const std::string& path) = 0; /* loads in the background; tabs get on_disc_opened when it is ready */
    virtual void open_iso_dialog() = 0;     /* File > Open ISO... */
    virtual void close_iso() = 0;           /* cancels jobs first; tabs get on_disc_closing */

    /* ---- settings (fk_toolkit.ini in the user dir; every set is saved at once) ---- */
    virtual std::string setting(const std::string& key, const std::string& def = std::string()) const = 0;
    virtual void set_setting(const std::string& key, const std::string& value) = 0;
    virtual const std::string& user_dir() const = 0;

    /* ---- log and status ---- */
    virtual void log(Level level, const char* fmt, ...) = 0; /* log window, status bar, stdout */

    /* ---- background jobs ---- */
    /* Starts a job; false (and a log line) when an engine job is asked for while another one runs. */
    virtual bool start_job(JobSpec spec) = 0;
    virtual bool job_running() const = 0;  /* any job */
    virtual bool engine_busy() const = 0;  /* an engine job runs: no HSD / MvDisc on the main thread */

    /* ---- file dialogs (native, through SDL3; the answer comes later, on the main thread) ----
     * `id` names the dialog for the test hook: the environment variable TK_TEST_PICK_<ID in upper case> answers it without a
     * window ("<path>", several answers for repeated dialogs separated by '|', or "cancel"). In test runs (--test-ui) a dialog
     * without an answer is cancelled instead of opened. `start` is the folder (or file) the dialog starts in. on_pick gets the
     * chosen path (UTF-8), or is not called when the user cancels (a log line says so). */
    virtual void open_file_dialog(const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                                  std::function<void(Context&, const std::string&)> on_pick) = 0;
    virtual void save_file_dialog(const char* id, const char* title, const std::vector<FileFilter>& filters, const std::string& start,
                                  std::function<void(Context&, const std::string&)> on_pick) = 0;
    virtual void folder_dialog(const char* id, const char* title, const std::string& start,
                               std::function<void(Context&, const std::string&)> on_pick) = 0;
    virtual bool dialog_open() const = 0;

    /* ---- the Patch tab's pending list (fk_iso.h FkJob; main thread only; call pending_changed after editing it) ---- */
    virtual FkJob& pending() = 0;
    /* Adds bytes (copied) for a disc file (record -1) or record; checks them against the disc; logs and returns false on refusal. */
    virtual bool add_pending(const std::string& disc_path, int record, const uint8_t* data, size_t size, const std::string& source) = 0;
    virtual void pending_changed() = 0;

    /* ---- patch freshness (main thread). The app remembers which tab built each pending entry (the tab whose code called
     * add_pending: during its draw, toolbar, frame, test action or navigate call, or during patch_rebuild) and that tab's
     * Tab::patch_version at the time. An entry is out of date when a tab it was built from reports another version now; "Update"
     * calls those tabs' Tab::patch_rebuild. Entries replaced by hand or from an .fkp have no tab and are never out of date. ---- */
    /* This tab's state for a disc file or record: NotIn when the tab did not build the entry (or there is none). */
    virtual PatchState patch_state(const Tab* tab, const std::string& disc_path, int record) = 0;
    /* Notes on pending().r[index] (never null for a valid index). */
    virtual const PendingInfo* pending_info(int index) = 0;
    /* Entries that a later one replaced (newest first; for the Patch tab's list, struck through). Emptied with the list. */
    virtual const std::vector<PendingInfo>& superseded() const = 0;
    virtual void remove_superseded(int i) = 0;
    virtual int pending_out_of_date() const = 0;
    /* Rebuilds pending().r[index] (or every out-of-date entry) from the tabs that built it. Returns false (and logs) when a tab
     * cannot. */
    virtual bool rebuild_pending(int index) = 0;
    virtual int rebuild_out_of_date() = 0;

    /* ---- tabs and the 3D viewport ---- */
    /* Selects the tab; one hidden in the current area (tk_areas.h) switches to an area that has it, with a status note. */
    virtual void select_tab(const char* id) = 0;
    /* The area the window shows (tk_areas.h): which tabs, and which Text & Data groups. */
    virtual Area area() const = 0;
    virtual Tab* find_tab(const char* id) = 0;
    /* The viewport rectangle of the current frame (window pixels; right of the panel, between the toolbar and the status bar). */
    virtual void viewport_rect(float& x, float& y, float& w, float& h) const = 0;
    /* A tab with Tab::full_body() places its viewport itself (window pixels) during draw_panel; render() then draws there. */
    virtual void place_viewport(float x, float y, float w, float h) = 0;
    /* Test runs (--test-ui) exit with a failure when a tab calls this. */
    virtual void test_fail(const std::string& why) = 0;
    virtual bool testing() const = 0;
    /* Ends the program after this frame with `code` (command-line batch runs). */
    virtual void request_exit(int code) = 0;
};

class Tab {
public:
    virtual ~Tab() = default;
    virtual const char* id() const = 0;    /* "viewer", "import", "patch" (test actions "<id>.<verb>", settings keys) */
    virtual const char* title() const = 0; /* the tab's label */
    virtual bool needs_disc() const { return true; } /* without a disc the app shows the start screen instead */

    virtual void on_disc_opened(Context&) {}
    virtual void on_disc_closing(Context&) {} /* free everything that points into the disc (models, entries, FkDisc data) */

    /* The tab's toolbar row: a full-width row under the tabs, while the tab is current. Clusters with captions
     * (ui::toolbar_cluster("Script")), then ui::toolbar_right() and the one primary action at the right end (ui::primary_slot or
     * ui::button(..., ui::Button_Primary)). tk_ui.h has the components. */
    virtual void toolbar(Context&) {}
    /* Items the tab adds to the Edit, View and Tools menus while it is current. */
    virtual void edit_menu(Context&) {}
    virtual void view_menu(Context&) {}
    virtual void tools_menu(Context&) {}
    /* The status bar while the tab is current, in the same order on every tab: selection, location, size (ui::rich markup:
     * **bold**, `mono`). The app adds the patch summary ("Patch: 3 pending, 1 out of date") after them. */
    virtual void status(Context&, std::vector<std::string>& parts) {}

    /* The body (a window under the toolbar row; use ImGui and tk_ui freely). Without full_body() it is the left panel of the panel
     * width (a draggable divider) when wants_viewport(), else the whole width. */
    virtual void draw_panel(Context&) = 0;
    /* True when the tab uses a 3D or image viewport. */
    virtual bool wants_viewport() const { return false; }
    /* True when draw_panel lays out the whole body itself (side lists, settings on the right) and, with wants_viewport(), calls
     * Context::place_viewport for the 3D view's rectangle; the app paints the body's ground around that hole. */
    virtual bool full_body() const { return false; }

    /* Patch freshness (Context, "patch freshness"). A tab that adds entries to the pending list returns, for a target it builds, a
     * number that changes whenever the content it builds from changes (cheap: it is asked every frame), and true. */
    virtual bool patch_version(Context&, const std::string& disc_path, int record, uint64_t& version) { return false; }
    /* Builds the target again from the tab's current content into the pending list (its "Add to patch" for that target). */
    virtual bool patch_rebuild(Context&, const std::string& disc_path, int record) { return false; }
    /* What changed since the build, for the Patch tab ("Scripts has 2 newer changed lines"); empty: a plain "has newer changes". */
    virtual std::string patch_stale_note(Context&, const std::string& disc_path, int record) { return std::string(); }
    /* ImGui content drawn over the viewport (an image view, a busy note); called when wants_viewport(). */
    virtual void draw_viewport_ui(Context&) {}
    /* GX/HSD drawing of the viewport (between aurora_begin_frame and aurora_end_frame, after the UI). vp_* in framebuffer pixels.
     * Not called while engine_busy(). */
    virtual void render(Context&, int vp_x, int vp_y, int vp_w, int vp_h) {}
    /* Every frame for every tab, current or not (poll results, run per-frame work). */
    virtual void frame(Context&) {}
    /* True while the tab wants the whole window as its viewport with no menus or panels (the command-line screenshot runs). */
    virtual bool hide_ui() const { return false; }
    /* False while the tab has unfinished per-frame work the test runner must wait for (a batch it steps itself). */
    virtual bool idle() const { return true; }

    /* Test hook: run action `verb` with `arg` ("viewer.model", "patch.addrecord:Model/MONSTER.MRG:42"). Return false for an unknown
     * verb (the run fails). Actions that start a dialog or a job return at once; the runner waits until they are finished. */
    virtual bool test_action(Context&, const std::string& verb, const std::string& arg) { return false; }

    /* A link from another tab ("event:<group>/<number>" from the Scripts tab opens that cut-scene). Return false when the tab does
     * not know the target; the caller selects the tab when it returns true. */
    virtual bool navigate(Context&, const std::string& target) { return false; }

    /* Values another tab may offer in its editor ("event_ids": the cut-scene ids as "group/number" with a description, which the
     * Scripts tab completes `event group= number=` with). Appends to `out`; nothing when the tab does not know `what`. */
    virtual void link_values(Context&, const std::string& what, std::vector<std::pair<std::string, std::string>>& out) {}
};

using TabFactory = std::unique_ptr<Tab> (*)();

/* Registration (static initialisation; the app creates the tabs in `order`). */
struct TabRegistrar {
    TabRegistrar(TabFactory factory, int order);
};
struct TabEntry {
    TabFactory factory;
    int order;
};
std::vector<TabEntry>& tab_registry();

} // namespace tk

#define TK_REGISTER_TAB(Class, order)                                                                                                 \
    static ::tk::TabRegistrar tk_registrar_##Class([]() -> std::unique_ptr<::tk::Tab> { return std::unique_ptr<::tk::Tab>(new Class()); }, \
                                                   (order))

#endif

/*
 * "Test in game…": see tk_testgame.h and README.md "Test in game".
 */
#include "tk_testgame.h"

#include "isotool/fk_mod.h"
#include "tk_ui.h"

#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <imgui.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>

namespace fs = std::filesystem;

namespace tk {

namespace {

fs::path u8p(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

std::string u8s(const fs::path& p)
{
    std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

std::string short_name(const std::string& path)
{
    size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? path : path.substr(s + 1);
}

bool own_saves(Context& ctx)
{
    return ctx.setting("test_game_own_saves") == "1";
}

/* The mod's folder name: the Patch tab's mod name (its Outputs field, kept in the settings) with the characters a folder cannot hold
 * replaced, else "My mod", the field's own default. */
std::string mod_name(Context& ctx)
{
    std::string n = ctx.setting("patch_mod_name");
    if (n.empty()) {
        n = "My mod";
    }
    for (char& c : n) {
        if (std::strchr("\\/:*?\"<>|", c) != nullptr || (unsigned char)c < 32) {
            c = '_';
        }
    }
    return n;
}

/* mod.ini's requires and the folders of those mods, from the New arenas tab (the mods whose arenas this one uses), so the test folder
 * holds them too */
void required_mods(Context& ctx, std::string& line, std::vector<std::string>& dirs)
{
    std::vector<std::pair<std::string, std::string>> v;
    if (Tab* t = ctx.find_tab("arenas")) {
        t->link_values(ctx, "requires", v);
        for (const auto& kv : v) {
            line += (line.empty() ? "" : ", ") + kv.first;
        }
        v.clear();
        t->link_values(ctx, "requires_dirs", v);
        for (const auto& kv : v) {
            dirs.push_back(kv.second);
        }
    }
}

std::shared_ptr<FkJob> new_job()
{
    return std::shared_ptr<FkJob>(new FkJob{}, [](FkJob* j) {
        fk_job_clear(j);
        delete j;
    });
}

/* Test hook: TK_TEST_GAME_ARGS adds arguments after the toolkit's ('|' between them), so a test run can give the program a window
 * position, a scratch settings file and no sound. */
void test_args(std::vector<std::string>& args)
{
    const char* e = std::getenv("TK_TEST_GAME_ARGS");
    if (e == nullptr || *e == '\0') {
        return;
    }
    std::string s = e, cur;
    for (char c : s) {
        if (c == '|') {
            if (!cur.empty()) {
                args.push_back(cur);
            }
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) {
        args.push_back(cur);
    }
}

void launch(Context& ctx, const GameTest& t, const std::string& program, const std::string& mods)
{
    std::vector<std::string> args = { program, "--disc", ctx.disc().path, "--mods-dir", mods, t.start_opt, t.start_value };
    if (!own_saves(ctx)) {
        std::error_code ec;
        fs::create_directories(u8p(test_game_card_dir(ctx)), ec);
        args.push_back("--card-dir");
        args.push_back(test_game_card_dir(ctx));
    }
    test_args(args);
    std::vector<const char*> argv;
    std::string shown;
    for (const std::string& a : args) {
        argv.push_back(a.c_str());
        shown += (shown.empty() ? "" : " ") + (a.find(' ') != std::string::npos ? "\"" + a + "\"" : a);
    }
    argv.push_back(nullptr);
    std::string dir = u8s(u8p(program).parent_path());
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)argv.data());
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    if (!dir.empty()) {
        SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, dir.c_str());
    }
    SDL_Process* p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (p == nullptr) {
        ctx.log(Level::Error, "Test in game: the game program did not start (%s): %s", SDL_GetError(), program.c_str());
        return;
    }
    SDL_PropertiesID pp = SDL_GetProcessProperties(p);
    long long pid = pp != 0 ? (long long)SDL_GetNumberProperty(pp, SDL_PROP_PROCESS_PID_NUMBER, 0) : 0;
    SDL_DestroyProcess(p); /* only the handle: the program goes on by itself */
    ctx.log(Level::Info, "Test in game: command line: %s", shown.c_str());
    ctx.log(Level::Info, "Test in game: the game program starts on %s (process %lld); the mod is in %s.", t.place.c_str(), pid, mods.c_str());
}

void run(Context& ctx, const GameTest& t, const std::string& program)
{
    std::error_code ec;
    if (!fs::is_regular_file(u8p(program), ec)) {
        ctx.log(Level::Error, "Test in game: the game program is missing (%s): choose it again under Tools > Choose the game program" TK_ELLIPSIS,
                program.c_str());
        return;
    }
    if (ctx.user_dir().empty()) {
        ctx.log(Level::Error, "Test in game: the toolkit has no user folder for the test folder.");
        return;
    }
    if (ctx.disc().iso == nullptr) {
        ctx.log(Level::Error, "Test in game: a mod folder needs a plain disc image (.iso, .gcm): open one.");
        return;
    }
    if (ctx.job_running()) {
        ctx.log(Level::Error, "Test in game: wait until the running job is done.");
        return;
    }
    if (!t.add_to_patch || !t.add_to_patch(ctx)) {
        ctx.log(Level::Error, "Test in game: %s could not be put in the patch (the line above says why).", t.place.c_str());
        return;
    }
    auto job = new_job();
    fk_job_copy(job.get(), &ctx.pending());
    std::string mods = test_game_mods_dir(ctx);
    std::string name = mod_name(ctx);
    std::string req;
    std::vector<std::string> req_dirs;
    required_mods(ctx, req, req_dirs);
    std::string path = ctx.disc().path;

    JobSpec s;
    s.title = "Test in game: writing the mod";
    s.work = [job, mods, name, req, req_dirs, path](Job& j) {
        std::error_code e;
        fs::path root = u8p(mods);
        fs::remove_all(root, e); /* the test folder holds only this test's mods */
        if (e) {
            j.log(Level::Error, "the test folder " + mods + " cannot be emptied (is the last test still running?): " + e.message());
            return false;
        }
        fs::create_directories(root, e);
        if (e) {
            j.log(Level::Error, "cannot make the test folder " + mods + ": " + e.message());
            return false;
        }
        FkDisc d{};
        if (!fk_disc_open(&d, path.c_str(), 1, j.fk_log())) {
            return false;
        }
        std::string dir = u8s(root / u8p(name));
        bool ok = fk_mod_write_ex(&d, job.get(), dir.c_str(), name.c_str(), req.c_str(), j.fk_log()) != 0;
        fk_disc_close(&d);
        for (const std::string& r : req_dirs) {
            fs::path src = u8p(r);
            fs::copy(src, root / src.filename(), fs::copy_options::recursive | fs::copy_options::overwrite_existing, e);
            if (e) {
                j.log(Level::Warn, "the required mod " + r + " was not copied: " + e.message());
                e.clear();
            } else {
                j.log(Level::Info, "required mod copied: " + r);
            }
        }
        return ok;
    };
    s.done = [t, program, mods](Context& c, bool ok, bool cancelled, const std::vector<std::pair<Level, std::string>>& report) {
        if (!ok) {
            std::string why;
            for (const auto& r : report) {
                if (r.first == Level::Error) {
                    why = r.second;
                    break;
                }
            }
            c.log(Level::Error, "Test in game: the mod folder was not written%s%s", why.empty() ? (cancelled ? " (cancelled)." : ".") : ": ",
                  why.c_str());
            return;
        }
        launch(c, t, program, mods);
    };
    ctx.start_job(std::move(s));
}

} // namespace

std::string test_game_mods_dir(Context& ctx)
{
    return u8s(u8p(ctx.user_dir()) / "test" / "mods");
}

std::string test_game_card_dir(Context& ctx)
{
    return u8s(u8p(ctx.user_dir()) / "test" / "card");
}

bool test_game_button(Context& ctx, const char* tooltip)
{
    return ui::button("Test in game" TK_ELLIPSIS, 0, nullptr, tooltip, ctx.has_disc() && !ctx.dialog_open());
}

static void choose_program(Context& ctx, std::function<void(Context&, const std::string&)> then)
{
    std::vector<FileFilter> f;
#ifdef _WIN32
    f.push_back({ "Programs (*.exe)", "exe" });
#endif
    f.push_back({ "All files", "*" });
    std::string cur = ctx.setting("test_game_program");
    ctx.open_file_dialog("test_game_program", "Choose the game program", f, cur.empty() ? ctx.setting("test_game_dir") : cur,
                         [then](Context& c, const std::string& p) {
                             c.set_setting("test_game_program", p);
                             c.set_setting("test_game_dir", u8s(u8p(p).parent_path()));
                             c.log(Level::Info, "Test in game: the game program is %s.", p.c_str());
                             if (then) {
                                 then(c, p);
                             }
                         });
}

void test_game_start(Context& ctx, const GameTest& t)
{
    if (t.errors > 0) {
        ctx.log(Level::Error, "Test in game: %s has %d error%s in Checks: fix them first.", t.place.c_str(), t.errors, t.errors == 1 ? "" : "s");
        return;
    }
    if (t.start_value.empty()) {
        ctx.log(Level::Error, "Test in game: %s.", t.refusal.c_str());
        return;
    }
    std::string program = ctx.setting("test_game_program");
    if (program.empty()) {
        choose_program(ctx, [t](Context& c, const std::string& p) { run(c, t, p); });
        return;
    }
    run(ctx, t, program);
}

void test_game_menu(Context& ctx)
{
    std::string p = ctx.setting("test_game_program");
    std::string label = "Game program: " + (p.empty() ? std::string("not chosen") : short_name(p));
    ImGui::MenuItem(label.c_str(), nullptr, false, false);
    if (!p.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ui::tooltip(p.c_str());
    }
    if (ImGui::MenuItem("Choose the game program" TK_ELLIPSIS, nullptr, false, !ctx.dialog_open())) {
        choose_program(ctx, nullptr);
    }
    bool own = own_saves(ctx);
    if (ImGui::MenuItem("Test with my own saves", nullptr, own)) {
        ctx.set_setting("test_game_own_saves", own ? "0" : "1");
    }
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Off: Test in game gives the game program a save folder of its own in the toolkit's user folder, so your saves are never "
                    "touched. On: the game program uses its usual saves.");
    }
}

} // namespace tk

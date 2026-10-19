/*
 * The Falsebound Kingdom Toolkit: the Model Viewer tab. Everything the former fk_modelview window did: the catalogue of the disc
 * (monsters by id and name, event scenes, arena and stage scenery, TPL texture files), the selected model drawn by the game's own
 * HSD library with its animation sets, texture files shown as images, and the exports (glTF 2.0 + PNG) into the export folder.
 * Exports run as engine jobs (tk_tab.h) with progress and cancel. The command-line batch modes (--export-all, --export-textures,
 * --screenshot, --screenshot-dir) run here too.
 */
#include "tk_tab.h"
#include "tk_modelpane.h"
#include "tk_options.h"
#include "tk_ui.h"
#include "tk_viewer.h"

#include <imgui.h>

#include <aurora/imgui.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "port_screenshot.h"

namespace tk {

void entry_base(const MvEntry& e, char* base, size_t n)
{
    switch (e.group) {
    case 0:
        std::snprintf(base, n, "monster_%03d", e.id);
        break;
    case 1:
        std::snprintf(base, n, "scene_%02d", e.id);
        break;
    case 2:
        std::snprintf(base, n, "battle%02d_%02d", e.id / 100, e.id % 100);
        break;
    default:
        std::snprintf(base, n, "local%02d_%02d", e.id / 100, e.id % 100);
        break;
    }
}

namespace {

enum Act { ACT_NONE = 0, ACT_MODEL, ACT_MODEL_TEX, ACT_TPL_IMAGES, ACT_ALL_MONSTERS, ACT_ALL_TEXTURES };

/* The exporter writes with fopen and a narrow path, which on Windows is the ANSI code page: a UTF-8 folder name goes through it, and a
 * name it cannot hold is refused instead of exporting somewhere else. */
bool to_native_path(const std::string& utf8, std::string& out, std::string& why)
{
#ifdef _WIN32
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), -1, nullptr, 0);
    std::wstring w;

    if (wn <= 0) {
        out = utf8; /* not valid UTF-8: typed or already native, use it as it is */
        return true;
    }
    w.resize((size_t)wn);
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, w.data(), wn);
    BOOL used_default = FALSE;
    int an = WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, nullptr, 0, nullptr, &used_default);

    out.assign((size_t)(an > 0 ? an : 1), '\0');
    WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, out.data(), an, nullptr, &used_default);
    out.resize(std::strlen(out.c_str()));
    if (used_default) {
        why = "the folder name has characters the exporter cannot write (it uses the system code page); choose a folder with a plain name";
        return false;
    }
    return true;
#else
    (void)why;
    out = utf8;
    return true;
#endif
}

/* Creates the folder if needed and proves that a file can be written in it. */
bool check_folder(const std::string& dir, std::string& why)
{
    namespace fs = std::filesystem;
    std::error_code ec;

    if (dir.empty()) {
        why = "no folder chosen";
        return false;
    }
    fs::create_directories(dir, ec);
    if (ec) {
        why = "cannot create the folder \"" + dir + "\": " + ec.message();
        return false;
    }
    if (!fs::is_directory(dir, ec)) {
        why = "\"" + dir + "\" is not a folder";
        return false;
    }
    fs::path probe = fs::path(dir) / ".fk_toolkit_write_test";
    {
        std::ofstream f(probe, std::ios::binary);

        if (!f || !(f << "x") || !f.flush()) {
            why = "cannot write into the folder \"" + dir + "\" (no permission, read-only or full)";
            return false;
        }
    }
    fs::remove(probe, ec);
    return true;
}

void open_folder(const char* dir)
{
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", dir, nullptr, nullptr, SW_SHOWNORMAL);
#else
    (void)dir;
#endif
}

/* Is every pixel of a PNG written by port_screenshot_png (stored deflate blocks, 8-bit RGB) the same colour? A window capture that the
 * compositor has not updated yet is one flat colour. */
bool png_uniform(const char* path)
{
    FILE* f = std::fopen(path, "rb");
    std::vector<uint8_t> d;
    size_t pos = 8;
    uint32_t width = 0;
    std::vector<uint8_t> idat;

    if (f == nullptr) {
        return false;
    }
    {
        uint8_t buf[65536];
        size_t n;

        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
            d.insert(d.end(), buf, buf + n);
        }
        std::fclose(f);
    }
    while (pos + 12 <= d.size()) {
        uint32_t len = (uint32_t)d[pos] << 24 | (uint32_t)d[pos + 1] << 16 | (uint32_t)d[pos + 2] << 8 | d[pos + 3];

        if (std::memcmp(&d[pos + 4], "IHDR", 4) == 0) {
            width = (uint32_t)d[pos + 8] << 24 | (uint32_t)d[pos + 9] << 16 | (uint32_t)d[pos + 10] << 8 | d[pos + 11];
        } else if (std::memcmp(&d[pos + 4], "IDAT", 4) == 0 && pos + 8 + len <= d.size()) {
            idat.insert(idat.end(), d.begin() + (long)pos + 8, d.begin() + (long)pos + 8 + len);
        }
        pos += 12 + len;
    }
    if (idat.size() < 8 || width == 0) {
        return false;
    }
    std::vector<uint8_t> raw;
    size_t p = 2;

    while (p + 5 <= idat.size()) {
        size_t n = idat[p + 1] | (size_t)idat[p + 2] << 8;

        if (p + 5 + n > idat.size()) {
            break;
        }
        raw.insert(raw.end(), idat.begin() + (long)p + 5, idat.begin() + (long)p + 5 + (long)n);
        if (idat[p] & 1) {
            break;
        }
        p += 5 + n;
    }
    size_t row = (size_t)width * 3 + 1;

    if (raw.size() < row + 4) {
        return false;
    }
    for (size_t i = 0; i < raw.size(); i++) {
        if (i % row != 0 && raw[i] != raw[1 + (i % row - 1) % 3]) {
            return false;
        }
    }
    return true;
}

/* Counters of a batch export. */
struct Batch {
    int ok = 0, failed = 0, skipped = 0;
    std::vector<std::string> first_errors;
};

void batch_fail(Job& j, Batch& b, const std::string& line, bool skip = false)
{
    j.log(skip ? Level::Warn : Level::Error, line);
    if (b.first_errors.size() < 3 && !skip) {
        b.first_errors.push_back(line);
    }
}

/* One item of "all monsters" (glTF) or "all textures" (PNG) exports, as the former viewer did them. Engine thread. */
void export_item(Job& j, MvDisc* disc, const MvEntry& e, bool gltf, const std::string& dir, bool anim, int fps, Batch& b)
{
    char base[64], err2[200] = "";

    if (gltf) {
        MvModel* m = mv_model_load(disc, &e, err2, sizeof(err2));

        entry_base(e, base, sizeof(base));
        if (m == nullptr) {
            batch_fail(j, b, std::string("FAIL load ") + e.label + ": " + err2);
            b.failed++;
            return;
        }
        MvExportOptions eo{};
        MvExportStats st{};

        eo.animations = anim;
        eo.bake_fps = fps;
        if (mv_export_gltf(m, dir.c_str(), base, &eo, &st, err2, sizeof(err2)) == 0) {
            char line[400];

            char extra[120] = "";

            if (st.right_matrix_prims) {
                std::snprintf(extra, sizeof(extra), " [non-root envelope: %d moving, %d helper joints]", st.right_moving_dobjs, st.helper_joints);
            }
            std::snprintf(line, sizeof(line), "OK   %s: %d nodes, %d prims, %d tris, %d tex, %d skinned, %d clips, pose offset %.2f, %d IK/scaled, %d held channels, "
                          "%d split joints, %d bind helpers, anim error %.4f%s%s", e.label, st.nodes, st.prims, st.tris, st.textures, st.skinned_prims,
                          st.anim_clips, st.skin_bind_error, st.rest_differs, st.anim_const_channels, st.split_joints, st.bind_helpers, st.anim_error,
                          st.shape_prims_skipped ? " [shape anims skipped]" : "", extra);
            if (st.nonfinite_samples) {
                std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line), " [%d joint samples not finite in the game]", st.nonfinite_samples);
            }
            if (st.shared_vtx_prims) {
                std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line), " [%d shared-vertex PObjs drawn rigid]", st.shared_vtx_prims);
            }
            j.log(Level::Info, line);
            b.ok++;
        } else {
            batch_fail(j, b, std::string("FAIL export ") + e.label + ": " + err2);
            b.failed++;
        }
        mv_model_free(m);
        return;
    }
    if (e.kind == MV_KIND_TPL) {
        MvTpl* t = mv_tpl_load(disc, &e, err2, sizeof(err2));
        std::string sub = dir + "/textures/" + (e.path + 8);

        if (t != nullptr) {
            mv_mkdir(sub.c_str());
            for (int k = 0; k < mv_tpl_count(t); k++) {
                MvImage im;
                char p[700];

                if (mv_tpl_image(t, k, &im)) {
                    std::snprintf(p, sizeof(p), "%s/tex_%03d_%d.png", sub.c_str(), e.id, k);
                    if (mv_png_write(p, im.rgba, im.w, im.h)) {
                        b.ok++;
                    } else {
                        b.failed++;
                    }
                    mv_image_free(&im);
                } else {
                    batch_fail(j, b, std::string("FAIL ") + e.label + " image " + std::to_string(k) + ": cannot decode");
                    b.failed++;
                }
            }
            mv_tpl_free(t);
        } else if (std::strstr(err2, "not a TPL") != nullptr) {
            batch_fail(j, b, std::string("SKIP ") + e.label + ": " + err2 + " (no picture in this member)", true);
            b.skipped++;
        } else {
            batch_fail(j, b, std::string("FAIL ") + e.label + ": " + err2);
            b.failed++;
        }
        return;
    }
    MvModel* m = mv_model_load(disc, &e, err2, sizeof(err2));

    if (m != nullptr) {
        entry_base(e, base, sizeof(base));
        std::string sub = dir + "/model_textures";
        int want = mv_model_info(m)->textures, got = mv_export_textures(m, sub.c_str(), base);

        b.ok += got;
        if (got != want) {
            batch_fail(j, b, std::string("FAIL ") + e.label + ": " + std::to_string(got) + " of " + std::to_string(want) + " textures decoded");
            b.failed += want - got;
        }
        mv_model_free(m);
    } else {
        batch_fail(j, b, std::string("FAIL ") + e.label + ": " + err2);
        b.failed++;
    }
}

class ViewerTab : public Tab {
public:
    const char* id() const override { return "viewer"; }
    const char* title() const override { return "Model Viewer"; }
    bool wants_viewport() const override { return true; }
    bool full_body() const override { return true; }
    bool hide_ui() const override { return shots_running && !options().shot_ui; }
    bool idle() const override { return !shots_running && pending == ACT_NONE && !mouse.busy(); }

    void on_disc_opened(Context& ctx) override;
    void on_disc_closing(Context& ctx) override;
    void toolbar(Context& ctx) override;
    void view_menu(Context& ctx) override;
    void tools_menu(Context& ctx) override;
    void status(Context& ctx, std::vector<std::string>& parts) override;
    void draw_panel(Context& ctx) override;
    void draw_viewport_ui(Context& ctx) override;
    void render(Context& ctx, int x, int y, int w, int h) override;
    void frame(Context& ctx) override;
    bool test_action(Context& ctx, const std::string& verb, const std::string& arg) override;

    void select_entry(Context& ctx, int index);
    void reveal_selection() { scroll_to_sel = 3; } /* the list scrolls to the selection */

private:
    ModelPane pane;
    MvTpl* tpl = nullptr;
    int selected = -1;
    int group = 0;
    char filter[64] = "";
    int tpl_image = 0;
    std::vector<ImTextureID> tpl_tex;
    std::vector<MvImage> tpl_imgs;
    char out_dir[512] = "";
    bool export_anim = true;
    std::string export_msg;
    bool dir_changed = false;
    int pending = ACT_NONE; /* an export waiting for the folder picker */
    bool first_open = true;
    int scroll_to_sel = 0; /* frames left to scroll the list to the selection (the list may have no height yet on the first) */
    /* command-line screenshots */
    bool shots_running = false;
    std::vector<int> shot_items;
    size_t shot_pos = 0;
    int shot_wait = 0, shot_tries = 0, shot_ok = 0, shot_failed = 0;
    /* layout */
    ViewHole hole;
    float list_w = 0;                  /* the list column (a splitter; setting viewer_list_w) */
    bool fold_model = true, fold_anim = true, fold_export = true, fold_view = true;
    MouseScript mouse;                 /* test hooks viewdrag / viewwheel */
    float cam_mark[6] = {};            /* the camera when a test drag started (expectview) */

    void draw_list(Context& ctx);
    void draw_side(Context& ctx);
    void mark_camera()
    {
        const MvView& v = pane.view;
        float c[6] = { v.yaw, v.pitch, v.dist, v.target[0], v.target[1], v.target[2] };
        std::memcpy(cam_mark, c, sizeof(c));
    }
    void free_tpl_view();
    ImTextureID tpl_texture(int i);
    bool passes_filter(const MvEntry& e) const;
    Context* ctx_ = nullptr; /* for set_msg (the app outlives the tabs) */
    void set_msg(const std::string& text)
    {
        export_msg = text;
        if (ctx_ != nullptr) {
            bool bad = text.find("refused") != std::string::npos || text.find("failed") != std::string::npos;
            ctx_->log(bad ? Level::Error : Level::Info, "[export] %s", text.c_str());
        } else {
            std::printf("[export] %s\n", text.c_str());
        }
    }
    void browse(Context& ctx);
    void request_action(Context& ctx, int act);
    /* The Scene tab gets the shown model at its animation set and frame (Tab::navigate "add:<group>:<id>:<set>:<frame>"). */
    bool open_in_scene(Context& ctx)
    {
        Tab* scene = ctx.find_tab("scene");

        if (scene == nullptr || pane.model == nullptr) {
            return false;
        }
        const MvEntry* e = mv_model_entry(pane.model);
        char t[96];
        std::snprintf(t, sizeof(t), "add:%d:%d:%d:%g", e->group, e->id, pane.anim_set, pane.frame);
        if (!scene->navigate(ctx, t)) {
            return false;
        }
        ctx.select_tab("scene");
        return true;
    }
    void start_batch(Context& ctx, bool gltf, const std::string& dir, std::vector<int> items, bool cli);
};

void ViewerTab::free_tpl_view()
{
    for (MvImage& im : tpl_imgs) {
        mv_image_free(&im);
    }
    tpl_imgs.clear();
    tpl_tex.clear();
}

ImTextureID ViewerTab::tpl_texture(int i)
{
    if (tpl_tex.size() < (size_t)mv_tpl_count(tpl)) {
        tpl_tex.assign((size_t)mv_tpl_count(tpl), (ImTextureID)0);
        tpl_imgs.assign((size_t)mv_tpl_count(tpl), MvImage{});
    }
    if (tpl_tex[(size_t)i] == (ImTextureID)0 && mv_tpl_image(tpl, i, &tpl_imgs[(size_t)i])) {
        tpl_tex[(size_t)i] = aurora_imgui_add_texture((uint32_t)tpl_imgs[(size_t)i].w, (uint32_t)tpl_imgs[(size_t)i].h, tpl_imgs[(size_t)i].rgba);
    }
    return tpl_tex[(size_t)i];
}

bool ViewerTab::passes_filter(const MvEntry& e) const
{
    if (filter[0] == '\0') {
        return true;
    }
    std::string l = e.label, f = filter;
    std::transform(l.begin(), l.end(), l.begin(), ::tolower);
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    return l.find(f) != std::string::npos;
}

void ViewerTab::select_entry(Context& ctx, int index)
{
    if (ctx.engine_busy()) {
        return;
    }
    pane.clear();
    if (tpl != nullptr) {
        mv_tpl_free(tpl);
        tpl = nullptr;
    }
    free_tpl_view();
    selected = index;
    const MvCatalog* cat = ctx.has_disc() ? ctx.disc().cat : nullptr;
    if (cat == nullptr || index < 0 || index >= cat->n) {
        return;
    }
    const MvEntry* e = &cat->e[index];
    char err[200] = "";

    group = e->group;
    if (e->kind == MV_KIND_MODEL) {
        MvModel* m = mv_model_load(ctx.disc().mv, e, err, sizeof(err));

        if (m == nullptr) {
            ctx.log(Level::Error, "cannot load %s: %s", e->label, err);
            return;
        }
        if (!mv_model_build(m)) {
            ctx.log(Level::Warn, "%s: the archive has no joint tree to draw", e->label);
        }
        pane.set_model(m);
    } else {
        tpl = mv_tpl_load(ctx.disc().mv, e, err, sizeof(err));
        if (tpl == nullptr) {
            ctx.log(Level::Error, "cannot load %s: %s", e->label, err);
            return;
        }
        tpl_image = 0;
    }
}

void ViewerTab::on_disc_opened(Context& ctx)
{
    Options& o = options();
    const MvCatalog* cat = ctx.disc().cat;

    ctx_ = &ctx;
    pane.start_yaw = o.shot_yaw;
    pane.start_pitch = o.shot_pitch;
    if (first_open) {
        pane.view.grid = o.shot_grid ? 1 : 0;
        pane.follow = o.follow;
        export_anim = o.anim;
        std::snprintf(out_dir, sizeof(out_dir), "%s", ctx.setting("export_dir").c_str());
        if (!o.out_dir.empty()) {
            std::snprintf(out_dir, sizeof(out_dir), "%s", o.out_dir.c_str()); /* the flag wins over the remembered folder for this run */
        }
    }
    bool first = first_open;
    first_open = false;
    /* the command-line batch modes (first disc only) */
    if (first && !o.export_all.empty()) {
        std::vector<int> ids = o.export_ids.empty() ? std::vector<int>() : parse_ids(o.export_ids);
        std::vector<int> groups = o.export_groups.empty() ? std::vector<int>{ 0 } : parse_ids(o.export_groups);
        std::vector<int> items;

        for (int i = 0; i < cat->n; i++) {
            const MvEntry& en = cat->e[i];

            if (en.kind == MV_KIND_MODEL && std::find(groups.begin(), groups.end(), en.group) != groups.end() &&
                (ids.empty() || std::find(ids.begin(), ids.end(), en.id) != ids.end())) {
                items.push_back(i);
            }
        }
        if (items.empty()) {
            std::fprintf(stderr, "fk_toolkit: nothing to do (check --export-ids)\n");
            ctx.request_exit(1);
            return;
        }
        start_batch(ctx, true, o.export_all, items, true);
    } else if (first && !o.export_textures_dir.empty()) {
        std::vector<int> items;

        for (int i = 0; i < cat->n; i++) {
            items.push_back(i);
        }
        start_batch(ctx, false, o.export_textures_dir, items, true);
    } else if (first && (!o.shot_dir.empty() || !o.screenshot.empty())) {
        if (!o.shot_dir.empty()) {
            mv_mkdir(o.shot_dir.c_str());
            for (int id : parse_ids(o.shot_ids)) {
                int e = find_entry(cat, "monster:" + std::to_string(id));

                if (e >= 0) {
                    shot_items.push_back(e);
                }
            }
        } else {
            int e = find_entry(cat, o.select.empty() ? "monster:0" : o.select);

            if (e >= 0) {
                shot_items.push_back(e);
            }
        }
        if (shot_items.empty()) {
            std::fprintf(stderr, "fk_toolkit: nothing to do (check --select / --shot-ids)\n");
            ctx.request_exit(1);
            return;
        }
        shots_running = true;
        ctx.select_tab("viewer");
        return;
    }
    int e = first && !o.select.empty() ? find_entry(cat, o.select) : -1;

    if (e < 0) {
        for (int i = 0; i < cat->n; i++) { /* start on the first monster */
            if (cat->e[i].group == 0) {
                e = i;
                break;
            }
        }
    }
    select_entry(ctx, e);
    scroll_to_sel = 3;
}

void ViewerTab::on_disc_closing(Context&)
{
    pane.clear();
    if (tpl != nullptr) {
        mv_tpl_free(tpl);
        tpl = nullptr;
    }
    free_tpl_view();
    selected = -1;
    shots_running = false;
    shot_items.clear();
}

void ViewerTab::browse(Context& ctx)
{
    ctx.folder_dialog("export_dir", "Export folder", out_dir, [this](Context& c, const std::string& path) {
        std::string native, why;
        int act = pending;

        pending = ACT_NONE;
        if (!to_native_path(path, native, why)) {
            set_msg("Folder refused: " + why + ".");
            return;
        }
        std::snprintf(out_dir, sizeof(out_dir), "%s", native.c_str());
        dir_changed = true;
        if (act != ACT_NONE) {
            request_action(c, act);
        } else if (check_folder(native, why)) {
            c.set_setting("export_dir", native);
            dir_changed = false;
            set_msg("Export folder: " + native);
        } else {
            set_msg("Folder refused: " + why + ".");
        }
    });
}

void ViewerTab::start_batch(Context& ctx, bool gltf, const std::string& dir, std::vector<int> items, bool cli)
{
    JobSpec s;
    auto b = std::make_shared<Batch>();
    MvDisc* disc = ctx.disc().mv;
    std::vector<MvEntry> entries;
    bool anim = export_anim;
    int fps = options().fps;

    for (int i : items) {
        entries.push_back(ctx.disc().cat->e[i]);
    }
    s.title = gltf ? "Exporting monsters (glTF)" : "Exporting textures (PNG)";
    s.engine = true;
    s.work = [=](Job& j) {
        for (size_t k = 0; k < entries.size(); k++) {
            if (j.cancelled()) {
                return false;
            }
            j.progress((double)k / (double)entries.size(), std::to_string(k + 1) + " of " + std::to_string(entries.size()));
            export_item(j, disc, entries[k], gltf, dir, anim, fps, *b);
            if ((k + 1) % 20 == 0) {
                std::printf("... %zu of %zu\n", k + 1, entries.size());
            }
        }
        return true;
    };
    s.done = [this, b, gltf, dir, cli](Context& c, bool ok, bool cancelled, const std::vector<std::pair<Level, std::string>>&) {
        std::printf("%s: %d ok, %d failed, %d skipped\n", gltf ? "export" : "textures", b->ok, b->failed, b->skipped);
        if (cli) {
            c.request_exit(b->failed != 0 || !ok ? 1 : 0);
            return;
        }
        std::string m = std::string(gltf ? "Exported " : "Exported textures: ") + std::to_string(b->ok) + (gltf ? " monster(s)" : " image(s)") + " to " + dir +
                        (b->failed != 0 ? "; " + std::to_string(b->failed) + " failed" : "") +
                        (b->skipped != 0 ? "; " + std::to_string(b->skipped) + " skipped (no picture)" : "") + (cancelled ? " (cancelled)" : "") + ".";
        for (const std::string& er : b->first_errors) {
            m += "\n" + er;
        }
        set_msg(m);
    };
    ctx.start_job(std::move(s));
}

/* What the export buttons do. With no folder yet, the picker opens first and the action runs when a folder comes back. A folder that cannot
 * be created or written is refused with the reason. */
void ViewerTab::request_action(Context& ctx, int act)
{
    std::string why, native;

    if (ctx.engine_busy()) {
        set_msg("Busy: wait for the running job.");
        return;
    }
    if (out_dir[0] == '\0') {
        pending = act;
        set_msg("Choose an export folder first; the export runs when you have picked one.");
        browse(ctx);
        return;
    }
    if (!to_native_path(out_dir, native, why) || !check_folder(native, why)) {
        while (!why.empty() && why.back() == '.') {
            why.pop_back(); /* system messages end with a full stop */
        }
        set_msg("Export refused: " + why + ".");
        return;
    }
    std::snprintf(out_dir, sizeof(out_dir), "%s", native.c_str());
    if (dir_changed) {
        ctx.set_setting("export_dir", native); /* a folder that works is the one to remember */
        dir_changed = false;
    }
    const MvCatalog* cat = ctx.disc().cat;
    std::string dir = native;

    if (act == ACT_ALL_MONSTERS || act == ACT_ALL_TEXTURES) {
        std::vector<int> ids = options().export_ids.empty() ? std::vector<int>() : parse_ids(options().export_ids);
        std::vector<int> items;

        for (int i = 0; i < cat->n; i++) {
            const MvEntry& en = cat->e[i];

            if (act == ACT_ALL_TEXTURES || (en.group == 0 && (ids.empty() || std::find(ids.begin(), ids.end(), en.id) != ids.end()))) {
                items.push_back(i);
            }
        }
        set_msg("Exporting" TK_ELLIPSIS);
        start_batch(ctx, act == ACT_ALL_MONSTERS, dir, items, false);
        return;
    }
    if ((act == ACT_MODEL || act == ACT_MODEL_TEX) && pane.model == nullptr) {
        return;
    }
    if (act == ACT_TPL_IMAGES && tpl == nullptr) {
        return;
    }
    JobSpec s;
    auto msg = std::make_shared<std::string>();
    MvModel* model = pane.model;
    MvTpl* t = tpl;
    bool anim = export_anim;
    int fps = options().fps;
    MvEntry e = act == ACT_TPL_IMAGES ? cat->e[selected] : *mv_model_entry(model);

    s.engine = true;
    s.title = act == ACT_MODEL ? "Exporting glTF" : "Exporting textures";
    s.work = [=](Job&) {
        char base[64], m[600], err[200] = "";

        entry_base(e, base, sizeof(base));
        if (act == ACT_MODEL) {
            MvExportOptions o{};
            MvExportStats st{};

            o.animations = anim;
            o.bake_fps = fps;
            if (mv_export_gltf(model, dir.c_str(), base, &o, &st, err, sizeof(err)) == 0) {
                std::snprintf(m, sizeof(m), "Exported %s to %s: %d files (%s.gltf, %s.bin, %d textures); %d nodes, %d triangles, %d animation clips", e.label,
                              dir.c_str(), 2 + st.textures, base, base, st.textures, st.nodes, st.tris, st.anim_clips);
            } else {
                std::snprintf(m, sizeof(m), "Export of %s to %s failed: %s", e.label, dir.c_str(), err);
            }
        } else if (act == ACT_MODEL_TEX) {
            int want = mv_model_info(model)->textures;
            int n = mv_export_textures(model, dir.c_str(), base);

            if (n == want) {
                std::snprintf(m, sizeof(m), "Exported %d texture(s) of %s to %s", n, e.label, dir.c_str());
            } else {
                std::snprintf(m, sizeof(m), "Exported %d of %d texture(s) of %s to %s; %d could not be decoded or written", n, want, e.label, dir.c_str(), want - n);
            }
        } else {
            const char* slash = std::strrchr(e.path, '/');
            std::string stem = slash != nullptr ? slash + 1 : e.path;
            int ok = 0, bad = 0;

            stem = stem.substr(0, stem.find('.'));
            std::transform(stem.begin(), stem.end(), stem.begin(), ::tolower);
            for (int k = 0; k < mv_tpl_count(t); k++) {
                MvImage im;
                char p[700];

                std::snprintf(p, sizeof(p), "%s/%s_%03d_%d.png", dir.c_str(), stem.c_str(), e.id, k);
                if (mv_tpl_image(t, k, &im)) {
                    if (mv_png_write(p, im.rgba, im.w, im.h)) {
                        ok++;
                    } else {
                        bad++;
                    }
                    mv_image_free(&im);
                } else {
                    bad++;
                }
            }
            if (bad == 0) {
                std::snprintf(m, sizeof(m), "Exported %d image(s) of %s to %s", ok, e.label, dir.c_str());
            } else {
                std::snprintf(m, sizeof(m), "Exported %d image(s) of %s to %s; %d failed", ok, e.label, dir.c_str(), bad);
            }
        }
        *msg = m;
        return true;
    };
    s.done = [this, msg](Context&, bool, bool, const std::vector<std::pair<Level, std::string>>&) { set_msg(*msg); };
    ctx.start_job(std::move(s));
}

void ViewerTab::toolbar(Context& ctx)
{
    bool busy = ctx.engine_busy();

    ui::toolbar_cluster("View");
    if (ui::button("Reset camera", 0, nullptr, "Frame the model again", !busy && pane.model != nullptr)) {
        pane.reset_camera();
    }
    ImGui::SameLine();
    if (ui::button(pane.playing ? "Pause" : "Play", 0, nullptr, "Play or pause the animation set", !busy && pane.model != nullptr)) {
        pane.playing = !pane.playing;
    }
    ui::toolbar_cluster("Export");
    if (ui::button("Export folder" TK_ELLIPSIS, 0, nullptr, out_dir[0] != '\0' ? out_dir : "Choose the folder the exports go to",
                   !busy && !ctx.dialog_open())) {
        browse(ctx);
    }
    ui::toolbar_right();
    if (ui::button("Export glTF" TK_ELLIPSIS, ui::Button_Primary, nullptr,
                   pane.model != nullptr ? "Export the shown model as glTF 2.0 with its textures into the export folder" : "Select a model first",
                   !busy && pane.model != nullptr)) {
        request_action(ctx, ACT_MODEL);
    }
}

void ViewerTab::view_menu(Context&)
{
    ImGui::MenuItem("Lit", nullptr, (bool*)&pane.view.lighting);
    ImGui::MenuItem("Grid", nullptr, (bool*)&pane.view.grid);
    ImGui::MenuItem("Translucent pass", nullptr, (bool*)&pane.view.show_xlu);
    ImGui::MenuItem("Follow the animation", nullptr, &pane.follow);
    if (ImGui::MenuItem("Reset camera", nullptr, false, pane.model != nullptr)) {
        pane.reset_camera();
    }
}

void ViewerTab::tools_menu(Context& ctx)
{
    bool busy = ctx.engine_busy();

    if (ImGui::MenuItem("Export all monsters (glTF)", nullptr, false, !busy)) {
        request_action(ctx, ACT_ALL_MONSTERS);
    }
    if (ImGui::MenuItem("Export all textures (PNG)", nullptr, false, !busy)) {
        request_action(ctx, ACT_ALL_TEXTURES);
    }
    if (ImGui::MenuItem("Open the export folder", nullptr, false, out_dir[0] != '\0')) {
        open_folder(out_dir);
    }
    ImGui::Separator();
}

void ViewerTab::status(Context& ctx, std::vector<std::string>& parts)
{
    const MvCatalog* cat = ctx.has_disc() ? ctx.disc().cat : nullptr;

    if (cat == nullptr || selected < 0 || selected >= cat->n) {
        return;
    }
    const MvEntry& e = cat->e[selected];
    parts.push_back(std::string("**") + e.label + "**");
    char rec[48] = "";
    if (std::strstr(e.path, ".MRG") != nullptr) {
        std::snprintf(rec, sizeof(rec), " record %d", e.id);
    }
    parts.push_back(std::string("`") + e.path + "`" + rec);
    if (pane.model != nullptr) {
        parts.push_back(ui::human_size(mv_model_info(pane.model)->raw_size));
    } else if (tpl != nullptr) {
        int n = mv_tpl_count(tpl);
        parts.push_back(std::to_string(n) + (n == 1 ? " image" : " images"));
    }
}

void ViewerTab::draw_list(Context& ctx)
{
    const MvCatalog* cat = ctx.disc().cat;
    std::string f = filter;
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    char sub[32];
    std::snprintf(sub, sizeof(sub), "%d", catalog_count(cat, group, f));
    ui::FrameOpts fo;
    fo.sub = sub;
    fo.height = -1.0f;

    bool textures = false;
    for (int i = 0; i < cat->n && !textures; i++) {
        textures = cat->e[i].group == group && cat->e[i].kind == MV_KIND_TPL;
    }
    if (ui::begin_frame(textures ? "Texture files##list" : "Models##list", fo)) {
        float w = ImGui::GetContentRegionAvail().x;
        if (ui::begin_combo("##group", cat->group_name[group], w)) {
            for (int g = 0; g < cat->n_groups; g++) {
                bool any = false;
                for (int i = 0; i < cat->n && !any; i++) {
                    any = cat->e[i].group == g;
                }
                if (any && ImGui::Selectable(cat->group_name[g], g == group)) {
                    group = g;
                }
            }
            ImGui::EndCombo();
        }
        ui::input_filter("##filter", "Filter: name or id", filter, sizeof(filter), w);
        ImGui::BeginDisabled(ctx.engine_busy());
        int scroll = scroll_to_sel > 0 ? selected : -1;
        scroll_to_sel = std::max(0, scroll_to_sel - 1);
        int hit = catalog_list("##models", cat, group, f, selected, scroll, ImVec2(0, ImGui::GetContentRegionAvail().y - ui::px(2)));
        if (hit >= 0 && hit != selected) {
            select_entry(ctx, hit);
        }
        ImGui::EndDisabled();
    }
    ui::end_frame();
}

void ViewerTab::draw_side(Context& ctx)
{
    const ui::Palette& p = ui::pal();
    const MvCatalog* cat = ctx.disc().cat;
    bool busy = ctx.engine_busy();
    float sp = ui::px(4);

    /* the selection */
    if (pane.model != nullptr) {
        if (begin_fold("Model", &fold_model)) {
            ImGui::PushFont(ui::font(ui::Font::BodyBold));
            ImGui::TextWrapped("%s", mv_model_entry(pane.model)->label);
            ImGui::PopFont();
            pane.info_ui();
            if (ctx.find_tab("scene") != nullptr && ui::button("Open in Scene", 0, nullptr, "Put this model into the Scene tab at its animation set and frame")) {
                open_in_scene(ctx);
            }
        }
        end_fold();
        ImGui::Dummy(ImVec2(1, sp));
        if (begin_fold("Animation", &fold_anim)) {
            pane.anim_ui();
        }
        end_fold();
    } else if (tpl != nullptr) {
        int n = mv_tpl_count(tpl);
        char sub[24];
        std::snprintf(sub, sizeof(sub), "%d %s", n, n == 1 ? "image" : "images");
        if (begin_fold("Texture file", &fold_model, sub)) {
            if (selected >= 0 && selected < cat->n) {
                ImGui::PushFont(ui::font(ui::Font::BodyBold));
                ImGui::TextWrapped("%s", cat->e[selected].label);
                ImGui::PopFont();
                if (ui::begin_props("##tpl", 64)) {
                    ui::prop_label("File");
                    ui::rich(std::string("`") + cat->e[selected].path + "`");
                    if (n > 1) {
                        ui::prop_label("Image");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::SliderInt("##img", &tpl_image, 0, n - 1, "%d");
                    }
                    ui::end_props();
                }
            }
        }
        end_fold();
    } else {
        ui::FrameOpts fo;
        if (ui::begin_frame("Model", fo)) {
            ui::empty_state("Nothing selected", "Pick a model or a texture file in the list on the left.");
        }
        ui::end_frame();
    }
    ImGui::Dummy(ImVec2(1, sp));

    /* exports */
    if (begin_fold("Export", &fold_export)) {
        if (ui::begin_props("##exp", 52)) {
            ui::prop_label("Folder");
            ImGui::PushFont(ui::font(ui::Font::Mono));
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputTextWithHint("##out", "none chosen yet", out_dir, sizeof(out_dir))) {
                dir_changed = true;
            }
            ImGui::PopFont();
            ui::prop_label("");
            if (ui::button("Browse" TK_ELLIPSIS, 0, nullptr, "Choose the export folder", !ctx.dialog_open())) {
                browse(ctx);
            }
            ImGui::SameLine(0, ui::px(6));
            if (ui::button("Open folder", 0, nullptr, "Show the export folder", out_dir[0] != '\0')) {
                open_folder(out_dir);
            }
            ui::prop_label("");
            ui::checkbox("With animations", &export_anim, "glTF exports carry the animation sets, baked at 30 samples a second");
            ui::end_props();
        }
        ImGui::BeginDisabled(busy);
        if (pane.model != nullptr && ui::button("Textures of this model", 0, nullptr, "Every texture of the model as PNG")) {
            request_action(ctx, ACT_MODEL_TEX);
        }
        if (tpl != nullptr && ui::button("Images of this texture file", 0, nullptr, "Every image of the file as PNG")) {
            request_action(ctx, ACT_TPL_IMAGES);
        }
        if (ui::button("All monsters (glTF)", 0, nullptr, "Every monster as glTF, a background job")) {
            request_action(ctx, ACT_ALL_MONSTERS);
        }
        ImGui::SameLine(0, ui::px(6));
        if (ui::button("All textures (PNG)", 0, nullptr, "Every texture file as PNG, a background job")) {
            request_action(ctx, ACT_ALL_TEXTURES);
        }
        ImGui::EndDisabled();
        if (!export_msg.empty()) {
            bool bad = export_msg.find("refused") != std::string::npos || export_msg.find("failed") != std::string::npos;
            ImGui::Dummy(ImVec2(1, ui::px(2)));
            ui::rich(export_msg, 0, ui::Font::Caption, bad ? p.err : p.dim);
        }
    }
    end_fold();
    ImGui::Dummy(ImVec2(1, sp));

    if (begin_fold("View", &fold_view)) {
        pane.view_ui();
    }
    end_fold();
}

void ViewerTab::draw_panel(Context& ctx)
{
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float split_w = std::round(ui::px(8)), gap = ui::px(12);
    float right_w = std::round(std::min(ui::px(330), std::max(ui::px(260), avail.x * 0.24f)));

    if (list_w <= 0) {
        list_w = (float)std::atof(ctx.setting("viewer_list_w", "0").c_str());
        if (list_w <= 0) {
            list_w = ui::px(300);
        }
    }
    float max_left = std::max(ui::px(200), avail.x - right_w - ui::px(280) - split_w - gap);
    list_w = std::round(std::clamp(list_w, ui::px(200), max_left));

    ImGui::BeginChild("##left", ImVec2(list_w, avail.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_list(ctx);
    ImGui::EndChild();
    ImGui::SameLine(0, ui::px(2));
    float w = list_w;
    if (ui::splitter("##listsplit", &w, ui::px(200), max_left, avail.y)) {
        list_w = w;
    }
    if (ImGui::IsItemDeactivated()) {
        ctx.set_setting("viewer_list_w", std::to_string((int)list_w));
    }
    ImGui::SameLine(0, ui::px(2));
    /* the view: its top on the frames' top border */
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

void ViewerTab::draw_viewport_ui(Context& ctx)
{
    if (tpl == nullptr || selected < 0 || ctx.engine_busy()) {
        return;
    }
    const ui::Palette& p = ui::pal();
    float x, y, w, h;
    ctx.viewport_rect(x, y, w, h);
    ImTextureID t = tpl_texture(std::min(tpl_image, mv_tpl_count(tpl) - 1));

    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.well);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##texview", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (t != (ImTextureID)0 && tpl_image < (int)tpl_imgs.size()) {
        const MvImage& im = tpl_imgs[(size_t)std::min(tpl_image, (int)tpl_imgs.size() - 1)];
        float avail = std::min(w - 40.0f, h - 60.0f);
        float s = std::max(1.0f, std::floor(avail / (float)std::max(im.w, im.h)));

        ui::text_dim("%d x %d, GX format %d", im.w, im.h, im.format);
        ImGui::Image(t, ImVec2((float)im.w * s, (float)im.h * s));
    } else {
        ui::text_dim("This texture could not be decoded.");
    }
    ImGui::End();
}

void ViewerTab::render(Context& ctx, int x, int y, int w, int h)
{
    float vx, vy, vw, vh;

    ctx.viewport_rect(vx, vy, vw, vh);
    if (!hide_ui()) {
        pane.camera_input(vx, vy, vw, vh, hole.mouse());
    }
    pane.tick(ImGui::GetIO().DeltaTime);
    pane.render(x, y, w, h);
}

void ViewerTab::frame(Context& ctx)
{
    mouse.step();
    if (pending != ACT_NONE && !ctx.dialog_open()) { /* the folder dialog closed without a folder */
        pending = ACT_NONE;
        set_msg("No folder chosen: nothing was exported.");
    }
    if (!shots_running || ctx.engine_busy()) {
        return;
    }
    Options& o = options();

    if (shot_wait == 0 && shot_pos < shot_items.size()) {
        select_entry(ctx, shot_items[shot_pos]);
        if (o.shot_set >= 0 && pane.model != nullptr) {
            pane.anim_set = o.shot_set;
            pane.frame = o.shot_frame;
        } else {
            pane.anim_set = -1;
        }
        pane.playing = false;
        shot_wait = 16; /* frames until the picture is on screen for the window capture (6 was not always enough) */
    } else if (shot_wait > 0 && --shot_wait == 0) {
        char p[700];
        const MvEntry& e = ctx.disc().cat->e[shot_items[shot_pos]];

        if (!o.shot_dir.empty()) {
            std::snprintf(p, sizeof(p), "%s/monster_%03d.png", o.shot_dir.c_str(), e.id);
        } else {
            std::snprintf(p, sizeof(p), "%s", o.screenshot.c_str());
        }
        bool saved = port_screenshot_png(p) != 0;

        if (saved && png_uniform(p) && shot_tries < 6) {
            shot_tries++; /* the compositor had not shown the picture yet (or nothing was drawn): wait and capture again */
            shot_wait = 15;
        } else {
            if (saved) {
                if (shot_tries > 0) {
                    std::printf("(captured after %d retries)\n", shot_tries);
                }
                std::printf("OK   %s -> %s\n", e.label, p);
                const MvView& v = pane.view;
                std::printf("camera target %.4f %.4f %.4f dist %.4f yaw %.4f pitch %.4f fov %.2f viewport %dx%d\n", v.target[0], v.target[1], v.target[2],
                            v.dist, v.yaw, v.pitch, v.fov_deg, v.vp_w, v.vp_h);
                shot_ok++;
            } else {
                std::printf("FAIL screenshot %s\n", e.label);
                shot_failed++;
            }
            shot_tries = 0;
            shot_pos++;
        }
    }
    if (shot_pos >= shot_items.size() && shot_wait == 0) {
        shots_running = false;
        ctx.request_exit(shot_failed != 0 ? 1 : 0);
    }
}

bool ViewerTab::test_action(Context& ctx, const std::string& verb, const std::string& arg)
{
    if (verb == "model") {
        request_action(ctx, ACT_MODEL);
    } else if (verb == "modeltex") {
        request_action(ctx, ACT_MODEL_TEX);
    } else if (verb == "tpl") {
        request_action(ctx, ACT_TPL_IMAGES);
    } else if (verb == "allmonsters") {
        request_action(ctx, ACT_ALL_MONSTERS);
    } else if (verb == "alltextures") {
        request_action(ctx, ACT_ALL_TEXTURES);
    } else if (verb == "browse") {
        browse(ctx);
    } else if (verb == "select") {
        if (!ctx.has_disc()) {
            return false;
        }
        int e = find_entry(ctx.disc().cat, arg);
        if (e < 0) {
            return false;
        }
        select_entry(ctx, e);
        scroll_to_sel = 3;
    } else if (verb == "set") {
        pane.anim_set = std::atoi(arg.c_str());
        pane.frame = 0;
    } else if (verb == "frame") {
        pane.frame = (float)std::atof(arg.c_str());
        pane.playing = false;
    } else if (verb == "openinscene") {
        if (!open_in_scene(ctx)) {
            ctx.test_fail("viewer.openinscene: no model shown or no Scene tab");
        }
    } else if (verb == "viewdrag" || verb == "viewwheel") { /* viewdrag:<dx>,<dy>[,<button>] from the view's middle; viewwheel:<n> (real mouse events) */
        float x, y, w, h, dx = 0, dy = 0;
        int b = 0;
        ctx.viewport_rect(x, y, w, h);
        mark_camera();
        ImVec2 mid(x + w * 0.5f, y + h * 0.5f);
        if (verb == "viewwheel") {
            mouse.wheel(mid, (float)std::atof(arg.c_str()));
        } else if (std::sscanf(arg.c_str(), "%f,%f,%d", &dx, &dy, &b) >= 2) {
            mouse.drag(mid, ImVec2(mid.x + dx, mid.y + dy), b);
        } else {
            return false;
        }
    } else if (verb == "expectview") { /* expectview:changed|same: the camera since the last viewdrag / viewwheel */
        const MvView& v = pane.view;
        float c[6] = { v.yaw, v.pitch, v.dist, v.target[0], v.target[1], v.target[2] };
        bool changed = std::memcmp(c, cam_mark, sizeof(c)) != 0;
        if (changed != (arg != "same")) {
            ctx.test_fail("viewer.expectview:" + arg + " but the camera " + (changed ? "moved" : "did not move"));
        }
    } else if (verb == "expectmodel") { /* the selected model's label contains `arg` */
        if (pane.model == nullptr || std::strstr(mv_model_entry(pane.model)->label, arg.c_str()) == nullptr) {
            ctx.test_fail("viewer shows " + std::string(pane.model != nullptr ? mv_model_entry(pane.model)->label : "nothing") + ", expected " + arg);
        }
    } else {
        return false;
    }
    return true;
}

} // namespace

void viewer_show_entry(Context& ctx, int index)
{
    ViewerTab* v = static_cast<ViewerTab*>(ctx.find_tab("viewer"));

    if (v != nullptr) {
        v->select_entry(ctx, index);
        v->reveal_selection();
        ctx.select_tab("viewer");
    }
}

TK_REGISTER_TAB(ViewerTab, 10);

} // namespace tk
